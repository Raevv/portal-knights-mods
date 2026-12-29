// Short way to list the settings of a mod for the "Mods" tab. See docs/MOD-SETTINGS.md.
//
//   static const PKSetting kSettings[] = {
//       pk::Toggle("Enabled", "MyMod", "Enabled", "1"),
//       pk::Slider("Distance (blocks)", "MyMod", "Distance", "30", 1, 200, 1),
//   };
//   PK_SETTINGS("My Mod", "my_mod.ini", kSettings)
#pragma once
#include "PKMod.h"

namespace pk {

constexpr PKSetting Header(const char* label, const char* onlyIf = nullptr) {
    return {PK_SETTING_HEADER, label, "", "", "", 0, 0, 0, nullptr, onlyIf};
}
constexpr PKSetting Toggle(const char* label, const char* section, const char* key, const char* defaultValue, const char* onlyIf = nullptr) {
    return {PK_SETTING_TOGGLE, label, section, key, defaultValue, 0, 0, 0, nullptr, onlyIf};
}
constexpr PKSetting Slider(const char* label, const char* section, const char* key, const char* defaultValue,
                           float minimum, float maximum, float step, const char* onlyIf = nullptr) {
    return {PK_SETTING_SLIDER, label, section, key, defaultValue, minimum, maximum, step, nullptr, onlyIf};
}
constexpr PKSetting Choice(const char* label, const char* section, const char* key, const char* defaultValue,
                           const char* options, const char* onlyIf = nullptr) {
    return {PK_SETTING_CHOICE, label, section, key, defaultValue, 0, 0, 0, options, onlyIf};
}
constexpr PKSetting Key(const char* label, const char* section, const char* key, const char* defaultValue, const char* onlyIf = nullptr) {
    return Choice(label, section, key, defaultValue, "F1|F2|F3|F4|F5|F6|F7|F8|F9|F10|F11|F12", onlyIf);
}
// Any key or mouse button, chosen like in the key bindings of the game. Read it with PKKeys.h.
constexpr PKSetting Binding(const char* label, const char* section, const char* key, const char* defaultValue, const char* onlyIf = nullptr) {
    return {PK_SETTING_KEYS, label, section, key, defaultValue, 0, 0, 0, nullptr, onlyIf};
}
constexpr PKSetting Color(const char* label, const char* section, const char* key, const char* defaultValue, const char* onlyIf = nullptr) {
    return {PK_SETTING_COLOR, label, section, key, defaultValue, 0, 255, 1, nullptr, onlyIf};
}

}  // namespace pk

#define PK_SETTINGS(modName, fileName, list)                              \
    PK_MOD_EXPORT bool PK_GetSettings(PKSettingsPage* page) {             \
        if (!page || page->size < sizeof(PKSettingsPage)) return false;   \
        page->settingSize = sizeof(PKSetting);                            \
        page->name = modName;                                             \
        page->file = fileName;                                            \
        page->settings = list;                                            \
        page->count = (unsigned int)(sizeof(list) / sizeof(list[0]));     \
        return true;                                                      \
    }
