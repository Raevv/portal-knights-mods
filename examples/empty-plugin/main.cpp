// Starting point for a new mod. It does not change the game: it only writes a
// line to mods\logs\pk_empty.log, to prove that the loader found it.
#include <windows.h>

#include "PKMod.h"
#include "logger.h"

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
