#include "settings.h"

#include <algorithm>
#include <cstdlib>

namespace settings {
namespace {

std::wstring g_path;

std::string ValueOf(const wchar_t* key, const char* fallback) {
    wchar_t wide[128];
    char text[256];
    GetPrivateProfileStringW(L"Movement", key, L"", wide, 128, g_path.c_str());
    if (!*wide || !WideCharToMultiByte(CP_UTF8, 0, wide, -1, text, sizeof(text), nullptr, nullptr)) return fallback;
    return text;
}

}  // namespace

void Prepare(const std::wstring& path) {
    g_path = path;
    HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return;  // already exists
    const char text[] =
        "; Sprint, and jump while locked on an enemy. Changes apply in game as soon as this file is saved.\r\n"
        "; To restore the defaults, delete this file and restart the game.\r\n\r\n"
        "[Movement]\r\n"
        "; 1 = enabled, 0 = disabled: the game moves as if the mod was not there\r\n"
        "Enabled=1\r\n\r\n"
        "; Keys: easier to choose in the game, in Settings > Mods. One or two keys, such as R or R,MouseButton4.\r\n"
        "; None = no key. Letters are the places of a US keyboard: Q is the key to the right of Tab.\r\n"
        "; Hold this key to sprint. If the game also uses it to dodge, it only sprints.\r\n"
        "SprintKey=R\r\n\r\n"
        "; Speed while sprinting, in percent of the normal speed (100 to 300)\r\n"
        "SprintSpeed=150\r\n\r\n"
        "; Locked on an enemy: 1 = the jump key (Space) jumps, 0 = it dodges, like in the normal game\r\n"
        "JumpWhenLocked=1\r\n\r\n"
        "; Lock key: 1 = also locks the enemy with the arrow when you do not aim exactly at an enemy, 0 = normal game\r\n"
        "LockMarkedEnemy=1\r\n\r\n"
        "; Dodge, locked on an enemy or not, sprinting or not. The dodge key of the game's own settings still works too, except while sprinting.\r\n"
        "DodgeKey=LeftShift\r\n";
    DWORD written = 0;
    WriteFile(h, text, sizeof(text) - 1, &written, nullptr);
    CloseHandle(h);
}

Settings ReadNow() {
    Settings r;
    r.enabled = ValueOf(L"Enabled", "1") != "0";
    r.sprint = pk::ReadKeys(ValueOf(L"SprintKey", "R"));
    r.dodge = pk::ReadKeys(ValueOf(L"DodgeKey", "LeftShift"));
    r.jumpWhenLocked = ValueOf(L"JumpWhenLocked", "1") != "0";
    r.lockMarked = ValueOf(L"LockMarkedEnemy", "1") != "0";
    const float percent = strtof(ValueOf(L"SprintSpeed", "150").c_str(), nullptr);
    if (percent > 0) r.speed = std::min(300.0f, std::max(100.0f, percent)) / 100.0f;
    return r;
}

FILETIME FileDate() {
    WIN32_FILE_ATTRIBUTE_DATA d = {};
    GetFileAttributesExW(g_path.c_str(), GetFileExInfoStandard, &d);
    return d.ftLastWriteTime;
}

}  // namespace settings
