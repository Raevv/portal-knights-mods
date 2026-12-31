// Better Movement: hold a key to sprint, jump while locked on an enemy, and lock the enemy with the arrow.
//
//   mods\config\better_movement.ini: settings, read again while playing
//   mods\logs\better_movement.log
#include <windows.h>
#include <string>

#include "PKMod.h"
#include "logger.h"
#include "movement.h"
#include "settings.h"

namespace {

HANDLE g_stop = nullptr, g_thread = nullptr;

void ReadSettings() {
    const settings::Settings s = settings::ReadNow();
    movement::Adjust(s);
    LOG_INFO("Settings: %s, sprint %s at %.0f %%, dodge %s, jump while locked %s, lock the enemy with the arrow %s.", s.enabled ? "enabled" : "DISABLED (Enabled=0)",
             pk::WriteKeys(s.sprint).c_str(), s.speed * 100, pk::WriteKeys(s.dodge).c_str(), s.jumpWhenLocked ? "on" : "off",
             s.lockMarked ? "on" : "off");
}

DWORD WINAPI Loop(void*) {
    FILETIME date = settings::FileDate();
    while (WaitForSingleObject(g_stop, 500) == WAIT_TIMEOUT) {
        const FILETIME d = settings::FileDate();
        if (CompareFileTime(&d, &date) == 0) continue;
        date = d;
        ReadSettings();
    }
    return 0;
}

}  // namespace

PK_MOD_EXPORT void PK_GetModInfo(PKModInfo* info) {
    if (!info) return;
    info->name        = "Better Movement";
    info->version     = "0.2.0";
    info->author      = "Raevv";
    info->description = "Sprint, jump while locked on an enemy, and easier locking.";
}

PK_MOD_EXPORT bool PK_ModInit() {
    Logger::Initialize(false, "better_movement.log");
    LOG_INFO("Better Movement 0.2.0: starting.");
    wchar_t path[MAX_PATH] = {0};
    GetModuleFileNameW(nullptr, path, MAX_PATH);
    std::wstring game = path;
    game = game.substr(0, game.find_last_of(L"\\/"));
    CreateDirectoryW((game + L"\\mods\\config").c_str(), nullptr);
    settings::Prepare(game + L"\\mods\\config\\better_movement.ini");
    if (!movement::Install()) {
        movement::Remove();
        LOG_ERROR("Setup incomplete: this mod cannot work (different game version?).");
        return false;
    }
    ReadSettings();
    g_stop = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (g_stop) g_thread = CreateThread(nullptr, 0, &Loop, nullptr, 0, nullptr);
    if (!g_thread) LOG_WARN("Changes of the settings will only apply at the next launch (error %lu).", GetLastError());
    return true;
}

PK_MOD_EXPORT void PK_ModShutdown() {
    if (g_thread) {
        SetEvent(g_stop);
        WaitForSingleObject(g_thread, 2000);
        CloseHandle(g_thread);
        g_thread = nullptr;
    }
    movement::Remove();
    LOG_INFO("Stopped.");
    Logger::Shutdown();
}
