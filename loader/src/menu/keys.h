// A row of the game's own "Key Bindings" screen, for the settings of the mods.
#pragma once
#include "catalog.h"

namespace keys {
// "screen" is the start of the game's key bindings screen. False: Row() only shows the current key.
bool Install(const uint8_t* screen);
void BeginPage(void* ui, catalog::Mod& mod);  // once per frame, before the rows
bool Row(void* ui, catalog::Item& item);      // false if the row could not be drawn
}
