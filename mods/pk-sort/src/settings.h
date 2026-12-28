// Sorting settings: mods\config\pk_sort.ini.
#pragma once
#include <windows.h>
#include <string>

#include "sort_plan.h"

namespace settings {

struct Settings {
    int key = 0;  // Windows code of the key, 0 = none
    std::string keyText;
    bool enabled = false;
    sort_plan::Order order_;
    bool button = true;
    float buttonX = 0.90f, buttonY = 0.27f, buttonSize = 1.5f;
};

// Creates the file, or adds the missing lines to it without touching the others.
void Prepare(const std::wstring& path_);
Settings ReadNow();
FILETIME FileDate();  // changes when the file is saved

// Writes Enabled=0: sorting stays disabled, even after a restart.
bool Disable();

}  // namespace settings
