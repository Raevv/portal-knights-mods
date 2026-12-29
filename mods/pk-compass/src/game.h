// Reads the look direction, the NPCs and the players from the game. Read only.
#pragma once
#include <cstdint>

namespace game {

enum class IconKind { Npc, Player };

// Images of the game's interface.
enum class Image { Npc, Shop, Tutorial, BossKeyNpc, BossKeyHelper, Glow };
constexpr int kImageCount = 6;

// Glow behind the icon of an NPC with a quest, as in the game.
enum class Glow { None, Active, Available, Ready };

struct ImageSource {
    uintptr_t view = 0;        // the game's ID3D11ShaderResourceView, 0 if not found
    uint32_t width = 0, height = 0;
};

struct Icon {
    uint16_t entity = 0;       // entity number in the game
    IconKind kind = IconKind::Npc;
    Image image = Image::Npc;  // the one above the NPC's head
    Glow glow = Glow::None;
    bool specialQuest = false; // purple glow instead of orange
    int playerNumber = 0;      // 0 for the first other player, 1 for the second...
    float bearing = 0.0f;      // direction in degrees: 0 = north, 90 = east
    float distance = 0.0f;     // in blocks, from our character
};

struct Snapshot {
    static constexpr int kMaxIcons = 64;
    float heading = 0.0f;      // camera heading, in degrees, in [0, 360[
    Icon icons[kMaxIcons];
    int iconCount = 0;
    ImageSource images[kImageCount];
};

// Looks for the signature in the executable. Call once, at startup.
bool Init();

// Returns false if the camera cannot be found (menu, loading...).
bool Read(Snapshot& out);

}  // namespace game
