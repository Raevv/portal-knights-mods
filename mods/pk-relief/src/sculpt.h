// Makes the height map of a block from the game's own textures, on the player's computer: no picture comes with the mod.
// Most normal maps of the game were made from a real sculpture. Integrating them gives it back almost exactly; the recipe of each
// texture (data/blocks.txt) says how to bring the tops to the surface, remove the grain, and what to do with bricks, logs, straw...
#pragma once
#include <atomic>
#include <cstdint>
#include <string>
#include <vector>

struct Recipe {
    std::string kind = "none";               // none, surface, coal, bricks, slabs, logs, bark, straw
    double pull = 0.7, reach = 0.8;          // how much the tops are brought to the same level, and the size of the area looked at, in blocks
    double grain = 0.6, boost = 1.5;         // noise removal, in pixels; how much the small shapes are raised compared with the big ones
    double sink = 0.6, steep = 0;            // level of the ordinary ground; steepest wall, in pixels down per pixel (0 = usual)
    double wall = 3.2, joint = 0.45; int seed = 9;   // slabs only
    double depth = 0;                        // in blocks

    bool Read(const std::string& text);      // "surface,pull=0.9,reach=0.4"
    bool NeedsSpecular() const { return kind == "coal" || kind == "bricks" || kind == "bark" || kind == "straw"; }
    bool NeedsColor() const { return kind == "logs"; }
};

struct TilePixels {
    int size = 0;                            // width and height in pixels
    std::vector<uint8_t> normal;             // BC3 blocks, as stored: x in alpha, y in green
    std::vector<uint8_t> specular, color;    // RGBA, only when the recipe needs them
};

constexpr int kSculptVersion = 1;            // to change with the results of Sculpt: the heights kept on disk are made again

// size x size heights, 255 = surface of the block, 0 = bottom. Empty when stopped. Takes up to a few seconds.
std::vector<uint8_t> Sculpt(const Recipe& recipe, double pixelsPerBlock, const TilePixels& tile, const std::atomic<bool>& stop);
