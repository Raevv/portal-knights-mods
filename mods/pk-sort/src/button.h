// "Sort" button, drawn on top of the game when the backpack is open.
//
// No hook on the mouse or keyboard: we only read where the cursor is
// and whether the left button is down. So the game receives everything, as usual.
#pragma once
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

// Call when the game has finished drawing its whole interface: if the backpack was
// not part of it, the button disappears at once.
void EndInterface();

}  // namespace button
