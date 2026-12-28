// PK Menu: a "Mods" tab in the settings of the game, for the settings of the other mods.
//
//   mods\config\*.ini       settings of the other mods, read and written here
//   mods\logs\pk_menu.log   log
#include <windows.h>
#include <string>

#include "PKMod.h"
#include "catalog.h"
#include "hooks.h"
#include "logger.h"
#include "tab.h"

PK_MOD_EXPORT void PK_GetModInfo(PKModInfo* info) {
    if (!info) return;
    info->name        = "PK Menu";
    info->version     = "0.1.1";
    info->author      = "Raevv";
    info->description = "Adds a Mods tab to the game's settings, to change the settings of the other mods while playing.";
}

PK_MOD_EXPORT bool PK_ModInit() {
    Logger::Initialize(false, "pk_menu.log");
    LOG_INFO("PK Menu 0.1.1: starting.");
    if (!tab::Install()) {
        hooks::Remove();
        LOG_ERROR("Setup incomplete: no Mods tab.");
        return false;
    }
    wchar_t path[MAX_PATH] = {0};
    GetModuleFileNameW(nullptr, path, MAX_PATH);
    std::wstring game = path;
    catalog::Start(game.substr(0, game.find_last_of(L"\\/")) + L"\\mods\\config");
    LOG_INFO("Ready: Settings > Mods.");
    return true;
}

PK_MOD_EXPORT void PK_ModShutdown() {
    hooks::Remove();
    catalog::Stop();
    LOG_INFO("Stopped.");
    Logger::Shutdown();
}
