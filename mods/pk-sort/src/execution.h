// Real sorting of the backpack: one move at a time, requested from the game.
#pragma once
#include "settings.h"
#include "sort_plan.h"

namespace execution {

// Call after watcher::Install().
bool Install(sort_plan::Lookup lookup);

void Adjust(const settings::Settings& r);

// Finishes the check if the backpack was closed while sorting. Call
// regularly, outside the game's threads.
void Monitor();

}  // namespace execution
