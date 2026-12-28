// Checks that the settings files kept in the repository (mods/<id>/config) are
// exactly the ones the mods create on their first launch.
// PK Compass creates its file when it first draws: scripts/test.ps1 checks that one.
#include "fake_world.h"

static uint64_t NotEnough(void*, void*) { return 0; }

int main() {
    CreateWorld();
    PrepareFakeGame();
    Connect(g_fakeIngredients, (const void*)&NotEnough);
    const char* mods[][2] = {{"PK_Craft.dll", "pk_craft.ini"}, {"PK_Sort.dll", "pk_sort.ini"},
                             {"PK_Stash.dll", "pk_stash.ini"}, {"pk-graphics.dll", "pk-graphics.ini"}};
    for (auto& m : mods) {
        const std::string created = std::string("mods\\config\\") + m[1];
        DeleteFileA(created.c_str());
        HMODULE dll = LoadLibraryA(m[0]);
        if (dll) {
            ((bool (*)())GetProcAddress(dll, "PK_ModInit"))();
            Sleep(1500);  // some mods write their file from their own thread
            ((void (*)())GetProcAddress(dll, "PK_ModShutdown"))();
        }
        const std::string a = FileText(created.c_str()), b = FileText((std::string("config\\") + m[1]).c_str());
        const bool ok = !a.empty() && a == b;
        printf("%s %s\n", ok ? "OK   " : "FAIL ", m[1]);
        if (!ok) ++g_failCount;
    }
    return g_failCount != 0;
}
