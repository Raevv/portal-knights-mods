#include "settings.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>

namespace settings {
namespace {

std::wstring g_pathW;

std::string ValueOf(const wchar_t* keyName) {
    wchar_t wide[2048];
    char text_[4096];
    GetPrivateProfileStringW(L"Stash", keyName, L"", wide, 2048, g_pathW.c_str());
    return WideCharToMultiByte(CP_UTF8, 0, wide, -1, text_, sizeof(text_), nullptr, nullptr) ? text_ : "";
}
std::string LowerCase(std::string s) {
    const size_t a = s.find_first_not_of(" \t"), b = s.find_last_not_of(" \t");
    if (a == std::string::npos) return "";
    s = s.substr(a, b - a + 1);
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return (char)std::tolower(c); });
    return s;
}
std::vector<std::string> List(const wchar_t* keyName) {
    std::vector<std::string> l;
    const std::string v = ValueOf(keyName) + ",";
    for (size_t a = 0, b; (b = v.find(',', a)) != std::string::npos; a = b + 1) {
        const std::string word = LowerCase(v.substr(a, b - a));
        if (!word.empty()) l.push_back(word);
    }
    return l;
}
float NumberOf(const wchar_t* keyName, float fallback, float minValue, float maxValue) {
    std::string v = ValueOf(keyName);
    std::replace(v.begin(), v.end(), ',', '.');
    char* end_ = nullptr;
    const float f = strtof(v.c_str(), &end_);
    return end_ == v.c_str() || !(f == f) ? fallback : std::min(maxValue, std::max(minValue, f));
}
// F1 to F12, A to Z, 0 to 9. Otherwise 0.
int KeyCode(const std::string& name_) {
    if (name_.size() == 1) {
        const char c = (char)std::toupper((unsigned char)name_[0]);
        if ((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')) return c;
    } else if (name_.size() >= 2 && name_.size() <= 3 && (name_[0] == 'F' || name_[0] == 'f')) {
        const int n = atoi(name_.c_str() + 1);
        if (n >= 1 && n <= 12 && std::to_string(n) == name_.substr(1)) return VK_F1 + n - 1;
    }
    return 0;
}

}  // namespace

bool Settings::Keeps(uint16_t itemNumber) const {
    return std::find(keep.begin(), keep.end(), std::to_string(itemNumber)) != keep.end();
}
bool Settings::IgnoresModel(uint32_t model) const {
    char hex[16];
    snprintf(hex, sizeof(hex), "%08x", model);
    return std::find(ignored.begin(), ignored.end(), hex) != ignored.end();
}

void Prepare(const std::wstring& path_) {
    g_pathW = path_;
    HANDLE h = CreateFileW(path_.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return;  // already exists
    const char text_[] =
        "; Stash your backpack into nearby chests. Changes apply in game as soon as this file is saved.\r\n"
        "; To restore the defaults, delete this file and restart the game.\r\n\r\n"
        "[Stash]\r\n"
        "; 1 = enabled, 0 = disabled. The mod sets 0 by itself if item totals ever stop matching.\r\n"
        "Enabled=1\r\n\r\n"
        "; Key, with the inventory open: F1 to F12, A to Z or 0 to 9.\r\n"
        "Key=F6\r\n\r\n"
        "; Maximum chest distance, in blocks (1 to 500)\r\n"
        "Distance=30\r\n\r\n"
        "; 1 = also stash the hotbar\r\n"
        "Hotbar=0\r\n\r\n"
        "; Items you always want to keep: item numbers, separated by commas. The number of an item\r\n"
        "; is written in mods\\logs\\pk_stash.log when it is stashed. Example: Keep=922, 199\r\n"
        "Keep=\r\n\r\n"
        "; Chests that must not be filled: models written in mods\\logs\\pk_stash.log. Example: Ignore=490B2251\r\n"
        "Ignore=\r\n\r\n"
        "; Button: 1 = shown. Position of its center (0 = left or top, 1 = right or bottom). Size: 0.5 to 3.\r\n"
        "Button=1\r\nButtonX=0.90\r\nButtonY=0.42\r\nButtonSize=1.0\r\n";
    DWORD written = 0;
    WriteFile(h, text_, sizeof(text_) - 1, &written, nullptr);
    CloseHandle(h);
}

Settings ReadNow() {
    Settings r;
    r.enabled = ValueOf(L"Enabled") != "0";
    r.keyText = ValueOf(L"Key");
    r.key = KeyCode(r.keyText);
    r.distance = NumberOf(L"Distance", 30.0f, 1.0f, 500.0f);
    r.includeHotbar = ValueOf(L"Hotbar") == "1";
    r.keep = List(L"Keep");
    r.ignored = List(L"Ignore");
    r.button = ValueOf(L"Button") != "0";
    r.buttonX = NumberOf(L"ButtonX", 0.90f, 0.0f, 1.0f);
    r.buttonY = NumberOf(L"ButtonY", 0.42f, 0.0f, 1.0f);
    r.buttonSize = NumberOf(L"ButtonSize", 1.0f, 0.5f, 3.0f);
    return r;
}

FILETIME FileDate() {
    WIN32_FILE_ATTRIBUTE_DATA d = {};
    GetFileAttributesExW(g_pathW.c_str(), GetFileExInfoStandard, &d);
    return d.ftLastWriteTime;
}

bool Disable() { return WritePrivateProfileStringW(L"Stash", L"Enabled", L"0", g_pathW.c_str()) != 0; }

}  // namespace settings
