// Crafting from chests, without the game: fake menu, fake button and fake
// server, which answers late, stays silent, refuses, loses or duplicates an item.
// Several parts, run at the same time: "normal", "undo", "failures"...
#include <functional>

#include "fake_world.h"

static uint16_t kSand = 0, kWheat = 0;
constexpr uint32_t kRecipe = 0xCAFE0001;
static Mem g_uiPlayers(4 * 0x50 / 8);
static uint16_t g_quantities[3166];
static Slot* g_stationResult = nullptr;

enum Mode { Ok, Loses, Silent, Double, PickedUp };
static Mode g_mode = Ok;
static std::function<void()> g_beforeServer;  // what the other player does, right before the server runs
static int g_timeout = 4;                       // frames between a request and its answer
static int g_failAt = 1;            // number of the transfer that goes wrong
static bool g_refuses = false;        // the server refuses to craft
static bool g_menuOpen = true, g_images_ = true;
static int g_sent = 0, g_overwritten = 0, g_countdown = 0;
static uint16_t g_t[6];
static int g_clicks = 0, g_craftRequests = 0, g_craftDelay = 0, g_crafted = 0, g_withoutEnough = 0;
static volatile LONG* g_press = nullptr;

static int InBackpack(uint16_t id) {
    int n = 0;
    for (int i = 0; i < 40; ++i) if (g_self[i].id == id) n += g_self[i].n;
    return n;
}
static void Request(void* ui, uint32_t player, const uint16_t* t) {
    ++g_sent;
    if (g_countdown) ++g_overwritten;  // the real game would lose the previous request
    if (ui != g_uiGame.data() || player != 9) ++g_failCount;
    memcpy(g_t, t, 12);
    g_countdown = g_mode == Silent && g_sent == g_failAt ? 0 : g_timeout;  // silent: the request is lost
}
struct Data { const uint8_t* p; uint64_t size_; };
static void Event(void* ui, uint32_t player, uint32_t type, const Data* d) {
    if (type != 0x1085BB70) return;
    ++g_craftRequests;
    if (ui != g_uiGame.data() || player != 9 || d->size_ != 8 || *(uint16_t*)d->p != 77 || *(uint32_t*)(d->p + 4) != kRecipe) ++g_failCount;
    g_craftDelay = g_timeout - 1;
}
static uint64_t Ingredients(void*, void* recipe) {
    const char* r = (const char*)recipe;
    const StackOf* p = *(const StackOf**)(r + 0x18);
    for (uint32_t i = 0; i < *(const uint32_t*)(r + 0x20); ++i)
        if (InBackpack(i ? kWheat : kSand) < p[i].n) return 0xAB00;  // only the low byte counts
    return 0xAB01;
}
static void Details(void* ctx, void* details, uint32_t number_) {
    uint16_t* n = (uint16_t*)((char*)details + 0x40);
    memset(details, 0, 0x50);
    if ((number_ & 0xFFFF) == 0xFFFF) return;
    n[0] = (uint16_t)InBackpack(kSand);
    n[1] = (uint16_t)InBackpack(kWheat);
    ((uint8_t*)details)[0x4C] = 1;
    ((uint8_t*)details)[0x4E] = (uint8_t)((uint64_t (*)(void*, void*))(void*)g_fakeIngredients)(ctx, g_recipe.data());
}
static uint8_t* MenuDetails() { return (uint8_t*)g_menu.data() + 0xA430; }
static bool Grayed() { return MenuDetails()[0x4E] == 0; }
static uint16_t Displayed(int i) { return ((uint16_t*)(MenuDetails() + 0x40))[i]; }

static Slot* Inventory_(uint16_t e) { return e == 5 ? g_self : e == 7 ? g_c1 : e == 8 ? g_c2 : g_c3; }
static void Remove(uint16_t id, int n) {
    for (int i = 0; i < 40 && n > 0; ++i)
        if (g_self[i].id == id) {
            const int k = std::min<int>(n, g_self[i].n);
            g_self[i].n -= (uint16_t)k;
            if (!g_self[i].n) g_self[i].id = 0xFFFF;
            n -= k;
        }
}
// Same rule as FUN_1401fc840, flaw included: if the stack has less than the requested
// quantity, what was left is removed and arrives nowhere.
static int g_lostItems = 0;
static void RunServer() {
    const Mode mode = g_sent == g_failAt ? g_mode : Ok;
    static Slot main_;  // item on its way
    if (g_countdown) {
        Slot& s = Inventory_(g_t[0])[g_t[1]];
        Slot& c = Inventory_(g_t[2])[g_t[3]];
        --g_countdown;
        if (g_countdown == 2 && mode == PickedUp) {  // a finished item goes from the station to the backpack
            g_self[20] = g_stationResult[0];
            g_stationResult[0] = {0xFFFF, 0};
        }
        if (g_countdown == 1) {  // the source first
            if (g_beforeServer) { auto f = g_beforeServer; g_beforeServer = nullptr; f(); }
            main_ = {0xFFFF, 0};
            if (s.id != 0xFFFF) {
                const int wants = g_t[5] == 0xFFFF ? s.n : g_t[5], takes_ = std::min<int>(wants, s.n);
                main_ = {s.id, (uint16_t)takes_};
                if (mode != Double && (s.n -= (uint16_t)takes_) == 0) s.id = 0xFFFF;
                if (takes_ < wants) { g_lostItems += takes_; main_ = {0xFFFF, 0}; }
            }
        }
        if (g_countdown == 0 && mode != Loses && main_.id != 0xFFFF) {
            if (c.id != 0xFFFF && c.id != main_.id) {  // slot taken by something else: back to the source
                if (s.id == 0xFFFF) s = {main_.id, 0};
                s.n += main_.n;
            } else {
                if (c.id == 0xFFFF) c = {main_.id, 0};
                c.n += main_.n;
            }
        }
    }
    if (g_craftDelay && --g_craftDelay == 0) {
        const bool enough = (Ingredients(nullptr, g_recipe.data()) & 0xFF) && InBackpack(922) >= 1;
        if (!enough) ++g_withoutEnough;
        if (enough && !g_refuses) {
            Remove(kSand, g_stacks[0].n);
            Remove(kWheat, g_stacks[1].n);
            ++g_crafted;
        }
    }
}
// One frame of the game. The button sends nothing if the recipe is grayed out.
static bool g_doClick = false;
static void GameFrame() {
    memset(g_quantities, 0, sizeof(g_quantities));
    for (int i = 0; i < 40; ++i) if (g_self[i].id != 0xFFFF) g_quantities[g_self[i].id & 0x7FFF] += g_self[i].n;
    if (g_images_) {
        if (g_menuOpen) {
            ((void (*)(void*, void*, uint32_t))(void*)g_fakeDetails)(g_ctx.data(), MenuDetails(), 2);
            ((void (*)(void*, void*, char))(void*)g_fakeMenu)(g_ctx.data(), g_menu.data(), 0);
            if (g_doClick && !Grayed()) {
                alignas(8) uint8_t request[8] = {77, 0};
                memcpy(request + 4, &kRecipe, 4);
                const Data d = {request, 8};
                ++g_clicks;
                ((void (*)(void*, uint32_t, uint32_t, const Data*))(void*)g_fakeEvent)(g_uiGame.data(), 9, 0x1085BB70, &d);
            }
        }
        g_doClick = false;
        ((void (*)(void*))(void*)g_fakeGameInterface)(g_ctx.data());
    }
    RunServer();
    Sleep(5);
}
static void RunImages(int n) { while (n-- > 0) GameFrame(); }

static const char* kRes = "mods\\logs\\pk_craft_result.txt";
static std::string ResultText() { return FileText(kRes); }
static bool Says2(const std::string& what) { return ResultText().find(what) != std::string::npos; }
static bool Enabled() { return GetPrivateProfileIntA("Craft", "Enabled", 9, ".\\mods\\config\\pk_craft.ini") == 1; }
static void WaitForResult(int ms = 20000) {
    for (ULONGLONG t = GetTickCount64(); GetTickCount64() - t < (ULONGLONG)ms && ResultText().empty();) GameFrame();
}
static void WaitForMenu(bool grayed) {  // the mod reads the chests again twice per second
    for (int i = 0; i < 400; ++i) { GameFrame(); if (i > 5 && Grayed() == grayed) return; }
}
static void PressKey() {
    DeleteFileA(kRes);
    RunImages(4);
    *g_press = 1;
    RunImages(3);
    *g_press = 0;
    WaitForResult();
}
static void ClickAt() {
    DeleteFileA(kRes);
    g_doClick = true;
    GameFrame();
    WaitForResult();
}
static void Zeros() { g_sent = g_overwritten = g_clicks = g_craftRequests = g_crafted = g_withoutEnough = 0; g_mode = Ok; g_failAt = 1; g_refuses = false; }

static HMODULE g_mod = nullptr;
static void Restart() {
    if (g_mod) { ((void (*)())GetProcAddress(g_mod, "PK_ModShutdown"))(); FreeLibrary(g_mod); }
    g_countdown = g_craftDelay = 0;
    Zeros();
    g_start = FileText(kLog).size();
    g_mod = LoadLibraryA("PK_Craft.dll");
    g_press = (volatile LONG*)GetProcAddress(g_mod, "PK_CraftTestKey");
    ((bool (*)())GetProcAddress(g_mod, "PK_ModInit"))();
}
// Recipe: 10 sand and 4 wheat, 1 potion to carry. 8 sand and 4 wheat are missing.
static void StashAll() {
    for (Slot& s : g_self) s = {0xFFFF, 0};
    for (Slot* t : {g_c1, g_c2, g_c3}) for (int i = 0; i < 8; ++i) t[i] = {0xFFFF, 0};
    g_self[0] = {2052, 3};
    g_self[2] = {922, 1};
    g_self[31] = {kSand, 2};  // hotbar
    g_c1[5] = {kSand, 5};    // the nearest one: not enough
    g_c2[1] = {kSand, 9};
    g_c2[6] = {kWheat, 4};      // emptied stack
    g_c3[0] = {kWheat, 50};     // too far
    Zeros();
}
static bool LikeAtStart() {
    return g_c1[5].id == kSand && g_c1[5].n == 5 && g_c2[1].n == 9 && g_c2[6].id == kWheat && g_c2[6].n == 4 &&
           InBackpack(kSand) == 2 && InBackpack(kWheat) == 0;
}
static void Verification(const char* name_, bool ok) {
    printf("%s %s\n", ok && !g_overwritten ? "OK   " : "FAIL ", name_);
    if ((!ok || g_overwritten) && ++g_failCount == 1)
        printf("--- sent %d, clicks %d, crafted %d, overwritten %d\n%s\n%s\n", g_sent, g_clicks, g_crafted, g_overwritten,
               ResultText().c_str(), FileText(kLog).substr(g_start).c_str());
}
static bool NothingLeaves(const char* what) { PressKey(); return Says2("NOTHING MOVED") && Says2(what) && g_sent == 0; }

static void Normal() {
    StashAll();
    Restart();
    GameFrame();
    Verification("at first, the menu is the game's own", Grayed() && Displayed(0) == 2);
    WaitForMenu(false);
    Verification("the menu counts backpack + nearby chests, recipe no longer gray", !Grayed() && Displayed(0) == 2 + 5 + 9 && Displayed(1) == 4);
    ClickAt();
    Verification("click: transfers, check, then craft",
             Says2("SUCCESS: crafting of") && g_sent == 3 && g_craftRequests == 1 && g_crafted == 1 && !g_withoutEnough &&
             InBackpack(kSand) == 0 && InBackpack(kWheat) == 0 && g_c2[1].n == 6 && g_c3[0].n == 50 && g_self[2].n == 1);
    WaitForMenu(true);
    Verification("not enough anymore, even with the chests: gray again", Grayed());

    StashAll();
    g_self[4] = {kSand, 20};
    g_self[5] = {kWheat, 9};
    WaitForMenu(false);
    RunImages(120);
    DeleteFileA(kRes);
    g_doClick = true;
    RunImages(40);
    Verification("everything in the backpack: the game crafts alone, without the mod", g_crafted == 1 && g_sent == 0 && ResultText().empty());

    StashAll();
    g_c1[5].n = 60;
    g_c2[6].n = 60;
    RunImages(150);
    for (int i = 0; i < 3; ++i) { g_doClick = true; RunImages(3); }
    for (int i = 0; i < 1500 && g_crafted < 3; ++i) GameFrame();
    Verification("three quick clicks: three crafts, one at a time", g_clicks == 3 && g_crafted == 3 && !g_withoutEnough &&
             InBackpack(kSand) == 0 && InBackpack(kWheat) == 0 && g_c1[5].n + g_c2[1].n == 69 - 28 && g_c2[6].n == 48);

    StashAll();
    Put<uint8_t>(g_recipe, 0xE, 1);
    RunImages(150);
    Verification("station upgrade: menu unchanged", Grayed() && Displayed(0) == 2);
    Put<uint8_t>(g_recipe, 0xE, 0);

    PressKey();
    Verification("the key still works, nearest chest first", Says2("SUCCESS: everything is in the backpack") && g_sent == 3 &&
             g_c1[5].id == 0xFFFF && g_c2[1].n == 6 && g_c2[6].id == 0xFFFF && g_self[1].n == 8 && g_self[3].n == 4 && !g_craftRequests);
    g_sent = 0;
    Verification("second press: everything is already there", NothingLeaves("everything is already in the backpack"));

    WritePrivateProfileStringA("Craft", "Automatic", "0", ".\\mods\\config\\pk_craft.ini");
    StashAll();
    RunImages(250);
    Verification("Automatic=0: menu unchanged", Grayed() && Displayed(0) == 2);
    PressKey();
    Verification("but the key still works", Says2("SUCCESS"));
    WritePrivateProfileStringA("Craft", "Automatic", "1", ".\\mods\\config\\pk_craft.ini");
}

static void Refusal_() {
    StashAll();
    Restart();
    WaitForMenu(false);
    g_refuses = true;
    ClickAt();
    Verification("craft refused by the game: everything goes back to the chests",
             Says2("CANCELED") && Says2("Everything is back") && LikeAtStart() && g_sent == 6 && Enabled());
    g_refuses = false;
    WaitForMenu(false);
    g_sent = 0;
    ClickAt();
    Verification("and it can be done again afterwards", Says2("SUCCESS: crafting") && g_crafted == 1);

    StashAll();
    for (int i = 0; i < 29; ++i) if (g_self[i].id == 0xFFFF) g_self[i] = {2052, 3};
    WaitForMenu(false);
    RunImages(120);
    ClickAt();
    Verification("backpack full: nothing moves", Says2("BACKPACK FULL") && g_sent == 0 && g_craftRequests == 0);

    StashAll();
    WaitForMenu(false);
    RunImages(120);
    g_c2[6].n = 1;  // taken elsewhere between the display and the click
    ClickAt();
    Verification("chest emptied in the meantime: nothing moves", Says2("still missing") && g_sent == 0 && g_craftRequests == 0);

    StashAll();
    Put<uint32_t>(g_hud, 0, 1);
    Verification("creative mode: nothing is sent", NothingLeaves("creative"));
    Put<uint32_t>(g_hud, 0, 0);
    g_uiTable[8] = Ptr(g_fakeServer);
    Verification("unknown function: nothing is sent", NothingLeaves("not recognized"));
    g_uiTable[8] = Ptr(g_fakeRequest);
    DeleteFileA(kRes);
    g_menuOpen = false;
    RunImages(100);
    *g_press = 1; RunImages(5); *g_press = 0; RunImages(100);
    Verification("key without the menu open: ignored", ResultText().empty() && g_sent == 0);
    g_menuOpen = true;
}

static void Failures() {
    StashAll();
    Restart();
    WaitForMenu(false);
    g_mode = PickedUp;
    g_failAt = 2;
    g_stationResult[0] = {2052, 1};
    RunImages(120);
    ClickAt();
    Verification("finished item picked up midway: not a mismatch, everything goes back",
             Says2("CANCELED") && Says2("picked up") && Enabled() && !g_craftRequests && g_c1[5].n == 5 && InBackpack(kSand) + g_c2[1].n == 11);

    StashAll();
    Restart();
    WaitForMenu(false);
    g_mode = Silent;
    g_failAt = 2;
    ClickAt();
    Verification("game silent on the 2nd transfer: the 1st is put back", Says2("CANCELED") && LikeAtStart() && Enabled() && !g_craftRequests);
    g_sent = 0;
    Verification("then disabled until restart", NothingLeaves("restart the game"));

    StashAll();
    Restart();
    WaitForMenu(false);
    g_mode = Loses;
    g_failAt = 2;
    ClickAt();
    Verification("lost item: mismatch, immediate stop, nothing crafted", Says2("DO NOT MATCH") && g_sent == 2 && !g_craftRequests && !Enabled() && Log("total item #"));
    RunImages(150);
    Verification("menu back to the game's own", Grayed() && Displayed(0) == InBackpack(kSand));
    Restart();
    Verification("still disabled after a restart", NothingLeaves("Enabled=0") && Grayed());
    WritePrivateProfileStringA("Craft", "Enabled", "1", ".\\mods\\config\\pk_craft.ini");
    StashAll();
    Restart();
    WaitForMenu(false);
    g_mode = Double;
    ClickAt();
    Verification("duplicated item: mismatch, mod disabled", Says2("DO NOT MATCH") && g_sent == 1 && !g_craftRequests && !Enabled());
}

// With two players. "guest": the same in another player's world, with network delay.
static Slot g_they[57];
static int TotalSand() {
    int n = InBackpack(kSand) + g_lostItems * 0;
    for (Slot* t : {g_c1, g_c2, g_c3}) for (int i = 0; i < 8; ++i) if (t[i].id == kSand) n += t[i].n;
    for (Slot& x : g_they) if (x.id == kSand) n += x.n;
    return n;
}
static void TheyDoNothing() { for (Slot& x : g_they) x = {0xFFFF, 0}; g_they[0] = {kSand, 99}; g_they[1] = {kWheat, 99}; }
static bool Ready() { WaitForMenu(false); RunImages(100); return !Grayed(); }
static void Coop(bool guest) {
    Put<uint8_t>(g_uiPlayers, 2 * 0x50 + 0x47, 1);
    if (guest) { Put<int32_t>(g_session, 0x6C, 1); g_timeout = 40; }
    TheyDoNothing();
    Inventory(4, 12, g_they, {30, 10, 1, 7, 7, 2});
    Entity(12, 0xEEEE0006, 101, 50, 100);  // right next to us
    Put<uint16_t>(g_playerCount, 0x40 + 8, 12);
    Put<uint8_t>(g_playerCount, 0x40 + 10, 1);
    StashAll();
    Restart();
    Verification("the menu counts the chests, not the other player's backpack", Ready() && Displayed(0) == 16 && Displayed(1) == 4);
    const int total = TotalSand();
    ClickAt();
    Verification("crafting works with two players, surplus returned", Says2("SUCCESS: crafting") && g_crafted == 1 && Enabled() &&
             g_c1[5].id == 0xFFFF && g_c2[1].n == 6 && g_c2[6].id == 0xFFFF && TotalSand() == total - 10);
    Verification("the other player's backpack did not change", g_they[0].n == 99 && g_they[1].n == 99);

    // They are not in the player list (yet): their slots give them away.
    Put<uint16_t>(g_playerCount, 0x40 + 8, 0xFFFF);
    StashAll();
    RunImages(120);
    Verification("also recognized by the shape of their inventory", Displayed(0) == 16);
    Put<uint16_t>(g_playerCount, 0x40 + 8, 12);

    // They take from the stack right before us: this is where the game loses items.
    StashAll();
    Ready();
    g_c2[1].n = 20;
    const int before = TotalSand();
    g_lostItems = 0;
    g_beforeServer = [] { g_c1[5].n = 2; g_they[5] = {kSand, 3}; };
    ClickAt();
    Verification("they take part of the stack before us: nothing lost, we complete it elsewhere",
             Says2("SUCCESS: crafting") && !g_lostItems && TotalSand() == before - 10 && g_they[5].n == 3 && Enabled());

    TheyDoNothing();
    StashAll();
    Ready();
    g_c2[1].n = 20;
    g_beforeServer = [] { g_they[5] = g_c1[5]; g_c1[5] = {0xFFFF, 0}; };
    ClickAt();
    Verification("they take the whole stack before us: we compute again", Says2("SUCCESS: crafting") && !g_lostItems && g_they[5].n == 5 && Enabled());

    TheyDoNothing();
    StashAll();
    Ready();
    g_beforeServer = [] { g_they[6] = g_c2[6]; g_c2[6] = {0xFFFF, 0}; };  // all the wheat
    ClickAt();
    Verification("they take the last ingredient: we return what we had taken", Says2("CANCELED") && Says2("Everything is back") && !g_craftRequests &&
             g_c1[5].n == 5 && g_c2[1].n == 9 && InBackpack(kSand) == 2 && !g_lostItems && Enabled());

    TheyDoNothing();
    StashAll();
    Ready();
    g_beforeServer = [] { g_c2[3] = {2052, 7}; g_c1[0] = {2052, 1}; };
    ClickAt();
    Verification("they store something else in the chests: not a mismatch", Says2("SUCCESS: crafting") && Enabled() && g_c2[3].n == 7);

    StashAll();
    Ready();
    g_refuses = true;
    ClickAt();
    Verification("craft refused: everything goes back", Says2("CANCELED") && Says2("Everything is back") && LikeAtStart() && Enabled());
    g_refuses = false;

    if (guest) return;
    StashAll();
    Ready();
    for (int i = 0; i < 28; ++i) if (g_self[i].id == 0xFFFF) g_self[i] = {2052, 3};
    RunImages(40);
    ClickAt();
    Verification("no room for all the stacks: nothing moves", Says2("BACKPACK FULL") && g_sent == 0);
    StashAll();
    Ready();
    g_mode = Double;
    ClickAt();
    Verification("duplicated item: mismatch, mod disabled", Says2("DO NOT MATCH") && g_sent == 1 && !g_craftRequests && !Enabled());
    WritePrivateProfileStringA("Craft", "Enabled", "1", ".\\mods\\config\\pk_craft.ini");

    // Split screen: the interface being drawn belongs to the 2nd player of this PC.
    StashAll();
    Restart();
    Put<uint32_t>(g_state, 0x78, 4);
    Put<uint32_t>(g_state, 0xA0, 9);
    RunImages(150);
    Verification("split screen: the 2nd player's menu stays the game's own", Grayed() && Displayed(0) == 2);
    Put<uint32_t>(g_state, 0x78, 9);
    Put<uint32_t>(g_state, 0xA0, 4);
    Ready();
    ClickAt();
    Verification("split screen: the 1st player crafts with the chests", Says2("SUCCESS: crafting") && g_crafted == 1);
}

// Someone else's world: things that may not exist in the author's own.
static bool Succeeds() { WaitForMenu(false); RunImages(120); ClickAt(); return Says2("SUCCESS: crafting") && g_crafted == 1 && Enabled(); }
static void Elsewhere() {
    DeleteFileA("mods\\config\\pk_craft.ini");
    StashAll();
    Restart();
    Verification("first launch, without a settings file", Succeeds() && GetPrivateProfileIntA("Craft", "Distance", 0, ".\\mods\\config\\pk_craft.ini") == 30);

    StashAll();
    Inventory(4, 10, nullptr, {8});
    Verification("a storage that cannot be read does not block the others", Succeeds());
    static Slot empty_[1];
    Inventory(4, 10, empty_, {0});
    StashAll();
    Verification("neither does a storage without any slot", Succeeds());
    Inventory(4, 0xFFFF, nullptr, {8});

    // During the transfers, the island lives on: a distant chest changes, then disappears.
    StashAll();
    WaitForMenu(false);
    RunImages(120);
    DeleteFileA(kRes);
    g_doClick = true;
    for (int i = 0; i < 600 && g_sent < 2; ++i) GameFrame();
    g_c3[0].n = 3;
    for (int i = 0; i < 600 && g_sent < 3; ++i) GameFrame();
    Inventory(3, 0xFFFF, g_c3, {8});
    WaitForResult();
    Verification("a distant chest changes and disappears: no mismatch", Says2("SUCCESS: crafting") && g_crafted == 1 && Enabled());
    Inventory(3, 9, g_c3, {8});

    // A chest in use disappears (broken, island unloaded): stop, without blaming the totals.
    StashAll();
    WaitForMenu(false);
    RunImages(120);
    DeleteFileA(kRes);
    g_doClick = true;
    for (int i = 0; i < 600 && g_sent < 2; ++i) GameFrame();
    Inventory(2, 0xFFFF, g_c2, {8});
    WaitForResult();
    Verification("a chest in use disappears: stop, mod not disabled", Says2("UNKNOWN RESULT") && !g_craftRequests && Enabled());
    Inventory(2, 8, g_c2, {8});
}

int main(int argc, char** argv) {
    CreateWorld();
    kSand = 579;
    kWheat = 1002;
    g_stacks[0].e = FindItemByNumber(kSand)->hash;
    g_stacks[1].e = FindItemByNumber(kWheat)->hash;
    Put<uint32_t>(g_recipe, 0x38, kRecipe);
    Put(g_ctx, 0xFB0, Ptr(g_uiGame.data()));
    g_uiGame[0] = Ptr(g_uiTable.data());
    g_uiTable[7] = Ptr(g_fakeEvent);
    g_uiTable[8] = Ptr(g_fakeRequest);
    Put(g_data, 0x71E0 + 0x1D0, Ptr(g_hud.data()));
    Put(g_data, 0x71E0 + 0x1B8, Ptr(g_uiPlayers.data()));
    Put<uint64_t>(g_data, 0x71E0 + 0x1C0, 4);
    Put(g_data, 0x71E0 + 0x288, Ptr(g_quantities));
    Put<uint64_t>(g_data, 0x71E0 + 0x290, 3166);
    Put<uint64_t>(g_data, 0x71E0 + 0x298, 2);
    Put<uint8_t>(g_uiPlayers, 0x47, 1);
    Inventory(4, 0xFFFF, nullptr, {8});  // the storage with unknown contents is tested separately
    static Slot station[8];
    for (Slot& s : station) s = {0xFFFF, 0};
    Inventory(5, 11, station, {0, 0, 0, 0, 0, 0, 7, 1});
    g_stationResult = station;
    Connect(g_fakeRequest, (const void*)&Request);
    Connect(g_fakeEvent, (const void*)&Event);
    Connect(g_fakeIngredients, (const void*)&Ingredients);
    Connect(g_fakeDetails, (const void*)&Details);

    const std::string part = argc > 1 ? argv[1] : "normal";
    if (part == "normal") Normal();
    else if (part == "undo") Refusal_();
    else if (part == "elsewhere") Elsewhere();
    else if (part == "coop") Coop(false);
    else if (part == "guest") Coop(true);
    else Failures();
    ((void (*)())GetProcAddress(g_mod, "PK_ModShutdown"))();
    printf(g_failCount ? "%d FAILURE(S)\n" : "Crafting: all good.\n", g_failCount);
    return g_failCount != 0;
}
