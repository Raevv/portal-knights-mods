// PK Quick Slots: two extra slots, always on screen, for potions and scrolls.
//
//   mods\config\pk_quick_slots.ini: settings, read again while playing
//   mods\config\pk_quick_slots_items.ini: what the slots hold
//   mods\logs\pk_quick_slots.log: every use and every refill
#include <windows.h>
#include <objbase.h>
#include <string>

#include "chests.h"
#include "game_ui.h"
#include "hooks.h"
#include "inventory.h"
#include "logger.h"
#include "overlay.h"
#include "PKMod.h"
#include "settings.h"
#include "slots.h"

namespace {

constexpr DWORD kPause = 100;
HANDLE g_stop = nullptr, g_thread = nullptr;

void ReadSettings() {
    const settings::Settings s = settings::ReadNow();
    game_ui::Adjust(s);
    overlay::Adjust(s);
    slots::Adjust(s.autoRefill);
    LOG_INFO("Settings: %s, keys %s and %s, refill %s.", s.enabled ? "enabled" : "DISABLED (Enabled=0)",
             pk::WriteKeys(s.key[0]).c_str(), pk::WriteKeys(s.key[1]).c_str(), s.autoRefill ? "on" : "off");
}

DWORD WINAPI Loop(void*) {
    FILETIME date = settings::FileDate();
    int round = 0;
    while (WaitForSingleObject(g_stop, kPause) == WAIT_TIMEOUT) {
        slots::Follow();
        if (++round % 5) continue;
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
    info->name        = "PK Quick Slots";
    info->version     = "0.1.0";
    info->author      = "Raevv";
    info->description = "Two extra slots, always on screen, to use potions and scrolls with one key.";
}

PK_MOD_EXPORT bool PK_ModInit() {
    Logger::Initialize(false, "pk_quick_slots.log");
    LOG_INFO("PK Quick Slots 0.1.0: starting.");
    if (!inventory::Init() || !chests::Init()) return false;
    wchar_t path[MAX_PATH] = {0};
    GetModuleFileNameW(nullptr, path, MAX_PATH);
    std::wstring config = path;
    config = config.substr(0, config.find_last_of(L"\\/")) + L"\\mods\\config";
    CreateDirectoryW(config.c_str(), nullptr);
    settings::Prepare(config);
    slots::Start();
    ReadSettings();
    if (!game_ui::Install()) {
        hooks::Remove();
        LOG_ERROR("Setup incomplete: this mod cannot work (different game version?).");
        return false;
    }
    const bool com = SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED));  // to read the picture of the slot
    if (!overlay::Install()) LOG_WARN("The slots cannot be drawn. The keys still work.");
    if (com) CoUninitialize();
    g_stop = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (g_stop) g_thread = CreateThread(nullptr, 0, &Loop, nullptr, 0, nullptr);
    if (!g_thread) LOG_ERROR("Could not start (error %lu).", GetLastError());
    return g_thread != nullptr;
}

PK_MOD_EXPORT void PK_ModShutdown() {
    if (g_thread) {
        SetEvent(g_stop);
        WaitForSingleObject(g_thread, 5000);
        CloseHandle(g_thread);
        g_thread = nullptr;
    }
    overlay::Remove();
    hooks::Remove();
    game_ui::ReleaseIcons();
    LOG_INFO("Stopped.");
    Logger::Shutdown();
}
