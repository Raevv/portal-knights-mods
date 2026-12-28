#include "settings.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cwchar>

namespace settings {
namespace {

std::wstring g_pathW;

std::string ValueOf(const wchar_t* keyName) {
    wchar_t wide[1024];
    char text_[2048];
    GetPrivateProfileStringW(L"Craft", keyName, L"", wide, 1024, g_pathW.c_str());
    if (!WideCharToMultiByte(CP_UTF8, 0, wide, -1, text_, sizeof(text_), nullptr, nullptr)) return "";
    return text_;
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

// Lower case, without spaces around it.
std::string Trim(std::string s) {
    const size_t a = s.find_first_not_of(" \t"), b = s.find_last_not_of(" \t");
    if (a == std::string::npos) return "";
    s = s.substr(a, b - a + 1);
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return (char)std::tolower(c); });
    return s;
}

}  // namespace

void Prepare(const std::wstring& path_) {
    g_pathW = path_;
    std::string text_;
    if (GetFileAttributesW(path_.c_str()) == INVALID_FILE_ATTRIBUTES) text_ =
        "; Craft with nearby chests. Changes apply in game as soon as this file is saved.\r\n"
        "; To restore the defaults, delete this file and restart the game.\r\n\r\n"
        "[Craft]\r\n"
        "; 1 = enabled, 0 = disabled. The mod sets 0 by itself if item totals ever stop matching.\r\n"
        "Enabled=1\r\n\r\n"
        "; Maximum chest distance, in blocks (1 to 500)\r\n"
        "Distance=30\r\n\r\n"
        "; Storage types to ignore, separated by commas: the name or the model\r\n"
        "; written in mods\\logs\\pk_craft_contents.txt. Example: Ignore=Chest II, 1A2B3C4D\r\n"
        "Ignore=\r\n";
    wchar_t start[8];
    if (GetPrivateProfileSectionW(L"Names", start, 8, path_.c_str()) == 0) text_ +=
        "\r\n[Names]\r\n"
        "; Name of each storage model. Add one line per unknown type.\r\n"
        "AE396D78=Chest\r\n"
        "B2AA564E=Cupboard\r\n";
    if (!text_.empty()) {
    HANDLE h = CreateFileW(path_.c_str(), FILE_APPEND_DATA, 0, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return;
    DWORD written_ = 0;
    WriteFile(h, text_.data(), (DWORD)text_.size(), &written_, nullptr);
    CloseHandle(h);
    }
    // Added to [Craft], without touching the rest of the file.
    if (ValueOf(L"Automatic").empty()) WritePrivateProfileStringW(L"Craft", L"Automatic", L"1", path_.c_str());
    if (ValueOf(L"Key").empty()) WritePrivateProfileStringW(L"Craft", L"Key", L"F7", path_.c_str());
}

Settings ReadNow() {
    Settings r;
    r.enabled = ValueOf(L"Enabled") != "0";
    r.automatic = ValueOf(L"Automatic") != "0";
    r.keyText = ValueOf(L"Key");
    r.key = KeyCode(r.keyText);
    std::string d = ValueOf(L"Distance");
    std::replace(d.begin(), d.end(), ',', '.');
    char* end_ = nullptr;
    const float f = strtof(d.c_str(), &end_);
    if (end_ != d.c_str() && f == f) r.distance = std::min(500.0f, std::max(1.0f, f));
    const std::string list_ = ValueOf(L"Ignore") + ",";
    for (size_t a = 0, b; (b = list_.find(',', a)) != std::string::npos; a = b + 1) {
        const std::string word = Trim(list_.substr(a, b - a));
        if (!word.empty()) r.ignored.push_back(word);
    }
    wchar_t section[8192];
    GetPrivateProfileSectionW(L"Names", section, 8192, g_pathW.c_str());
    for (const wchar_t* p = section; *p; p += wcslen(p) + 1) {
        const wchar_t* equal_ = wcschr(p, L'=');
        const uint32_t model = (uint32_t)wcstoul(p, nullptr, 16);
        char name_[128];
        if (equal_ && model && WideCharToMultiByte(CP_UTF8, 0, equal_ + 1, -1, name_, sizeof(name_), nullptr, nullptr) && name_[0])
            r.names[model] = name_;
    }
    return r;
}

bool Disable() { return WritePrivateProfileStringW(L"Craft", L"Enabled", L"0", g_pathW.c_str()) != 0; }

FILETIME FileDate() {
    WIN32_FILE_ATTRIBUTE_DATA d = {};
    GetFileAttributesExW(g_pathW.c_str(), GetFileExInfoStandard, &d);
    return d.ftLastWriteTime;
}

bool Ignore(const Settings& r, const std::string& name_, uint32_t model) {
    char hex[16];
    snprintf(hex, sizeof(hex), "%08x", model);
    const std::string n = Trim(name_);
    return std::any_of(r.ignored.begin(), r.ignored.end(),
                       [&](const std::string& word) { return word == hex || (!n.empty() && word == n); });
}

}  // namespace settings
