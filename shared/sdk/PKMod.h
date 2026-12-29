#pragma once
#include <windows.h>

#ifdef __cplusplus
extern "C" {
#endif

// Mod Metadata
struct PKModInfo {
    const char* name;
    const char* version;
    const char* author;
    const char* description;
};

// Standard Lifecycle Function Signatures
typedef void (*tPK_GetModInfo)(PKModInfo* pOutInfo);
typedef bool (*tPK_ModInit)();
typedef void (*tPK_ModShutdown)();

#define PK_MOD_EXPORT extern "C" __declspec(dllexport)

// ---------------------------------------------------------------------------
// LOCAL ADDITION: the "Mods" tab in the settings of the game.
//
// A mod that exports PK_GetSettings gets its own entry in the tab. The loader draws the settings
// and writes the new values to the mod's file in mods\config. The mod only has to read its file
// again when it changes. PKSettings.h makes the list easier to write; see docs/MOD-SETTINGS.md.
// ---------------------------------------------------------------------------
enum PKSettingType {
    PK_SETTING_HEADER = 0,  // title between two groups: only "label"
    PK_SETTING_TOGGLE = 1,  // writes 1 or 0
    PK_SETTING_SLIDER = 2,  // number from "minimum" to "maximum"
    PK_SETTING_CHOICE = 3,  // one of the "options"
    PK_SETTING_COLOR  = 4,  // three sliders, writes red,green,blue from 0 to 255
    PK_SETTING_KEYS   = 5,  // row of the game's key bindings: "R", "R,MouseButton4" or "None" (PKKeys.h)
};

struct PKSetting {
    int type;
    const char* label;         // shown to the player (UTF-8)
    const char* section;       // [section] of the file
    const char* key;
    const char* defaultValue;  // when the file does not have the key
    float minimum, maximum, step;
    const char* options;       // "Low|Medium|High"
    const char* onlyIf;        // hidden unless "Section.Key=Value" (several: joined by &), or nullptr
};

struct PKSettingsPage {
    unsigned int size;         // set by the loader: sizeof(PKSettingsPage)
    unsigned int settingSize;  // set by the mod: sizeof(PKSetting)
    const char* name;          // name in the list of mods. nullptr = the one of PK_GetModInfo
    const char* file;          // name of the file in mods\config, such as "my_mod.ini"
    const PKSetting* settings; // must stay valid while the mod is loaded
    unsigned int count;
};

// Optional. Called once, after PK_ModInit has returned true.
typedef bool (*tPK_GetSettings)(PKSettingsPage* pOutPage);

#ifdef __cplusplus
}
#endif
