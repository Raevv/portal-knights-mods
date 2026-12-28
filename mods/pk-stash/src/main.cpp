// PK Stash: a button in the inventory moves the backpack items into nearby
// chests that already hold the same items.
//
//   mods\config\pk_stash.ini: settings, read again while playing
//   mods\config\pk_stash_button.png: button image (optional)
//   mods\logs\pk_stash.log: every item stashed
//   mods\logs\pk_stash_result.txt: result of the last stash
#include <windows.h>
#include <objbase.h>
#include <string>

#include "chests.h"
#include "hooks.h"
#include "inventory.h"
#include "PKMod.h"
#include "button.h"
#include "transfer.h"
#include "logger.h"
#include "stash.h"
#include "settings.h"

namespace {

constexpr DWORD kPause = 500;
HANDLE g_stop = nullptr, g_thread = nullptr;
std::wstring g_result, g_image;
settings::Settings g_options;

void ReadSettings() {
    g_options = settings::ReadNow();
    transfer::Adjust(g_options.key);
    button::Adjust(g_options);
    transfer::ShowText(g_options.enabled ? button::Aspect::Ready : button::Aspect::TurnedOff);
    LOG_INFO("Settings: %s, key %s%s, distance %.0f blocks, %d item(s) to keep.", g_options.enabled ? "enabled" : "DISABLED (Enabled=0)",
             g_options.keyText.c_str(), g_options.key ? "" : " (NOT RECOGNIZED)", g_options.distance, (int)g_options.keep.size());
}

void Write(const std::string& text_) {
    HANDLE h = CreateFileW(g_result.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return;
    DWORD written = 0;
    WriteFile(h, text_.data(), (DWORD)text_.size(), &written, nullptr);
    CloseHandle(h);
}

void StashAll() {
    if (!g_options.enabled) {
        LOG_WARN("STASH: nothing moved (Enabled=0).");
        Write("NOTHING MOVED: the mod is disabled (Enabled=0 in pk_stash.ini).\r\n");
        return;
    }
    transfer::ShowText(button::Aspect::InProgress);
    const stash::ResultText r = stash::Launch(g_options, g_stop, transfer::Click());
    if (r.disable) {
        g_options.enabled = false;
        if (!settings::Disable()) LOG_ERROR("Could not write Enabled=0: disabled until the next launch only.");
    }
    button::Message(r.shortName);
    transfer::ShowText(g_options.enabled ? button::Aspect::Ready : button::Aspect::TurnedOff);
    Write(r.text_);
    ResetEvent(transfer::Click());
}

DWORD WINAPI Loop(void*) {
    FILETIME date = settings::FileDate();
    const bool com = SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED));  // to read the image
    const HANDLE signals[] = {g_stop, transfer::Click()};
    for (DWORD w; (w = WaitForMultipleObjects(2, signals, FALSE, kPause)) != WAIT_OBJECT_0 && w != WAIT_FAILED;) {
        button::FollowImage(g_image);
        const FILETIME d = settings::FileDate();
        if (CompareFileTime(&d, &date) != 0) {
            date = d;
            ReadSettings();
        }
        if (w == WAIT_OBJECT_0 + 1) StashAll();
    }
    if (com) CoUninitialize();
    return 0;
}

}  // namespace

PK_MOD_EXPORT void PK_GetModInfo(PKModInfo* info) {
    if (!info) return;
    info->name        = "PK Stash";
    info->version     = "1.1.0";
    info->author      = "Raevv";
    info->description = "A button moves your backpack items into nearby chests that already hold the same items.";
}

PK_MOD_EXPORT bool PK_ModInit() {
    Logger::Initialize(false, "pk_stash.log");
    LOG_INFO("PK Stash 1.1.0: starting.");
    if (!inventory::Init() || !chests::Init()) return false;
    wchar_t path[MAX_PATH] = {0};
    GetModuleFileNameW(nullptr, path, MAX_PATH);
    std::wstring game = path;
    game = game.substr(0, game.find_last_of(L"\\/"));
    CreateDirectoryW((game + L"\\mods\\config").c_str(), nullptr);
    g_result = game + L"\\mods\\logs\\pk_stash_result.txt";
    g_image = game + L"\\mods\\config\\pk_stash_button.png";
    settings::Prepare(game + L"\\mods\\config\\pk_stash.ini");
    ReadSettings();
    if (!transfer::Install()) {
        hooks::Remove();
        LOG_ERROR("Setup incomplete: this mod cannot work (different game version?).");
        return false;
    }
    if (!button::Install()) LOG_WARN("No button. The key still works.");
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
    button::Remove();
    hooks::Remove();
    LOG_INFO("Stopped.");
    Logger::Shutdown();
}
