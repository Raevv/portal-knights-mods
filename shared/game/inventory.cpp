// Path to the backpack:
//   signature -> fixed block B -> [B+10] -> [+30] = states -> [+8*8] = play state P
//   [P+90] = Client, which stores the components by entity type
//   ClientInventoryComponent of our character:
//     +68 address of the slots, +70 number of slots, +78 size of the 9 zones
//   [P+68] = item registry: number -> sheet (hash, maximum stack, category)
//
// All reads go through ReadProcessMemory on our own process:
// if an address is no longer valid, the call fails without raising an exception.
// Nothing is ever written, and no game function is called.
#include "inventory.h"

#include <windows.h>
#include <cstring>

#include "logger.h"
#include "signature.h"

namespace inventory {

// Names taken from the error message of the game's initializeInventory function.
const char* const kZoneName[kZones] = {
    "Backpack", "Hotbar", "Unknown zone (+12)", "Equipment", "Appearance",
    "Pet", "Crafting ingredients", "Crafting result", "Unknown zone (+18)"};

namespace {

// The play state is number 8 in the manager's array of states. Each state
// carries its own number, which lets us check that we read the right one.
constexpr uintptr_t kStateManager = 0x10, kStates = 0x30, kStateId = 0x10, kClient = 0x90, kItemRegistry = 0x68;
constexpr int32_t kPlayStateId = 8;
// Session state, parent of the play state: 0 = we are the host, 1 = guest.
constexpr uintptr_t kSession = 0x30, kRole = 0x6C;
constexpr uintptr_t kLocalEntity = 0x1470, kTypeRegistry = 0x4CD68, kPools = 0x4CDF0;
constexpr uintptr_t kTypeSize = 0x80, kTypeCrc = 0x58;
constexpr uint32_t kCrcInventory = 0xA7A7A712;  // ClientInventoryComponent
constexpr uint32_t kInventoryStride = 0xA0;
constexpr uintptr_t kInventory = 0x68;
constexpr uintptr_t kRegistryTable = 0x10, kSheetHash = 0x04, kSheetMaxStack = 0x0C;
constexpr uintptr_t kSheetRecipe = 0x30, kSheetCategory = 0x44, kSheetSubcategory = 0x48, kSheetCatalogue = 0x4C;
#ifdef PK_ITEM_USE
constexpr uintptr_t kSheetFlags = 0x40, kSheetCooldown = 0x1F0;
constexpr uint32_t kClientItemInfo = 0x80B1C643;  // first field of a full sheet
#endif

uintptr_t g_block = 0;
thread_local const char* t_error = "";  // why the last read failed

bool Fail(const char* reason_) {
    t_error = reason_;
    return false;
}

template <class T> bool Read(uintptr_t address, T& out) {
    SIZE_T got = 0;
    return address >= 0x10000 &&
           ReadProcessMemory(GetCurrentProcess(), (const void*)address, &out, sizeof(T), &got) &&
           got == sizeof(T);
}

bool ReadPointer(uintptr_t address, uintptr_t& out) {
    return Read(address, out) && out >= 0x10000 && (out & 7) == 0;
}

bool PlayState(uintptr_t& state) {
    uintptr_t manager, states;
    int32_t id;
    if (!g_block || !ReadPointer(g_block + kStateManager, manager)) return Fail("state manager not found");
    if (!ReadPointer(manager + kStates, states) || !ReadPointer(states + kPlayStateId * 8, state) ||
        !Read(state + kStateId, id))
        return Fail("play state not found");
    return id == kPlayStateId || Fail("unexpected play state (different game version?)");
}

// "Inventory" component of an entity. Chests have one too: we only
// keep the one of the requested entity. 0 if not found.
uintptr_t FindInventory(uintptr_t client, uint16_t entity) {
    uintptr_t registry, types, pools, chunk;
    uint64_t typeCount;
    if (!ReadPointer(client + kTypeRegistry, registry) || !ReadPointer(registry, types) ||
        !Read(registry + 8, typeCount) || typeCount == 0 || typeCount > 1024)
        return 0;

    uint32_t type = 0, crc = 0, stride = 0;
    while (type < typeCount && !(Read(types + type * kTypeSize + kTypeCrc, crc) && crc == kCrcInventory))
        ++type;
    if (type == typeCount || !Read(types + type * kTypeSize, stride) || stride != kInventoryStride ||
        !ReadPointer(client + kPools, pools) || !Read(pools + type * 8, chunk))
        return 0;

    struct Chunk { uint64_t next, unused, data; uint16_t a, b, capacity, c; };
    static_assert(sizeof(Chunk) == 0x20, "size of a block header");
    int budget = 4096;  // safety limit if the memory is inconsistent
    for (int n = 0; chunk != 0 && n < 256; ++n) {
        Chunk head;
        if (!Read(chunk, head)) return 0;
        for (uint32_t i = 0; i < head.capacity && budget > 0; ++i, --budget) {
            const uintptr_t component = (uintptr_t)head.data + (uintptr_t)i * stride;
            struct { uint64_t owner; uint16_t entity; uint8_t flags; uint8_t pad[5]; } c;
            if (!Read(component, c)) return 0;
            if (c.entity == entity && (c.flags & 1)) return component;
        }
        chunk = (uintptr_t)head.next;
    }
    return 0;
}

}  // namespace

bool Init() {
    // Same signature as the compass.
    const uint8_t* found = FindSignature("play state",
        "48 8D 1D ?? ?? ?? ?? 48 8B CB E8 ?? ?? ?? ?? 48 8D 05 ?? ?? ?? ?? 48 8D 0D ?? ?? ?? ?? "
        "48 89 05 ?? ?? ?? ?? E8 ?? ?? ?? ?? 48 8D 0D ?? ?? ?? ?? E8 ?? ?? ?? ?? 48 8D 0D ?? ?? ?? ?? "
        "E8 ?? ?? ?? ?? 8B 15 ?? ?? ?? ?? 48 8D 0D ?? ?? ?? ?? 33 C0 89 15");
    if (!found) return false;
    const auto* base = (const uint8_t*)GetModuleHandleW(nullptr);
    const auto* nt = (const IMAGE_NT_HEADERS*)(base + ((const IMAGE_DOS_HEADER*)base)->e_lfanew);
    int32_t offset;
    memcpy(&offset, found + 3, sizeof(offset));
    const uint8_t* block = found + 7 + offset;
    if (block < base || block >= base + nt->OptionalHeader.SizeOfImage) {
        LOG_ERROR("Signature found, but the resulting address makes no sense.");
        return false;
    }
    g_block = (uintptr_t)block;
    return true;
}

bool ReadNow(Inventory& out) {
    uintptr_t state, client;
    uint16_t self;
    if (!PlayState(state)) return false;
    if (!ReadPointer(state + kClient, client)) return Fail("not in a world");
    if (!Read(client + kLocalEntity, self) || self == 0xFFFF) return Fail("character not ready yet");
    const uintptr_t component = FindInventory(client, self);
    if (!component) return Fail("character inventory not found");

    struct { uint64_t slots_, count_; uint8_t zones[kZones]; uint8_t pad[7]; } head;
    static_assert(sizeof(head) == 0x20, "inventory header");
    if (!Read(component + kInventory, head) || head.count_ == 0 || head.count_ > kMaxCases)
        return Fail("unexpected number of slots");
    unsigned total = 0;
    for (uint8_t z : head.zones) total += z;
    if (total != head.count_ || head.zones[0] == 0) return Fail("unexpected backpack zones");

    // A single read for all the slots, more consistent than slot by slot.
    SIZE_T got = 0;
    const SIZE_T size = (SIZE_T)head.count_ * sizeof(InvSlot);
    if (head.slots_ < 0x10000 ||
        !ReadProcessMemory(GetCurrentProcess(), (const void*)head.slots_, out.slots_, size, &got) || got != size)
        return Fail("slots not readable");
    out.count_ = (int)head.count_;
    out.entity_ = self;
    memcpy(out.zones, head.zones, sizeof(out.zones));
    return true;
}

const char* LastError() { return t_error; }

bool IsHost(bool& yes) {
    uintptr_t state, session;
    int32_t role;
    if (!PlayState(state) || !ReadPointer(state + kSession, session) || !Read(session + kRole, role)) return false;
    yes = role == 0;
    return true;
}

bool ReadSheet(uint16_t number, ItemSheet& out) {
    uintptr_t state, accessor, table, entries, entry, sheet;
    uint32_t count;
    if (!PlayState(state) || !ReadPointer(state + kItemRegistry, accessor) ||
        !ReadPointer(accessor + kRegistryTable, table) || !ReadPointer(table, entries) ||
        !Read(table + 8, count) || number >= count || !ReadPointer(entries + (uintptr_t)number * 8, entry) ||
        !ReadPointer(entry, sheet) || !Read(sheet + kSheetHash, out.hash) ||
        !Read(sheet + kSheetMaxStack, out.maxStack))
        return false;
    // Only sorting needs these: a failure here does not make the sheet invalid.
    if (!Read(sheet + kSheetCategory, out.category)) out.category = 0;
    if (!Read(sheet + kSheetSubcategory, out.subcategory)) out.subcategory = 0;
    if (!Read(sheet + kSheetCatalogue, out.catalogue)) out.catalogue = 0;
    if (!Read(sheet + kSheetRecipe, out.recipe)) out.recipe = 0;
#ifdef PK_ITEM_USE
    if (!Read(sheet + kSheetFlags, out.flags)) out.flags = 0;
    uint32_t kind;
    if (!Read(sheet, kind) || kind != kClientItemInfo || !Read(sheet + kSheetCooldown, out.cooldownType)) out.cooldownType = 0;
#endif
    return true;
}

std::string ItemName(uint16_t number) { return "item #" + std::to_string(number); }

}  // namespace inventory
