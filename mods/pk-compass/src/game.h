// Reads the look direction, the NPCs and the players from the game. Read only.
#pragma once
#include <cstdint>

namespace game {

enum class IconKind { Npc, Shop, Player };

struct Icon {
    uint16_t entity = 0;       // entity number in the game
    IconKind kind = IconKind::Npc;
    float bearing = 0.0f;      // direction in degrees: 0 = north, 90 = east
    float distance = 0.0f;     // in blocks, from our character
};

struct Snapshot {
    static constexpr int kMaxIcons = 64;
    float heading = 0.0f;      // camera heading, in degrees, in [0, 360[
    Icon icons[kMaxIcons];
    int iconCount = 0;
};

// Looks for the signature in the executable. Call once, at startup.
bool Init();

// Returns false if the camera cannot be found (menu, loading...).
bool Read(Snapshot& out);

}  // namespace game
