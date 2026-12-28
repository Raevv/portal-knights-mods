#include "config.h"

#include <windows.h>
#include <algorithm>
#include <cwchar>
#include <string>

#include "logger.h"

namespace {

const char kDefaultFile[] =
    "; Compass settings. Save this file while the game is running:\r\n"
    "; the change shows up after about one second.\r\n"
    "; To restore the defaults, delete this file and restart the game.\r\n"
    "\r\n"
    "[Compass]\r\n"
    "; 1 = shown, 0 = hidden\r\n"
    "Show=1\r\n"
    "; Size of the text and of the bar (0.5 to 3)\r\n"
    "Size=1.0\r\n"
    "; Width, as a share of the screen (0.1 to 1)\r\n"
    "Width=0.36\r\n"
    "; Position of the center: 0 = left, 0.5 = middle, 1 = right\r\n"
    "PositionX=0.5\r\n"
    "; Position of the top edge: 0 = top of the screen, 1 = bottom\r\n"
    "PositionY=0.015\r\n"
    "; Opacity: from 0 (invisible) to 1 (solid)\r\n"
    "Opacity=0.9\r\n"
    "; Degrees visible from one end to the other (60 to 360)\r\n"
    "VisibleAngle=180\r\n"
    "; Shifts north, in degrees. 0 = the game's own north\r\n"
    "NorthOffset=0\r\n";

// Added to the end of files that do not have it yet.
const char kIconSection[] =
    "\r\n"
    "[Icons]\r\n"
    "; Show NPCs: 1 = yes, 0 = no\r\n"
    "NPCs=1\r\n"
    "; Show other players online: 1 = yes, 0 = no\r\n"
    "Players=1\r\n"
    "; Size of the icons (0.5 to 3)\r\n"
    "Size=1.0\r\n"
    "; Up to this distance (in blocks), the icon is large and clearly visible\r\n"
    "NearDistance=8\r\n"
    "; From this distance on, the icon is at its smallest and faintest\r\n"
    "FarDistance=80\r\n"
    "; Size when far away, as a share of the normal size (0.1 to 1)\r\n"
    "FarSize=0.4\r\n"
    "; Opacity when far away (0 = invisible, 1 = solid)\r\n"
    "FarOpacity=0.2\r\n";

std::wstring g_path;
Config g_config;
FILETIME g_stamp = {};
ULONGLONG g_nextCheck = 0;

float ReadFloat(const wchar_t* section, const wchar_t* key, float fallback, float lo, float hi) {
    wchar_t buf[64] = {0};
    GetPrivateProfileStringW(section, key, L"", buf, 64, g_path.c_str());
    std::replace(buf, buf + 64, L',', L'.');  // "0,5" is accepted too
    wchar_t* end = nullptr;
    const float v = std::wcstof(buf, &end);
    if (end == buf || !(v == v)) return fallback;
    return std::clamp(v, lo, hi);
}

void Append(const char* text, size_t size, DWORD creationResult) {
    HANDLE h = CreateFileW(g_path.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ, nullptr, creationResult,
                           FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return;
    DWORD written = 0;
    WriteFile(h, text, (DWORD)size, &written, nullptr);
    CloseHandle(h);
}

// Never replaces an existing setting: only missing ones are created.
void CreateMissingSettings() {
    if (GetFileAttributesW(g_path.c_str()) == INVALID_FILE_ATTRIBUTES)
        Append(kDefaultFile, sizeof(kDefaultFile) - 1, CREATE_NEW);
    wchar_t section[8];
    if (GetPrivateProfileSectionW(L"Icons", section, 8, g_path.c_str()) == 0)
        Append(kIconSection, sizeof(kIconSection) - 1, OPEN_EXISTING);
}

}  // namespace

const Config& GetConfig() {
    const ULONGLONG now = GetTickCount64();
    if (now < g_nextCheck) return g_config;
    g_nextCheck = now + 1000;

    if (g_path.empty()) {
        wchar_t exe[MAX_PATH] = {0};
        GetModuleFileNameW(nullptr, exe, MAX_PATH);
        g_path = exe;
        g_path = g_path.substr(0, g_path.find_last_of(L"\\/")) + L"\\mods";
        CreateDirectoryW(g_path.c_str(), nullptr);
        CreateDirectoryW((g_path + L"\\config").c_str(), nullptr);
        g_path += L"\\config\\pk_compass.ini";
        CreateMissingSettings();
    }

    WIN32_FILE_ATTRIBUTE_DATA info;
    if (!GetFileAttributesExW(g_path.c_str(), GetFileExInfoStandard, &info) ||
        CompareFileTime(&info.ftLastWriteTime, &g_stamp) == 0)
        return g_config;
    g_stamp = info.ftLastWriteTime;

    const Config d;
    const wchar_t* const kMain = L"Compass";
    const wchar_t* const kIcons = L"Icons";
    g_config.show    = ReadFloat(kMain, L"Show", 1.0f, 0.0f, 1.0f) >= 0.5f;
    g_config.size    = ReadFloat(kMain, L"Size", d.size, 0.5f, 3.0f);
    g_config.width   = ReadFloat(kMain, L"Width", d.width, 0.1f, 1.0f);
    g_config.posX    = ReadFloat(kMain, L"PositionX", d.posX, 0.0f, 1.0f);
    g_config.posY    = ReadFloat(kMain, L"PositionY", d.posY, 0.0f, 1.0f);
    g_config.opacity = ReadFloat(kMain, L"Opacity", d.opacity, 0.0f, 1.0f);
    g_config.span    = ReadFloat(kMain, L"VisibleAngle", d.span, 60.0f, 360.0f);
    g_config.north   = ReadFloat(kMain, L"NorthOffset", d.north, -360.0f, 360.0f);
    g_config.npcs     = ReadFloat(kIcons, L"NPCs", 1.0f, 0.0f, 1.0f) >= 0.5f;
    g_config.players  = ReadFloat(kIcons, L"Players", 1.0f, 0.0f, 1.0f) >= 0.5f;
    g_config.iconSize = ReadFloat(kIcons, L"Size", d.iconSize, 0.5f, 3.0f);
    g_config.nearDist = ReadFloat(kIcons, L"NearDistance", d.nearDist, 0.0f, 1000.0f);
    g_config.farDist  = ReadFloat(kIcons, L"FarDistance", d.farDist, 1.0f, 2000.0f);
    g_config.farDist  = std::max(g_config.farDist, g_config.nearDist + 1.0f);
    g_config.farSize  = ReadFloat(kIcons, L"FarSize", d.farSize, 0.1f, 1.0f);
    g_config.farAlpha = ReadFloat(kIcons, L"FarOpacity", d.farAlpha, 0.0f, 1.0f);
    LOG_INFO("Settings: size %.2f, width %.2f, position %.3f / %.3f, opacity %.2f.",
             g_config.size, g_config.width, g_config.posX, g_config.posY, g_config.opacity);
    return g_config;
}
