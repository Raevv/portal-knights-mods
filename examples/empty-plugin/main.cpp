// Starting point for a new mod. It does not change the game: it writes a line to
// mods\logs\pk_empty.log, and adds two settings to the Mods tab in the settings of the game.
#include <windows.h>

#include "PKMod.h"
#include "PKSettings.h"
#include "logger.h"

// Optional: the entry of this mod in the Mods tab. See docs/MOD-SETTINGS.md.
static const PKSetting kSettings[] = {
    pk::Toggle("Enabled", "Empty", "Enabled", "1"),
    pk::Slider("Distance (blocks)", "Empty", "Distance", "30", 1, 200, 1, "Empty.Enabled=1"),
};
PK_SETTINGS("PK Empty", "pk_empty.ini", kSettings)

PK_MOD_EXPORT void PK_GetModInfo(PKModInfo* info) {
    if (!info) return;
    info->name        = "PK Empty";
    info->version     = "0.1.0";
    info->author      = "Your name";
    info->description = "Starting point, changes nothing.";
}

// Called when the game starts. Return false if the mod cannot work.
PK_MOD_EXPORT bool PK_ModInit() {
    Logger::Initialize(false, "pk_empty.log");
    LOG_INFO("Empty plugin loaded.");
    return true;
}

// Called when the loader stops the mods.
PK_MOD_EXPORT void PK_ModShutdown() { Logger::Shutdown(); }
