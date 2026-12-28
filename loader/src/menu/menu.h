// The "Mods" tab in the settings of the game. It starts empty: each mod adds its own entry.
#pragma once
#include <string>
#include <vector>

#include "mod_manager.h"

namespace menu {
// Once the mods are running. If the game is not recognized, there is no tab and the mods still work.
void Start(const std::vector<LoadedMod>& mods, const std::wstring& configFolder);
// Before the mods are unloaded.
void Stop();
}
