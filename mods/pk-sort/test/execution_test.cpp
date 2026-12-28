// Tests real sorting without the game: fake backpack, fake interface, and a fake server
// that moves the items with a delay, or makes mistakes on purpose.
#include "fake_game.h"

int main() {
    CreateDirectoryA("mods", nullptr);
    CreateDirectoryA("mods\\config", nullptr);
    CreateDirectoryA("mods\\logs", nullptr);
    DeleteFileA("mods\\logs\\pk_sort.log");
    {   // user setting, created by an older version
        std::ofstream f("mods\\config\\pk_sort.ini", std::ios::binary);
        f << "; my note\r\n[Sort]\r\nOrder=Blocks, Weapons";
    }
    PrepareFakeGame();
    Put(g_state, 0x90, Ptr(g_client.data()));

    FillIn();
    Launch();
    Check("existing setting kept, lines added", Ini("Order") == "Blocks, Weapons" && Ini("Key") == "F8" && Ini("Enabled") == "1" &&
          Log().find("key F8, sorting enabled") != std::string::npos);

    // Complete sorts.
    bool totals = true, success = true, hotbar = true, blocks = true, already = true;
    for (int n = 0; n < 6; ++n) {
        FillIn();
        const auto before = Totals();
        const Slot fast[2] = {g_bag[33], g_bag[34]};
        if (n) Sleep(1000);
        Mark();
        Key();
        WaitFor();
        success = success && Says("SORT: SUCCESS");
        totals = totals && Totals() == before;
        hotbar = hotbar && memcmp(fast, &g_bag[33], sizeof(fast)) == 0;
        blocks = blocks && g_bag[0].id == 2052;
        Sleep(n == 5 ? 1000 : 0);
        if (n == 5) already = Refuses("already sorted");
    }
    Check("6 backpacks fully sorted", success);
    Check("totals unchanged, counted by the test", totals);
    Check("hotbar intact", hotbar);
    Check("order from pk_sort.ini respected (blocks first)", blocks);
    Check("backpack already sorted: nothing is requested", already);
    Check("never two requests at once", g_overwrites == 0);
    Check("never outside the backpack slots", g_outsideBackpack == 0);

    // Refused at the start.
    FillIn();
    Put<uint16_t>(g_bagUi, 0x2C, 4);
    Check("refused: item held", Refuses("held with the mouse"));
    Put<uint16_t>(g_bagUi, 0x2C, 0xFFFF);
    Put<uint32_t>(g_uiData, 0x1D8, 5);
    Check("refused: other tab", Refuses("not the backpack"));
    Put<uint32_t>(g_uiData, 0x1D8, 0);
    Put<uint32_t>(g_hud, 0, 1);
    Check("refused: creative mode", Refuses("creative"));
    Put<uint32_t>(g_hud, 0, 0);
    g_uiTable[8] = Ptr(g_fakeServer);
    Check("refused: unknown function", Refuses("not recognized"));
    g_uiTable[8] = Ptr(g_fakeRequest);
    Put<uint16_t>(g_client, 0x1470, 900);
    Check("precise refusal: inventory not found", Refuses("character inventory not found"));
    Put<uint16_t>(g_client, 0x1470, 823);
    Put<int32_t>(g_state, 0x10, 7);
    Check("precise refusal: wrong state", Refuses("unexpected play state"));
    Put<int32_t>(g_state, 0x10, 8);
    g_bag[7] = {2052, 401};
    Check("refused: stack too large", Refuses("larger than the game's limit"));

    // Clean stops in the middle of sorting.
    FillIn();
    auto before = Totals();
    Mark(); Key(); Images(6);
    Put<uint16_t>(g_bagUi, 0x2C, 4);
    int receivedOnes = g_received;
    WaitFor();
    Check("item picked up: clean stop", Says("held with the mouse). Totals unchanged") && g_received == receivedOnes && Totals() == before);
    Put<uint16_t>(g_bagUi, 0x2C, 0xFFFF);
    Sleep(500);
    Mark(); Key(); WaitFor();
    Check("sorting can resume afterwards", Says("SORT: SUCCESS") && Totals() == before);

    FillIn();
    before = Totals();
    Sleep(1000);
    Mark(); Key(); Images(6);
    receivedOnes = g_received;
    for (int i = 0; i < 5; ++i) ServerRun();  // the server finishes, but the backpack is closed
    Sleep(1600);
    Check("backpack closed: clean stop", Says("backpack closed while sorting). Totals unchanged") && g_received == receivedOnes && Totals() == before);

    Mark(); Key(); Images(6); Key(); WaitFor();
    Check("second press: clean stop", Says("stop requested). Totals unchanged") && Totals() == before);

    Sleep(1000);
    Mark(); Key(); Images(6);
    while (g_onItsWay) ServerRun();
    const uint16_t main[6] = {823, 28, 823, 27, 1, 0xFFFF};
    ((void (*)(void*, uint32_t, const void*))(void*)g_fakeRequest)(g_uiGame.data(), 8, main);
    WaitFor();
    Check("manual move while sorting: clean stop", Says("moved by hand). Totals unchanged") && Totals() == before);

    // Guest in another player's world: same checks, slower answers.
    Put<int32_t>(g_session, 0x6C, 1);
    g_delay = 10;
    FillIn();
    before = Totals();
    const Slot fast[2] = {g_bag[33], g_bag[34]};
    Sleep(1000);
    Mark(); Key(); WaitFor(30000);
    Check("guest: backpack sorted, totals unchanged", Says("as another player's guest") && Says("SORT: SUCCESS") && Totals() == before);
    Check("guest: hotbar intact", memcmp(fast, &g_bag[33], sizeof(fast)) == 0);

    Launch();
    FillIn();
    before = Totals();
    g_failure = kSilent; g_failureAt = 3;
    Mark(); Key();
    for (const ULONGLONG end_ = GetTickCount64() + 5000; GetTickCount64() < end_;) Images(10);
    const bool waiting = g_received == 3 && !Says("SORT: stopped");
    g_failure = kNormal; g_images = 0;  // the answer finally arrives
    WaitFor(30000);
    Check("guest: 5 s cut, sorting waits then finishes", waiting && Says("SORT: SUCCESS") && Totals() == before);

    Launch();
    FillIn();
    before = Totals();
    g_failure = kSilent; g_failureAt = 3;
    Mark(); Key(); WaitFor(12000);
    Check("guest: silent host, stops after 8 s", Says("after 8 seconds). Totals unchanged") && g_received == 3 && Totals() == before);

    Launch();
    FillIn();
    g_failure = kLoses; g_failureAt = 4;
    Mark(); Key(); WaitFor(20000);
    Check("guest: lost item, stop and sorting disabled", Says("ITEM TOTALS DO NOT MATCH") && g_received == 4 && Ini("Enabled") == "0");
    WritePrivateProfileStringA("Sort", "Enabled", "1", ".\\mods\\config\\pk_sort.ini");
    Put<int32_t>(g_session, 0x6C, 0);
    g_delay = 0;

    // Game failures.
    Launch();
    FillIn();
    g_failure = kSilent; g_failureAt = 3;
    Sleep(300);
    Mark(); Key(); WaitFor(6000);
    Check("silent game: stops after 3 s, a single request without an answer", Says("after 3 seconds). Totals unchanged") && g_received == 3);
    Check("then sorting disabled until restart", Refuses("next launch") && Ini("Enabled") == "1");

    Launch();
    FillIn();
    g_failure = kLoses; g_failureAt = 4;
    Mark(); Key(); WaitFor(6000);
    Check("lost item: immediate stop and mismatch noted", Says("ITEM TOTALS DO NOT MATCH") && Says("<-- MISMATCH") && g_received == 4);
    Check("sorting disabled in pk_sort.ini, order kept", Ini("Enabled") == "0" && Ini("Order") == "Blocks, Weapons");
    Launch();
    Check("still disabled after a restart", Refuses("Enabled=0"));
    WritePrivateProfileStringA("Sort", "Enabled", "1", ".\\mods\\config\\pk_sort.ini");
    WritePrivateProfileStringA("Sort", "Key", "k", ".\\mods\\config\\pk_sort.ini");
    Mark();
    Sleep(700);
    Check("setting read again in game", Says("key k, sorting enabled"));

    FillIn();
    g_failure = kDuplicates; g_failureAt = 2;
    Mark(); Key(); WaitFor(6000);
    Check("duplicated item: mismatch noted too", Says("ITEM TOTALS DO NOT MATCH") && g_received == 2 && Ini("Enabled") == "0");
    Check("still no request overwritten or outside the backpack", g_overwrites == 0 && g_outsideBackpack == 0);

    ((void (*)())GetProcAddress(g_dll, "PK_ModShutdown"))();
    printf(g_failCount ? "%d failure(s)\n" : "All real sorting tests pass.\n", g_failCount);
    return g_failCount ? 1 : 0;
}
