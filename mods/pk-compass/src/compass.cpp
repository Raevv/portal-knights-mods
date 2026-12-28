#include "compass.h"

#include <algorithm>
#include <cfloat>
#include <cmath>

#include "imgui.h"

namespace {

ImU32 Color(int r, int g, int b, float alpha) {
    return IM_COL32(r, g, b, (int)(std::clamp(alpha, 0.0f, 1.0f) * 255.0f + 0.5f));
}

// Text centered on x, with an outline. ImGui rounds text to whole pixels, which
// would make it shake during slow turns: the fraction is added afterwards.
void SmoothText(ImDrawList* dl, ImFont* font, float size, float x, float y, int r, int g, int b,
                float alpha, const char* text) {
    const float left = x - font->CalcTextSizeA(size, FLT_MAX, 0.0f, text).x * 0.5f;
    const float whole = std::floor(left);
    const float top = std::floor(y);
    const float o = std::max(1.0f, size / 18.0f);
    const int first = dl->VtxBuffer.Size;
    for (int dy = -1; dy <= 1; ++dy)
        for (int dx = -1; dx <= 1; ++dx)
            if (dx || dy)
                dl->AddText(font, size, ImVec2(whole + dx * o, top + dy * o), Color(0, 0, 0, alpha * alpha * 0.45f), text);
    dl->AddText(font, size, ImVec2(whole, top), Color(r, g, b, alpha), text);
    for (int i = first; i < dl->VtxBuffer.Size; ++i) dl->VtxBuffer[i].pos.x += left - whole;
}

// Small figure, like the NPC icon in the game. It is drawn as a single
// outline: overlapping shapes would show through the transparency.
void Silhouette(ImDrawList* dl, float cx, float cy, float height, ImU32 fill, ImU32 outline, float thickness) {
    // Right half, from head to feet; the left half is its mirror image.
    static const ImVec2 kBody[] = {{0.11f, 0.45f}, {0.20f, 0.49f}, {0.35f, 0.60f}, {0.31f, 0.69f},
                                   {0.18f, 0.64f}, {0.20f, 0.80f}, {0.22f, 0.98f}, {0.05f, 0.98f}};
    constexpr int kBodyCount = sizeof(kBody) / sizeof(kBody[0]), kHeadSteps = 9;
    constexpr float kPi = 3.14159265f;

    ImVec2 half[kHeadSteps + kBodyCount];
    for (int i = 0; i < kHeadSteps; ++i) {
        const float a = -kPi * 0.5f + (kPi * 0.84f) * ((float)i + 0.5f) / kHeadSteps;
        half[i] = ImVec2(std::cos(a) * 0.23f, 0.24f + std::sin(a) * 0.23f);
    }
    for (int i = 0; i < kBodyCount; ++i) half[kHeadSteps + i] = kBody[i];

    constexpr int kHalf = kHeadSteps + kBodyCount;
    ImVec2 p[kHalf * 2 + 1];
    int n = 0;
    const float top = cy - height * 0.5f;
    for (int i = 0; i < kHalf; ++i) p[n++] = ImVec2(cx + half[i].x * height, top + half[i].y * height);
    p[n++] = ImVec2(cx, top + 0.84f * height);
    for (int i = kHalf - 1; i >= 0; --i) p[n++] = ImVec2(cx - half[i].x * height, top + half[i].y * height);

    // Without smoothing, the fill has no overlapping edges (bright dots
    // through the transparency). The smooth outline is drawn on top afterwards.
    const ImDrawListFlags saved = dl->Flags;
    dl->Flags &= ~ImDrawListFlags_AntiAliasedFill;
    dl->AddConcavePolyFilled(p, n, fill);
    dl->Flags = saved;
    dl->AddPolyline(p, n, outline, ImDrawFlags_Closed, thickness);
}

void DrawIcon(ImDrawList* dl, const CompassIcon& c, float cx, float cy, float fullHeight, float alpha,
              const Config& cfg) {
    // 0 = very close, 1 = far away, with a smooth transition.
    float t = std::clamp((c.icon.distance - cfg.nearDist) / (cfg.farDist - cfg.nearDist), 0.0f, 1.0f);
    t = t * t * (3.0f - 2.0f * t);
    const float height = fullHeight * (1.0f + (cfg.farSize - 1.0f) * t);
    alpha *= 1.0f + (cfg.farAlpha - 1.0f) * t;

    int r = 255, g = 255, b = 255;                                                  // NPC: white
    if (c.icon.kind == game::IconKind::Shop)   { r = 255; g = 214; b = 90; }        // merchant: gold
    if (c.icon.kind == game::IconKind::Player) { r = 90;  g = 190; b = 255; }       // player: blue
    Silhouette(dl, cx, cy, height, Color(r, g, b, alpha), Color(0, 0, 0, alpha * 0.8f),
               std::max(1.0f, height * 0.07f));
}

}  // namespace

void DrawCompass(float screenW, float screenH, float heading, float fade, const Config& cfg,
                 const CompassIcon* icons, int iconCount) {
    static const char* const kNames[8] = {"N", "NE", "E", "SE", "S", "SW", "W", "NW"};

    const float alpha = cfg.opacity * fade;
    if (alpha <= 0.004f) return;

    const float unit = std::max(screenH, 480.0f) / 1080.0f * cfg.size;
    const float bigText = 30.0f * unit, smallText = 20.0f * unit;
    const float height = 46.0f * unit;
    const float iconHeight = 38.0f * unit * cfg.iconSize;
    const float half = screenW * cfg.width * 0.5f;
    const float cx = std::clamp(screenW * cfg.posX, half, screenW - half);
    const float top = std::clamp(screenH * cfg.posY, 0.0f, std::max(0.0f, screenH - height - 10.0f * unit));
    const float pixelsPerDegree = half * 2.0f / cfg.span;

    ImDrawList* dl = ImGui::GetForegroundDrawList();
    ImFont* font = ImGui::GetFont();

    // Dark background that fades out towards the edges.
    const ImU32 dark = Color(0, 0, 0, alpha * 0.45f), clear = Color(0, 0, 0, 0.0f);
    const float solid = std::floor(half * 0.55f);
    const ImVec2 a(cx - half, top), b(cx + half, top + height);
    dl->AddRectFilledMultiColor(a, ImVec2(cx - solid, b.y), clear, dark, dark, clear);
    dl->AddRectFilledMultiColor(ImVec2(cx - solid, a.y), ImVec2(cx + solid, b.y), dark, dark, dark, dark);
    dl->AddRectFilledMultiColor(ImVec2(cx + solid, a.y), b, dark, clear, clear, dark);

    // A mark every 15 degrees, a name every 45.
    for (int deg = 0; deg < 360; deg += 15) {
        // Shortest gap between the mark and the heading, in [-180, 180]:
        // this is what makes going from 360 to 0 invisible.
        const float delta = std::remainder((float)deg - heading, 360.0f);
        const float x = cx + delta * pixelsPerDegree;
        const float edge = 1.0f - std::fabs(x - cx) / half;
        if (edge <= 0.0f) continue;
        const float shown = alpha * std::min(1.0f, edge * 3.0f);

        if (deg % 45 != 0) {
            const float h = 9.0f * unit;
            dl->AddLine(ImVec2(x, top + (height - h) * 0.5f), ImVec2(x, top + (height + h) * 0.5f),
                        Color(255, 255, 255, shown * 0.6f), std::max(1.0f, 2.0f * unit));
            continue;
        }
        const bool main = deg % 90 == 0;
        const float size = main ? bigText : smallText;
        const float y = top + (height - size) * 0.5f;
        if (deg == 0)
            SmoothText(dl, font, size, x, y, 255, 80, 70, shown, kNames[0]);
        else
            SmoothText(dl, font, size, x, y, 255, 255, 255, main ? shown : shown * 0.85f, kNames[deg / 45]);
    }

    // Icons, on top of the letters. The farthest ones are drawn first.
    for (int i = 0; i < iconCount; ++i) {
        const float delta = std::remainder(icons[i].icon.bearing - heading, 360.0f);
        const float x = cx + delta * pixelsPerDegree;
        const float edge = 1.0f - std::fabs(x - cx) / half;
        if (edge <= 0.0f) continue;
        DrawIcon(dl, icons[i], x, top + height * 0.5f, iconHeight,
                 alpha * icons[i].fade * std::min(1.0f, edge * 3.0f), cfg);
    }

    // Fixed marker in the middle: a small triangle under the bar, pointing up.
    const float t = 7.0f * unit, ty = top + height;
    dl->AddTriangleFilled(ImVec2(cx, ty - t * 0.6f), ImVec2(cx + t, ty + t), ImVec2(cx - t, ty + t),
                          Color(255, 210, 90, alpha));
    dl->AddTriangle(ImVec2(cx, ty - t * 0.6f), ImVec2(cx + t, ty + t), ImVec2(cx - t, ty + t),
                    Color(0, 0, 0, alpha * 0.7f), std::max(1.0f, 1.2f * unit));
}
