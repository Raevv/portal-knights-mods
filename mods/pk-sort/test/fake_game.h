// Fake game in memory, shared by the sorting and button tests: fake backpack,
// fake interface, and a fake server that moves the items with a delay.
#pragma once
#include <windows.h>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>
#include <algorithm>
#include <map>
#include <random>
#include <vector>

#include "fake_items.h"

#pragma section(".pkfake", execute, read)
__declspec(allocate(".pkfake")) extern const unsigned char g_fakeCode[] = {
    0x48, 0x8D, 0x1D, 0, 0, 0, 0, 0x48, 0x8B, 0xCB, 0xE8, 0, 0, 0, 0, 0x48, 0x8D, 0x05, 0, 0, 0, 0,
    0x48, 0x8D, 0x0D, 0, 0, 0, 0, 0x48, 0x89, 0x05, 0, 0, 0, 0, 0xE8, 0, 0, 0, 0, 0x48, 0x8D, 0x0D,
    0, 0, 0, 0, 0xE8, 0, 0, 0, 0, 0x48, 0x8D, 0x0D, 0, 0, 0, 0, 0xE8, 0, 0, 0, 0, 0x8B, 0x15, 0, 0,
    0, 0, 0x48, 0x8D, 0x0D, 0, 0, 0, 0, 0x33, 0xC0, 0x89, 0x15};

// Fake game functions: same start as the real ones, then an immediate return.
// "request" with player 0 jumps to its RET. "server" calls a small piece of
// code that restores the stack and returns 5.
__declspec(allocate(".pkfake")) extern const unsigned char g_fakeRequest[] = {
    0x85, 0xD2, 0x0F, 0x84, 63, 0, 0, 0, 0x53, 0xB8, 0x30, 0, 0, 0, 0xE8, 53, 0, 0, 0, 0x48, 0x2B, 0xE0, 0x8B, 0xC2,
    0x48, 0x89, 0x7C, 0x24, 0x50, 0x83, 0xE0, 0x03, 0x49, 0x8B, 0xD8, 0x48, 0x69, 0xD0, 0x28, 0x06, 0, 0, 0x48, 0x8B,
    0x41, 0x08, 0x48, 0x8B, 0x7C, 0x02, 0x60, 0x48, 0x85, 0xFF, 0x0F, 0x84, 0, 0, 0, 0, 0x48, 0x8B, 0x8F, 0xA0, 0x07,
    0, 0, 0xCC, 0xCC, 0xCC, 0xCC, 0xC3,
    // player not zero: restores the stack, then jumps to FakeRequest
    0x48, 0x83, 0xC4, 0x08, 0x5B, 0xFF, 0x25, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
__declspec(allocate(".pkfake")) extern const unsigned char g_fakeServer[] = {
    0x44, 0x89, 0x4C, 0x24, 0x20, 0x48, 0x89, 0x4C, 0x24, 0x08, 0x55, 0x53, 0x56, 0x57, 0x41, 0x55, 0x41, 0x56, 0x41,
    0x57, 0x48, 0x8D, 0x6C, 0x24, 0xA0, 0xB8, 0x60, 0x01, 0, 0, 0xE8, 32, 0, 0, 0, 0x48, 0x2B, 0xE0, 0x4C, 0x8B, 0xF9,
    0x48, 0x8B, 0xFA, 0x49, 0x8B, 0x48, 0x30, 0x41, 0x8B, 0xD9, 0x0F, 0xB7, 0x12, 0x48, 0x81, 0xC1, 0xA0, 0, 0, 0,
    0x4D, 0x8B, 0xF0, 0xCC, 0xCC, 0xCC,
    0x48, 0x83, 0xC4, 0x08, 0x41, 0x5F, 0x41, 0x5E, 0x41, 0x5D, 0x5F, 0x5E, 0x5B, 0x5D, 0x66, 0xB8, 5, 0, 0xC3};

__declspec(allocate(".pkfake")) extern const unsigned char g_fakeBag[] = {
    0x48, 0x89, 0x74, 0x24, 0x18, 0x44, 0x89, 0x4C, 0x24, 0x20, 0x55, 0x41, 0x54, 0x41, 0x55, 0x41, 0x56, 0x41, 0x57,
    0x48, 0x8D, 0xAC, 0x24, 0xA0, 0xFE, 0xFF, 0xFF, 0xB8, 0x60, 0x02, 0, 0, 0xE8, 46, 0, 0, 0, 0x48, 0x2B, 0xE0, 0x48,
    0x8B, 0x05, 0, 0, 0, 0, 0x48, 0x33, 0xC4, 0x48, 0x89, 0x85, 0xB0, 0, 0, 0, 0x8B, 0x82, 0xC0, 0x0F, 0, 0, 0x4C, 0x8B,
    0xF2, 0x44, 0x0F, 0xB6, 0x69, 0x11, 0x83, 0xE0, 0x03, 0x44, 0x0F, 0xB7, 0x61, 0x2C, 0xCC, 0xCC, 0xCC, 0xCC,
    0x48, 0x83, 0xC4, 0x08, 0x41, 0x5F, 0x41, 0x5E, 0x41, 0x5D, 0x41, 0x5C, 0x5D, 0xC3};

// Drawing of the whole interface: calls FakeInterface.
__declspec(allocate(".pkfake")) extern const unsigned char g_fakeUi[] = {
    0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x6C, 0x24, 0x10, 0x48, 0x89, 0x74, 0x24, 0x18, 0x57, 0xB8, 0x30, 0, 0, 0,
    0xE8, 51, 0, 0, 0, 0x48, 0x2B, 0xE0, 0x48, 0x8B, 0xF1, 0x48, 0x8B, 0xEA, 0x48, 0x8B, 0xCA, 0xE8, 0, 0, 0, 0, 0x48,
    0x8B, 0xC8, 0xE8, 0, 0, 0, 0, 0x44, 0x8B, 0xC0, 0x0F, 0x57, 0xD2, 0x48, 0xC1, 0xE8, 0x20, 0x0F, 0x57, 0xC9, 0x48,
    0xC7, 0x44, 0x24, 0x20, 0, 0, 0, 0, 0x33, 0xFF, 0xCC, 0xCC,
    0x48, 0x83, 0xC4, 0x08, 0x5F, 0xFF, 0x25, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};

using Mem = std::vector<uint64_t>;
constexpr size_t kSheetWords = 0x60 / 8;  // size of a fake item sheet
static uint64_t g_block[8];
static Mem g_manager(0xD0 / 8), g_states(9), g_session(25), g_state(0x200 / 8), g_client(0x62B30 / 8);
static Mem g_registry(2), g_types(4 * 0x80 / 8), g_pools(4), g_chunk1(4), g_chunk2(4), g_comp1(0xA0 / 8), g_comp2(0xA0 / 8);
static Mem g_accessor(16), g_table(2), g_entries(3166), g_boxes(3166), g_sheets(3166 * kSheetWords);

struct Slot { uint16_t id, n; };
static Slot g_chest[40], g_bag[57], g_before[57];

template <class T> static void Put(Mem& m, size_t at, T v) { memcpy((char*)m.data() + at, &v, sizeof(v)); }
template <class T> static uint64_t Ptr(T* p) { return (uint64_t)(uintptr_t)p; }

static void Sheet(const Item& item) {
    const size_t at = item.number * kSheetWords * 8;
    Put(g_sheets, at + 0x04, item.hash);
    Put(g_sheets, at + 0x0C, item.maxStack);
    Put(g_sheets, at + 0x30, item.recipe);
    Put(g_sheets, at + 0x44, item.category);
    Put(g_sheets, at + 0x48, item.subcategory);
    Put(g_sheets, at + 0x4C, item.catalogue);
}
static void Component(Mem& c, uint16_t entity, Slot* slots, uint64_t count, std::vector<uint8_t> zones) {
    Put(c, 8, entity);
    Put<uint8_t>(c, 10, 0x0F);
    Put(c, 0x68, Ptr(slots));
    Put(c, 0x70, count);
    for (size_t i = 0; i < zones.size(); ++i) Put(c, 0x78 + i, zones[i]);
}

static void Setup() {
    DWORD old;
    VirtualProtect((void*)g_fakeCode, sizeof(g_fakeCode), PAGE_EXECUTE_READWRITE, &old);
    const int32_t rel = (int32_t)((uintptr_t)g_block - ((uintptr_t)g_fakeCode + 7));
    memcpy((void*)(g_fakeCode + 3), &rel, 4);
    VirtualProtect((void*)g_fakeCode, sizeof(g_fakeCode), old, &old);

    g_block[2] = Ptr(g_manager.data());
    Put(g_manager, 0x30, Ptr(g_states.data()));  // separate array, as in the game
    g_states[8] = Ptr(g_state.data());
    Put<int32_t>(g_state, 0x10, 8);
    Put(g_state, 0x30, Ptr(g_session.data()));
    Put<int32_t>(g_session, 0x6C, 0);  // we are the host
    Put(g_state, 0x68, Ptr(g_accessor.data()));
    Put(g_client, 0x4CD68, Ptr(g_registry.data()));
    Put(g_client, 0x4CDF0, Ptr(g_pools.data()));
    Put<uint16_t>(g_client, 0x1470, 823);  // not always 0, even when playing alone

    g_registry = {Ptr(g_types.data()), 4};
    Put<uint32_t>(g_types, 2 * 0x80, 0xA0);
    Put<uint32_t>(g_types, 2 * 0x80 + 0x58, 0xA7A7A712);
    g_pools[2] = Ptr(g_chunk1.data());
    g_chunk1 = {Ptr(g_chunk2.data()), 0, Ptr(g_comp1.data()), 0};
    g_chunk2 = {0, 0, Ptr(g_comp2.data()), 0};
    Put<uint16_t>(g_chunk1, 0x1C, 1);
    Put<uint16_t>(g_chunk2, 0x1C, 1);

    Put(g_accessor, 0x10, Ptr(g_table.data()));
    g_table = {Ptr(g_entries.data()), 3166};
    for (int i = 0; i < 3166; ++i) {
        g_boxes[i] = Ptr(&g_sheets[i * kSheetWords]);
        g_entries[i] = Ptr(&g_boxes[i]);
    }
    for (int i = 0; i < 3166; ++i)
        Sheet(*FindItemByNumber((uint16_t)i));
    for (Slot& s : g_chest) s = {9, 1};
    for (Slot& s : g_bag) s = {0xFFFF, 0};
    Component(g_comp1, 3, g_chest, 40, {40});             // a chest, to be ignored
    Component(g_comp2, 823, g_bag, 57, {30, 10, 0, 7, 7, 3});  // us
}

static Mem g_bagUi(0x1E900 / 8), g_context(0x1100 / 8), g_uiData(0x71E0 / 8), g_hud(1), g_uiGame(1), g_uiTable(16);
static volatile LONG* g_key = nullptr;

static int64_t g_time = 10000000000;  // game time, in nanoseconds
static void TimeNow(int64_t t) { g_time = t; Put(g_context, 0x1060, t); }
static void SetupUi() {
    TimeNow(g_time);
    Put<uint16_t>(g_bagUi, 0x2C, 0xFFFF);
    Put(g_context, 0xFB0, Ptr(g_uiGame.data()));
    Put(g_context, 0xFB8, Ptr(g_uiData.data()));
    Put<uint32_t>(g_context, 0xFC0, 8);
    Put(g_uiData, 0x1D0, Ptr(g_hud.data()));
    g_uiGame[0] = Ptr(g_uiTable.data());
    g_uiTable[8] = Ptr(g_fakeRequest);
}

// --- Fake server ----------------------------------------------------------
enum Failure { kNormal, kLoses, kSilent, kDuplicates };
static Failure g_failure = kNormal;
static int g_failureAt = 0;       // number of the request that goes wrong
static int g_received = 0, g_overwrites = 0, g_outsideBackpack = 0;
static bool g_onItsWay = false;
static int g_images = 0, g_delay = 0;  // g_delay: extra frames, like the network
static uint16_t g_request[6];
static Slot g_final[2];

static int Max(uint16_t id) { return *(uint16_t*)((char*)&g_sheets[(id & 0x7FFF) * kSheetWords] + 12); }
static bool Empty(Slot s) { return s.id == 0xFFFF; }
static void PutInto(Slot& rest, Slot& target_) {
    if (Empty(rest) || (!Empty(target_) && target_.id != rest.id)) return;
    if (rest.id & 0x8000) { if (Empty(target_)) { target_ = rest; rest.id = 0xFFFF; } return; }
    if (Empty(target_)) target_ = {rest.id, 0};
    const uint16_t n = (uint16_t)std::min<int>(rest.n, Max(rest.id) - target_.n);
    target_.n += n;
    rest.n -= n;
    if (!rest.n) rest.id = 0xFFFF;
}
static void FakeRequest(void*, uint32_t, const uint16_t* t) {
    ++g_received;
    if (g_onItsWay) ++g_overwrites;  // the real game would lose the previous request
    if (t[0] != 823 || t[2] != 823 || t[1] >= 30 || t[3] >= 30 || t[5] != 0xFFFF) ++g_outsideBackpack;
    memcpy(g_request, t, 12);
    g_onItsWay = true;
    g_images = 0;
}
// One server frame: 2 frames of delay, then a half-done state, then the result.
static void ServerRun() {
    if (!g_onItsWay) return;
    ++g_images;
    const bool failure = g_received == g_failureAt;
    if (failure && g_failure == kSilent) return;
    const int s = g_request[1], c = g_request[3];
    if (g_images == 3 + g_delay) {
        Slot a = g_bag[s], rest;
        Slot b = g_bag[c];
        g_final[0].id = 0xFFFF;
        if (*(uint8_t*)&g_request[4] == 1) {
            g_final[1].id = 0xFFFF;
            PutInto(a, g_final[1]);
            PutInto(b, g_final[0]);
        } else {
            g_final[1] = b;
            rest = a;
            PutInto(rest, g_final[1]);
            PutInto(rest, g_final[0]);
        }
        if (failure && g_failure == kLoses) g_final[1].id = 0xFFFF;
        if (failure && g_failure == kDuplicates) g_final[0] = a = g_final[1];
        g_bag[s].id = 0xFFFF;  // the source empties before the target changes
    } else if (g_images == 4 + g_delay) {
        g_bag[s] = g_final[0];
        g_bag[c] = g_final[1];
        g_onItsWay = false;
    }
}

static std::string Log() {
    std::ifstream f("mods\\logs\\pk_sort.log", std::ios::binary);
    return {std::istreambuf_iterator<char>(f), {}};
}
static size_t g_mark = 0;
static void Mark() { g_mark = Log().size(); }
static bool Says(const char* what_) { return Log().substr(g_mark).find(what_) != std::string::npos; }
static int g_failCount = 0;
static void Check(const char* name_, bool ok) {
    printf("%s %s\n", ok ? "OK   " : "FAIL ", name_);
    if (!ok) { ++g_failCount; printf("%s\n", Log().substr(g_mark).c_str()); }
}

static void Image() {
    ((void (*)(void*, void*, void*, uint32_t))(void*)g_fakeBag)(g_bagUi.data(), g_context.data(), nullptr, 0);
    ServerRun();
}
// The whole interface: with or without the backpack.
static bool g_backpackOpen = false;
static uint64_t FakeInterface(void*, void*) { if (g_backpackOpen) Image(); else ServerRun(); return 1; }
static void Interface(bool isOpen) {
    g_backpackOpen = isOpen;
    ((uint64_t (*)(void*, void*))(void*)g_fakeUi)(nullptr, nullptr);
}
static void Images(int n) { while (n-- > 0) { Image(); Sleep(1); } }
static void Key() { *g_key = 0; Images(2); *g_key = 1; Images(1); *g_key = 0; }
// Frames until the log contains "SORT: " + a verdict, or timeout.
static void WaitFor(int ms = 5000) {
    const ULONGLONG end_ = GetTickCount64() + ms;
    while (GetTickCount64() < end_) {
        Images(10);
        if (Says("SORT: SUCCESS") || Says("SORT: stopped") || Says("SORT: ITEM TOTALS") || Says("SORT: finished") || Says("nothing moved")) return;
    }
}
static std::map<uint32_t, int> Totals() {
    std::map<uint32_t, int> t;
    for (Slot s : g_bag) if (!Empty(s)) t[(uint32_t)s.id << 16 | (s.id & 0x8000 ? s.n : 0)] += s.id & 0x8000 ? 1 : s.n;
    return t;
}

static std::mt19937 g_rng(7);
static int Random(int n) { return (int)(g_rng() % (unsigned)n); }
static void FillIn() {
    for (Slot& s : g_bag) s = {0xFFFF, (uint16_t)Random(9)};
    for (int i = 0; i < 30; ++i) {
        if (Random(3) == 0) continue;
        const uint16_t picked[] = {2052, 922, 9, 1704, 316, 1620, 3108};
        const uint16_t id = picked[Random(7)];
        if (Max(id) == 1) g_bag[i] = {(uint16_t)(id | 0x8000), (uint16_t)(40000 + i)};
        else g_bag[i] = {id, (uint16_t)(1 + Random(Max(id)))};
    }
    g_bag[0] = {2052, 3};  // at least two stacks to merge: never already sorted
    g_bag[29] = {2052, 4};
    g_bag[33] = {2052, 7};                     // hotbar
    g_bag[34] = {(uint16_t)(9 | 0x8000), 77};
}

static HMODULE g_dll = nullptr;
static void Launch() {
    if (g_dll) {
        ((void (*)())GetProcAddress(g_dll, "PK_ModShutdown"))();
        FreeLibrary(g_dll);
    }
    g_onItsWay = false;
    g_failure = kNormal;
    g_failureAt = 0;
    g_received = 0;
    g_dll = LoadLibraryA("PK_Sort.dll");
    g_key = (volatile LONG*)GetProcAddress(g_dll, "PK_SortTestKey");
    ((bool (*)())GetProcAddress(g_dll, "PK_ModInit"))();
    Mark();
}
static bool Refuses(const char* reason_) {
    Mark();
    const int before = g_received;
    Key();
    return Says("nothing moved") && Says(reason_) && g_received == before;
}
static std::string Ini(const char* keyName) {
    char v[200];
    GetPrivateProfileStringA("Sort", keyName, "", v, 200, ".\\mods\\config\\pk_sort.ini");
    return v;
}


static void PrepareFakeGame() {
    Setup();
    SetupUi();
    DWORD old;
    VirtualProtect((void*)g_fakeRequest, sizeof(g_fakeRequest), PAGE_EXECUTE_READWRITE, &old);
    const uint64_t addr = (uint64_t)(uintptr_t)&FakeRequest;
    memcpy((void*)(g_fakeRequest + sizeof(g_fakeRequest) - 8), &addr, 8);
    VirtualProtect((void*)g_fakeRequest, sizeof(g_fakeRequest), old, &old);
    VirtualProtect((void*)g_fakeUi, sizeof(g_fakeUi), PAGE_EXECUTE_READWRITE, &old);
    const uint64_t interface_ = (uint64_t)(uintptr_t)&FakeInterface;
    memcpy((void*)(g_fakeUi + sizeof(g_fakeUi) - 8), &interface_, 8);
    VirtualProtect((void*)g_fakeUi, sizeof(g_fakeUi), old, &old);
}
