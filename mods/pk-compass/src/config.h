// Compass settings, read from mods/config/pk_compass.ini.
#pragma once

struct Config {
    bool  show      = true;
    float size      = 1.0f;    // size of the text and of the bar
    float width     = 0.36f;   // width, as a share of the screen
    float posX      = 0.5f;    // center, 0 = left, 1 = right
    float posY      = 0.015f;  // top of the bar, 0 = top, 1 = bottom
    float opacity   = 0.9f;
    float span      = 180.0f;  // degrees visible from one end to the other
    float north     = 0.0f;    // north correction, in degrees

    bool  npcs      = true;    // NPC icons
    bool  players   = true;    // icons of other players (online)
    float iconSize  = 1.0f;
    float nearDist  = 8.0f;    // closer than this: solid icon at full size
    float farDist   = 80.0f;   // farther than this: smallest and faintest icon
    float farSize   = 0.4f;    // size when far away, as a share of the full size
    float farAlpha  = 0.2f;    // opacity when far away
};

// Returns the settings. Reads the file again if it changed (at most once per
// second), and creates it with the default values if it does not exist.
const Config& GetConfig();
