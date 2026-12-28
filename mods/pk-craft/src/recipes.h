// Recipe selected in the crafting menu (watching only), and
// calculation of what is missing: nothing is moved.
#pragma once
#include <cstdint>
#include <functional>
#include <vector>

#include "inventory.h"

namespace recipes {

constexpr int kMaxIngredients = 8;

struct Ingredient {
    uint32_t hash;
    uint16_t quantity;
    bool used;      // false: must be present, but is not used up
};

struct Recipe {
    uint16_t number_ = 0xFFFF;
    uint32_t item = 0;          // hash of the crafted item
    uint16_t made = 0;        // how many per craft
    int count_ = 0;
    Ingredient ingredients[kMaxIngredients] = {};
    uint32_t hash = 0;      // of the recipe itself
    bool upgrade = false;   // station upgrade
    bool enoughInBackpack = false;   // the game's answer, without counting the chests
    bool station = false;        // the game says: the right station is there
};

bool Install();

// Address of a recipe in the registry (0 if not found), and how to read it.
uintptr_t AddressOf(uintptr_t context, uint16_t number_);
bool ReadRecipe(uintptr_t addr, Recipe& out);

// Last recipe seen. false if the menu is not open or if none is selected.
bool Selection(Recipe& out);

// --- Calculation, unrelated to the game's memory ---

struct Source {              // a usable storage, from nearest to farthest
    uint16_t entity_;
    const std::vector<inventory::InvSlot>* slots_;
};
struct TakenStack { uint16_t entity_; int sourceSlot; int quantity; };
struct Need {
    uint16_t item = 0;      // item number
    int required = 0, inBackpack = 0;
    int used = 0;        // share of "required" that is used up by crafting
    std::vector<TakenStack> takes;
    int missing = 0;          // not found, even with the chests
    int uniques = 0;         // seen in the chests but left there: unique items
};

// Slots that the game counts: backpack, hotbar and the extra zone (FUN_14065bab0).
int CountedSlots(const inventory::Inventory& inv);

// false if an ingredient is not in the game's item table.
bool Compute(const Recipe& r, const inventory::Inventory& inv, const std::vector<Source>& sources,
              const std::function<bool(uint32_t, uint16_t&)>& numberOf, std::vector<Need>& out);

}  // namespace recipes
