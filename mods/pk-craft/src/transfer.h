// What the mod asks the game, from the game's own thread: a move, or a
// craft. Never touches the slots.
#pragma once
#include <windows.h>
#include <cstdint>

#include "inventory.h"
#include "recipes.h"

namespace transfer {

// A move between a chest and the backpack (either way), and what
// both slots must hold right before it is sent.
struct Order {
    uint16_t self_, sourceEntity, sourceSlot, targetEntity, targetSlot, quantity;
    inventory::InvSlot sourceBefore, targetBefore;
};
constexpr uint16_t kWholeStack = 0xFFFF;  // quantity: the whole stack, whatever it has become

// A click on "Craft", held because the backpack does not have enough.
struct Craft {
    recipes::Recipe recipe;
    uint8_t request[8] = {};  // as prepared by the menu: station and recipe
};

enum class Continuation { Waiting, Sent, Refuses };

bool Install();
void Adjust(int key);           // Windows key code, 0 = none
void Automatic(bool yes);        // hold the clicks on "Craft" or not

int Players();                     // connected to the session, including us; 0 = not known yet

HANDLE Press();                    // the key, with the crafting menu open
HANDLE Click();                     // a craft was held
bool NextOne(Craft& out);  // the oldest one; false if there are none left

void AskFor(const Order& o);     // will be sent on the next frame
void CraftNow(const Craft& f);
Continuation ResultText(const char*& reason_);
bool Cancel();                    // false if it has already left

}  // namespace transfer
