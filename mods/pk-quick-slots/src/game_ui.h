// Link with the interface of the game: keys, use of the items, drag and drop, icons.
#pragma once
#include "settings.h"

namespace game_ui {

bool Install();  // places the hooks
void Adjust(const settings::Settings& s);
void ReleaseIcons();

}  // namespace game_ui
