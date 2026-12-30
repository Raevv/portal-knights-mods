// Settings shown in the "Mods" tab of the game. The loader draws them and writes pk_relief.ini;
// main.cpp reads it again while playing. Same names and defaults as there.
#include "PKSettings.h"

namespace {
constexpr PKSetting kSettings[] = {
    pk::Toggle("Relief on the blocks", "Relief", "On", "1"),
    pk::Slider("Strength", "Relief", "Strength", "1.0", 0, 2, 0.05f, "Relief.On=1"),
    pk::Slider("Distance (blocks)", "Relief", "Distance", "44", 8, 100, 2, "Relief.On=1"),
    pk::Choice("Quality", "Relief", "Quality", "Medium", "Low|Medium|High", "Relief.On=1"),
    pk::Toggle("Text and keys to adjust each block", "Relief", "Text", "0"),
};
}  // namespace

PK_SETTINGS("PK Relief", "pk_relief.ini", kSettings)
