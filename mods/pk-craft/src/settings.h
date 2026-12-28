// Settings: mods\config\pk_craft.ini.
#pragma once
#include <windows.h>
#include <map>
#include <string>
#include <vector>

namespace settings {

struct Settings {
    bool enabled = true;
    bool automatic = true;  // the menu counts the chests, crafting takes from them
    int key = 0;          // Windows key code, 0 = none
    std::string keyText;
    float distance = 30.0f;  // in blocks
    std::vector<std::string> ignored;  // type names or model hashes, in lower case
    std::map<uint32_t, std::string> names;  // model -> name given by the user
};

void Prepare(const std::wstring& path_);  // creates the file, or adds [Names] to it if missing
Settings ReadNow();
bool Disable();  // writes Enabled=0: stays disabled after a restart
FILETIME FileDate();  // changes when the file is saved
bool Ignore(const Settings& r, const std::string& name_, uint32_t model);

}  // namespace settings
