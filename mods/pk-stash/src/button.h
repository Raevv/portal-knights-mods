// "Stash" button, drawn on top of the game when the backpack is open.
//
// No hook on the mouse or keyboard: we only read where the cursor is
// and whether the left button is down. So the game receives everything, as usual.
#pragma once
#include <string>

#include "settings.h"

namespace button {

enum class Aspect { Ready, InProgress, TurnedOff };

bool Install();
void Remove();
// Reads the button image again if the file changed. Call regularly,
// from one of our threads where COM is initialized. Without an image: plate and text.
void FollowImage(const std::wstring& path_);

void Adjust(const settings::Settings& r);

// Call on every frame where the game draws the backpack, from its thread. Returns true if it was just
// clicked.
bool Image(bool visible, Aspect aspect);

// Shows a line under the button for a few seconds (UTF-8).
void Message(const std::string& text_);

}  // namespace button
