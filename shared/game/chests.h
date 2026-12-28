// Finds the chests and other storages loaded on the island. Read only.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

#include "inventory.h"

namespace chests {

// Station: its inventory belongs to the craft in progress. Preview: the
// character of the menu. Player: someone else's backpack. None of them is a chest.
enum class Kind { Unknown, Chest, Station, Preview, Player_ };

struct Storage {
    Kind kind = Kind::Unknown;
    uint16_t entity_ = 0xFFFF;
    uint32_t model = 0;         // entity model hash (EntityTemplate)
    bool located = false;          // known position
    float pos[3] = {};
    bool known = false;          // contents present in the client's memory
    uint8_t zones[inventory::kZones] = {};
    std::vector<inventory::InvSlot> slots_;
};

struct State {
    uint16_t self_ = 0xFFFF;
    float pos[3] = {};
    int otherPlayers = 0;       // seen on the island
    uint16_t isOpen = 0xFFFF;    // entity of the chest shown on screen
    std::vector<Storage> storages;  // without our own inventory
};

// In blocks; very large if the position is unknown.
float Distance(const State& e, const Storage& s);

bool Init();

// Split screen: the mod only serves the first local player, the one whose backpack
// it reads. false if "player" is the other one. Usable from any thread.
bool RightPlayer(uint32_t player);
bool SplitScreen();
bool ReadNow(State& out);
const char* LastError();

// Slots of a single storage. Usable from any thread.
bool ReadSlots(uint16_t entity_, std::vector<inventory::InvSlot>& out);

// Number of an item from its hash. Usable from any thread.
bool NumberFromHash(uint32_t hash, uint16_t& number_);

// Names of an entity's components, to understand an unknown storage.
std::string Components(uint16_t entity_);

}  // namespace chests
