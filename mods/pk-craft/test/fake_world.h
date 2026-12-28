// Fake world shared by the tests: player, chests, entities, recipe.
#pragma once
#include "fake_game.h"

static Mem g_typesC(3 * 0x80 / 8), g_poolsC(3), g_invBlock(4), g_playerBlock(4), g_inv(6 * 0xA0 / 8), g_playerCount(2 * 0x40 / 8);
static Mem g_entities(20 * 0x68 / 8), g_itemSheets(20 * 0x100 / 8), g_list(2);
static const char kTypeNames[] = "ClientInventoryComponent";
static Slot g_c1[8], g_c2[8], g_c3[8], g_self[57];
static Mem g_types2(2 * 0x80 / 8), g_stationList(4);
static const char kStationName[] = "ClientCraftingComponent";

// Fake crafting menu: same start as the real one, then an immediate return.
// The "E8" call jumps to a small piece of code that restores the stack.
__declspec(allocate(".pkfake")) extern const unsigned char g_fakeMenu[] = {
    0x40, 0x55, 0x48, 0x8D, 0xAC, 0x24, 0x10, 0xFC, 0xFF, 0xFF, 0xB8, 0xF0, 0x04, 0, 0, 0xE8, 32, 0, 0, 0, 0x48, 0x2B,
    0xE0, 0x48, 0x8B, 0x81, 0, 0x03, 0, 0, 0x0F, 0x57, 0xC0, 0x48, 0x89, 0x9C, 0x24, 0x10, 0x05, 0, 0, 0x48, 0x8B, 0xDA,
    0x48, 0x89, 0xB4, 0x24, 0xE8, 0x04, 0, 0,
    0x48, 0x83, 0xC4, 0x08, 0x5D, 0xC3};
static Mem g_ctx(0x1100 / 8), g_data(4 * 0x71E0 / 8), g_menu(0xA500 / 8), g_regAccess(1), g_reg(2), g_regTab(3);
static Mem g_slotBoxes(3), g_recipe(0x50 / 8);
struct StackOf { uint32_t e; uint16_t n, x; };
static StackOf g_stacks[2], g_present[1];
static void Draw(int n) {
    while (n-- > 0) { ((void (*)(void*, void*, char))(void*)g_fakeMenu)(g_ctx.data(), g_menu.data(), 0); Sleep(20); }
}
static std::string Recipe() { std::ifstream f("mods\\logs\\pk_craft_recipe.txt", std::ios::binary); return {std::istreambuf_iterator<char>(f), {}}; }
static bool Rec(const std::string& what) { Draw(5); return Recipe().find(what) != std::string::npos; }

static std::string FileText(const char* name_) {
    std::ifstream f(name_, std::ios::binary);
    return {std::istreambuf_iterator<char>(f), {}};
}
static const char* kLog = "mods\\logs\\pk_craft.log";
static const char* kTxt = "mods\\logs\\pk_craft_contents.txt";
static size_t g_start = 0;

template <class F> static void Check(const char* name_, F ok) {
    bool r = false;
    for (int i = 0; i < (g_failCount ? 15 : 80) && !(r = ok()); ++i) Sleep(50);
    printf("%s %s\n", r ? "OK   " : "FAIL ", name_);
    if (!r && ++g_failCount == 1) printf("--- log\n%s\n--- txt\n%s\n", FileText(kLog).substr(g_start).c_str(), FileText(kTxt).c_str());
}
static bool Log(const char* what) { return FileText(kLog).find(what, g_start) != std::string::npos; }
static bool Txt(const char* what) { return FileText(kTxt).find(what) != std::string::npos; }

static void Inventory(int i, uint16_t entity_, Slot* slots_, std::vector<uint8_t> zones) {
    const size_t at = i * 0xA0;
    Put(g_inv, at + 8, entity_);
    Put<uint8_t>(g_inv, at + 10, entity_ == 0xFFFF ? 0 : 1);
    Put(g_inv, at + 0x68, Ptr(slots_));
    uint64_t n = 0;
    for (size_t z = 0; z < zones.size(); ++z) { Put(g_inv, at + 0x78 + z, zones[z]); n += zones[z]; }
    Put(g_inv, at + 0x70, n);
}
static void Entity(uint16_t e, uint32_t model, float x, float y, float z) {
    Put(g_entities, e * 0x68, model);
    Put(g_entities, e * 0x68 + 0x48, Ptr((char*)g_itemSheets.data() + e * 0x100));
    Put(g_entities, e * 0x68 + 0x50, Ptr(g_list.data()));
    Put<uint64_t>(g_entities, e * 0x68 + 0x58, 1);
    Put(g_itemSheets, e * 0x100 + 0xB0, x);
    Put(g_itemSheets, e * 0x100 + 0xB4, y);
    Put(g_itemSheets, e * 0x100 + 0xB8, z);
}

// Fake game functions: same start as the real ones, then a jump to the
// C++ functions below (or an immediate return for the interface).
#define JUMP_TO 0xFF, 0x25, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0
__declspec(allocate(".pkfake")) extern const unsigned char g_fakeGameInterface[] = {
    0x40, 0x55, 0x53, 0x41, 0x55, 0x48, 0x8D, 0x6C, 0x24, 0xB0, 0xB8, 0x50, 0x01, 0, 0, 0xE8, 25, 0, 0, 0, 0x48, 0x2B,
    0xE0, 0x48, 0x8B, 0x05, 0, 0, 0, 0, 0x48, 0x33, 0xC4, 0x48, 0x89, 0x45, 0x10, 0x48, 0x89, 0xB4, 0x24, 0x78, 0x01, 0, 0,
    0x48, 0x83, 0xC4, 0x08, 0x41, 0x5D, 0x5B, 0x5D, 0xC3};
__declspec(allocate(".pkfake")) extern const unsigned char g_fakeEvent[] = {
    0x40, 0x55, 0x53, 0x56, 0x57, 0x41, 0x56, 0x48, 0x8D, 0xAC, 0x24, 0x60, 0xFF, 0xFF, 0xFF, 0xB8, 0xA0, 0x01, 0, 0,
    0xE8, 37, 0, 0, 0, 0x48, 0x2B, 0xE0, 0x48, 0x8B, 0x05, 0, 0, 0, 0, 0x48, 0x33, 0xC4, 0x48, 0x89, 0x85, 0x90, 0, 0, 0,
    0x33, 0xFF, 0x44, 0x89, 0x44, 0x24, 0x40, 0x49, 0x8B, 0xF1, 0x8B, 0xDA, 0x4C, 0x8B, 0xF1, 0x85, 0xD2,
    0x48, 0x83, 0xC4, 0x08, 0x41, 0x5E, 0x5F, 0x5E, 0x5B, 0x5D, JUMP_TO};
__declspec(allocate(".pkfake")) extern const unsigned char g_fakeIngredients[] = {
    0x48, 0x89, 0x5C, 0x24, 0x10, 0x48, 0x89, 0x6C, 0x24, 0x18, 0x48, 0x89, 0x74, 0x24, 0x20, 0x57, 0xB8, 0x20, 0, 0, 0,
    0xE8, 33, 0, 0, 0, 0x48, 0x2B, 0xE0, 0x8B, 0x81, 0xC0, 0x0F, 0, 0, 0x48, 0x8B, 0xF2, 0x48, 0x8B, 0xE9, 0x85, 0xC0,
    0x0F, 0x84, 0, 0, 0, 0, 0x83, 0xE0, 0x03, 0x4C, 0x69, 0xC0, 0xE0, 0x71, 0, 0,
    0x48, 0x83, 0xC4, 0x08, 0x5F, JUMP_TO};
__declspec(allocate(".pkfake")) extern const unsigned char g_fakeDetails[] = {
    0x40, 0x56, 0x57, 0x41, 0x55, 0x41, 0x56, 0xB8, 0x48, 0, 0, 0, 0xE8, 22, 0, 0, 0, 0x48, 0x2B, 0xE0, 0x4C, 0x8B, 0xF2,
    0x41, 0x0F, 0xB7, 0xF8, 0x48, 0x8B, 0xF1, 0x44, 0x8D, 0x40, 0x08, 0x49, 0x8B, 0xCE, 0x33, 0xD2,
    0x48, 0x83, 0xC4, 0x08, 0x41, 0x5E, 0x41, 0x5D, 0x5F, 0x5E, JUMP_TO};
template <size_t N> static void Connect(const unsigned char (&code)[N], const void* function_) {
    DWORD old;
    VirtualProtect((void*)code, N, PAGE_EXECUTE_READWRITE, &old);
    memcpy((void*)(code + N - 8), &function_, 8);
    VirtualProtect((void*)code, N, old, &old);
}

static void CreateWorld() {
    CreateDirectoryA("mods", nullptr);
    CreateDirectoryA("mods\\logs", nullptr);
    CreateDirectoryA("mods\\config", nullptr);
    DeleteFileA("mods\\logs\\pk_craft_recipe.txt");
    // File without [Names]: the mod must add the section.
    { std::ofstream f("mods\\config\\pk_craft.ini", std::ios::binary); f << "[Craft]\r\nEnabled=1\r\nDistance=30\r\nIgnore=\r\n"; }
    DeleteFileA(kTxt);
    g_start = FileText(kLog).size();
    Setup();
    Put(g_state, 0x90, Ptr(g_client.data()));  // in a world

    // Types: 0 other, 1 inventory, 2 player.
    g_registry = {Ptr(g_typesC.data()), 3};
    Put<uint32_t>(g_typesC, 0x80, 0xA0);
    Put<uint32_t>(g_typesC, 0x80 + 0x58, 0xA7A7A712);
    Put(g_typesC, 0x80 + 0x70, Ptr(kTypeNames));
    Put<uint32_t>(g_typesC, 0x100, 0x40);
    Put<uint32_t>(g_typesC, 0x100 + 0x58, 0x68C0A374);
    g_list = {0, Ptr((char*)g_typesC.data() + 0x80)};
    Put(g_client, 0x4CDF0, Ptr(g_poolsC.data()));
    g_poolsC[1] = Ptr(g_invBlock.data());
    g_poolsC[2] = Ptr(g_playerBlock.data());
    g_invBlock = {0, 0, Ptr(g_inv.data()), 0};
    g_playerBlock = {0, 0, Ptr(g_playerCount.data()), 0};
    Put<uint16_t>(g_invBlock, 0x1C, 6);
    Put<uint16_t>(g_playerBlock, 0x1C, 2);
    Put<uint16_t>(g_client, 0x1470, 5);
    Put<uint16_t>(g_playerCount, 8, 5);
    Put<uint8_t>(g_playerCount, 10, 1);
    Put<float>(g_playerCount, 0x20, 100); Put<float>(g_playerCount, 0x24, 50); Put<float>(g_playerCount, 0x28, 100);
    Put<uint16_t>(g_playerCount, 0x40 + 8, 0xFFFF);
    Put(g_client, 0x4CE68, Ptr(g_entities.data()));
    Put<uint64_t>(g_client, 0x4CE70, 20);

    for (Slot* t : {g_c1, g_c2, g_c3}) for (int i = 0; i < 8; ++i) t[i] = {0xFFFF, 0};
    for (Slot& s : g_self) s = {0xFFFF, 0};
    g_c1[2] = {9, 7};
    g_c2[0] = {(uint16_t)(9 | 0x8000), 77};
    g_c3[0] = {9, 3};
    Inventory(0, 5, g_self, {30, 10, 0, 7, 7, 3});
    Inventory(1, 7, g_c1, {8});
    Inventory(2, 8, g_c2, {8});
    Inventory(3, 9, g_c3, {8});
    Inventory(4, 10, nullptr, {8});  // contents never received
    Inventory(5, 0xFFFF, g_c1, {8});
    Entity(7, 0xAAAA0001, 103, 50, 104);   // 5 blocks
    Entity(8, 0xBBBB0002, 100, 50, 80);    // 20 blocks to the south
    Entity(9, 0xAAAA0001, 200, 50, 100);   // 100 blocks
    Entity(10, 0xCCCC0003, 101, 51, 100);

    // Entity 10 is a station: its contents must never be used.
    Put(g_types2, 0x70, Ptr(kStationName));
    g_stationList = {0, Ptr((char*)g_typesC.data() + 0x80), 0, Ptr(g_types2.data())};
    Entity(11, 0xDDDD0004, 101, 50, 100);
    Put(g_entities, 11 * 0x68 + 0x50, Ptr(g_stationList.data()));
    Put<uint64_t>(g_entities, 11 * 0x68 + 0x58, 2);
    static Slot station[8];
    for (Slot& s : station) s = {9, 99};
    Inventory(5, 11, station, {8});

    // Recipe n2: 10 x item 9 and 4 x item 316, with one item 922 to carry.
    g_stacks[0] = {FindItemByNumber(9)->hash, 10, 0};
    g_stacks[1] = {FindItemByNumber(316)->hash, 4, 0};
    g_present[0] = {FindItemByNumber(922)->hash, 1, 0};
    Put<uint32_t>(g_recipe, 0, FindItemByNumber(2052)->hash);
    Put<uint16_t>(g_recipe, 4, 3);
    Put(g_recipe, 0x18, Ptr(g_stacks));
    Put<uint32_t>(g_recipe, 0x20, 2);
    Put(g_recipe, 0x28, Ptr(g_present));
    Put<uint32_t>(g_recipe, 0x30, 1);
    g_slotBoxes[2] = Ptr(g_recipe.data());
    g_regTab[2] = Ptr(&g_slotBoxes[2]);
    g_reg = {Ptr(g_regTab.data()), 3};
    g_regAccess[0] = Ptr(g_reg.data());
    Put(g_ctx, 0xFB8, Ptr(g_data.data()));
    Put<uint32_t>(g_ctx, 0xFC0, 9);  // slot 1 of the array
    Put(g_data, 0x71E0 + 0x240, Ptr(g_regAccess.data()));
    Put<int32_t>(g_menu, 0x1B8, 3);
    Put<uint64_t>(g_menu, 0xA1C0, 1);
    Put<uint16_t>(g_menu, 0xA2B0 + 6, 2);
    Put<uint16_t>(g_menu, 0xA430 + 0x40, 2);
    Put<uint8_t>(g_menu, 0xA430 + 0x4C, 1);
    g_self[31] = {9, 2};      // hotbar: counted
    g_self[41] = {9, 50};     // equipment: not counted
    g_self[3] = {922, 1};
    g_c2[6] = {9, 40};
}
