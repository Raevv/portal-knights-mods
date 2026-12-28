// Settings: mods\config\pk_stash.ini.
#pragma once
#include <windows.h>
#include <string>
#include <vector>

namespace settings {

struct Settings {
    bool enabled = true;
    int key = 0;  // Windows key code, 0 = none
    std::string keyText;
    float distance = 30.0f;  // in blocks
    bool includeHotbar = false;
    std::vector<std::string> keep;   // item numbers
    std::vector<std::string> ignored;  // chest models, in lower case
    bool button = true;
    float buttonX = 0.90f, buttonY = 0.42f, buttonSize = 1.0f;

    bool Keeps(uint16_t itemNumber) const;
    bool IgnoresModel(uint32_t model) const;
};

void Prepare(const std::wstring& path_);  // creates the file if it is missing
Settings ReadNow();
FILETIME FileDate();
bool Disable();  // writes Enabled=0

}  // namespace settings
