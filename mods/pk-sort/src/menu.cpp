// Settings shown in the "Mods" tab of the game. The loader draws them and writes pk_sort.ini;
// settings.cpp reads it again while playing. Same names and defaults as in settings.cpp.
#include "PKSettings.h"

namespace {
constexpr PKSetting kSettings[] = {
    pk::Toggle("Enabled", "Sort", "Enabled", "1"),
    pk::Key("Key", "Sort", "Key", "F8"),
    pk::Header("Button"),
    pk::Toggle("Show the button", "Sort", "Button", "1"),
    pk::Slider("Position X (left to right)", "Sort", "ButtonX", "0.90", 0, 1, 0.005f, "Sort.Button=1"),
    pk::Slider("Position Y (top to bottom)", "Sort", "ButtonY", "0.27", 0, 1, 0.005f, "Sort.Button=1"),
    pk::Slider("Size", "Sort", "ButtonSize", "1.5", 0.5f, 3, 0.05f, "Sort.Button=1"),
};
}  // namespace

PK_SETTINGS("PK Sort", "pk_sort.ini", kSettings)
