// Path to the data:
//   signature -> fixed block B -> [B+10] -> [+30] = states -> [+8*8] -> [+90] = "Client" object
//   Client holds the camera, the list of icons shown above heads,
//   and the entities of the island (including every NPC and player).
//
// Online, the game receives the position of other players and stores it in these
// same lists. So we never talk to the network: we read what is already there.
//
// All reads go through ReadProcessMemory on our own process:
// if an address is no longer valid, the call fails without raising an exception.
#include "game.h"

#include <windows.h>
#include <cmath>
#include <cstdint>
#include <cstring>

#include "logger.h"

namespace game {
namespace {

// The play state is number 8 in the manager's array of states. Each state
// carries its own number, which lets us check that we read the right one.
constexpr uintptr_t kStateManager = 0x10, kStates = 0x30, kStateId = 0x10, kClient = 0x90;
constexpr int32_t kPlayStateId = 8;
constexpr uintptr_t kCamera = 0x59C20, kMatrix = 0x59C50, kCameraPos = 0x59C80;

// List of icons (HudData.questMarkerData).
constexpr uintptr_t kMarkers = 0x583F8, kMarkerCount = 0x58400;
constexpr uint32_t kMaxMarkers = 128;
struct Marker {
    uint16_t entity; uint16_t pad0;
    uint32_t type, color, questId, questState, name;
    uint32_t pad1[2];
    float pos[3]; float pad2;
    float distance; uint32_t pad3[3];
};
static_assert(sizeof(Marker) == 0x40, "size of an icon in the game");
constexpr uint32_t kMarkerNpcShop = 3;

// Entities: registry of component types, then one pool per type.
constexpr uintptr_t kLocalEntity = 0x1470, kTypeRegistry = 0x4CD68, kPools = 0x4CDF0;
constexpr uintptr_t kTypeSize = 0x80, kTypeCrc = 0x58;
constexpr uint32_t kCrcPlayer = 0x68C0A374;  // ClientPlayerControlComponent
constexpr uint32_t kCrcNpc    = 0x65B975CB;  // ClientNPCControlComponent
constexpr uintptr_t kPlayerPos = 0x20;       // position inside this component
constexpr uint16_t kNoEntity = 0xFFFF;

// -1 = any byte (relative addresses, which change from one version to the next).
constexpr int A = -1;
constexpr int kSignature[] = {
    0x48, 0x8D, 0x1D, A, A, A, A, 0x48, 0x8B, 0xCB, 0xE8, A, A, A, A, 0x48, 0x8D, 0x05, A, A, A, A,
    0x48, 0x8D, 0x0D, A, A, A, A, 0x48, 0x89, 0x05, A, A, A, A, 0xE8, A, A, A, A, 0x48, 0x8D, 0x0D,
    A, A, A, A, 0xE8, A, A, A, A, 0x48, 0x8D, 0x0D, A, A, A, A, 0xE8, A, A, A, A, 0x8B, 0x15, A, A,
    A, A, 0x48, 0x8D, 0x0D, A, A, A, A, 0x33, 0xC0, 0x89, 0x15};
constexpr size_t kSignatureSize = sizeof(kSignature) / sizeof(kSignature[0]);

uintptr_t g_moduleStart = 0, g_moduleEnd = 0;
uintptr_t g_block = 0;

template <class T> bool Read(uintptr_t address, T& out) {
    SIZE_T got = 0;
    return address >= 0x10000 &&
           ReadProcessMemory(GetCurrentProcess(), (const void*)address, &out, sizeof(T), &got) &&
           got == sizeof(T);
}

bool ReadPointer(uintptr_t address, uintptr_t& out) {
    return Read(address, out) && out >= 0x10000 && (out & 7) == 0;
}

bool InModule(uintptr_t p) { return p >= g_moduleStart && p < g_moduleEnd; }

bool Matches(const uint8_t* p) {
    for (size_t i = 0; i < kSignatureSize; ++i)
        if (kSignature[i] != A && p[i] != kSignature[i]) return false;
    return true;
}

float Dot(const float* a, const float* b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }

// A real camera matrix has three perpendicular axes of length 1, and a
// horizontal "right" axis. Recycled memory does not pass this check.
bool LooksLikeCamera(const float (&m)[3][4]) {
    for (int i = 0; i < 3; ++i) {
        if (!(std::fabs(Dot(m[i], m[i]) - 1.0f) < 0.01f)) return false;
        if (!(std::fabs(Dot(m[i], m[(i + 1) % 3])) < 0.01f)) return false;
    }
    return std::fabs(m[0][1]) < 0.01f;
}

bool ValidPosition(const float (&p)[3]) {
    for (float v : p)
        if (!(std::fabs(v) < 100000.0f)) return false;  // also rejects NaN
    return true;
}

struct ComponentType { uint32_t crc; uint32_t index; };
ComponentType g_npcType = {kCrcNpc, 0}, g_playerType = {kCrcPlayer, 0};

// Calls fn(entity number, component address) for every active component
// of a type. The type is found by its hash, not by a fixed position.
template <class F> void ForEachComponent(uintptr_t client, ComponentType& type, F fn) {
    uintptr_t registry, types, pools, chunk;
    uint64_t typeCount;
    if (!ReadPointer(client + kTypeRegistry, registry) || !ReadPointer(registry, types) ||
        !Read(registry + 8, typeCount) || typeCount == 0 || typeCount > 1024)
        return;

    auto matches = [&](uint32_t i) {
        uint32_t crc;
        return i < typeCount && Read(types + i * kTypeSize + kTypeCrc, crc) && crc == type.crc;
    };
    if (!matches(type.index)) {
        uint32_t i = 0;
        while (i < typeCount && !matches(i)) ++i;
        if (i == typeCount) return;
        type.index = i;
    }

    uint32_t stride;
    if (!Read(types + type.index * kTypeSize, stride) || stride < 0x10 || stride > 0x10000 ||
        !ReadPointer(client + kPools, pools) || !Read(pools + type.index * 8, chunk))
        return;

    // Each block of the pool points to the next one.
    struct Chunk { uint64_t next, unused, data; uint16_t a, b, capacity, c; };
    static_assert(sizeof(Chunk) == 0x20, "size of a block header");
    int budget = 512;  // safety limit if the memory is inconsistent
    for (int n = 0; chunk != 0 && n < 64; ++n) {
        Chunk head;
        if (!Read(chunk, head)) return;
        for (uint32_t i = 0; i < head.capacity && budget > 0; ++i, --budget) {
            const uintptr_t component = (uintptr_t)head.data + (uintptr_t)i * stride;
            struct { uint64_t owner; uint16_t entity; uint8_t flags; uint8_t pad[5]; } c;
            if (!Read(component, c)) return;
            if (c.entity != kNoEntity && (c.flags & 1)) fn(c.entity, component);
        }
        chunk = (uintptr_t)head.next;
    }
}

void AddIcon(Snapshot& out, uint16_t entity, IconKind kind, const float (&pos)[3], const float (&from)[3]) {
    if (out.iconCount >= Snapshot::kMaxIcons || !ValidPosition(pos)) return;
    const float dx = pos[0] - from[0], dy = pos[1] - from[1], dz = pos[2] - from[2];
    Icon& icon = out.icons[out.iconCount++];
    icon.entity = entity;
    icon.kind = kind;
    icon.distance = std::sqrt(dx * dx + dy * dy + dz * dz);
    const float b = std::atan2(dx, dz) * 57.2957795f;  // north = +Z, east = +X
    icon.bearing = b < 0.0f ? b + 360.0f : b;
}

void ReadIcons(uintptr_t client, Snapshot& out) {
    uint16_t self = kNoEntity;
    Read(client + kLocalEntity, self);

    // Players on the island: us (origin of the distances) and the others.
    struct Other { uint16_t entity; float pos[3]; } others[8];
    int otherCount = 0;
    float from[3];
    bool haveSelf = false;
    ForEachComponent(client, g_playerType, [&](uint16_t entity, uintptr_t component) {
        float pos[3];
        if (!Read(component + kPlayerPos, pos) || !ValidPosition(pos)) return;
        if (entity == self) {
            memcpy(from, pos, sizeof(from));
            haveSelf = true;
        } else if (otherCount < 8) {
            others[otherCount].entity = entity;
            memcpy(others[otherCount++].pos, pos, sizeof(pos));
        }
    });
    if (!haveSelf && (!Read(client + kCameraPos, from) || !ValidPosition(from))) return;

    // NPCs: entities that have the NPC component AND that the game marks with an
    // icon. An NPC can have several icons (one per quest): it is kept
    // only once.
    uintptr_t list;
    uint32_t count;
    static Marker markers[kMaxMarkers];  // only one thread draws at a time
    SIZE_T got = 0;
    if (ReadPointer(client + kMarkers, list) && Read(client + kMarkerCount, count) && count > 0 &&
        count <= kMaxMarkers &&
        ReadProcessMemory(GetCurrentProcess(), (const void*)list, markers, count * sizeof(Marker), &got) &&
        got == count * sizeof(Marker)) {
        ForEachComponent(client, g_npcType, [&](uint16_t entity, uintptr_t) {
            const Marker* found = nullptr;
            bool shop = false;
            for (uint32_t i = 0; i < count; ++i) {
                if (markers[i].entity != entity) continue;
                if (!found) found = &markers[i];
                shop = shop || markers[i].type == kMarkerNpcShop;
            }
            if (found) AddIcon(out, entity, shop ? IconKind::Shop : IconKind::Npc, found->pos, from);
        });
    }
    // Without our own player, others cannot be told apart from us.
    if (haveSelf)
        for (int i = 0; i < otherCount; ++i)
            AddIcon(out, others[i].entity, IconKind::Player, others[i].pos, from);
}

}  // namespace

bool Init() {
    const auto* base = (const uint8_t*)GetModuleHandleW(nullptr);
    const auto* nt = (const IMAGE_NT_HEADERS*)(base + ((const IMAGE_DOS_HEADER*)base)->e_lfanew);
    g_moduleStart = (uintptr_t)base;
    g_moduleEnd = g_moduleStart + nt->OptionalHeader.SizeOfImage;

    const uint8_t* found = nullptr;
    int count = 0;
    const IMAGE_SECTION_HEADER* s = IMAGE_FIRST_SECTION(nt);
    for (int i = 0; i < nt->FileHeader.NumberOfSections; ++i, ++s) {
        if (!(s->Characteristics & IMAGE_SCN_MEM_EXECUTE) || s->Misc.VirtualSize < kSignatureSize) continue;
        const uint8_t* p = base + s->VirtualAddress;
        const uint8_t* end = p + s->Misc.VirtualSize - kSignatureSize;
        while (p <= end && (p = (const uint8_t*)memchr(p, kSignature[0], end - p + 1)) != nullptr) {
            if (Matches(p)) { found = p; ++count; }
            ++p;
        }
    }
    if (count != 1) {
        LOG_ERROR("Camera signature: %d match(es) instead of 1. Compass hidden "
                  "(different game version?).", count);
        return false;
    }
    int32_t offset;
    memcpy(&offset, found + 3, sizeof(offset));
    const uintptr_t block = (uintptr_t)found + 7 + offset;
    if (!InModule(block)) {
        LOG_ERROR("Camera signature found, but the resulting address makes no sense.");
        return false;
    }
    g_block = block;
    LOG_INFO("Camera signature found (exe+%llX, block exe+%llX).",
             (unsigned long long)((uintptr_t)found - g_moduleStart),
             (unsigned long long)(block - g_moduleStart));
    return true;
}

bool Read(Snapshot& out) {
    out.iconCount = 0;
    uintptr_t manager, states, state, client, vtable;
    int32_t id;
    if (!g_block || !ReadPointer(g_block + kStateManager, manager) ||
        !ReadPointer(manager + kStates, states) || !ReadPointer(states + kPlayStateId * 8, state) ||
        !Read(state + kStateId, id) || id != kPlayStateId || !ReadPointer(state + kClient, client) ||
        !ReadPointer(client + kCamera, vtable) || !InModule(vtable))
        return false;

    float m[3][4];
    if (!Read(client + kMatrix, m) || !LooksLikeCamera(m)) return false;

    // In the game: north = +Z, east = +X. The "right" axis (x, z) gives the horizontal
    // look direction (-z, x), even when looking straight up or down.
    const float h = std::atan2(-m[0][2], m[0][0]) * 57.2957795f;
    out.heading = h < 0.0f ? h + 360.0f : h;
    if (out.heading >= 360.0f) out.heading = 0.0f;
    ReadIcons(client, out);
    return true;
}

}  // namespace game
