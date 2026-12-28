// The settings of the other mods: what the tab shows, and the ini files behind it.
//
// This mod never talks to the other mods. It writes their settings files, which they
// already read again while playing.
#pragma once
#include <windows.h>
#include <mutex>
#include <string>
#include <vector>

namespace catalog {

enum class Kind { Header, Toggle, Slider, Choice, Color };

struct Condition { const wchar_t* section; const wchar_t* key; const char* value; };

struct Item {
    Kind kind = Kind::Header;
    const char* label = "";
    const wchar_t* section = L"";
    const wchar_t* key = L"";
    std::string initial;                 // when the file does not say
    float low = 0, high = 1, step = 0;   // Slider and Color
    int decimals = 0;
    std::vector<std::string> options;    // Choice: values written to the file
    std::vector<Condition> conditions;   // shown only if all of them are true

    // Under Lock().
    std::string value;                   // text of the file
    float raw[3] = {};                   // Slider (first one) and Color, not rounded
    bool dirty = false;                  // must be written

    // Only used by the drawing thread. The game keeps pointers to these
    // texts until the end of the frame.
    std::string shown[3];
    std::string custom;                  // Choice: value that is not in the options
};

struct Mod {
    const char* name;
    const wchar_t* dll;
    const wchar_t* ini;
    std::vector<Item> items;
    bool loaded = false;                 // under Lock()
    bool read = false;                   // the fields below: file thread only
    FILETIME date = {};
};

std::mutex& Lock();
std::vector<Mod>& Mods();
bool AnyLoaded();

bool Visible(const Mod& mod, const Item& item);
std::string Rounded(const Item& item, float value);  // as shown and as written
void Set(Item& item, const std::string& value);      // new value chosen by the player
void SetNumber(Item& item, int part, float value);

void Start(const std::wstring& configFolder);
void Stop();  // writes what is left

}  // namespace catalog
