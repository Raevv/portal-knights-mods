// PK Craft and PK Sort in the same game, loaded in one order and then the other.
// Neither may stop the other from recognizing its functions.
#include "fake_world.h"

static uint64_t NotEnough(void*, void*) { return 0; }
static HMODULE LoadIt(const char* name_) {
    HMODULE m = LoadLibraryA(name_);
    if (!m || !((bool (*)())GetProcAddress(m, "PK_ModInit"))()) ++g_failCount;
    return m;
}
static void Close(HMODULE m) { ((void (*)())GetProcAddress(m, "PK_ModShutdown"))(); FreeLibrary(m); }

int main() {
    CreateWorld();
    PrepareFakeGame();
    Put(g_state, 0x90, Ptr(g_client.data()));
    Connect(g_fakeIngredients, (const void*)&NotEnough);
    const char* orders[2][2] = {{"PK_Craft.dll", "PK_Sort.dll"}, {"PK_Sort.dll", "PK_Craft.dll"}};
    for (auto& o : orders) {
        const size_t c = FileText(kLog).size(), s = FileText("mods\\logs\\pk_sort.log").size();
        HMODULE a = LoadIt(o[0]), b = LoadIt(o[1]);
        Sleep(300);
        Close(b);
        Close(a);
        const std::string lc = FileText(kLog).substr(c), ls = FileText("mods\\logs\\pk_sort.log").substr(s);
        const bool ok = lc.find("ERROR") == std::string::npos && lc.find("incomplete") == std::string::npos &&
                        ls.find("ERROR") == std::string::npos && ls.find("incomplete") == std::string::npos &&
                        ls.find("Watching \"backpack drawing\"") != std::string::npos;
        printf("%s %s then %s\n", ok ? "OK   " : "FAIL ", o[0], o[1]);
        if (!ok) { ++g_failCount; printf("%s\n%s\n", lc.c_str(), ls.c_str()); }
    }
    printf(g_failCount ? "%d FAILURE(S)\n" : "Living together: all good.\n", g_failCount);
    return g_failCount != 0;
}
