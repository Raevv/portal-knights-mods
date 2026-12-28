// Two game functions are called, the ones the interface itself calls:
//   PkUiGame::inventoryTransfer (FUN_140602cd0, table + 40): item dropped with the mouse
//   PkUiGame + 38 (FUN_1405f17e0): event 1085BB70 = "Craft" button
// PkUiGame is created again on every frame: it is called from a hook on
// FUN_140564ae0, which draws the interface on every frame, menu open or not.
#include "transfer.h"

#include <cstring>
#include <deque>
#include <mutex>
#include <vector>

#include "signature.h"
#include "chests.h"
#include "hooks.h"
#include "logger.h"

// For testing without the game: replaces the key. Stays 0 in the game.
extern "C" __declspec(dllexport) volatile LONG PK_CraftTestKey = 0;

namespace transfer {
namespace {

// Request, as the game stores it (12 bytes).
struct Transfer {
    uint16_t sourceEntity, sourceSlot, targetEntity, targetSlot;
    uint8_t swap_, unknown;  // 0 = stack: the surplus goes back to the source
    uint16_t quantity;
};
static_assert(sizeof(Transfer) == 12, "size of a request");
struct Data { const void* addr; uint64_t size_; };

constexpr uint32_t kCraftCode = 0x1085BB70;
constexpr size_t kMaxFile = 10;

using InterfaceFn = void (*)(void* context);
using RequestFn = void (*)(void* ui, uint32_t player, const Transfer* t);
using EventFn = void (*)(void* ui, uint32_t player, uint32_t type, const Data* d);
InterfaceFn g_interface = nullptr;
EventFn g_event = nullptr;
uintptr_t g_requestAddress = 0, g_eventAddress = 0;
std::atomic<int> g_keyCode{0}, g_playerCount{0};
std::atomic<bool> g_auto{false};
HANDLE g_press = nullptr, g_click = nullptr;

std::mutex g_lock;  // protects what follows
enum { kNothing, kTransfer, kCraft } g_toSend = kNothing;
Order g_order;
uint8_t g_craft[8];
Continuation g_next = Continuation::Refuses;
const char* g_reason = "no request";
std::deque<Craft> g_file;
bool g_working = false;  // a held craft is being served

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

// nullptr if we may call the game now, otherwise the reason.
const char* Check(uintptr_t context, uintptr_t place, uintptr_t expectedSize, uintptr_t& ui, uint32_t& player) {
    uintptr_t data_, table, function_, hud;
    int32_t mode;
    if (!ReadNow(context + 0xFB0, ui) || !ReadNow(context + 0xFB8, data_) || !ReadNow(context + 0xFC0, player) || !player)
        return "interface not readable";
    const uintptr_t d = data_ + (player & 3) * 0x71E0;
    if (!ReadNow(d + 0x1D0, hud) || !ReadNow(hud, mode)) return "interface not readable";
    if (mode == 1) return "creative mode";
    if (!ReadNow(ui, table) || !ReadNow(table + place, function_) || !expectedSize || function_ != expectedSize)
        return "game function not recognized";
    return nullptr;
}

bool ReadSlots(uint16_t self_, uint16_t entity_, std::vector<inventory::InvSlot>& out) {
    if (entity_ != self_) return chests::ReadSlots(entity_, out);
    static inventory::Inventory inv;  // under g_lock
    if (!inventory::ReadNow(inv) || inv.entity_ != self_) return false;
    out.assign(inv.slots_, inv.slots_ + inv.zones[0]);  // the backpack only
    return true;
}

const char* SendTransfer(uintptr_t context, const Order& o) {
    uintptr_t ui;
    uint32_t player;
    if (const char* reason_ = Check(context, 0x40, g_requestAddress, ui, player)) return reason_;
    // Last check, right before the call.
    std::vector<inventory::InvSlot> source, target_;
    if ((o.sourceEntity == o.self_) == (o.targetEntity == o.self_)) return "invalid order";
    if (!ReadSlots(o.self_, o.sourceEntity, source) || !ReadSlots(o.self_, o.targetEntity, target_)) return "backpack or chest not readable";
    if (o.sourceSlot >= source.size() || o.targetSlot >= target_.size() || !SameOne(source[o.sourceSlot], o.sourceBefore) ||
        !SameOne(target_[o.targetSlot], o.targetBefore))
        return "the backpack or the chest just changed";
    const Transfer t = {o.sourceEntity, o.sourceSlot, o.targetEntity, o.targetSlot, 0, 0, o.quantity};
    ((RequestFn)g_requestAddress)((void*)ui, player, &t);
    return nullptr;
}

const char* SendCraft(uintptr_t context, const uint8_t (&request)[8]) {
    uintptr_t ui;
    uint32_t player;
    if (const char* reason_ = Check(context, 0x38, g_eventAddress, ui, player)) return reason_;
    alignas(8) uint8_t copy[8];
    memcpy(copy, request, sizeof(copy));
    const Data d = {copy, sizeof(copy)};
    g_event((void*)ui, player, kCraftCode, &d);  // directly: not held a second time
    return nullptr;
}

// Players in the session, on any island: the game counts the same ones (+47).
int CountPlayers(uintptr_t context, uint32_t player) {
    uintptr_t data_, list_;
    uint64_t count_;
    if (!ReadNow(context + 0xFB8, data_)) return 0;
    const uintptr_t d = data_ + (player & 3) * 0x71E0;
    if (!ReadNow(d + 0x1B8, list_) || !ReadNow(d + 0x1C0, count_)) return 0;
    int n = 0;
    for (uint64_t i = 0; i < count_ && i < 64; ++i) {
        uint8_t present;
        if (!ReadNow(list_ + i * 0x50 + 0x47, present)) return 0;
        n += present != 0;
    }
    return n;
}

void OnInterface(void* context) {
    hooks::Passing round;
    g_interface(context);  // the game first
    // Split screen: the interface is drawn once per player.
    uint32_t player;
    if (!ReadNow((uintptr_t)context + 0xFC0, player) || !chests::RightPlayer(player)) return;
    g_playerCount = CountPlayers((uintptr_t)context, player);
    recipes::Recipe r;
    static bool before = true;  // a key that is already down does not count
    const int key = g_keyCode;
    const bool lower = PK_CraftTestKey != 0 || (key && GameInFront() && (GetAsyncKeyState(key) & 0x8000));
    if (lower && !before && recipes::Selection(r)) SetEvent(g_press);
    before = lower;

    std::lock_guard<std::mutex> lock(g_lock);
    if (g_toSend == kNothing) return;
    if (g_toSend == kTransfer) g_reason = SendTransfer((uintptr_t)context, g_order);
    else g_reason = SendCraft((uintptr_t)context, g_craft);
    g_toSend = kNothing;  // whatever happens, a single try
    g_next = g_reason ? Continuation::Refuses : Continuation::Sent;
}

void OnEvent(void* ui, uint32_t player, uint32_t type, const Data* d) {
    hooks::Passing round;
    if (type == kCraftCode && g_auto && chests::RightPlayer(player)) {
        Data x;
        Craft f;
        uint64_t raw;
        uint32_t recipe;
        if (ReadNow((uintptr_t)d, x) && x.size_ == 8 && ReadNow((uintptr_t)x.addr, raw) && recipes::Selection(f.recipe)) {
            memcpy(f.request, &raw, 8);
            memcpy(&recipe, f.request + 4, 4);
            if (recipe == f.recipe.hash && !f.recipe.upgrade) {
                std::lock_guard<std::mutex> lock(g_lock);
                // If another one is already waiting, this one goes after it: the backpack items are meant for that one.
                if (g_working || !g_file.empty() || !f.recipe.enoughInBackpack) {
                    if (g_file.size() < kMaxFile) g_file.push_back(f);
                    SetEvent(g_click);
                    return;
                }
            }
        }
    }
    g_event(ui, player, type, d);
}

}  // namespace

bool Install() {
    g_press = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    g_click = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    // The first 8 bytes are skipped: PK Sort may have placed its hook there.
    if (const uint8_t* p = FindSignature("move request",
            "53 B8 30 00 00 00 E8 ?? ?? ?? ?? 48 2B E0 8B C2 48 89 7C 24 50 83 E0 03 49 8B D8 48 69 D0 28 06 00 00 "
            "48 8B 41 08 48 8B 7C 02 60 48 85 FF 0F 84 ?? ?? ?? ?? 48 8B 8F A0 07 00 00"))
        g_requestAddress = (uintptr_t)p - 8;
    if (!g_press || !g_click || !g_requestAddress) return false;
    g_eventAddress = (uintptr_t)hooks::Hook("interface event",
        "40 55 53 56 57 41 56 48 8D AC 24 60 FF FF FF B8 A0 01 00 00 E8 ?? ?? ?? ?? 48 2B E0 48 8B 05 ?? ?? ?? ?? "
        "48 33 C4 48 89 85 90 00 00 00 33 FF 44 89 44 24 40 49 8B F1 8B DA 4C 8B F1 85 D2",
        (void*)&OnEvent, (void**)&g_event);
    return g_eventAddress &&
           hooks::Hook("interface",
               "40 55 53 41 55 48 8D 6C 24 B0 B8 50 01 00 00 E8 ?? ?? ?? ?? 48 2B E0 48 8B 05 ?? ?? ?? ?? 48 33 C4 "
               "48 89 45 10 48 89 B4 24 78 01 00 00",
               (void*)&OnInterface, (void**)&g_interface);
}

void Adjust(int key) { g_keyCode = key; }
void Automatic(bool yes) { g_auto = yes; }
int Players() { return g_playerCount; }
HANDLE Press() { return g_press; }
HANDLE Click() { return g_click; }

bool NextOne(Craft& out) {
    std::lock_guard<std::mutex> lock(g_lock);
    g_working = !g_file.empty();
    if (!g_working) return false;
    out = g_file.front();
    g_file.pop_front();
    return true;
}

void AskFor(const Order& o) {
    std::lock_guard<std::mutex> lock(g_lock);
    g_order = o;
    g_toSend = kTransfer;
    g_next = Continuation::Waiting;
    g_reason = nullptr;
}

void CraftNow(const Craft& f) {
    std::lock_guard<std::mutex> lock(g_lock);
    memcpy(g_craft, f.request, sizeof(g_craft));
    g_toSend = kCraft;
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
    const bool wasState = g_toSend != kNothing;
    g_toSend = kNothing;
    return wasState;
}

}  // namespace transfer
