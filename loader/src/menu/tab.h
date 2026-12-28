// The "Mods" tab in the settings of the game, drawn with the game's own widgets.
#pragma once

namespace tab {
bool Install();  // after catalog::Start(). False if the game is not recognized
void Remove();
}
