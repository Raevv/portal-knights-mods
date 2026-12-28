// Draws the horizontal compass.
#pragma once
#include "config.h"
#include "game.h"

struct CompassIcon {
    game::Icon icon;
    float fade = 0.0f;  // from 0 to 1: smooth fade in and out
};

// heading: in degrees (0 = north, 90 = east). fade: from 0 to 1.
void DrawCompass(float screenW, float screenH, float heading, float fade, const Config& cfg,
                 const CompassIcon* icons, int iconCount);
