// Tests PK Sort without the game: builds the same layout in memory, loads
// the DLL and checks the files it writes. Exit code: 0 = everything is fine.
#include <windows.h>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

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
    0x48, 0x83, 0xC4, 0x08, 0x5B, 0xC3};  // player not zero: restores the stack and returns
__declspec(allocate(".pkfake")) extern const unsigned char g_fakeServer[] = {
    0x44, 0x89, 0x4C, 0x24, 0x20, 0x48, 0x89, 0x4C, 0x24, 0x08, 0x55, 0x53, 0x56, 0x57, 0x41, 0x55, 0x41, 0x56, 0x41,
    0x57, 0x48, 0x8D, 0x6C, 0x24, 0xA0, 0xB8, 0x60, 0x01, 0, 0, 0xE8, 32, 0, 0, 0, 0x48, 0x2B, 0xE0, 0x4C, 0x8B, 0xF9,
    0x48, 0x8B, 0xFA, 0x49, 0x8B, 0x48, 0x30, 0x41, 0x8B, 0xD9, 0x0F, 0xB7, 0x12, 0x48, 0x81, 0xC1, 0xA0, 0, 0, 0,
    0x4D, 0x8B, 0xF0, 0xCC, 0xCC, 0xCC,
    0x48, 0x83, 0xC4, 0x08, 0x41, 0x5F, 0x41, 0x5E, 0x41, 0x5D, 0x5F, 0x5E, 0x5B, 0x5D, 0x66, 0xB8, 5, 0, 0xC3};

using Mem = std::vector<uint64_t>;
constexpr size_t kSheetWords = 0x60 / 8;  // size of a fake item sheet
static uint64_t g_block[8];
static Mem g_manager(0xD0 / 8), g_states(9), g_session(25), g_state(0x200 / 8), g_client(0x62B30 / 8);
static Mem g_registry(2), g_types(4 * 0x80 / 8), g_pools(4), g_chunk1(4), g_chunk2(4), g_comp1(0xA0 / 8), g_comp2(0xA0 / 8);
static Mem g_accessor(16), g_table(2), g_entries(5000), g_boxes(5000), g_sheets(5000 * kSheetWords);

struct Slot { uint16_t id, n; };
static Slot g_chest[40], g_bag[57], g_before[57];

template <class T> static void Put(Mem& m, size_t at, T v) { memcpy((char*)m.data() + at, &v, sizeof(v)); }
template <class T> static uint64_t Ptr(T* p) { return (uint64_t)(uintptr_t)p; }

static void Sheet(int id, uint16_t maxStack, uint32_t category) {
    const size_t at = id * kSheetWords * 8;
    Put<uint32_t>(g_sheets, at + 0x04, 1000u + id);
    Put(g_sheets, at + 0x0C, maxStack);
    Put(g_sheets, at + 0x44, category);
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
    Put<uint16_t>(g_client, 0x1470, 0);

    g_registry = {Ptr(g_types.data()), 4};
    Put<uint32_t>(g_types, 2 * 0x80, 0xA0);
    Put<uint32_t>(g_types, 2 * 0x80 + 0x58, 0xA7A7A712);
    g_pools[2] = Ptr(g_chunk1.data());
    g_chunk1 = {Ptr(g_chunk2.data()), 0, Ptr(g_comp1.data()), 0};
    g_chunk2 = {0, 0, Ptr(g_comp2.data()), 0};
    Put<uint16_t>(g_chunk1, 0x1C, 1);
    Put<uint16_t>(g_chunk2, 0x1C, 1);

    Put(g_accessor, 0x10, Ptr(g_table.data()));
    g_table = {Ptr(g_entries.data()), 5000};
    for (int i = 0; i < 5000; ++i) {
        g_boxes[i] = Ptr(&g_sheets[i * kSheetWords]);
        g_entries[i] = Ptr(&g_boxes[i]);
    }
    Sheet(9, 1, 0x6933A7E6);      // a weapon
    Sheet(1704, 16, 0x20F33ED1);  // a tool
    Sheet(2052, 400, 0x831B9722);  // a block
    Sheet(50, 99, 0x12345678);    // item without a known category
    Sheet(4000, 99, 0);           // another one

    for (Slot& s : g_chest) s = {9, 1};
    for (Slot& s : g_bag) s = {0xFFFF, 0};
    g_bag[0] = {1704, 12};
    g_bag[2] = {(uint16_t)(9 | 0x8000), 321};
    g_bag[3] = {4000, 5};
    g_bag[4] = {50, 6};
    g_bag[30] = {1704, 16};                               // hotbar
    Component(g_comp1, 3, g_chest, 40, {40});             // a chest, to be ignored
    Component(g_comp2, 0, g_bag, 57, {30, 10, 0, 7, 7, 3});  // us
}

static std::string ReadAll(const char* path) {
    std::ifstream f(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(f), {}};
}
static int g_failures = 0;
static void Check(const char* name, bool ok) {
    printf("%s %s\n", ok ? "OK   " : "FAIL ", name);
    if (!ok) ++g_failures;
}
static bool Has(const std::string& s, const char* what) { return s.find(what) != std::string::npos; }

int main() {
    const char* kLog = "mods\\logs\\pk_sort.log";
    const char* kContent = "mods\\logs\\pk_sort_contents.txt";
    DeleteFileA(kLog);
    DeleteFileA(kContent);
    DeleteFileA("mods\\logs\\pk_sort_plan.txt");
    DeleteFileA("mods\\config\\pk_sort.ini");
    Setup();

    HMODULE dll = LoadLibraryA("PK_Sort.dll");
    auto init = dll ? (bool (*)())GetProcAddress(dll, "PK_ModInit") : nullptr;
    auto stop = dll ? (void (*)())GetProcAddress(dll, "PK_ModShutdown") : nullptr;
    if (!init || !stop || !init()) { printf("FAILED to load\n"); return 1; }

    Sleep(1300);
    Check("menu: nothing is written", ReadAll(kContent).empty());
    Check("menu: step noted in the log", Has(ReadAll(kLog), "Reading the backpack: not in a world."));

    memcpy(g_before, g_bag, sizeof(g_bag));
    Put(g_state, 0x90, Ptr(g_client.data()));
    Sleep(1800);
    std::string c = ReadAll(kContent);
    Check("backpack zone", Has(c, "== Backpack: 30 slot(s), 4 used =="));
    Check("hotbar zone", Has(c, "== Hotbar: 10 slot(s), 1 used =="));
    Check("quantity, stack and group", Has(c, "slot  1: 12 / 16  item #1704  [Tools]"));
    Check("empty slot", Has(c, "slot  2: empty"));
    Check("unique item counts as 1", Has(c, "slot  3: 1 / 1  item #9  [Weapons]") && Has(c, "unique item n321"));
    Check("item of unknown category", Has(c, "slot  4: 5 / 99  item #4000  [Other]"));
    Check("second item of unknown category", Has(c, "slot  5: 6 / 99") && Has(c, "[Other]"));
    Check("the chest is ignored", !Has(c, "40 slot(s)"));
    Check("the backpack was not changed", memcmp(g_before, g_bag, sizeof(g_bag)) == 0);

    const uint16_t move[6] = {7, 0, 7, 1, 1, 0xFFFF};
    ((void (*)(void*, uint32_t, const void*))(void*)g_fakeRequest)(g_block, 0, move);
    const uint16_t moved =
        ((uint16_t(*)(void*, const void*, void*, uint32_t))(void*)g_fakeServer)(g_block, move, g_block, 0);
    Check("the server's result is passed on as is", moved == 5);

    g_bag[1] = g_bag[0];
    g_bag[0] = {0xFFFF, 0};
    Sleep(1800);
    std::string log = ReadAll(kLog);
    Check("change noted", Has(log, "Backpack, slot 1: 12 / 16  item #1704") && Has(log, "Backpack, slot 2: empty  ->  12 / 16"));

    Check("request observed", Has(log, "REQUEST at ") && Has(log, "entity 7 slot 0 -> entity 7 slot 1, swap, quantity -1"));
    Check("run observed", Has(log, "SERVER at ") && Has(log, "5 item(s) moved"));

    // Dry run: torch 12, axe, 5 x unknown, 6 x unknown.
    const char* kSort = "mods\\logs\\pk_sort_plan.txt";
    std::string t = ReadAll(kSort);
    Check("dry run written", Has(t, "it moves nothing") && Has(t, "-- Weapons --\r\nslot  1: 1 x item #9"));
    Check("the hotbar is not part of the sorting", !Has(t, "16 x") && !Has(t, "slot 31"));
    memcpy(g_before, g_bag, sizeof(g_bag));
    WritePrivateProfileStringA("Sort", "Order", "Other,Weapons", ".\\mods\\config\\pk_sort.ini");
    Sleep(1100);
    t = ReadAll(kSort);
    Check("order read again from pk_sort.ini", t.find("-- Other --") < t.find("-- Weapons --") && Has(t, "-- Weapons --"));
    Check("the dry run changed nothing", memcmp(g_before, g_bag, sizeof(g_bag)) == 0);
    g_bag[9] = {1704, 17};
    Sleep(1600);
    Check("sorting refused if a stack is too large", Has(ReadAll(kSort), "SORT REFUSED. Backpack, slot 10"));

    Put<uint64_t>(g_comp2, 0x70, 5000);  // inconsistent header
    Sleep(1300);
    Check("inconsistent header rejected", Has(ReadAll(kLog), "No backpack"));

    stop();
    Check("hooks removed", g_fakeRequest[0] == 0x85 && g_fakeServer[0] == 0x44);
    Check("clean stop", Has(ReadAll(kLog), "Stopped."));
    printf(g_failures ? "%d failure(s)\n" : "All tests pass.\n", g_failures);
    return g_failures ? 1 : 0;
}
