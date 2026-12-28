// Watches the inventory screen: button, key, and sending of the moves to the game
// from its own thread. Never touches the slots.
#pragma once
#include <windows.h>
#include <cstdint>

#include "inventory.h"
#include "button.h"

namespace transfer {

// The whole stack of a backpack slot to a chest slot. What does not fit
// goes back to the backpack slot: the game does it, nothing is lost.
struct Order {
    uint16_t self_, backpackSlot, chest, chestSlot;
    inventory::InvSlot backpackBefore, chestBefore;  // contents required right before sending
};
enum class Continuation { Waiting, Sent, Refuses };

bool Install();
void Adjust(int key);  // Windows key code, 0 = none
void ShowText(button::Aspect aspect);
HANDLE Click();            // button or key, inventory open
int Players();            // connected to the session, including us; 0 = not known yet

void AskFor(const Order& o);  // will be sent on the next frame
Continuation ResultText(const char*& reason_);
bool Cancel();                 // false if it has already left

}  // namespace transfer
