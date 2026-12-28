// The crafting menu counts the backpack + the nearby chests.
#pragma once
#include <cstdint>
#include <unordered_map>

namespace menu_counts {

// Hash of an item -> quantity in the usable chests.
using Stock = std::unordered_map<uint32_t, int>;

bool Install();
void Publish(Stock stock);  // empty = the menu goes back to the game's own

// The game's answer without the chests: are the ingredients in the backpack?
bool EnoughInBackpack(void* context, uintptr_t recipe);

}  // namespace menu_counts
