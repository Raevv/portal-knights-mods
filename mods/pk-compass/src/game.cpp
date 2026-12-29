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

// Data of the game's interface: it holds its images, the quests and the options.
//   block B -> [B+18] -> [+3C8] -> [+3360] = interface -> [+F470] = table of images
constexpr uintptr_t kApp = 0x18, kAppContext = 0x3C8, kInterface = 0x3360;
constexpr uintptr_t kImages = 0xF470, kPlayerUi = 0xE60;               // in the interface
constexpr uintptr_t kUiHud = 0x1D0, kUiOptions = 0x420, kUiQuests = 0x510, kUiQuestCount = 0x518;  // in the player's part
constexpr uintptr_t kClientHud = 0x537C0;                              // in Client: same address as [kUiHud]
constexpr uintptr_t kOptionTutorial = 0x20, kOptionGlow = 0x24;
constexpr uintptr_t kImageOffset[kImageCount] = {0x558, 0x580, 0x568, 0x570, 0x578, 0x10};
constexpr uintptr_t kQuestSize = 0x6D0, kQuestInfo = 0x628, kQuestDone = 0x648, kQuestGoals = 0x6C0;
constexpr uintptr_t kInfoGoals = 0x18, kInfoKind = 0x80;
constexpr uint32_t kSpecialQuest = 3;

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

// --- Same icon as above the NPC's head ------------------------------------

struct Ui {
    uintptr_t player = 0;     // our player's part, 0 if the interface was not found
    bool glow = true;         // game option: opacity of the quest markers above 0
    bool tutorial = false;    // game option
};

Ui ReadUi(uintptr_t client, Snapshot& out) {
    Ui ui;
    uintptr_t app, context, screen, hud, options, table;
    for (ImageSource& s : out.images) s = ImageSource{};
    // The interface points to the HUD data of our Client: this proves that we read the right object.
    if (!ReadPointer(g_block + kApp, app) || !ReadPointer(app + kAppContext, context) ||
        !ReadPointer(context + kInterface, screen) || !ReadPointer(screen + kPlayerUi + kUiHud, hud) ||
        hud != client + kClientHud)
        return ui;
    ui.player = screen + kPlayerUi;
    if (ReadPointer(ui.player + kUiOptions, options)) {
        float opacity;
        uint8_t tutorial;
        if (Read(options + kOptionGlow, opacity)) ui.glow = opacity > 0.0f;
        if (Read(options + kOptionTutorial, tutorial)) ui.tutorial = tutorial != 0;
    }
    if (!ReadPointer(screen + kImages, table)) return ui;
    for (int i = 0; i < kImageCount; ++i) {
        uintptr_t entry, object;
        struct { uint32_t width, height; uint64_t other[3]; uint64_t texture, view; } t;
        static_assert(sizeof(t) == 0x30, "part of a texture in the game");
        if (ReadPointer(table + kImageOffset[i], entry) && ReadPointer(entry, object) && Read(object + 0x10, t) &&
            t.texture >= 0x10000 && t.view >= 0x10000 && (t.view & 7) == 0 && t.width >= 8 && t.width <= 1024 &&
            t.height >= 8 && t.height <= 1024)
            out.images[i] = {(uintptr_t)t.view, t.width, t.height};
    }
    return ui;
}

// Image the game draws for a type of marker. False: it draws nothing above the head.
// Same choice as the game's own function (FUN_140571720).
bool ImageOf(const Marker& m, const Ui& ui, Image& image) {
    switch (m.type) {
        case 2: case 4: case 5: image = Image::Npc; return true;       // NPC, quest, NPC who can move in
        case 3: image = Image::Shop; return true;
        case 6: image = Image::Tutorial; return ui.tutorial && m.questState != 0;
        case 7: image = ui.glow ? Image::BossKeyNpc : Image::Npc; return true;
        case 8: image = Image::BossKeyHelper; return true;
        default: return false;
    }
}

struct Quest { bool special = false, goalsReached = true; };

Quest ReadQuest(const Ui& ui, uint32_t id) {
    Quest q;
    uintptr_t list, info, goals;
    uint64_t count, goalCount;
    if (!ui.player || !id || !ReadPointer(ui.player + kUiQuests, list) || !Read(ui.player + kUiQuestCount, count) || count > 512)
        return q;
    for (uint64_t i = 0; i < count; ++i) {
        const uintptr_t quest = list + (uintptr_t)i * kQuestSize;
        uint32_t questId, kind;
        if (!ReadPointer(quest + kQuestInfo, info) || !Read(info, questId)) return q;
        if (questId != id) continue;
        q.special = Read(info + kInfoKind, kind) && kind == kSpecialQuest;
        if (!Read(quest + kQuestGoals, goalCount) || goalCount > 7 || !ReadPointer(info + kInfoGoals, goals)) return q;
        for (uint64_t g = 0; g < goalCount; ++g) {
            uint64_t done;
            uint16_t wanted;
            if (Read(quest + kQuestDone + (uintptr_t)g * 0x10, done) && Read(goals + 4 + (uintptr_t)g * 8, wanted) &&
                done < wanted)
                q.goalsReached = false;
        }
        return q;
    }
    return q;
}

Glow GlowOf(const Marker& m, const Ui& ui, bool& special) {
    if (!ui.glow || m.type < 2 || m.type > 7 || m.type == 6) return Glow::None;
    if (m.questState != 2 && m.questState != 3 && m.questState != 4 && m.questState != 6) return Glow::None;
    const Quest q = ReadQuest(ui, m.questId);
    special = q.special;
    if (m.questState == 2) return Glow::Available;
    if (m.questState == 4 && q.goalsReached) return Glow::Ready;
    return Glow::Active;
}

void AddIcon(Snapshot& out, uint16_t entity, IconKind kind, const float (&pos)[3], const float (&from)[3]) {
    if (out.iconCount >= Snapshot::kMaxIcons || !ValidPosition(pos)) return;
    const float dx = pos[0] - from[0], dy = pos[1] - from[1], dz = pos[2] - from[2];
    Icon& icon = out.icons[out.iconCount++];
    icon = Icon{};
    icon.entity = entity;
    icon.kind = kind;
    icon.distance = std::sqrt(dx * dx + dy * dy + dz * dz);
    const float b = std::atan2(dx, dz) * 57.2957795f;  // north = +Z, east = +X
    icon.bearing = b < 0.0f ? b + 360.0f : b;
}

void ReadIcons(uintptr_t client, Snapshot& out) {
    const Ui ui = ReadUi(client, out);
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
    // icon above their head. An NPC can have several icons (one per quest): the game draws
    // them on top of each other, so the last one is visible, with the strongest glow.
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
            Image image = Image::Npc;
            Glow glow = Glow::None;
            bool special = false;
            for (uint32_t i = 0; i < count; ++i) {
                Image drawn;
                if (markers[i].entity != entity || !ImageOf(markers[i], ui, drawn)) continue;
                found = &markers[i];
                image = drawn;
                bool s = false;
                const Glow g = GlowOf(markers[i], ui, s);
                if (g > glow) { glow = g; special = s; }
            }
            const int before = out.iconCount;
            if (found) AddIcon(out, entity, IconKind::Npc, found->pos, from);
            if (out.iconCount > before) {
                Icon& icon = out.icons[before];
                icon.image = image;
                icon.glow = glow;
                icon.specialQuest = special;
            }
        });
    }
    // Without our own player, others cannot be told apart from us.
    if (haveSelf)
        for (int i = 0; i < otherCount; ++i) {
            const int before = out.iconCount;
            AddIcon(out, others[i].entity, IconKind::Player, others[i].pos, from);
            if (out.iconCount == before) continue;
            for (int j = 0; j < otherCount; ++j)  // the number does not depend on the order of the list
                if (others[j].entity < others[i].entity) ++out.icons[before].playerNumber;
        }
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
