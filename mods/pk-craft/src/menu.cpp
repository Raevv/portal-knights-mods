// Settings shown in the "Mods" tab of the game. The loader draws them and writes pk_craft.ini;
// settings.cpp reads it again while playing. Same names and defaults as in settings.cpp.
#include "PKSettings.h"

namespace {
constexpr PKSetting kSettings[] = {
    pk::Toggle("Enabled", "Craft", "Enabled", "1"),
    pk::Toggle("Craft directly from chests", "Craft", "Automatic", "1"),
    pk::Key("Key: only fetch the items", "Craft", "Key", "F7"),
    pk::Slider("Chest detection radius (blocks)", "Craft", "Distance", "30", 1, 200, 1),
};
}  // namespace

PK_SETTINGS("PK Craft", "pk_craft.ini", kSettings)
