// Settings: mods\config\better_movement.ini.
#pragma once
#include <windows.h>
#include <string>

#include "PKKeys.h"

namespace settings {

struct Settings {
    bool enabled = true;
    pk::Keys sprint, dodge;
    float speed = 1.5f;           // 1 = normal
    bool jumpWhenLocked = true;
    bool lockMarked = true;       // the lock key also takes the enemy with the arrow
};

void Prepare(const std::wstring& path);  // creates the file if it is missing
Settings ReadNow();
FILETIME FileDate();

}  // namespace settings
