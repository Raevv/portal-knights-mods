// Checks the lists that the real mods give to the "Mods" tab, against their default files:
// same names, same default values, nothing forgotten.
#include <windows.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <set>
#include <string>

#include "../../shared/sdk/PKMod.h"

int g_failures = 0;
void Fail(const char* mod, const std::string& what) {
    printf("FAIL  %s: %s\n", mod, what.c_str());
    ++g_failures;
}

// Free text, or only useful to look for a problem: these stay in the files.
const std::set<std::string> kOnlyInFile = {
    "Stash.Keep", "Stash.Ignore", "Craft.Ignore", "Sort.Order",
    "Debug.View", "Debug.LogTimings", "Debug.CaptureFolder", "Debug.SkyDepth",
};

bool Same(const PKSetting& s, const std::string& value) {
    if (s.type != PK_SETTING_SLIDER) return value == s.defaultValue;
    return std::fabs(atof(value.c_str()) - atof(s.defaultValue)) < 1e-6;
}

void CheckMod(const char* dll, const char* file) {
    HMODULE m = LoadLibraryA(dll);
    const auto get = m ? (tPK_GetSettings)GetProcAddress(m, "PK_GetSettings") : nullptr;
    PKSettingsPage page = {sizeof(PKSettingsPage)};
    if (!get || !get(&page) || page.settingSize != sizeof(PKSetting)) return Fail(dll, "no settings");
    if (strcmp(page.file, file) != 0) Fail(dll, "wrong file");
    char path[MAX_PATH];
    GetFullPathNameA((std::string("config\\") + file).c_str(), MAX_PATH, path, nullptr);

    std::set<std::string> listed;
    for (unsigned i = 0; i < page.count; ++i) {
        const PKSetting& s = page.settings[i];
        if (s.type == PK_SETTING_HEADER) continue;
        const std::string id = std::string(s.section) + "." + s.key;
        if (!listed.insert(id).second) Fail(dll, id + " is listed twice");
        char value[256];
        GetPrivateProfileStringA(s.section, s.key, "", value, 256, path);
        // Craft adds these two keys to its file on the first launch.
        if (!*value) Fail(dll, id + " is not in the default file");
        else if (!Same(s, value)) Fail(dll, id + ": default " + s.defaultValue + ", but " + value + " in the file");
        if (s.type == PK_SETTING_SLIDER && (atof(s.defaultValue) < s.minimum || atof(s.defaultValue) > s.maximum)) Fail(dll, id + ": default outside the slider");
        if (s.type == PK_SETTING_CHOICE && ("|" + std::string(s.options) + "|").find("|" + std::string(s.defaultValue) + "|") == std::string::npos) Fail(dll, id + ": default not in the options");
    }
    // Conditions must name a setting of the list.
    for (unsigned i = 0; i < page.count; ++i) {
        std::string c = page.settings[i].onlyIf ? page.settings[i].onlyIf : "";
        for (size_t a = 0; a < c.size();) {
            const size_t b = std::min(c.find('&', a), c.size());
            const std::string id = c.substr(a, c.find('=', a) - a);
            if (!listed.count(id)) Fail(dll, "condition on " + id + ", which is not listed");
            a = b + 1;
        }
    }
    char sections[2048], lines[8192];
    GetPrivateProfileSectionNamesA(sections, sizeof(sections), path);
    for (const char* s = sections; *s; s += strlen(s) + 1) {
        if (!strcmp(s, "Names")) continue;  // names of chests, free text
        GetPrivateProfileSectionA(s, lines, sizeof(lines), path);
        for (const char* l = lines; *l; l += strlen(l) + 1) {
            const std::string id = std::string(s) + "." + std::string(l, strcspn(l, "="));
            if (*l != ';' && !listed.count(id) && !kOnlyInFile.count(id)) Fail(dll, id + " is missing from the tab");
        }
    }
    printf("OK    %s: %d settings\n", page.name, (int)listed.size());
}

int main() {
    setvbuf(stdout, nullptr, _IONBF, 0);
    CheckMod("pk-graphics.dll", "pk-graphics.ini");
    CheckMod("PK_Compass.dll", "pk_compass.ini");
    CheckMod("PK_Relief.dll", "pk_relief.ini");
    CheckMod("PK_Stash.dll", "pk_stash.ini");
    CheckMod("PK_Sort.dll", "pk_sort.ini");
    CheckMod("PK_Craft.dll", "pk_craft.ini");
    CheckMod("Better_Movement.dll", "better_movement.ini");
    CheckMod("PK_QuickSlots.dll", "pk_quick_slots.ini");
    return g_failures != 0;
}
