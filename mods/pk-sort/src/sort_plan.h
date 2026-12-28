// Computes the sorting of the backpack, without moving anything. Reads and writes nothing in the game.
#pragma once
#include <string>
#include <vector>

#include "inventory.h"

namespace sort_plan {

// What sorting needs to know about an item.
using ItemInfo = inventory::ItemSheet;
using Lookup = bool (*)(uint16_t number_, ItemInfo& out);  // false = sheet not readable

// Groups of categories, in the wanted order: "Weapons, Tools, ...".
extern const char* const kDefaultOrder;
struct Order {
    std::vector<int> rank;  // rank of each group
    std::string unknownNames;  // names in the setting that match nothing
};
Order ReadOrder(const char* text_);
int GroupOf(const ItemInfo& item);  // "Other" if the category is unknown
const char* GroupName(int group_);

// A move to request from the game. Slots are counted from 0.
struct Move {
    int source, target_;
    bool swap_;  // false = stack: the surplus stays in the source slot
};

struct Plan {
    std::string refusal;  // empty = sorting is possible
    std::vector<Move> moves;
    int merges = 0;  // the first moves, which complete stacks
    std::vector<inventory::InvSlot> result;
};

// "slots": only the backpack slots, never the hotbar.
Plan Compute(const inventory::InvSlot* slots_, int count_, const Order& order_, Lookup lookup);

}  // namespace sort_plan
