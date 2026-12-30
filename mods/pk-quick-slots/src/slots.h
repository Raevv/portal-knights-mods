// Content of the slots, followed by a thread of the mod: count, refill, and what is in hand.
#pragma once
#include <cstdint>
#include <vector>

#include "items.h"
#include "settings.h"

namespace slots {

struct Slot {
    uint32_t hash = 0;           // 0 = nothing chosen
    items::Use use = items::Use::None;
    uint32_t cooldownType = 0;
    int count = 0;               // backpack and hotbar
};

void Start();                    // reads the items chosen last time
void Adjust(bool autoRefill);
void Follow();                   // call about 10 times per second from our thread
Slot Get(int slot);

// Puts an item in a slot (0 = empties it). Usable from any thread.
void Choose(int slot, uint32_t hash);

// Backpack and hotbar right now. false if they cannot be read.
bool ReadStacks(std::vector<items::Stack>& out, uint16_t& entity, int& hotbarStart);

// For the log: checks that the item was really used. "before": how many there were.
void Used(int slot, uint32_t hash, int place, int before);

}  // namespace slots
