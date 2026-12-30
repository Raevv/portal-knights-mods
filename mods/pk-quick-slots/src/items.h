// Which items can go in a slot, and what replaces them when they run out.
#pragma once
#include <cstdint>
#include <vector>

namespace items {

// Direct: used at once, like the round slots of the hotbar.
// Held: taken in hand first, because the player still has to aim (Scroll of Teleportation...).
enum class Use { None, Direct, Held };

Use UseOf(uint32_t hash, uint32_t category, uint32_t flags);

struct Stack {
    int slot;       // place in the whole inventory
    uint32_t hash;
    int count;
    bool hotbar;
};

int Total(const std::vector<Stack>& stacks, uint32_t hash);

// Stack to use first: the backpack before the hotbar, then the smallest one. -1 if there is none.
// "Held" items are the opposite: the hotbar first, where the game shows what is in hand.
int StackToUse(const std::vector<Stack>& stacks, uint32_t hash, Use use);

// Next item of the same family that is in the inventory: the stronger ones first, from the
// closest one, then the weaker ones. 0 if there is none.
uint32_t Replacement(const std::vector<Stack>& stacks, uint32_t hash);

}  // namespace items
