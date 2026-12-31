// Settings shown in the "Mods" tab of the game. The loader draws them and writes better_movement.ini;
// settings.cpp reads it again while playing. Same names and defaults as in settings.cpp.
#include "PKSettings.h"

namespace {
constexpr PKSetting kSettings[] = {
    pk::Toggle("Enabled", "Movement", "Enabled", "1"),
    pk::Header("Sprint"),
    pk::Binding("Sprint (hold)", "Movement", "SprintKey", "R", "Movement.Enabled=1"),
    pk::Slider("Sprint speed (%)", "Movement", "SprintSpeed", "150", 105, 250, 5, "Movement.Enabled=1"),
    pk::Header("Locking on an enemy"),
    pk::Toggle("Lock the enemy with the arrow", "Movement", "LockMarkedEnemy", "1", "Movement.Enabled=1"),
    pk::Toggle("Jump key jumps instead of dodging", "Movement", "JumpWhenLocked", "1", "Movement.Enabled=1"),
    pk::Binding("Extra dodge key (optional)", "Movement", "DodgeKey", "None", "Movement.Enabled=1"),
};
}  // namespace

PK_SETTINGS("Better Movement", "better_movement.ini", kSettings)
