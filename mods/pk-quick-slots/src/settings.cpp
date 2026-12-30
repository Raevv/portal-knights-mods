#include "settings.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>

namespace settings {
namespace {

std::wstring g_path, g_items;

std::string ValueOf(const std::wstring& file, const wchar_t* section, const wchar_t* key, const char* fallback) {
    wchar_t wide[128];
    char text[256];
    GetPrivateProfileStringW(section, key, L"", wide, 128, file.c_str());
    if (!*wide || !WideCharToMultiByte(CP_UTF8, 0, wide, -1, text, sizeof(text), nullptr, nullptr)) return fallback;
    return text;
}
std::string Setting(const wchar_t* key, const char* fallback) { return ValueOf(g_path, L"QuickSlots", key, fallback); }
float NumberOf(const wchar_t* key, float fallback, float minimum, float maximum) {
    std::string v = Setting(key, "");
    std::replace(v.begin(), v.end(), ',', '.');
    char* end = nullptr;
    const float f = strtof(v.c_str(), &end);
    return end == v.c_str() || !(f == f) ? fallback : std::min(maximum, std::max(minimum, f));
}

}  // namespace

void Prepare(const std::wstring& configFolder) {
    g_path = configFolder + L"\\pk_quick_slots.ini";
    g_items = configFolder + L"\\pk_quick_slots_items.ini";
    HANDLE h = CreateFileW(g_path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return;  // already exists
    const char text[] =
        "; Two extra slots for potions and scrolls. Changes apply in game as soon as this file is saved.\r\n"
        "; To restore the defaults, delete this file and restart the game.\r\n\r\n"
        "[QuickSlots]\r\n"
        "; 1 = enabled, 0 = disabled\r\n"
        "Enabled=1\r\n\r\n"
        "; Keys: easier to choose in the game, in Settings > Mods. One or two keys, such as H or H,MouseButton4.\r\n"
        "; None = no key. Letters are the places of a US keyboard: Q is the key to the right of Tab.\r\n"
        "Key1=H\r\n"
        "Key2=G\r\n\r\n"
        "; When an item runs out: 1 = the next one of the same kind takes its place, such as regular healing\r\n"
        "; potions after the minor ones. 0 = the slot stays empty.\r\n"
        "AutoRefill=1\r\n\r\n"
        "; Position of the center of the last slot (0 = left or top, 1 = right or bottom). Size: 0.5 to 2.\r\n"
        "X=0.955\r\n"
        "Y=0.925\r\n"
        "Size=1.0\r\n\r\n"
        "; Vertical = one above the other, Horizontal = side by side\r\n"
        "Layout=Vertical\r\n";
    DWORD written = 0;
    WriteFile(h, text, sizeof(text) - 1, &written, nullptr);
    CloseHandle(h);
}

Settings ReadNow() {
    Settings r;
    r.enabled = Setting(L"Enabled", "1") != "0";
    r.key[0] = pk::ReadKeys(Setting(L"Key1", "H"));
    r.key[1] = pk::ReadKeys(Setting(L"Key2", "G"));
    r.autoRefill = Setting(L"AutoRefill", "1") != "0";
    r.x = NumberOf(L"X", 0.955f, 0.0f, 1.0f);
    r.y = NumberOf(L"Y", 0.925f, 0.0f, 1.0f);
    r.size = NumberOf(L"Size", 1.0f, 0.5f, 2.0f);
    r.sideBySide = _stricmp(Setting(L"Layout", "Vertical").c_str(), "Horizontal") == 0;
    return r;
}

FILETIME FileDate() {
    WIN32_FILE_ATTRIBUTE_DATA d = {};
    GetFileAttributesExW(g_path.c_str(), GetFileExInfoStandard, &d);
    return d.ftLastWriteTime;
}

void ReadItems(uint32_t (&items)[kSlots]) {
    for (int i = 0; i < kSlots; ++i)
        items[i] = strtoul(ValueOf(g_items, L"Items", (L"Slot" + std::to_wstring(i + 1)).c_str(), "0").c_str(), nullptr, 16);
}

void WriteItems(const uint32_t (&items)[kSlots]) {
    for (int i = 0; i < kSlots; ++i) {
        wchar_t hex[16];
        swprintf_s(hex, L"%08X", items[i]);
        WritePrivateProfileStringW(L"Items", (L"Slot" + std::to_wstring(i + 1)).c_str(), hex, g_items.c_str());
    }
}

}  // namespace settings
