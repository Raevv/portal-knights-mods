// Function called: PkUiGame::inventoryTransfer (FUN_140602cd0, table + 40), the one
// for an item dropped with the mouse. PkUiGame is created again on every frame: it is called
// from a hook on the inventory screen (FUN_1405298d0), while it is being drawn.
//
// Functions already hooked by PK Sort and PK Craft: do not touch them.
#include "transfer.h"

#include <atomic>
#include <mutex>
#include <vector>

#include "chests.h"
#include "hooks.h"
#include "signature.h"
#include "logger.h"

// For testing without the game: replaces the key. Stays 0 in the game.
extern "C" __declspec(dllexport) volatile LONG PK_StashTestKey = 0;

namespace transfer {
namespace {

struct Transfer {  // 12 bytes
    uint16_t sourceEntity, sourceSlot, targetEntity, targetSlot;
    uint8_t swap_, unknown;
    uint16_t quantity;
};
static_assert(sizeof(Transfer) == 12, "size of a request");
constexpr uint16_t kWholeStack = 0xFFFF;
constexpr int64_t kOpening = 300000000;  // nanoseconds: opening and tab animations

using ScreenFn = uint64_t (*)(void* context, void* state_);
using RequestFn = void (*)(void* ui, uint32_t player, const Transfer* t);
ScreenFn g_screen = nullptr;
uintptr_t g_request = 0;
std::atomic<int> g_keyCode{0}, g_playerCount{0}, g_aspect{0};
HANDLE g_click = nullptr;

std::mutex g_lock;  // protects what follows
Order g_order;
bool g_toSend = false;
Continuation g_next = Continuation::Refuses;
const char* g_reason = "no request";

template <class T> bool ReadNow(uintptr_t addr, T& out) {
    SIZE_T readOk = 0;
    return addr >= 0x10000 &&
           ReadProcessMemory(GetCurrentProcess(), (const void*)addr, &out, sizeof(T), &readOk) && readOk == sizeof(T);
}
bool SameOne(inventory::InvSlot a, inventory::InvSlot b) {
    return inventory::IsEmpty(a) ? inventory::IsEmpty(b) : a.id == b.id && a.value_ == b.value_;
}
bool GameInFront() {
    DWORD pid = 0;
    GetWindowThreadProcessId(GetForegroundWindow(), &pid);
    return pid == GetCurrentProcessId();
}

int CountPlayers(uintptr_t d) {
    uintptr_t list_;
    uint64_t count_;
    if (!ReadNow(d + 0x1B8, list_) || !ReadNow(d + 0x1C0, count_)) return 0;
    int n = 0;
    for (uint64_t i = 0; i < count_ && i < 64; ++i) {
        uint8_t present;
        if (!ReadNow(list_ + i * 0x50 + 0x47, present)) return 0;
        n += present != 0;
    }
    return n;
}

// Backpack shown, animations done, and the game has not decided to change screens.
bool BackpackShown(uintptr_t context, uintptr_t d) {
    static int64_t since = 0;
    static uint32_t lastOne = ~0u;
    static ULONGLONG seen = 0;
    const ULONGLONG t = GetTickCount64();
    const bool outage = t - seen > 150;  // the inventory was closed
    seen = t;
    uint32_t screen, nextOne;
    uintptr_t hud;
    int32_t mode;
    int64_t frameTime;
    if (!ReadNow(d + 0x1D8, screen) || screen > 1 || !ReadNow(d + 0x1DC, nextOne) || nextOne != screen ||
        !ReadNow(d + 0x1D0, hud) || !ReadNow(hud, mode) || mode == 1 || !ReadNow(context + 0x1060, frameTime)) {
        lastOne = ~0u;
        return false;
    }
    if (outage || screen != lastOne) since = frameTime;
    lastOne = screen;
    return frameTime - since >= kOpening;
}

const char* Send(uintptr_t context, uintptr_t d, uint32_t player, const Order& o) {
    uintptr_t ui, table, function_, hud;
    int32_t mode;
    if (!ReadNow(context + 0xFB0, ui) || !ReadNow(d + 0x1D0, hud) || !ReadNow(hud, mode)) return "interface not readable";
    if (mode == 1) return "creative mode";
    if (!ReadNow(ui, table) || !ReadNow(table + 0x40, function_) || !g_request || function_ != g_request)
        return "game function not recognized";
    static inventory::Inventory inv;  // under g_lock
    std::vector<inventory::InvSlot> chest;
    if (!inventory::ReadNow(inv) || !chests::ReadSlots(o.chest, chest)) return "backpack or chest not readable";
    if (inv.entity_ != o.self_ || o.chest == o.self_ || o.backpackSlot >= inv.zones[0] + inv.zones[1] || o.chestSlot >= chest.size() ||
        !SameOne(inv.slots_[o.backpackSlot], o.backpackBefore) || !SameOne(chest[o.chestSlot], o.chestBefore))
        return "the backpack or the chest just changed";
    const Transfer t = {o.self_, o.backpackSlot, o.chest, o.chestSlot, 0, 0, kWholeStack};
    ((RequestFn)function_)((void*)ui, player, &t);
    return nullptr;
}

uint64_t OnScreen(void* context, void* state_) {
    hooks::Passing round_;
    const uint64_t r = g_screen(context, state_);  // the game first
    const uintptr_t c = (uintptr_t)context;
    uint32_t player;
    uintptr_t data_;
    // Split screen: the interface is drawn once per player, only the first one is served.
    if (!ReadNow(c + 0xFC0, player) || !player || !chests::RightPlayer(player) || !ReadNow(c + 0xFB8, data_)) return r;
    const uintptr_t d = data_ + (player & 3) * 0x71E0;
    g_playerCount = CountPlayers(d);

    static bool before = true;  // a key that is already down does not count
    static ULONGLONG lastOne = 0;
    const ULONGLONG t = GetTickCount64();
    if (t - lastOne > 250) before = true;
    lastOne = t;
    const bool shownNow = BackpackShown(c, d);
    const int key = g_keyCode;
    const bool lower = PK_StashTestKey != 0 || (key && GameInFront() && (GetAsyncKeyState(key) & 0x8000));
    const bool press = shownNow && lower && !before;
    before = lower;
    if (button::Image(shownNow, (button::Aspect)g_aspect.load()) || press) SetEvent(g_click);

    std::lock_guard<std::mutex> lock(g_lock);
    if (g_toSend) {
        g_toSend = false;  // whatever happens, a single try
        g_reason = Send(c, d, player, g_order);
        g_next = g_reason ? Continuation::Refuses : Continuation::Sent;
    }
    return r;
}

}  // namespace

bool Install() {
    g_click = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    // The first 8 bytes are skipped: PK Sort may have placed its hook there.
    if (const uint8_t* p = FindSignature("item transfer",
            "53 B8 30 00 00 00 E8 ?? ?? ?? ?? 48 2B E0 8B C2 48 89 7C 24 50 83 E0 03 49 8B D8 48 69 D0 28 06 00 00 "
            "48 8B 41 08 48 8B 7C 02 60 48 85 FF 0F 84 ?? ?? ?? ?? 48 8B 8F A0 07 00 00"))
        g_request = (uintptr_t)p - 8;
    return g_click && g_request &&
           hooks::Hook("inventory screen",
               "40 55 57 48 8D AC 24 B8 FE FF FF B8 48 02 00 00 E8 ?? ?? ?? ?? 48 2B E0 48 8B 05 ?? ?? ?? ?? 48 33 C4 "
               "48 89 85 80 00 00 00 44 8B 81 C0 0F 00 00 48 8B F9",
               (void*)&OnScreen, (void**)&g_screen);
}

void Adjust(int key) { g_keyCode = key; }
void ShowText(button::Aspect aspect) { g_aspect = (int)aspect; }
HANDLE Click() { return g_click; }
int Players() { return g_playerCount; }

void AskFor(const Order& o) {
    std::lock_guard<std::mutex> lock(g_lock);
    g_order = o;
    g_toSend = true;
    g_next = Continuation::Waiting;
    g_reason = nullptr;
}
Continuation ResultText(const char*& reason_) {
    std::lock_guard<std::mutex> lock(g_lock);
    reason_ = g_reason;
    return g_next;
}
bool Cancel() {
    std::lock_guard<std::mutex> lock(g_lock);
    const bool wasState = g_toSend;
    g_toSend = false;
    return wasState;
}

}  // namespace transfer
