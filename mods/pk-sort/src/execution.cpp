// Nothing is ever written to the slots. Each move is requested from
// PkUiGame::inventoryTransfer, the function the game calls when an item is dropped
// with the mouse, from the same thread and while the backpack is being drawn.
// The PkUiGame object is created again on every frame: it is never kept.
//
// The game has a single place for these requests: the next one only leaves
// when the backpack is EXACTLY as expected. Otherwise nothing more is sent, the
// totals are compared, and at the slightest mismatch sorting is disabled (Enabled=0).
#include "execution.h"

#include <windows.h>
#include <cstring>
#include <map>
#include <mutex>

#include "PKMod.h"
#include "button.h"
#include "watcher.h"
#include "logger.h"
#include "inventory.h"

// For testing without the game: replaces the key. Stays 0 in the game.
extern "C" __declspec(dllexport) volatile LONG PK_SortTestKey = 0;

namespace execution {
namespace {

// State of the backpack interface, and drawing context.
constexpr uintptr_t kHeldItem = 0x2C, kHeldItemPad = 0x1E814;
constexpr uintptr_t kInterface = 0xFB0, kData = 0xFB8, kPlayer = 0xFC0;
constexpr uintptr_t kPlayerSize = 0x71E0, kHudData = 0x1D0, kScreen = 0x1D8, kNextScreen = 0x1DC;
constexpr uintptr_t kFrameTime = 0x1060;                      // context: time of the frame, in nanoseconds
constexpr uintptr_t kWindowStart = 0x00, kContentStart = 0xE8, kDirection = 0xF0;  // backpack: animations
constexpr uintptr_t kTransferSlot = 0x40;  // position in the table of PkUiGame

// Durations read in the game's code: 0.2 s when opening. The contents slide
// for 0.3 s, but only when switching tabs (direction not zero).
constexpr int64_t kOpenDuration = 200000000, kTabDuration = 300000000;

// Waiting for a move. Seen in game: 50 to 75 ms as host, 50 to 140 ms as a
// guest, where the network can slow things down: same delay as PK Craft.
constexpr ULONGLONG kHostTimeout = 3000, kGuestTimeout = 8000;
constexpr ULONGLONG kEndDelay = 500;    // calm required before the final check
constexpr ULONGLONG kBackpackClosed = 400;    // nothing drawn for this long = backpack closed

using BackpackFn = void (*)(void* inventory, void* context, void* frame, uint32_t value_);
using RequestFn = void (*)(void* ui, uint32_t player, const watcher::Transfer* t);
using InterfaceFn = uint64_t (*)(void* interface_, void* target_);
BackpackFn g_drawBackpack = nullptr;
InterfaceFn g_drawInterface = nullptr;
sort_plan::Lookup g_search = nullptr;

enum State { kReady, kInProgress, kVerification };

std::mutex g_lock;  // protects everything that follows
settings::Settings g_options;
State g_status = kReady;
bool g_blocked = false;      // until the next launch of the game
const char* g_reason = nullptr;  // why sorting stopped; nullptr = completed
sort_plan::Plan g_plan;
size_t g_following = 0;       // next move to request
bool g_waiting = false;     // a request has left, result not seen yet
inventory::Inventory g_start, g_planned;
uint64_t g_requests = 0;    // expected number of requests, from any source
ULONGLONG g_timeout = kHostTimeout;  // depends on our role, fixed when sorting starts
ULONGLONG g_sending = 0, g_startState = 0, g_drawing = 0;

template <class T> bool ReadNow(uintptr_t addr, T& out) {
    SIZE_T readOk = 0;
    return addr >= 0x10000 &&
           ReadProcessMemory(GetCurrentProcess(), (const void*)addr, &out, sizeof(T), &readOk) && readOk == sizeof(T);
}

// An empty slot sometimes keeps an old number: it does not count.
bool SameSlot(const inventory::Inventory& a, const inventory::Inventory& b) {
    if (a.count_ != b.count_ || a.entity_ != b.entity_ || memcmp(a.zones, b.zones, sizeof(a.zones)) != 0) return false;
    for (int i = 0; i < a.count_; ++i) {
        const inventory::InvSlot x = a.slots_[i], y = b.slots_[i];
        if (inventory::IsEmpty(x) != inventory::IsEmpty(y)) return false;
        if (!inventory::IsEmpty(x) && memcmp(&x, &y, sizeof(x)) != 0) return false;
    }
    return true;
}

bool ReadStable(inventory::Inventory& out) {
    static inventory::Inventory other;  // under g_lock
    return inventory::ReadNow(out) && inventory::ReadNow(other) && SameSlot(out, other);
}

// Total of each item in the whole inventory. A unique item keeps its number.
using Totals = std::map<uint32_t, int>;
Totals CountItems(const inventory::Inventory& inv) {
    Totals t;
    for (int i = 0; i < inv.count_; ++i) {
        const inventory::InvSlot c = inv.slots_[i];
        if (!inventory::IsEmpty(c)) t[((uint32_t)c.id << 16) | (inventory::IsUnique(c) ? c.value_ : 0)] += inventory::QuantityOf(c);
    }
    return t;
}

void WriteTotals(const Totals& before, const Totals& after) {
    Totals all = before;
    all.insert(after.begin(), after.end());
    for (const auto& e : all) {
        const uint16_t number_ = (uint16_t)(e.first >> 16) & 0x7FFF;
        const auto x = before.find(e.first), y = after.find(e.first);
        const int n = x == before.end() ? 0 : x->second, m = y == after.end() ? 0 : y->second;
        LOG_INFO("    total item #%u: %d before, %d after%s", number_, n, m,
                 n == m ? "" : "  <-- MISMATCH");
    }
}

bool KeyPressed() {
    static bool before = true;  // a key that is already down does not count
    static ULONGLONG lastOne = 0;
    const ULONGLONG t = GetTickCount64();
    if (t - lastOne > 250) before = true;  // the backpack was just opened
    lastOne = t;
    DWORD pid = 0;
    GetWindowThreadProcessId(GetForegroundWindow(), &pid);
    const bool lower = PK_SortTestKey != 0 || (g_options.key && pid == GetCurrentProcessId() &&
                                               (GetAsyncKeyState(g_options.key) & 0x8000) != 0);
    const bool front = lower && !before;
    before = lower;
    return front;
}

// The button shows where sorting is possible, once the backpack is fully
// displayed, and hides as soon as the game decides to change screens.
bool BackpackShown(uintptr_t bagUi, uintptr_t context) {
    int64_t frameTime, window, contents;
    int32_t sens;
    if (!ReadNow(context + kFrameTime, frameTime) || !ReadNow(bagUi + kWindowStart, window) || !ReadNow(bagUi + kContentStart, contents) ||
        !ReadNow(bagUi + kDirection, sens) || frameTime - window < kOpenDuration ||
        frameTime - contents < (sens ? kTabDuration : kOpenDuration))
        return false;
    uint32_t player, screen, nextOne;
    uintptr_t data_, hud;
    int32_t mode;
    if (!ReadNow(context + kData, data_) || !ReadNow(context + kPlayer, player)) return false;
    const uintptr_t base = data_ + (player & 3) * kPlayerSize;
    return ReadNow(base + kScreen, screen) && screen <= 1 && ReadNow(base + kNextScreen, nextOne) && nextOne == screen &&
           ReadNow(base + kHudData, hud) && ReadNow(hud, mode) && mode != 1;
}

struct Access { uintptr_t ui, function_; uint32_t player; };

// nullptr if the interface allows a move, otherwise the reason.
const char* Check_(uintptr_t bagUi, uintptr_t context, Access& a) {
    uint16_t held;
    uint32_t heldPad, screen;
    uintptr_t data_, hud, table;
    int32_t mode;
    if (!ReadNow(bagUi + kHeldItem, held) || !ReadNow(bagUi + kHeldItemPad, heldPad) ||
        !ReadNow(context + kInterface, a.ui) || !ReadNow(context + kData, data_) ||
        !ReadNow(context + kPlayer, a.player) || a.player == 0)
        return "interface not readable";
    const uintptr_t base = data_ + (a.player & 3) * kPlayerSize;
    if (!ReadNow(base + kScreen, screen) || !ReadNow(base + kHudData, hud) || !ReadNow(hud, mode))
        return "interface not readable";
    if (screen > 1) return "this tab is not the backpack";
    if (mode == 1) return "creative mode";
    if (held != 0xFFFF || heldPad != 0) return "an item is held with the mouse";
    // The object must really be PkUiGame: its table contains the watched function.
    if (!ReadNow(a.ui, table) || !ReadNow(table + kTransferSlot, a.function_) || !watcher::RequestAddress() ||
        a.function_ != (uintptr_t)watcher::RequestAddress())
        return "move function not recognized";
    return nullptr;
}

void Stop(const char* reason_) {
    g_reason = reason_;
    g_status = kVerification;
}

// Same rule as the game's server.
void Apply(inventory::Inventory& inv, const sort_plan::Move& m) {
    inventory::InvSlot &s = inv.slots_[m.source], &c = inv.slots_[m.target_];
    if (m.swap_) { std::swap(s, c); return; }
    if (c.id == inventory::kEmpty) { std::swap(s, c); return; }
    sort_plan::ItemInfo f;
    if (!g_search(inventory::ItemNumber(c), f)) return;
    const uint16_t n = s.value_ < f.maxStack - c.value_ ? s.value_ : (uint16_t)(f.maxStack - c.value_);
    c.value_ += n;
    s.value_ -= n;
    if (s.value_ == 0) s.id = inventory::kEmpty;
}

const char* Start(uintptr_t bagUi, uintptr_t context) {
    if (g_blocked) return "sorting is disabled until the next launch of the game, see earlier in this log";
    if (!g_options.enabled) return "Enabled=0 in pk_sort.ini";
    Access access;
    if (const char* reason_ = Check_(bagUi, context, access)) return reason_;
    if (watcher::SinceLastRequest() < 1000) return "a move just happened, try again";
    if (!ReadStable(g_start)) {
        static inventory::Inventory attempt;
        return inventory::ReadNow(attempt) ? "the backpack is changing right now, try again" : inventory::LastError();
    }
    bool isHost;
    if (!inventory::IsHost(isHost)) return "session not readable";
    const int count_ = g_start.zones[0];  // the backpack only, never the hotbar
    g_plan = sort_plan::Compute(g_start.slots_, count_, g_options.order_, g_search);
    if (!g_plan.refusal.empty()) {
        static std::string reason_;
        reason_ = "backpack, " + g_plan.refusal;
        return reason_.c_str();
    }
    for (const sort_plan::Move& m : g_plan.moves)
        if (m.source < 0 || m.source >= count_ || m.target_ < 0 || m.target_ >= count_ || m.source == m.target_)
            return "internal calculation error";
    if (g_plan.moves.empty()) return "the backpack is already sorted";

    g_timeout = isHost ? kHostTimeout : kGuestTimeout;
    LOG_INFO("SORT: start, %d move(s) planned%s.", (int)g_plan.moves.size(),
             isHost ? "" : ", as another player's guest");
    g_planned = g_start;
    g_following = 0;
    g_waiting = false;
    g_reason = nullptr;
    g_requests = watcher::RequestCount();
    g_startState = g_sending = GetTickCount64();
    g_status = kInProgress;
    return nullptr;
}

void Advance(uintptr_t bagUi, uintptr_t context) {
    if (watcher::RequestCount() != g_requests) return Stop("an item was moved by hand");
    Access access;
    if (const char* reason_ = Check_(bagUi, context, access)) return Stop(reason_);
    static inventory::Inventory now_;
    if (!ReadStable(now_) || !SameSlot(now_, g_planned)) {
        // Result not there yet. After the delay, we do not insist.
        if (GetTickCount64() - g_sending > g_timeout) {
            g_blocked = true;
            Stop(g_timeout == kHostTimeout ? "the backpack is not as expected after 3 seconds"
                                          : "the backpack is not as expected after 8 seconds");
        }
        return;
    }
    g_waiting = false;
    if (g_following == g_plan.moves.size()) return Stop(nullptr);

    const sort_plan::Move m = g_plan.moves[g_following++];
    Apply(g_planned, m);
    const uint16_t e = g_start.entity_;
    const watcher::Transfer t = {e, (uint16_t)m.source, e, (uint16_t)m.target_, (uint8_t)(m.swap_ ? 1 : 0), 0, 0xFFFF};
    g_waiting = true;
    g_sending = GetTickCount64();
    ++g_requests;
    ((RequestFn)access.function_)((void*)access.ui, access.player, &t);
}

// Final check, whether sorting completed or not: the totals first.
void Verify() {
    const ULONGLONG elapsed = GetTickCount64() - g_sending;
    if (elapsed < kEndDelay) return;
    static inventory::Inventory end_;
    if (!ReadStable(end_)) {
        if (elapsed < g_timeout) return;
        g_status = kReady;
        g_blocked = true;
        LOG_ERROR("SORT: stopped, and the backpack is not readable (back to the menu?). Totals not checked: look at your backpack.");
        return;
    }
    const Totals before = CountItems(g_start), after = CountItems(end_);
    const bool totals = before == after, planned = SameSlot(end_, g_planned);
    // One last move may still be on its way.
    if ((!totals || (g_waiting && !planned)) && elapsed < g_timeout) return;

    g_status = kReady;
    WriteTotals(before, after);
    if (!totals) {
        g_blocked = true;
        const bool written_ = settings::Disable();
        LOG_ERROR("SORT: ITEM TOTALS DO NOT MATCH. Sorting stopped after %d move(s) and disabled%s.", (int)g_following,
                  written_ ? " (Enabled=0 in pk_sort.ini)" : " until the next launch");
        for (int i = 0; i < end_.count_; ++i)
            if (memcmp(&end_.slots_[i], &g_planned.slots_[i], sizeof(inventory::InvSlot)) != 0 &&
                !(inventory::IsEmpty(end_.slots_[i]) && inventory::IsEmpty(g_planned.slots_[i])))
                LOG_ERROR("    slot %d: expected %04X/%u, found %04X/%u", i + 1, g_planned.slots_[i].id,
                          g_planned.slots_[i].value_, end_.slots_[i].id, end_.slots_[i].value_);
    } else if (g_reason) {
        LOG_WARN("SORT: stopped after %d move(s) out of %d (%s). Totals unchanged, nothing is lost.%s",
                 (int)g_following, (int)g_plan.moves.size(), g_reason,
                 g_blocked ? " Restart the game to try again." : "");
    } else if (!planned) {
        LOG_WARN("SORT: finished, totals unchanged, but the backpack changed right after.");
    } else {
        LOG_INFO("SORT: SUCCESS, %d move(s) in %.1f s, totals unchanged.", (int)g_following,
                 (g_sending - g_startState) / 1000.0);
    }
}

void OnBackpackDraw(void* bagUi, void* context, void* frame, uint32_t value_) {
    watcher::Passing round_;
    // The game first: it may finish a mouse action during this call.
    g_drawBackpack(bagUi, context, frame, value_);
    std::lock_guard<std::mutex> lock(g_lock);
    const ULONGLONG t = GetTickCount64();
    if (g_status == kInProgress && t - g_drawing > kBackpackClosed) Stop("backpack closed while sorting");
    g_drawing = t;
    const button::Aspect aspect = g_status != kReady ? button::Aspect::InProgress
                                  : g_blocked || !g_options.enabled ? button::Aspect::TurnedOff : button::Aspect::Ready;
    const bool click = button::Image(BackpackShown((uintptr_t)bagUi, (uintptr_t)context), aspect);
    const bool key = KeyPressed() || click;
    if (g_status == kReady) {
        if (!key) return;
        if (const char* reason_ = Start((uintptr_t)bagUi, (uintptr_t)context))
            LOG_WARN("SORT: nothing moved (%s).", reason_);
    } else if (g_status == kInProgress && key) {
        Stop("stop requested");
    }
    if (g_status == kInProgress) Advance((uintptr_t)bagUi, (uintptr_t)context);
    if (g_status == kVerification) Verify();
}

uint64_t OnInterface(void* interface_, void* target_) {
    watcher::Passing round_;
    const uint64_t r = g_drawInterface(interface_, target_);
    button::EndInterface();
    return r;
}

}  // namespace

bool Install(sort_plan::Lookup lookup) {
    g_search = lookup;
    // Optional: without it, the button disappears with a slight delay.
    if (!watcher::Hook("interface drawing",
            "48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 57 B8 30 00 00 00 E8 ?? ?? ?? ?? 48 2B E0 48 8B F1 "
            "48 8B EA 48 8B CA E8 ?? ?? ?? ?? 48 8B C8 E8 ?? ?? ?? ?? 44 8B C0 0F 57 D2 48 C1 E8 20 0F 57 C9 "
            "48 C7 44 24 20 00 00 00 00 33 FF",
            (void*)&OnInterface, (void**)&g_drawInterface))
        LOG_WARN("The button will disappear with a slight delay.");
    return watcher::Hook("backpack drawing",
        "48 89 74 24 18 44 89 4C 24 20 55 41 54 41 55 41 56 41 57 48 8D AC 24 A0 FE FF FF B8 60 02 00 00 "
        "E8 ?? ?? ?? ?? 48 2B E0 48 8B 05 ?? ?? ?? ?? 48 33 C4 48 89 85 B0 00 00 00 8B 82 C0 0F 00 00 "
        "4C 8B F2 44 0F B6 69 11 83 E0 03 44 0F B7 61 2C",
        (void*)&OnBackpackDraw, (void**)&g_drawBackpack) != nullptr;
}

void Adjust(const settings::Settings& r) {
    std::lock_guard<std::mutex> lock(g_lock);
    g_options = r;
}

void Monitor() {
    std::lock_guard<std::mutex> lock(g_lock);
    if (g_status == kReady || GetTickCount64() - g_drawing < kBackpackClosed) return;
    if (g_status == kInProgress) Stop("backpack closed while sorting");
    Verify();
}

}  // namespace execution
