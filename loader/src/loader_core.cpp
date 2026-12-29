#include "loader_core.h"
#include "logger.h"
#include "mod_manager.h"
#include "menu/menu.h"

#include <atomic>
#include <fstream>
#include <string>

namespace LoaderCore {

namespace {

    // Process-wide owner token. LOCAL CHANGE: the name holds the process id. The original one
    // was shared by the whole Windows session, so a second program could not load its mods.
    std::wstring OwnerMutexName() {
        return L"Local\\PKModLoader.SingleOwner." + std::to_wstring(GetCurrentProcessId());
    }

    HANDLE g_hOwnerMutex = nullptr;
    std::atomic<bool> g_bOwner{false};

    DWORD WINAPI ModLoaderThread(LPVOID lpParam) {
        (void)lpParam;

        // Sleep briefly to ensure game window, CRT and Steam runtime are loaded
        Sleep(600);

        // 1. Ensure BepInEx-like standard directories exist using absolute paths
        char path[MAX_PATH] = {0};
        GetModuleFileNameA(nullptr, path, MAX_PATH);
        std::string s(path);
        size_t pos = s.find_last_of("\\/");
        std::string gameDir = (pos != std::string::npos) ? s.substr(0, pos) : ".";

        std::string modsDir = gameDir + "\\mods";
        std::string pluginsDir = modsDir + "\\plugins";
        std::string configDir = modsDir + "\\config";
        std::string logsDir = modsDir + "\\logs";

        CreateDirectoryA(modsDir.c_str(), nullptr);
        CreateDirectoryA(pluginsDir.c_str(), nullptr);
        CreateDirectoryA(configDir.c_str(), nullptr);
        CreateDirectoryA(logsDir.c_str(), nullptr);

        std::string preferredIni = configDir + "\\ModLoader.ini";
        std::string legacyIni = modsDir + "\\Cores\\ModLoader.ini";
        std::string iniPath = preferredIni;

        // Check if legacy ini exists, otherwise use preferred
        std::ifstream testLegacy(legacyIni);
        if (testLegacy.good()) {
            iniPath = legacyIni;
        }

        // 2. If config does not exist, create default config
        std::ifstream testIni(iniPath);
        if (!testIni.good()) {
            std::ofstream outIni(iniPath);
            if (outIni.is_open()) {
                outIni << "; ==========================================================\n";
                outIni << ";   Portal Knights Native Mod Loader - main settings\n";
                outIni << "; ==========================================================\n\n";
                outIni << "[Logging.Console]\n";
                outIni << "; Show the debug console window (true = shown, false = hidden, the loader runs silently)\n";
                outIni << "Enabled=false\n\n";
                outIni << "; Title of the console window\n";
                outIni << "Title=[Portal Knights] Native Mod Console\n";
                outIni << "; Do not change\n";
                outIni << "SettingsVersion=2\n\n";
                outIni << "[Logging.File]\n";
                outIni << "; Write a log file\n";
                outIni << "Enabled=true\n\n";
                outIni << "; Path of the log file\n";
                outIni << "LogFile=" << logsDir << "\\pk_mod_loader.log\n";
                outIni << "\n[ModsTab]\n";
                outIni << "; The Mods tab in the settings of the game (true = shown, false = off)\n";
                outIni << "Enabled=true\n";
                outIni.close();
            }
        }

        // LOCAL CHANGE: the console window is hidden unless the player asks for it. Older versions
        // wrote Enabled=true by themselves: that value is changed, once.
        if (GetPrivateProfileIntA("Logging.Console", "SettingsVersion", 1, iniPath.c_str()) < 2) {
            WritePrivateProfileStringA("Logging.Console", "Enabled", "false", iniPath.c_str());
            WritePrivateProfileStringA("Logging.Console", "SettingsVersion", "2", iniPath.c_str());
        }

        // 3. Read settings from ini
        char consoleEnabledBuf[16] = "false";
        GetPrivateProfileStringA("Logging.Console", "Enabled", "false", consoleEnabledBuf, sizeof(consoleEnabledBuf), iniPath.c_str());
        bool showConsole = (_stricmp(consoleEnabledBuf, "true") == 0 || strcmp(consoleEnabledBuf, "1") == 0);

        char consoleTitleBuf[128] = "[Portal Knights] Native Mod Console";
        GetPrivateProfileStringA("Logging.Console", "Title", "[Portal Knights] Native Mod Console", consoleTitleBuf, sizeof(consoleTitleBuf), iniPath.c_str());

        std::string defaultLogFile = logsDir + "\\pk_mod_loader.log";
        char logFileBuf[MAX_PATH] = {0};
        GetPrivateProfileStringA("Logging.File", "LogFile", defaultLogFile.c_str(), logFileBuf, sizeof(logFileBuf), iniPath.c_str());

        // 4. Initialize Logger
        Logger::Initialize(showConsole, consoleTitleBuf, logFileBuf);

        LOG_INFO("=================================================");
        LOG_INFO("   Portal Knights Native Mod Loader (v1.1.0-raevv.4, modified)");
        LOG_INFO("   Architecture: x86-64 Native (Keen Engine)     ");
        LOG_INFO("   GitHub: https://github.com/jipzeongit         ");
        LOG_INFO("=================================================");
        LOG_INFO("[ModLoader] Config loaded from: %s", iniPath.c_str());
        LOG_INFO("[ModLoader] Console Display: %s", showConsole ? "Enabled" : "Disabled (Hidden)");

        // Report the carrier that actually pulled us in -- this is the single
        // most useful line when a mod "does not load" on someone else's machine.
        {
            char exePath[MAX_PATH] = {0};
            GetModuleFileNameA(nullptr, exePath, MAX_PATH);
            LOG_INFO("[ModLoader] Host executable: %s", exePath);
            LOG_INFO("[ModLoader] Carrier module: %s",
                     IsOwner() ? "dinput8.dll proxy" : "secondary proxy (not the owner)");
        }

        // Scan and load all mod plugins from mods/ directory
        ModManager::Initialize();

        // LOCAL ADDITION: the "Mods" tab in the settings of the game, filled by the mods.
        char tabBuf[16] = "true";
        GetPrivateProfileStringA("ModsTab", "Enabled", "true", tabBuf, sizeof(tabBuf), iniPath.c_str());
        if (_stricmp(tabBuf, "false") != 0 && strcmp(tabBuf, "0") != 0)
            menu::Start(ModManager::GetLoadedMods(), ModManager::ConfigFolder());
        else
            LOG_INFO("[Mods tab] Turned off in ModLoader.ini.");

        return 0;
    }

} // namespace

bool IsOwner() {
    return g_bOwner.load();
}

void OnProcessAttach(HMODULE hSelf) {
    (void)hSelf;

    // Single-owner gate: only the first proxy module to get here may start the
    // loader thread. Without it, a second installed copy of the proxy would
    // inject every mod twice (double hooks, double hotkey listeners).
    SetLastError(ERROR_SUCCESS);
    HANDLE hMutex = CreateMutexW(nullptr, FALSE, OwnerMutexName().c_str());
    DWORD createErr = GetLastError();

    if (hMutex != nullptr && createErr == ERROR_ALREADY_EXISTS) {
        CloseHandle(hMutex);
        OutputDebugStringA("[PK Loader] Another proxy DLL already started the loader; skipping.\n");
        return;
    }

    // Fail open: if the mutex could not be created we still want the mods to
    // load rather than silently doing nothing.
    g_hOwnerMutex = hMutex;
    g_bOwner = true;

    // LOCAL CHANGE: upstream calls ApplyInputHardening() here. It forces a US
    // (QWERTY) keyboard layout in the game, which breaks other layouts.
    // ApplyInputHardening();

    // Spawn loader thread asynchronously to avoid loader lock
    HANDLE hThread = CreateThread(nullptr, 0, ModLoaderThread, nullptr, 0, nullptr);
    if (hThread) {
        CloseHandle(hThread);
    }
}

void OnProcessDetach() {
    if (!g_bOwner.exchange(false)) {
        return;
    }

    menu::Stop();
    ModManager::Shutdown();
    Logger::Shutdown();

    if (g_hOwnerMutex) {
        CloseHandle(g_hOwnerMutex);
        g_hOwnerMutex = nullptr;
    }
}

} // namespace LoaderCore
