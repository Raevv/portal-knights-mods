// Settings shown in the "Mods" tab of the game. The loader draws them and writes pk_compass.ini;
// config.cpp reads it again while playing. Same names and defaults as in config.cpp.
#include "PKSettings.h"

namespace {
constexpr PKSetting kSettings[] = {
    pk::Toggle("Show the compass", "Compass", "Show", "1"),
    pk::Slider("Size", "Compass", "Size", "1.0", 0.5f, 3, 0.05f),
    pk::Slider("Width", "Compass", "Width", "0.36", 0.1f, 1, 0.01f),
    pk::Slider("Position X (left to right)", "Compass", "PositionX", "0.5", 0, 1, 0.005f),
    pk::Slider("Position Y (top to bottom)", "Compass", "PositionY", "0.015", 0, 1, 0.005f),
    pk::Slider("Opacity", "Compass", "Opacity", "0.9", 0, 1, 0.01f),
    pk::Slider("Visible angle (degrees)", "Compass", "VisibleAngle", "180", 60, 360, 1),
    pk::Slider("Shift north (degrees)", "Compass", "NorthOffset", "0", -180, 180, 1),
    pk::Header("Icons"),
    pk::Toggle("Show NPCs", "Icons", "NPCs", "1"),
    pk::Toggle("Show other players", "Icons", "Players", "1"),
    pk::Slider("Icon size", "Icons", "Size", "1.0", 0.5f, 3, 0.05f),
    pk::Slider("Near distance (blocks)", "Icons", "NearDistance", "8", 0, 100, 1),
    pk::Slider("Far distance (blocks)", "Icons", "FarDistance", "80", 1, 500, 1),
    pk::Slider("Size when far away", "Icons", "FarSize", "0.4", 0.1f, 1, 0.01f),
    pk::Slider("Opacity when far away", "Icons", "FarOpacity", "0.2", 0, 1, 0.01f),
};
}  // namespace

PK_SETTINGS("PK Compass", "pk_compass.ini", kSettings)
