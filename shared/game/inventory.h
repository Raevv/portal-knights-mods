// Reads the player's backpack in the game's memory. Read only.
#pragma once
#include <cstdint>
#include <string>

namespace inventory {

constexpr uint16_t kEmpty = 0xFFFF;
constexpr int kMaxCases = 73;  // limit of the game, all zones included
constexpr int kZones = 9;

// A slot, as the game stores it (4 bytes).
struct InvSlot {
    uint16_t id;      // 0xFFFF = empty; bit 15 = unique item (see IsUnique)
    uint16_t value_;  // quantity, or number of the unique item
};

// Unique item: it has its own data and does not stack.
inline bool IsEmpty(InvSlot c) { return c.id == kEmpty || (!(c.id & 0x8000) && c.value_ == 0); }
inline bool IsUnique(InvSlot c) { return c.id != kEmpty && (c.id & 0x8000); }
inline uint16_t ItemNumber(InvSlot c) { return c.id & 0x7FFF; }
inline int QuantityOf(InvSlot c) { return IsEmpty(c) ? 0 : IsUnique(c) ? 1 : c.value_; }

// Zones, in slot order. Only zone 0 is sorted.
extern const char* const kZoneName[kZones];

struct Inventory {
    InvSlot slots_[kMaxCases];
    int count_ = 0;
    uint16_t entity_ = 0xFFFF;    // our character (not always 0)
    uint8_t zones[kZones] = {};  // number of slots of each zone
};

struct ItemSheet {
    uint32_t hash = 0;
    uint16_t maxStack = 0;
    // The game's own classification (hashes). 0 if it could not be read.
    uint32_t category = 0, subcategory = 0, catalogue = 0;
    uint32_t recipe = 0;  // not 0: the item teaches a recipe
#ifdef PK_ITEM_USE  // only for the mods that use items: the others stay exactly the same
    uint32_t flags = 0;         // ItemConfigFlags of the game: 16 = used as soon as its key is pressed
    uint32_t cooldownType = 0;  // 0: no cooldown, or unknown
#endif
};

// Looks for the signature in the executable. Call once, at startup.
bool Init();

// Returns false if the backpack cannot be found (menu, loading...).
bool ReadNow(Inventory& out);

// Step where the last read of this thread failed.
const char* LastError();

// yes = our game runs the session (including alone), no = in a friend's world.
bool IsHost(bool& yes);

// Sheet of an item in the game's table (number without bit 15).
bool ReadSheet(uint16_t number_, ItemSheet& out);

// Items are shown by number: "item #922". Their names are not read from the game.
std::string ItemName(uint16_t number);

}  // namespace inventory
