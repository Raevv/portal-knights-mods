// Small plugins for menu_test. test_graphics and test_stash get the real lists of settings of
// these mods (menu.cpp). The others declare unusual or wrong lists.
#include "PKSettings.h"

PK_MOD_EXPORT void PK_GetModInfo(PKModInfo* info) {
    info->name = "Unusual Mod";
    info->version = "1";
    info->author = "test";
    info->description = "test";
}
PK_MOD_EXPORT bool PK_ModInit() { return true; }

#if defined(BAD_SETTINGS)
// Outside mods\config: must be refused.
static const PKSetting kSettings[] = {pk::Toggle("Danger", "A", "B", "1")};
PK_SETTINGS("Bad Mod", "..\\danger.ini", kSettings)
#elif defined(UNUSUAL_SETTINGS)
// Built with a later PKSetting that has one more field, no name, and wrong lines in the list.
struct LaterSetting : PKSetting { const char* somethingNew; };
static const LaterSetting kSettings[] = {
    {pk::Slider("Backwards", "A", "Backwards", "1", 5, 1, 1), "x"},
    {pk::Toggle(nullptr, "A", "NoLabel", "1"), "x"},
    {pk::Choice("No options", "A", "NoOptions", "1", ""), "x"},
    {pk::Slider("Good", "A.B", "Good", "3", 1, 5, 1), "x"},
    {pk::Toggle("Only if good is 4", "A.B", "Other", "1", "A.B.Good=4"), "x"},
};
PK_MOD_EXPORT bool PK_GetSettings(PKSettingsPage* page) {
    page->settingSize = sizeof(LaterSetting);
    page->file = "unusual.ini";
    page->settings = kSettings;
    page->count = 5;
    return true;
}
#endif
