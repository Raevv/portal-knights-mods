// Sprint, dodge key, jump while locked on an enemy, and lock of the enemy with the arrow.
#pragma once
#include "settings.h"

namespace movement {
bool Install();                               // false if the game is not recognized
void Adjust(const settings::Settings& now);   // new settings, from any thread
void Remove();                                // the game's code is back as it was
}
