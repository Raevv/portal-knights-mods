// Builds a fake game in memory (player, chests, entities, item sheets),
// loads PK_Craft.dll and compares its files with what is expected.
#include "fake_world.h"

static uint64_t NotEnough(void*, void*) { return 0; }

int main() {
    CreateWorld();
    Connect(g_fakeIngredients, (const void*)&NotEnough);
    HMODULE dll = LoadLibraryA("PK_Craft.dll");
    if (!dll || !((bool (*)())GetProcAddress(dll, "PK_ModInit"))()) { printf("FAILED to load\n"); return 1; }
    Sleep(300);  // the mod must be watching the file before it changes
    { std::ofstream f("mods\\config\\pk_craft.ini", std::ios::binary | std::ios::app); f << "AAAA0001=Test chest\r\n"; }
    const auto invCopy = g_inv;
    const auto menuCopy = g_menu;

    Check("nearby chest: name, distance, direction", [] {
        return Txt("Test chest [model AAAA0001, entity 7]\r\n  5.0 blocks (4 north, 3 east)"); });
    const std::string item = "item #9";
    Check("contents, slot by slot", [&] { return Txt(("slot  3: 7 x " + item + "\r\n").c_str()); });
    Check("unique item", [&] { return Txt(("slot  1: 1 x " + item + " (unique item n77)").c_str()); });
    Check("type without a known item", [] { return Txt("Unknown type [model BBBB0002, entity 8]\r\n  20.0 blocks (20 south"); });
    Check("contents not received are reported", [] { return Txt("CONTENTS UNKNOWN to the client"); });
    Check("chest too far away set apart", [] { return Txt("== 2 other(s)") && Txt("- Test chest [model AAAA0001, entity 9], 100.0"); });
    Check("my inventory is not a chest", [] { return !Txt("entity 5]") && Txt("== 3 storage(s) within 30"); });
    Check("components noted", [] { return Log("components: ClientInventoryComponent"); });

    Check("[Names] section added to the existing file", [] { return FileText("mods\\config\\pk_craft.ini").find("AE396D78=Chest") != std::string::npos; });
    Check("station recognized and set apart", [] { return Txt("- Crafting station [model DDDD0004, entity 11]"); });

    const std::string other = "item #316", made = "item #2052";
    Check("menu closed: no recipe", [] { return Recipe().empty(); });
    Check("selected recipe", [&] { return Rec("RECIPE: 3 x " + made + " (recipe n2)"); });
    Check("backpack + hotbar counted", [&] { return Rec(item + ": 10 needed, backpack 2, MISSING 8"); });
    Check("nearest chest first", [&] { return Rec("take 7 from Test chest [model AAAA0001, entity 7], slot 3, at 5.0 blocks\r\n    take 1 from Unknown type [model BBBB0002, entity 8], slot 7"); });
    Check("unique item never taken", [] { return Rec("left in the chests: 1 unique item(s)"); });
    Check("item not found", [&] { return Rec("not found in nearby chests: 4") && Rec("not enough, even with the chests"); });
    Check("item that only has to be present", [&] { return Rec("item #922" ": 1 needed, backpack 1\r\n"); });
    g_c2[5] = {316, 9};
    Check("can be crafted with the chests", [] { return Rec("CAN BE CRAFTED with the nearby chests"); });
    g_c1[2].n = 12;
    Check("change noted", [&] { return Log(("7 x " + item + "  ->  12 x " + item).c_str()); });

    Put<uint16_t>(g_client, 0x537C0 + 0x53A8, 99);  // the inventory on the left is not ours
    Put<uint16_t>(g_client, 0x537C0 + 0x5AA4, 7);
    Sleep(1500);
    Check("doubtful screen: no opening", [] { return !Log("OPENED"); });
    Put<uint16_t>(g_client, 0x537C0 + 0x53A8, 5);
    Check("opening: identical contents", [] { return Log("OPENED Test chest [model AAAA0001, entity 7]") && Log("IDENTICAL"); });
    Put<uint16_t>(g_client, 0x537C0 + 0x5AA4, 8);
    g_c2[4] = {9, 1};  // filled only when opened
    Check("opening: different contents", [] { return Log("DIFFERENT"); });

    { std::ofstream f("mods\\config\\pk_craft.ini"); f << "[Craft]\nEnabled=1\nDistance=150\nIgnore=test chest , cccc0003\n[Names]\nAAAA0001=Test chest\n"; }
    Check("distance and types to ignore", [] { return Log("2 type(s) ignored") && Txt("== 1 storage(s) within 150") && Txt("IGNORED"); });

    Put<uint16_t>(g_playerCount, 0x40 + 8, 6);
    Put<uint8_t>(g_playerCount, 0x40 + 10, 1);
    Check("other player: mod still active", [] { return Log("multiplayer, as host"); });
    Put<uint16_t>(g_playerCount, 0x40 + 8, 0xFFFF);
    Put<int32_t>(g_session, 0x6C, 1);
    Check("guest: mod still active", [] { return Log("In a world, as another player's guest."); });
    Put<int32_t>(g_session, 0x6C, 0);
    { std::ofstream f("mods\\config\\pk_craft.ini"); f << "[Craft]\nEnabled=0\n"; }
    Check("Enabled=0", [] { return Log("Mod disabled by the setting"); });

    ((void (*)())GetProcAddress(dll, "PK_ModShutdown"))();
    Check("nothing written in the fake game", [&] { return invCopy == g_inv && menuCopy == g_menu && g_c1[2].n == 12 && g_c3[0].n == 3 && g_self[31].n == 2; });
    printf(g_failCount ? "%d FAILURE(S)\n" : "All good.\n", g_failCount);
    return g_failCount != 0;
}
