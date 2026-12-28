// Path to the data:
//   signature -> fixed block B -> [B+10] -> [+30] -> [+8*8] = play state P -> [P+90] = Client
//   Client + 4CD68: component types, + 4CDF0: component pools
//   Client + 4CE68: entity table (0x68 bytes each), + 4CE70: their count
//     +00 model hash, +48 entity (position at +B0), +50 components, +58 their count
//   Client + 537C0: interface data; +53A8 = entity of the inventory on the
//     left (us), +5AA4 = entity of the open chest
//
// All reads go through ReadProcessMemory on our own process.
// Nothing is written, no game function is called or hooked.
#include "chests.h"

#include <windows.h>
#include <atomic>
#include <cmath>
#include <cstring>
#include <map>
#include <mutex>
#include <unordered_map>

#include "signature.h"
#include "logger.h"

namespace chests {
namespace {

constexpr uintptr_t kStateManager = 0x10, kStates = 0x30, kStateId = 0x10, kClient = 0x90, kItemRegistry = 0x68;
constexpr int32_t kPlayStateId = 8;
constexpr uintptr_t kLocalEntity = 0x1470, kTypeRegistry = 0x4CD68, kPools = 0x4CDF0;
constexpr uintptr_t kEntities = 0x4CE68, kEntityCount = 0x4CE70, kEntitySize = 0x68, kEntityPos = 0xB0;
constexpr uintptr_t kTypeSize = 0x80, kTypeCrc = 0x58, kTypeName = 0x70;
constexpr uint32_t kCrcInventory = 0xA7A7A712;  // ClientInventoryComponent
constexpr uint32_t kCrcPlayer = 0x68C0A374;     // ClientPlayerControlComponent
constexpr uint32_t kInventoryStride = 0xA0;
constexpr uintptr_t kInventory = 0x68, kPlayerPos = 0x20;
constexpr uintptr_t kPlayer1 = 0x78, kPlayer2 = 0xA0;  // play state: numbers of the players of this PC, 0 = absent
constexpr uintptr_t kHud = 0x537C0, kHudLeft = 0x53A8, kHudRight = 0x5AA4;

uintptr_t g_block = 0;
const char* g_error = "";

bool Fail(const char* reason_) { g_error = reason_; return false; }

bool CopyIt(uintptr_t address, void* out, size_t size) {
    SIZE_T got = 0;
    return address >= 0x10000 && ReadProcessMemory(GetCurrentProcess(), (const void*)address, out, size, &got) &&
           got == size;
}
template <class T> bool Read(uintptr_t address, T& out) { return CopyIt(address, &out, sizeof(T)); }
bool ReadPointer(uintptr_t address, uintptr_t& out) {
    return Read(address, out) && out >= 0x10000 && (out & 7) == 0;
}

bool PlayState(uintptr_t& state) {
    uintptr_t manager, states;
    int32_t id;
    return (g_block && ReadPointer(g_block + kStateManager, manager) && ReadPointer(manager + kStates, states) &&
            ReadPointer(states + kPlayStateId * 8, state) && Read(state + kStateId, id) && id == kPlayStateId) ||
           Fail("play state not found");
}
bool Client(uintptr_t& client) {
    uintptr_t state;
    return PlayState(state) && (ReadPointer(state + kClient, client) || Fail("not in a world"));
}

bool PositionIsValid(const float (&p)[3]) {
    for (float v : p)
        if (!(std::fabs(v) < 100000.0f)) return false;  // also rejects NaN
    return p[0] != 0.0f || p[1] != 0.0f || p[2] != 0.0f;
}

// Calls fn(entity, address) for every active component of a type. Returns
// false if the list could not be read to the end.
template <class F> bool ForEach(uintptr_t client, uint32_t hash, uint32_t expectedLength, F fn) {
    uintptr_t registry, types, pools, chunk;
    uint64_t count;
    if (!ReadPointer(client + kTypeRegistry, registry) || !ReadPointer(registry, types) ||
        !Read(registry + 8, count) || count == 0 || count > 1024)
        return false;
    uint32_t type = 0, crc = 0, stride = 0;
    while (type < count && !(Read(types + type * kTypeSize + kTypeCrc, crc) && crc == hash)) ++type;
    if (type == count || !Read(types + type * kTypeSize, stride) || stride < 0x10 || stride > 0x10000 ||
        (expectedLength && stride != expectedLength) || !ReadPointer(client + kPools, pools) ||
        !Read(pools + type * 8, chunk))
        return false;

    struct Chunk { uint64_t next, unused, data; uint16_t a, b, capacity, c; };
    static_assert(sizeof(Chunk) == 0x20, "size of a block header");
    int budget = 16384;  // safety limit if the memory is inconsistent
    for (int n = 0; chunk != 0; ++n) {
        Chunk head;
        if (n >= 1024 || !Read(chunk, head)) return false;
        for (uint32_t i = 0; i < head.capacity; ++i) {
            const uintptr_t component = (uintptr_t)head.data + (uintptr_t)i * stride;
            struct { uint64_t owner; uint16_t entity; uint8_t flags; uint8_t pad[5]; } c;
            if (--budget < 0 || !Read(component, c)) return false;
            if (c.entity != 0xFFFF && (c.flags & 1)) fn(c.entity, component);
        }
        chunk = (uintptr_t)head.next;
    }
    return true;
}

// Address of an entity's row in the table, 0 if it does not exist.
uintptr_t Row(uintptr_t client, uint16_t entity_) {
    uintptr_t table;
    uint64_t count;
    if (!ReadPointer(client + kEntities, table) || !Read(client + kEntityCount, count) || count > 0x10000 ||
        entity_ >= count)
        return 0;
    return table + entity_ * kEntitySize;
}

// Based on the component names. The same model always has the same ones.
Kind KindOf(uint32_t model, uint16_t entity_) {
    static std::map<uint32_t, Kind> knownOnes;  // called by a single thread
    const auto it = knownOnes.find(model);
    if (it != knownOnes.end()) return it->second;
    const std::string c = Components(entity_);
    auto a = [&](const char* name_) { return c.find(name_) != std::string::npos; };
    if (!model || !a("ClientInventoryComponent")) return Kind::Unknown;  // incomplete read: we will try again
    return knownOnes[model] = a("ClientPlayerControlComponent") ? Kind::Player_
                          : a("PregameCharacterComponent") ? Kind::Preview
                          : a("ClientCraftingComponent")   ? Kind::Station : Kind::Chest;
}

bool ReadInventory(uintptr_t component_, uint8_t (&zones)[inventory::kZones], std::vector<inventory::InvSlot>& slots_) {
    struct { uint64_t slots_, count_; uint8_t zones[inventory::kZones]; uint8_t pad[7]; } head;
    slots_.clear();
    if (!Read(component_ + kInventory, head) || head.count_ == 0 || head.count_ > inventory::kMaxCases) return false;
    unsigned total = 0;
    for (uint8_t z : head.zones) total += z;
    if (total != head.count_) return false;
    memcpy(zones, head.zones, sizeof(zones));
    slots_.resize((size_t)head.count_);
    if (CopyIt((uintptr_t)head.slots_, slots_.data(), slots_.size() * sizeof(inventory::InvSlot))) return true;
    slots_.clear();
    return false;
}

Storage ReadStorage(uintptr_t client, uint16_t entity_, uintptr_t component_) {
    Storage s;
    s.entity_ = entity_;
    if (const uintptr_t row = Row(client, entity_)) {
        uintptr_t item;
        if (Read(row, s.model)) s.kind = KindOf(s.model, entity_);
        s.located = ReadPointer(row + 0x48, item) && Read(item + kEntityPos, s.pos) && PositionIsValid(s.pos);
    }
    s.known = ReadInventory(component_, s.zones, s.slots_);
    // A chest only has simple slots. Hotbar, equipment...: this is somebody.
    for (int z = 1; z < inventory::kZones; ++z)
        if (s.kind == Kind::Chest && s.zones[z]) s.kind = Kind::Player_;
    return s;
}

bool ItemTable(uintptr_t& entries, uint32_t& count) {
    uintptr_t state, accessor, table;
    return PlayState(state) && ReadPointer(state + kItemRegistry, accessor) && ReadPointer(accessor + 0x10, table) &&
           ReadPointer(table, entries) && Read(table + 8, count) && count > 0 && count < 0x8000;
}

}  // namespace

bool Init() {
    // Same signature as the compass and the sorting.
    const uint8_t* found = FindSignature("play state",
        "48 8D 1D ?? ?? ?? ?? 48 8B CB E8 ?? ?? ?? ?? 48 8D 05 ?? ?? ?? ?? 48 8D 0D ?? ?? ?? ?? "
        "48 89 05 ?? ?? ?? ?? E8 ?? ?? ?? ?? 48 8D 0D ?? ?? ?? ?? E8 ?? ?? ?? ?? 48 8D 0D ?? ?? ?? ?? "
        "E8 ?? ?? ?? ?? 8B 15 ?? ?? ?? ?? 48 8D 0D ?? ?? ?? ?? 33 C0 89 15");
    if (!found) return false;
    int32_t offset;
    memcpy(&offset, found + 3, sizeof(offset));
    g_block = (uintptr_t)found + 7 + offset;
    return true;
}

bool SplitScreen() {
    uintptr_t state;
    uint32_t other;
    return PlayState(state) && Read(state + kPlayer2, other) && other != 0;
}

bool RightPlayer(uint32_t player) {
    uintptr_t state;
    uint32_t firstOne;
    return !SplitScreen() || (PlayState(state) && Read(state + kPlayer1, firstOne) && firstOne == player);
}

float Distance(const State& e, const Storage& s) {
    if (!s.located) return 1e9f;
    const float x = s.pos[0] - e.pos[0], y = s.pos[1] - e.pos[1], z = s.pos[2] - e.pos[2];
    return std::sqrt(x * x + y * y + z * z);
}

const char* LastError() { return g_error; }

bool ReadNow(State& out) {
    out = State();
    uintptr_t client;
    if (!Client(client)) return false;
    if (!Read(client + kLocalEntity, out.self_) || out.self_ == 0xFFFF) return Fail("character not ready yet");

    bool self_ = false;
    std::vector<uint16_t> islandPlayers;
    const bool players_ = ForEach(client, kCrcPlayer, 0, [&](uint16_t entity_, uintptr_t component_) {
        islandPlayers.push_back(entity_);
        if (entity_ != out.self_) ++out.otherPlayers;
        else self_ = Read(component_ + kPlayerPos, out.pos) && PositionIsValid(out.pos);
    });
    if (!players_ || !self_) return Fail("character position not found");

    if (!ForEach(client, kCrcInventory, kInventoryStride, [&](uint16_t entity_, uintptr_t component_) {
            if (entity_ == out.self_) return;
            out.storages.push_back(ReadStorage(client, entity_, component_));
            for (uint16_t j : islandPlayers)
                if (j == entity_) out.storages.back().kind = Kind::Player_;
        }))
        return Fail("list of inventories not readable");

    // The inventory screen: trusted only if its left side is really ours.
    uint16_t left_, right_;
    if (Read(client + kHud + kHudLeft, left_) && Read(client + kHud + kHudRight, right_) && left_ == out.self_)
        out.isOpen = right_;
    return true;
}

bool ReadSlots(uint16_t entity_, std::vector<inventory::InvSlot>& out) {
    uintptr_t client;
    uint8_t zones[inventory::kZones];
    bool readOk = false;
    return Client(client) && ForEach(client, kCrcInventory, kInventoryStride, [&](uint16_t e, uintptr_t component_) {
               if (e == entity_) readOk = ReadInventory(component_, zones, out);
           }) && readOk;
}

bool NumberFromHash(uint32_t hash, uint16_t& number_) {
    // Built once, then read by several threads without ever changing.
    static std::unordered_map<uint32_t, uint16_t> table;
    static std::atomic<bool> ready{false};
    static std::mutex lock;
    if (!ready) {
        std::lock_guard<std::mutex> v(lock);
        uintptr_t entries;
        uint32_t count;
        if (!ready) {
            if (!ItemTable(entries, count)) return false;
            std::vector<uint64_t> boxes(count);
            if (!CopyIt(entries, boxes.data(), count * sizeof(uint64_t))) return false;
            std::unordered_map<uint32_t, uint16_t> t;
            for (uint32_t i = 0; i < count; ++i) {
                uintptr_t sheet_;
                uint32_t e;
                if (ReadPointer((uintptr_t)boxes[i], sheet_) && Read(sheet_ + 4, e)) t.emplace(e, (uint16_t)i);
            }
            if (t.size() < count / 2) return false;  // table still loading
            table.swap(t);
            ready = true;
        }
    }
    const auto it = table.find(hash);
    if (it == table.end()) return false;
    number_ = it->second;
    return true;
}

std::string Components(uint16_t entity_) {
    std::string s;
    uintptr_t client, list_, row;
    uint64_t count_;
    if (!Client(client) || !(row = Row(client, entity_)) || !Read(row + 0x58, count_)) return "not readable";
    uintptr_t item = 0;
    Read(row + 0x48, item);
    if (!item) s = "(without an entity sheet) ";
    if (!ReadPointer(row + 0x50, list_)) return s + "no component listed";
    for (uint64_t i = 0; i < count_ && i < 40; ++i) {
        uintptr_t type, text_;
        char name_[64] = {};
        if (!Read(list_ + i * 16 + 8, type) || !type || !Read(type + kTypeName, text_)) continue;
        for (int c = 0; c < 63 && Read(text_ + c, name_[c]) && name_[c]; ++c) {}
        s += name_;
        s += ' ';
    }
    return s;
}

}  // namespace chests
