// The settings shown in the "Mods" tab, and the ini files behind them.
//
// Each mod gives its own list (PK_GetSettings, see PKMod.h). Nothing here is about a mod in
// particular. New values are written to the mod's file, which the mod reads again while playing.
#pragma once
#include <windows.h>
#include <mutex>
#include <string>
#include <vector>

#include "PKMod.h"

namespace catalog {

struct Condition { std::wstring section, key; std::string value; };

struct Item {
    int type = PK_SETTING_HEADER;
    std::string label;
    std::wstring section, key;
    std::string initial;                 // when the file does not say
    float low = 0, high = 1, step = 0;   // slider and color
    int decimals = 0;
    std::vector<std::string> options;    // choice: values written to the file
    std::vector<Condition> conditions;   // shown only if all of them are true

    // Under Lock().
    std::string value;                   // text of the file
    float raw[3] = {};                   // slider (first one) and color, not rounded
    bool dirty = false;                  // must be written

    // Only used by the drawing thread. The game keeps pointers to these
    // texts until the end of the frame.
    std::string shown[3];
    std::string custom;                  // choice: value that is not in the options
};

struct Mod {
    std::string name;
    std::wstring file;
    std::vector<Item> items;
    bool read = false;                   // file thread only
    FILETIME date = {};                  // file thread only
};

// Asks a loaded mod for its settings. Before Start() only. False if it has none.
bool Add(HMODULE mod, const char* modName);

std::mutex& Lock();
std::vector<Mod>& Mods();  // the list itself does not change after Start()

bool Visible(const Mod& mod, const Item& item);
std::string Rounded(const Item& item, float value);  // as shown and as written
void Set(Item& item, const std::string& value);      // new value chosen by the player
void SetNumber(Item& item, int part, float value);

void Start(const std::wstring& configFolder);
void Stop();  // writes what is left

}  // namespace catalog
