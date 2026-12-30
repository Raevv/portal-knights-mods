// Settings shown in the "Mods" tab of the game. The loader draws them and writes pk_quick_slots.ini;
// settings.cpp reads it again while playing. Same names and defaults as in settings.cpp.
#include "PKSettings.h"

namespace {
constexpr PKSetting kSettings[] = {
    pk::Toggle("Enabled", "QuickSlots", "Enabled", "1"),
    pk::Binding("Use slot 1", "QuickSlots", "Key1", "H", "QuickSlots.Enabled=1"),
    pk::Binding("Use slot 2", "QuickSlots", "Key2", "G", "QuickSlots.Enabled=1"),
    pk::Toggle("Refill with the same kind of potion", "QuickSlots", "AutoRefill", "1", "QuickSlots.Enabled=1"),
    pk::Header("Display"),
    pk::Choice("Layout", "QuickSlots", "Layout", "Vertical", "Vertical|Horizontal", "QuickSlots.Enabled=1"),
    pk::Slider("Position X (left to right)", "QuickSlots", "X", "0.955", 0, 1, 0.005f, "QuickSlots.Enabled=1"),
    pk::Slider("Position Y (top to bottom)", "QuickSlots", "Y", "0.925", 0, 1, 0.005f, "QuickSlots.Enabled=1"),
    pk::Slider("Size", "QuickSlots", "Size", "1.0", 0.5f, 2, 0.05f, "QuickSlots.Enabled=1"),
};
}  // namespace

PK_SETTINGS("PK Quick Slots", "pk_quick_slots.ini", kSettings)
