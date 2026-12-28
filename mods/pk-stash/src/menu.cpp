// Settings shown in the "Mods" tab of the game. The loader draws them and writes pk_stash.ini;
// settings.cpp reads it again while playing. Same names and defaults as in settings.cpp.
#include "PKSettings.h"

namespace {
constexpr PKSetting kSettings[] = {
    pk::Toggle("Enabled", "Stash", "Enabled", "1"),
    pk::Key("Key", "Stash", "Key", "F6"),
    pk::Slider("Chest detection radius (blocks)", "Stash", "Distance", "30", 1, 200, 1),
    pk::Toggle("Also stash the hotbar", "Stash", "Hotbar", "0"),
    pk::Header("Button"),
    pk::Toggle("Show the button", "Stash", "Button", "1"),
    pk::Slider("Position X (left to right)", "Stash", "ButtonX", "0.90", 0, 1, 0.005f, "Stash.Button=1"),
    pk::Slider("Position Y (top to bottom)", "Stash", "ButtonY", "0.42", 0, 1, 0.005f, "Stash.Button=1"),
    pk::Slider("Size", "Stash", "ButtonSize", "1.0", 0.5f, 3, 0.05f, "Stash.Button=1"),
};
}  // namespace

PK_SETTINGS("PK Stash", "pk_stash.ini", kSettings)
