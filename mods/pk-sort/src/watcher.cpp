// Two game functions are watched:
//   request: the interface asks for a move (PkUiGame, game thread)
//   server: the server part of the game runs it and returns the quantity moved
// The hooks only copy a few bytes: the log is written
// later by the PK Sort thread.
#include "watcher.h"

#include <windows.h>
#include <intrin.h>
#include <atomic>
#include <cstdint>

#include "MinHook.h"
#include "logger.h"
#include "signature.h"

namespace watcher {

std::atomic<int> g_inProgress{0};

namespace {

using RequestFn = void (*)(void* ui, uint32_t player, const Transfer* t);
using ServerFn = uint16_t (*)(void* component_, const Transfer* t, void* context, uint32_t protection);
RequestFn g_request = nullptr;
ServerFn g_server = nullptr;
void* g_requestAddress = nullptr;
std::atomic<uint64_t> g_lastRequest{0}, g_requestCount{0};

struct Note {
    SYSTEMTIME frameTime;
    bool server, readable;
    Transfer t;
    void* item;
    uintptr_t caller;
    DWORD thread;
    uint32_t player;
    uint16_t moved_;
};
constexpr int kMaxNotes = 256;
Note g_notes[kMaxNotes];
int g_count = 0, g_lost = 0;
SRWLOCK g_lock = SRWLOCK_INIT;

Note Prepare(bool server, void* item, const Transfer* t, void* undo) {
    Note n = {};
    GetLocalTime(&n.frameTime);
    n.server = server;
    n.item = item;
    n.caller = (uintptr_t)undo - (uintptr_t)GetModuleHandleW(nullptr);
    n.thread = GetCurrentThreadId();
    SIZE_T readOk = 0;
    n.readable = ReadProcessMemory(GetCurrentProcess(), t, &n.t, sizeof(n.t), &readOk) && readOk == sizeof(n.t);
    return n;
}

void StashAll(const Note& n) {
    AcquireSRWLockExclusive(&g_lock);
    if (g_count < kMaxNotes) g_notes[g_count++] = n;
    else ++g_lost;
    ReleaseSRWLockExclusive(&g_lock);
}

void OnRequest(void* ui, uint32_t player, const Transfer* t) {
    Passing round_;
    g_lastRequest = GetTickCount64();
    ++g_requestCount;
    Note n = Prepare(false, ui, t, _ReturnAddress());
    n.player = player;
    StashAll(n);
    g_request(ui, player, t);
}

uint16_t OnServer(void* component_, const Transfer* t, void* context, uint32_t protection) {
    Passing round_;
    Note n = Prepare(true, component_, t, _ReturnAddress());
    const uint16_t moved_ = g_server(component_, t, context, protection);
    n.moved_ = moved_;
    StashAll(n);
    return moved_;
}

DWORD WindowThread() {
    struct Search { DWORD thread; } r = {0};
    EnumWindows([](HWND h, LPARAM p) -> BOOL {
        DWORD pid = 0;
        const DWORD thread = GetWindowThreadProcessId(h, &pid);
        if (pid != GetCurrentProcessId() || !IsWindowVisible(h)) return TRUE;
        ((Search*)p)->thread = thread;
        return FALSE;
    }, (LPARAM)&r);
    return r.thread;
}

}  // namespace

void* Hook(const char* name_, const char* pattern, void* hookFn, void** original) {
    void* target_ = FindSignature(name_, pattern);
    if (!target_) return nullptr;
    MH_STATUS st = MH_CreateHook(target_, hookFn, original);
    if (st == MH_OK) st = MH_EnableHook(target_);
    if (st != MH_OK) {
        LOG_ERROR("Cannot hook \"%s\": %s.", name_, MH_StatusToString(st));
        return nullptr;
    }
    LOG_INFO("Watching \"%s\" (exe+%llX).", name_,
             (unsigned long long)((uintptr_t)target_ - (uintptr_t)GetModuleHandleW(nullptr)));
    return target_;
}

void* RequestAddress() { return g_requestAddress; }
uint64_t RequestCount() { return g_requestCount; }
uint64_t SinceLastRequest() { return GetTickCount64() - g_lastRequest; }

bool Install() {
    const MH_STATUS st = MH_Initialize();
    if (st != MH_OK) {
        LOG_ERROR("MinHook does not start: %s.", MH_StatusToString(st));
        return false;
    }
    g_requestAddress = Hook("request",
        "85 D2 0F 84 ?? ?? ?? ?? 53 B8 30 00 00 00 E8 ?? ?? ?? ?? 48 2B E0 8B C2 48 89 7C 24 50 83 E0 03 "
        "49 8B D8 48 69 D0 28 06 00 00 48 8B 41 08 48 8B 7C 02 60 48 85 FF 0F 84 ?? ?? ?? ?? 48 8B 8F A0 07 00 00",
        (void*)&OnRequest, (void**)&g_request);
    const void* server = Hook("server",
        "44 89 4C 24 20 48 89 4C 24 08 55 53 56 57 41 55 41 56 41 57 48 8D 6C 24 A0 B8 60 01 00 00 E8 ?? ?? ?? ?? "
        "48 2B E0 4C 8B F9 48 8B FA 49 8B 48 30 41 8B D9 0F B7 12 48 81 C1 A0 00 00 00 4D 8B F0",
        (void*)&OnServer, (void**)&g_server);
    return g_requestAddress && server;
}

void Remove() {
    MH_DisableHook(MH_ALL_HOOKS);
    for (int i = 0; i < 100 && g_inProgress > 0; ++i) Sleep(5);
    if (g_inProgress == 0) MH_Uninitialize();
}

void WriteEvents() {
    static Note copy[kMaxNotes];
    AcquireSRWLockExclusive(&g_lock);
    const int count_ = g_count, lostOnes = g_lost;
    for (int i = 0; i < count_; ++i) copy[i] = g_notes[i];
    g_count = g_lost = 0;
    ReleaseSRWLockExclusive(&g_lock);
    if (count_ == 0) return;

    const DWORD window = WindowThread();
    for (int i = 0; i < count_; ++i) {
        const Note& n = copy[i];
        const Transfer& t = n.t;
        LOG_INFO("%s at %02u:%02u:%02u.%03u: entity %u slot %u -> entity %u slot %u, %s, quantity %d%s",
                 n.server ? "SERVER" : "REQUEST", n.frameTime.wHour, n.frameTime.wMinute, n.frameTime.wSecond,
                 n.frameTime.wMilliseconds, t.sourceEntity, t.sourceSlot, t.targetEntity, t.targetSlot,
                 t.swap_ == 1 ? "swap" : "stack", t.quantity == 0xFFFF ? -1 : t.quantity,
                 n.readable ? "" : " (NOT READABLE)");
        if (n.server)
            LOG_INFO("    %u item(s) moved, thread %lu%s, called by exe+%llX", n.moved_, n.thread,
                     n.thread == window ? " (the window's thread)" : "", (unsigned long long)n.caller);
        else
            LOG_INFO("    player %08X, interface %p, thread %lu%s, called by exe+%llX", n.player, n.item, n.thread,
                     n.thread == window ? " (the window's thread)" : "", (unsigned long long)n.caller);
    }
    if (lostOnes) LOG_WARN("%d event(s) not noted: too many at once.", lostOnes);
}

}  // namespace watcher
