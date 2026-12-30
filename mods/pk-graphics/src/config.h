// Settings read from mods\config\pk-graphics.ini, reloaded while playing.
#pragma once
#include <string>

struct Config {
    bool  enabled = true;
    int   toggleKey = 0x78;   // F9
    int   debugView = 0;

    bool  aoOn = true;   float aoIntensity = 1.0f, aoRadius = 2.0f, aoInSun = 0.35f, aoDarkest = 0.22f, aoPower = 2.7f, aoFar = 160.0f;
    bool  giOn = true;   float giIntensity = 4.5f, giRadius = 8.0f, giThickness = 0.6f, giBounces = 0.6f;
    bool  tintOn = true; float tintStrength = 0.55f, tintSaturation = 1.5f, tintInAo = 1.0f;
    bool  tintAuto = true; float tintColor[3] = {0.43f, 0.37f, 0.78f};
    bool  raysOn = true; float raysIntensity = 1.0f, raysDensity = 1.0f, raysDistance = 80.0f, raysFocus = 0.7f, raysSaturation = 1.0f, raysHaze = 0.1f, raysThreshold = 0.3f;
    bool  fogOn = true;  float fogStart = 50.0f, fogDensity = 1.0f, fogHeight = 45.0f, fogMax = 0.7f, fogCaves = 1.0f, fogSaturation = 1.6f;
    bool  fogAuto = true; float fogColor[3] = {0.72f, 0.70f, 0.78f};
    bool  dofOn = true;  float dofBlur = 2.5f, dofRange = 0.6f, dofTransition = 2.0f, dofMinFocus = 12.0f, dofSpeed = 3.0f;
    bool  dofPause = false; float dofPauseSeconds = 4.0f;

    bool  bloomOn = true; int bloomKey = 0x73;   // F4
    float bloomIntensity = 0.9f, bloomThreshold = 0.54f, bloomSoftness = 0.33f, bloomSize = 0.15f, bloomSaturation = 1.0f, bloomGame = 0.0f;
    float bloomColor[3] = {1, 1, 1};

    bool  expoOn = true; int expoKey = 0x7A;   // F11
    float expoStrength = 0.6f, expoMin = -1.0f, expoMax = 1.5f, expoCompensation = 0.0f, expoUp = 1.0f, expoDown = 3.0f,
          expoLow = 50.0f, expoHigh = 95.0f, expoCenter = 0.5f;

    int   slices = 2, steps = 5, denoise = 3, history = 16, dofTaps = 16, raysSteps = 20;
    std::string preset = "Medium";

    bool  logTimings = true;
    float skyDepth = 0.99997f;
    std::wstring captureDir;
};

namespace config {
void Init(const std::wstring& gameDir);
// Re-reads the file when it changed. Returns true when values were reloaded.
bool Poll(Config& out);
// One word left in mods\config\pk-graphics.cmd ("capture", "trace"), then deleted.
std::string PollCommand();
}
