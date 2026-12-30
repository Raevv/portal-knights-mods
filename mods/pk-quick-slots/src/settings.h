// Settings: mods\config\pk_quick_slots.ini. Items of the slots: mods\config\pk_quick_slots_items.ini.
#pragma once
#include <windows.h>
#include <cstdint>
#include <string>

#include "PKKeys.h"

constexpr int kSlots = 2;

namespace settings {

struct Settings {
    bool enabled = true;
    pk::Keys key[kSlots];
    bool autoRefill = true;
    float x = 0.955f, y = 0.925f;  // center of the last slot
    float size = 1.0f;
    bool sideBySide = false;
};

void Prepare(const std::wstring& configFolder);  // creates the settings file if it is missing
Settings ReadNow();
FILETIME FileDate();

void ReadItems(uint32_t (&items)[kSlots]);
void WriteItems(const uint32_t (&items)[kSlots]);

}  // namespace settings
