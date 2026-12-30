// Three places of the game, all on its interface thread:
//   FUN_1404cd820(context, state, backpack, out): draws the hotbar on every frame while playing.
//     Not called when a full screen menu is open.
//   FUN_1404c66f0(context, backpack): called on every frame while the backpack is drawn, before the
//     game looks at where the dragged item was released (FUN_14053cfa0).
//   PkUiGame (context + FB0), created again on every frame, called through its table:
//     +08 icon(ui, player, 4, item, size): texture with the item, drawn again by the game on every frame
//     +38 event(ui, player, type, data): what the player asks for
//
// Using an item: event A4AEE110 {1, place in the inventory}. It is what the round slots of the hotbar and
// "Use" in the menu of the backpack send, so the host checks and removes the item like any other.
// Nothing is moved: a slot only remembers which item to use.
//
// Taking an item in hand: event 69D4FB82 {our entity, hand, place}, as for the square slots.
#include "game_ui.h"

#include <windows.h>
#include <d3d11.h>
#include <atomic>
#include <mutex>
#include <vector>

#include "chests.h"
#include "hooks.h"
#include "inventory.h"
#include "logger.h"
#include "overlay.h"
#include "signature.h"
#include "slots.h"

// For testing without the game: replaces the keys. Stays 0 in the game.
extern "C" __declspec(dllexport) volatile LONG PK_QuickSlotsTestKeys = 0;

namespace game_ui {
namespace {

using HotbarFn = uint64_t (*)(void* context, const float* state, void* backpack, void* out);
using BackpackFn = void (*)(void* context, void* backpack);
using IconFn = const void* (*)(void* ui, uint32_t player, uint32_t kind, uint64_t item, uint64_t size);
struct Data { const void* address; uint64_t size; };
using EventFn = void (*)(void* ui, uint32_t player, uint32_t type, const Data* data);

HotbarFn g_hotbar = nullptr;
BackpackFn g_backpack = nullptr;
uintptr_t g_icon = 0, g_event = 0;

constexpr uint32_t kUseEvent = 0xA4AEE110, kEquipEvent = 0x69D4FB82;
constexpr uint32_t kPlaying = 0x1B;      // no menu open
constexpr uint32_t kNoSlot = 0xFFFF;
constexpr ULONGLONG kBetweenUses = 200;  // the game has a similar limit

std::atomic<bool> g_enabled{true};
std::mutex g_keyLock;
pk::Keys g_keys[kSlots];

template <class T> bool Read(uintptr_t address, T& out) {
    SIZE_T got = 0;
    return address >= 0x10000 &&
           ReadProcessMemory(GetCurrentProcess(), (const void*)address, &out, sizeof(T), &got) && got == sizeof(T);
}
template <class T> bool Write(uintptr_t address, T value) {
    SIZE_T done = 0;
    return WriteProcessMemory(GetCurrentProcess(), (void*)address, &value, sizeof(T), &done) && done == sizeof(T);
}

struct Screen {
    uintptr_t ui = 0, table = 0, data = 0, hud = 0;
    uint32_t player = 0, now = 0, next = 0;
    bool creative = false, transformed = false;
};

bool ReadScreen(void* context, Screen& s) {
    const uintptr_t c = (uintptr_t)context;
    uintptr_t base;
    int32_t mode;
    uint8_t transformed;
    // Split screen: the interface is drawn once per player, only the first one is served.
    if (!Read(c + 0xFC0, s.player) || !s.player || !chests::RightPlayer(s.player) || !Read(c + 0xFB0, s.ui) ||
        !Read(s.ui, s.table) || !Read(c + 0xFB8, base))
        return false;
    s.data = base + (s.player & 3) * 0x71E0;
    if (!Read(s.data + 0x1D8, s.now) || !Read(s.data + 0x1DC, s.next) || !Read(s.data + 0x1D0, s.hud) ||
        !Read(s.hud, mode) || !Read(s.hud + 0x4DA, transformed))
        return false;
    s.creative = mode == 1;
    s.transformed = transformed != 0;
    return true;
}

bool SendEvent(const Screen& s, uint32_t type, const void* data, uint64_t size) {
    uintptr_t function;
    if (!Read(s.table + 0x38, function) || function != g_event) return false;
    const Data d = {data, size};
    ((EventFn)function)((void*)s.ui, s.player, type, &d);
    return true;
}
bool UseItem(const Screen& s, uint16_t place) {
    const struct { uint32_t action; uint16_t place, unused; } request = {1, place, 0};
    static_assert(sizeof(request) == 8, "size of the event");
    return SendEvent(s, kUseEvent, &request, sizeof(request));
}
bool TakeInHand(const Screen& s, uint16_t place) {
    uint16_t entity;
    if (!Read(s.data + 0x20, entity)) return false;
    const struct { uint16_t entity, unused1; uint32_t hand; uint16_t place, unused2; } request = {entity, 0, 0, place, 0};
    static_assert(sizeof(request) == 12, "size of the event");
    return SendEvent(s, kEquipEvent, &request, sizeof(request));
}

// Remaining cooldown, from 1 (just used) to 0. Same calculation as FUN_1405cfbd0.
float Cooldown(const Screen& s, uint32_t type) {
    uintptr_t list;
    uint64_t count;
    if (!type || !Read(s.data + 0x66F0, list) || !Read(s.data + 0x66F8, count)) return 0;
    for (uint64_t i = 0; i < count && i < 128; ++i) {
        struct { uint32_t type; float left, whole; } c;
        if (!Read(list + i * sizeof(c), c)) return 0;
        if (c.type == type) return c.whole > 0 && c.left > 0 ? (c.left < c.whole ? c.left / c.whole : 1.0f) : 0;
    }
    return 0;
}

// --- Icons ----------------------------------------------------------------

struct Icon {
    ID3D11ShaderResourceView* view = nullptr;  // we hold a reference: it stays valid until the drawing
    float uv[4] = {0, 0, 1, 1};
};
Icon g_icons[kSlots];
bool g_iconsOff = false;

void Forget(Icon& icon) {
    if (icon.view) icon.view->Release();
    icon = Icon();
}

bool AskIcon(const Screen& s, uint32_t item, uint32_t size, Icon& icon) {
    __try {
        const auto texture = (const uint8_t*)((IconFn)g_icon)((void*)s.ui, s.player, 4, item, (uint64_t)size << 32 | size);
        if (!texture) return true;  // no more room, or not ready yet: try again on the next frame
        const auto graphics = *(const uint8_t* const*)texture;
        if (!graphics || *(const uint32_t*)(graphics + 0x10) != size || *(const uint32_t*)(graphics + 0x14) != size) return false;
        const auto view = *(ID3D11ShaderResourceView* const*)(graphics + 0x38);
        if (!view) return true;
        if (view != icon.view) {
            view->AddRef();
            if (icon.view) icon.view->Release();
            icon.view = view;
        }
        memcpy(icon.uv, texture + 0x10, sizeof(icon.uv));
        return true;
    } __except (GetExceptionCode() == EXCEPTION_ACCESS_VIOLATION ? EXCEPTION_EXECUTE_HANDLER : EXCEPTION_CONTINUE_SEARCH) {
        return false;
    }
}

void UpdateIcon(const Screen& s, int slot, uint32_t item) {
    static uint32_t shown[kSlots] = {};
    Icon& icon = g_icons[slot];
    if (item != shown[slot]) Forget(icon);
    shown[slot] = item;
    uintptr_t function;
    if (!item || g_iconsOff || !Read(s.table + 8, function) || function != g_icon) return;
    if (!AskIcon(s, item, overlay::IconSize(), icon)) {
        g_iconsOff = true;
        LOG_WARN("Unexpected item picture: the slots stay without icons.");
    }
}

// --- Display --------------------------------------------------------------

void Show(const Screen& s, bool backpackOpen, int hover, uint32_t heldItem) {
    overlay::View views[kSlots];
    for (int i = 0; i < kSlots; ++i) {
        const slots::Slot slot = slots::Get(i);
        UpdateIcon(s, i, slot.hash);
        overlay::View& v = views[i];
        v.filled = slot.hash != 0;
        v.icon = g_icons[i].view;
        memcpy(v.uv, g_icons[i].uv, sizeof(v.uv));
        v.count = slot.count;
        v.cooldown = slot.count > 0 ? Cooldown(s, slot.cooldownType) : 0;
        v.inHand = slot.hash && slot.hash == heldItem;
        v.hover = i == hover;
    }
    overlay::Show(views, backpackOpen);
}

// --- While playing --------------------------------------------------------

uint32_t g_taken = 0;             // item that a slot put in our hand
uint16_t g_takenFrom = kNoSlot;   // its place
uint16_t g_before = kNoSlot;      // what was in hand

const items::Stack* At(const std::vector<items::Stack>& stacks, int place) {
    for (const items::Stack& s : stacks) if (s.slot == place) return &s;
    return nullptr;
}

void PressSlot(const Screen& s, int i, uint16_t hand) {
    const slots::Slot slot = slots::Get(i);
    if (!slot.hash) return overlay::Refuse(i, nullptr);
    std::vector<items::Stack> stacks;
    uint16_t entity;
    int hotbar;
    if (!slots::ReadStacks(stacks, entity, hotbar)) return;
    if (slot.use == items::Use::Held && g_taken == slot.hash && hand == g_takenFrom) {  // second press: put it away
        TakeInHand(s, g_before != kNoSlot ? g_before : (uint16_t)hotbar);
        g_taken = 0;
        return;
    }
    const int place = items::StackToUse(stacks, slot.hash, slot.use);
    if (place < 0 || slot.use == items::Use::None) return overlay::Refuse(i, nullptr);
    if (slot.use == items::Use::Direct) {
        if (UseItem(s, (uint16_t)place)) slots::Used(i, slot.hash, place, items::Total(stacks, slot.hash));
        else LOG_WARN("Slot %d: interface function not recognized, nothing was used.", i + 1);
        return;
    }
    if (hand == place) return;  // already in hand, chosen in the hotbar
    if (!TakeInHand(s, (uint16_t)place)) return;
    // Going from one held item to another: keep what the player really had.
    if (!g_taken || hand != g_takenFrom) g_before = hand >= hotbar ? hand : kNoSlot;
    g_taken = slot.hash;
    g_takenFrom = (uint16_t)place;
    LOG_INFO("Slot %d: item %08X in hand, place %d.", i + 1, slot.hash, place);
}

// The last scroll is used, or something else took its place in the backpack: back to what was in hand.
void FollowHand(const Screen& s, uint16_t hand) {
    static ULONGLONG lastLook = 0, taken = 0;
    static uint32_t followed = 0;
    if (!g_taken) { followed = 0; return; }
    const ULONGLONG now = GetTickCount64();
    if (followed != g_taken) { followed = g_taken; taken = now; }
    if (hand != g_takenFrom) {
        if (now - taken > 1500) g_taken = 0;  // the player chose something else (or the host refused)
        return;
    }
    if (now - lastLook < 100) return;
    lastLook = now;
    std::vector<items::Stack> stacks;
    uint16_t entity;
    int hotbar;
    if (!slots::ReadStacks(stacks, entity, hotbar)) return;
    const items::Stack* there = At(stacks, g_takenFrom);
    if (there && there->hash == g_taken) return;
    TakeInHand(s, g_before != kNoSlot ? g_before : (uint16_t)hotbar);
    g_taken = 0;
}

bool GameInFront() {
    DWORD pid = 0;
    GetWindowThreadProcessId(GetForegroundWindow(), &pid);
    return pid == GetCurrentProcessId();
}

uint64_t OnHotbar(void* context, const float* state, void* backpack, void* out) {
    hooks::Passing passing;
    const uint64_t r = g_hotbar(context, state, backpack, out);  // the game first
    static bool wasDown[kSlots] = {true, true};  // a key that is already down does not count
    static ULONGLONG lastFrame = 0, lastUse = 0;
    Screen s;
    float opacity;
    if (!g_enabled || !ReadScreen(context, s) || s.creative || !Read((uintptr_t)state, opacity) || opacity < 0.5f) {
        wasDown[0] = wasDown[1] = true;
        return r;
    }
    const ULONGLONG now = GetTickCount64();
    if (now - lastFrame > 250) wasDown[0] = wasDown[1] = true;  // back from a menu
    lastFrame = now;

    uint16_t hand = kNoSlot;
    Read(s.hud + 0x39C, hand);
    pk::Keys keys[kSlots];
    {
        std::lock_guard<std::mutex> lock(g_keyLock);
        for (int i = 0; i < kSlots; ++i) keys[i] = g_keys[i];
    }
    // Not in the chat, a conversation, or while the game is opening a menu.
    const bool playing = s.now == kPlaying && s.next == kPlaying && !s.transformed;
    const bool front = GameInFront();
    for (int i = 0; i < kSlots; ++i) {
        const bool down = (PK_QuickSlotsTestKeys >> i & 1) || (front && pk::IsDown(keys[i]));
        if (down && !wasDown[i] && playing && now - lastUse >= kBetweenUses) {
            lastUse = now;
            PressSlot(s, i, hand);
        }
        wasDown[i] = down;
    }
    if (playing) FollowHand(s, hand);
    Show(s, false, -1, g_taken && hand == g_takenFrom ? g_taken : 0);
    return r;
}

// --- Backpack open --------------------------------------------------------

// An item dragged over a slot is chosen at once, and the game is told that nothing is held any more.
// It must not see the release: outside its window, that would throw the item on the ground.
void Drop(const Screen& s, uintptr_t backpack, int slot, uint16_t held) {
    uint16_t id = kNoSlot;
    inventory::ItemSheet sheet;
    const bool readable = held < inventory::kMaxCases && Read(s.hud + 0x4CD0 + held * 0x18, id) && id != kNoSlot;
    const bool fits = readable && !(id & 0x8000) && inventory::ReadSheet(id, sheet) &&
                      items::UseOf(sheet.hash, sheet.category, sheet.flags) != items::Use::None;
    if (!Write<uint16_t>(backpack + 0x2C, kNoSlot)) return;
    Write<uint16_t>(backpack + 0x58, kNoSlot);  // no item menu either
    if (!fits) return overlay::Refuse(slot, "Potions and scrolls from your backpack only");
    slots::Choose(slot, sheet.hash);
    overlay::Accept();
}

void OnBackpack(void* context, void* backpack) {
    hooks::Passing passing;
    static bool wasDown = true;  // right button
    static ULONGLONG lastFrame = 0;
    Screen s;
    if (g_enabled && ReadScreen(context, s) && !s.creative && s.now <= 1 && s.next == s.now) {
        const ULONGLONG now = GetTickCount64();
        if (now - lastFrame > 250) wasDown = true;
        lastFrame = now;
        bool rightButton = false;
        const int hover = overlay::SlotUnderMouse(rightButton);
        const uintptr_t b = (uintptr_t)backpack;
        uint16_t held = kNoSlot;
        int32_t side = 0;
        if (hover >= 0 && Read(b + 0x2C, held) && held != kNoSlot && Read(b + 0x30, side)) {
            Drop(s, b, hover, side == 0 ? held : kNoSlot);  // 1 = from a chest: refused
        } else if (hover >= 0 && rightButton && !wasDown) {
            slots::Choose(hover, 0);
        }
        wasDown = rightButton;
        Show(s, true, hover, 0);
    }
    g_backpack(context, backpack);
}

}  // namespace

bool Install() {
    if (const uint8_t* p = FindSignature("item picture",
            "48 89 5C 24 10 48 89 6C 24 18 48 89 74 24 20 57 41 54 41 55 41 56 41 57 B8 50 00 00 00 E8 ?? ?? ?? ?? "
            "48 2B E0 48 8B 41 08 4D 8B F9 45 8B E0 8B FA 4C 8B E9 48 8B B0 60 09 01 00"))
        g_icon = (uintptr_t)p;
    // The first 5 bytes are skipped: PK Craft may have placed its hook there.
    if (const uint8_t* p = FindSignature("interface event",
            "41 56 48 8D AC 24 60 FF FF FF B8 A0 01 00 00 E8 ?? ?? ?? ?? 48 2B E0 48 8B 05 ?? ?? ?? ?? "
            "48 33 C4 48 89 85 90 00 00 00 33 FF 44 89 44 24 40 49 8B F1 8B DA 4C 8B F1 85 D2"))
        g_event = (uintptr_t)p - 5;
    return g_icon && g_event &&
           hooks::Hook("hotbar",
               "40 55 53 56 57 41 55 41 56 48 8D AC 24 E8 FE FF FF B8 18 02 00 00 E8 ?? ?? ?? ?? 48 2B E0 48 8B 05 "
               "?? ?? ?? ?? 48 33 C4 48 89 85 A0 00 00 00 8B 81 C0 0F 00 00 4C 8B F2 48 8B B1 B8 0F 00 00",
               (void*)&OnHotbar, (void**)&g_hotbar) &&
           hooks::Hook("backpack",
               "48 89 5C 24 08 45 33 D2 4C 8B CA 4C 8B C1 44 38 52 12 74 7E 44 38 52 69 75 0B 44 38 52 11 75 05 "
               "45 32 DB EB 03 41 B3 01 4C 39 91 08 0F 00 00",
               (void*)&OnBackpack, (void**)&g_backpack);
}

void Adjust(const settings::Settings& s) {
    g_enabled = s.enabled;
    std::lock_guard<std::mutex> lock(g_keyLock);
    for (int i = 0; i < kSlots; ++i) g_keys[i] = s.key[i];
}

void ReleaseIcons() {
    for (Icon& i : g_icons) Forget(i);
}

}  // namespace game_ui
