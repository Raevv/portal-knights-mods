#include "settings.h"

#include <cstdlib>

namespace settings {
namespace {

std::wstring g_pathW;

std::string ValueOf(const wchar_t* keyName) {
    wchar_t wide[1024];
    char text_[1024];
    GetPrivateProfileStringW(L"Sort", keyName, L"", wide, 1024, g_pathW.c_str());
    if (!WideCharToMultiByte(CP_UTF8, 0, wide, -1, text_, sizeof(text_), nullptr, nullptr)) return "";
    return text_;
}

void AppendText(const std::string& s) {
    HANDLE h = CreateFileW(g_pathW.c_str(), FILE_APPEND_DATA, 0, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return;
    DWORD written_ = 0;
    WriteFile(h, s.data(), (DWORD)s.size(), &written_, nullptr);
    CloseHandle(h);
}

float NumberOf(const wchar_t* keyName, float fallback, float minValue, float maxValue) {
    std::string v = ValueOf(keyName);
    for (char& c : v) if (c == ',') c = '.';
    char* end_ = nullptr;
    const float f = strtof(v.c_str(), &end_);
    return end_ == v.c_str() || !(f == f) ? fallback : f < minValue ? minValue : f > maxValue ? maxValue : f;
}

// F1 to F12, A to Z, 0 to 9. Otherwise 0.
int KeyCode(const std::string& name_) {
    if (name_.size() == 1) {
        const char c = (char)toupper((unsigned char)name_[0]);
        if ((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')) return c;
    } else if (name_.size() <= 3 && (name_[0] == 'F' || name_[0] == 'f')) {
        const int n = atoi(name_.c_str() + 1);
        if (n >= 1 && n <= 12 && std::to_string(n) == name_.substr(1)) return VK_F1 + n - 1;
    }
    return 0;
}

}  // namespace

void Prepare(const std::wstring& path_) {
    g_pathW = path_;
    if (GetFileAttributesW(path_.c_str()) == INVALID_FILE_ATTRIBUTES)
        AppendText(std::string(
            "; Backpack sorting settings. Changes apply in game as soon as this file is saved.\r\n"
            "; To restore the defaults, delete this file and restart the game.\r\n\r\n[Sort]\r\n"
            "; Order of the groups, from the start to the end of the backpack. A missing group goes last.\r\n"
            "Order=") + sort_plan::kDefaultOrder + "\r\n");
    // [Sort] is the only section: a line added at the end belongs to it.
    if (ValueOf(L"Key").empty())
        AppendText("\r\n; Key that starts sorting, with the backpack open: F1 to F12 (recommended), A to Z or 0 to 9.\r\nKey=F8\r\n");
    if (ValueOf(L"Enabled").empty())
        AppendText("\r\n; 1 = enabled, 0 = disabled.\r\n"
                "; The mod sets 0 by itself if item totals ever stop matching.\r\nEnabled=1\r\n");
    if (ValueOf(L"Button").empty())
        AppendText("\r\n; Sort button on screen when the backpack is open: 1 = yes, 0 = no.\r\nButton=1\r\n"
                "; Position of its center: 0 = left or top, 1 = right or bottom. Size: 0.5 to 3.\r\n"
                "ButtonX=0.90\r\nButtonY=0.27\r\nButtonSize=1.5\r\n");
}

Settings ReadNow() {
    Settings r;
    r.order_ = sort_plan::ReadOrder(ValueOf(L"Order").c_str());
    r.keyText = ValueOf(L"Key");
    r.key = KeyCode(r.keyText);
    r.enabled = ValueOf(L"Enabled") == "1";
    r.button = ValueOf(L"Button") != "0";
    r.buttonX = NumberOf(L"ButtonX", 0.90f, 0.0f, 1.0f);
    r.buttonY = NumberOf(L"ButtonY", 0.27f, 0.0f, 1.0f);
    r.buttonSize = NumberOf(L"ButtonSize", 1.5f, 0.5f, 3.0f);
    return r;
}

FILETIME FileDate() {
    WIN32_FILE_ATTRIBUTE_DATA d = {};
    GetFileAttributesExW(g_pathW.c_str(), GetFileExInfoStandard, &d);
    return d.ftLastWriteTime;
}

bool Disable() { return WritePrivateProfileStringW(L"Sort", L"Enabled", L"0", g_pathW.c_str()) != 0; }

}  // namespace settings
