#include "config.h"
#include <windows.h>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cmath>
#include "logger.h"

namespace {
std::wstring g_ini, g_cmd, g_logs;
FILETIME g_time = {};
bool g_first = true;

// Also added to files made by an older version.
#define AUTO_EXPOSURE \
"[AutoExposure]\r\n" \
"; The image adapts to brightness, like the eye. Nights and caves stay dark, but readable\r\n" \
"Enabled=1\r\n" \
"; Key that turns only this effect on and off. 0 = no key\r\n" \
"ToggleKey=F11\r\n" \
"; 0 = image of the game, 1 = everything brought to the same brightness, within the limits below\r\n" \
"Strength=0.6\r\n" \
"; Limits in EV: -1 = half the light at most, 1.5 = nearly 3 times the light at most\r\n" \
"MinEV=-1.0\r\n" \
"MaxEV=1.5\r\n" \
"; Brighter (+) or darker (-) image, in EV\r\n" \
"Compensation=0.0\r\n" \
"; Seconds to get used to light, then to darkness\r\n" \
"SpeedUp=1.0\r\n" \
"SpeedDown=3.0\r\n" \
"; Parts of the image that count: the darkest 50% and the brightest 5% (above 95) are ignored\r\n" \
"LowPercentile=50\r\n" \
"HighPercentile=95\r\n" \
"; 0 = the whole image counts the same, 1 = mostly the center\r\n" \
"CenterWeight=0.5\r\n" \
"\r\n"

#define BLOOM \
"[Bloom]\r\n" \
"; Light spreading around what is really bright. Takes the place of the game's own bloom\r\n" \
"Enabled=1\r\n" \
"; Key that switches between this bloom and the game's. 0 = no key\r\n" \
"ToggleKey=F4\r\n" \
"Intensity=0.9\r\n" \
"; Brightness where the glow begins: 1 = white. Lower = more things glow\r\n" \
"Threshold=0.54\r\n" \
"; 0 = sharp limit, 1 = the glow comes little by little\r\n" \
"Softness=0.33\r\n" \
"; 0 = tight glow, 1 = very wide\r\n" \
"Size=0.15\r\n" \
"; 0 = white glow, 1 = color of the light\r\n" \
"Saturation=1.0\r\n" \
"; Tint of the glow (255,255,255 = none)\r\n" \
"Color=255,255,255\r\n" \
"; Share of the game's own bloom kept as well (0 to 1)\r\n" \
"GameBloom=0\r\n" \
"\r\n"

const char* kDefault =
"; PK Graphics settings. Saved changes apply while the game is running.\r\n"
"; Delete this file to get the default values back.\r\n"
"\r\n"
"[General]\r\n"
"Enabled=1\r\n"
"; Low, Medium, High or Custom (Custom uses the [Quality] values below)\r\n"
"Preset=Medium\r\n"
"; Key that turns all effects on and off (F9). 0 = no key\r\n"
"ToggleKey=F9\r\n"
"\r\n"
"[AmbientOcclusion]\r\n"
"Enabled=1\r\n"
"Intensity=1.0\r\n"
"; Size of the darkened creases, in blocks\r\n"
"Radius=2.0\r\n"
"; Share of the effect kept in full sunlight (0 to 1)\r\n"
"InSunlight=0.35\r\n"
"; Brightness of a fully closed corner (0 = black)\r\n"
"Darkest=0.22\r\n"
"Contrast=2.7\r\n"
"; The effect fades out before this distance, in blocks\r\n"
"MaxDistance=160\r\n"
"\r\n"
"[GlobalIllumination]\r\n"
"; SSGI: light bouncing off nearby surfaces, with their color\r\n"
"Enabled=1\r\n"
"Intensity=4.5\r\n"
"; How far light travels, in blocks\r\n"
"Radius=8\r\n"
"; Light that bounces again from surface to surface (0 to 1)\r\n"
"ExtraBounces=0.6\r\n"
"; Assumed thickness of objects, in blocks\r\n"
"Thickness=0.6\r\n"
"\r\n"
"[ColoredShadows]\r\n"
"; Tinted shadows: they take the color of the sky, or yours\r\n"
"Enabled=1\r\n"
"Strength=0.55\r\n"
"Saturation=1.5\r\n"
"; 1 = color taken from the sky, 0 = the Color below\r\n"
"AutoColor=1\r\n"
"Color=110,95,200\r\n"
"\r\n"
"[GodRays]\r\n"
"; Sun rays in the air, cut by trees and walls\r\n"
"Enabled=1\r\n"
"Intensity=1.0\r\n"
"; How thick the air is\r\n"
"Density=1.0\r\n"
"; In blocks\r\n"
"MaxDistance=80\r\n"
"; 0 = same from every side, 0.9 = only around the sun\r\n"
"Focus=0.7\r\n"
"; 0 = white rays, 1 = color of the sun\r\n"
"Saturation=1.0\r\n"
"; Veil kept where the sun shines everywhere (0 = only beams between shadows)\r\n"
"Haze=0.1\r\n"
"; How much shade is needed for rays to appear. Lower = more rays, in more places (0 to 1)\r\n"
"Threshold=0.3\r\n"
"\r\n"
"[Fog]\r\n"
"Enabled=1\r\n"
"; Distance where the fog begins, in blocks\r\n"
"Start=50\r\n"
"Density=1.0\r\n"
"; The fog gets thinner above you: height, in blocks (0 = same everywhere)\r\n"
"Height=45\r\n"
"MaxOpacity=0.7\r\n"
"; 1 = color of the world you are in, 0 = the Color below\r\n"
"AutoColor=1\r\n"
"; Strength of that color: 1 = as the game gives it, 0 = gray\r\n"
"Saturation=1.6\r\n"
"Color=184,178,199\r\n"
"; Fog removed in caves and interiors (0 to 1)\r\n"
"ReduceInCaves=1\r\n"
"\r\n"
"[DepthOfField]\r\n"
"; Soft blur far behind what you aim at. The foreground always stays sharp\r\n"
"Enabled=1\r\n"
"; Largest blur, in pixels on a 1080p screen\r\n"
"MaxBlur=2.5\r\n"
"; Sharp zone behind the focus point (0.6 = 60% further)\r\n"
"SharpRange=0.6\r\n"
"; How gradually the blur appears after the sharp zone\r\n"
"Transition=2.0\r\n"
"; Aiming closer than this does not blur more, in blocks\r\n"
"MinFocus=12\r\n"
"FocusSpeed=3\r\n"
"; 1 = no blur while fighting, mining or building (after a mouse click)\r\n"
"PauseOnAction=0\r\n"
"PauseSeconds=4\r\n"
"\r\n"
BLOOM
AUTO_EXPOSURE
"[Quality]\r\n"
"; Only used with Preset=Custom\r\n"
"Slices=2\r\n"
"Steps=5\r\n"
"DenoisePasses=3\r\n"
"HistoryFrames=16\r\n"
"BlurSamples=16\r\n"
"GodRaySteps=20\r\n"
"\r\n"
"[Debug]\r\n"
"; 0 off, 1 depth, 2 normals, 3 occlusion, 4 bounced light, 5 sunlight, 6 fog, 7 blur, 8 sky color, 9 world grid, 10 history, 11 god rays, 12 auto exposure, 13 bloom\r\n"
"View=0\r\n"
"LogTimings=1\r\n"
"; Folder for test captures (empty = mods\\logs\\pk-graphics-captures)\r\n"
"CaptureFolder=\r\n"
"SkyDepth=0.99997\r\n";

std::wstring Text(const wchar_t* s, const wchar_t* k) {
    wchar_t b[512] = {};
    GetPrivateProfileStringW(s, k, L"", b, 512, g_ini.c_str());
    return b;
}
float Num(const wchar_t* s, const wchar_t* k, float def, float lo, float hi) {
    const std::wstring t = Text(s, k);
    wchar_t* end = nullptr;
    const float v = std::wcstof(t.c_str(), &end);
    if (t.empty() || end == t.c_str() || !std::isfinite(v)) return def;
    return std::clamp(v, lo, hi);
}
bool On(const wchar_t* s, const wchar_t* k, bool def) { return Num(s, k, def ? 1.f : 0.f, 0, 1) > 0.5f; }

void Color(const wchar_t* s, float* out) {
    int v[3];
    if (swscanf_s(Text(s, L"Color").c_str(), L"%d , %d , %d", &v[0], &v[1], &v[2]) != 3) return;
    for (int i = 0; i < 3; ++i) out[i] = std::clamp(v[i], 0, 255) / 255.f;
}

int Key(const std::wstring& t, int def) {
    if (t.empty()) return def;
    if (t == L"0") return 0;
    if ((t[0] == L'F' || t[0] == L'f') && t.size() > 1) {
        const int n = _wtoi(t.c_str() + 1);
        if (n >= 1 && n <= 24) return VK_F1 + n - 1;
    }
    if (t.size() == 1 && iswalnum(t[0])) return towupper(t[0]);
    return def;
}

void Load(Config& c) {
    const Config d;
    c.enabled   = On(L"General", L"Enabled", true);
    c.toggleKey = Key(Text(L"General", L"ToggleKey"), d.toggleKey);
    const wchar_t* s = L"AmbientOcclusion";
    c.aoOn = On(s, L"Enabled", true);
    c.aoIntensity = Num(s, L"Intensity", d.aoIntensity, 0, 4);
    c.aoRadius    = Num(s, L"Radius", d.aoRadius, 0.1f, 10);
    c.aoInSun     = Num(s, L"InSunlight", d.aoInSun, 0, 1);
    c.aoDarkest   = Num(s, L"Darkest", d.aoDarkest, 0, 1);
    c.aoPower     = Num(s, L"Contrast", d.aoPower, 0.2f, 5);
    c.aoFar       = Num(s, L"MaxDistance", d.aoFar, 10, 1000);
    s = L"GlobalIllumination";
    c.giOn = On(s, L"Enabled", true);
    c.giIntensity = Num(s, L"Intensity", d.giIntensity, 0, 20);
    c.giRadius    = Num(s, L"Radius", d.giRadius, 0.5f, 20);
    c.giThickness = Num(s, L"Thickness", d.giThickness, 0.05f, 5);
    c.giBounces   = Num(s, L"ExtraBounces", d.giBounces, 0, 1);
    s = L"ColoredShadows";
    c.tintOn = On(s, L"Enabled", true);
    c.tintStrength   = Num(s, L"Strength", d.tintStrength, 0, 1);
    c.tintSaturation = Num(s, L"Saturation", d.tintSaturation, 0, 3);
    c.tintAuto       = On(s, L"AutoColor", true);
    Color(s, c.tintColor);
    s = L"GodRays";
    c.raysOn = On(s, L"Enabled", true);
    c.raysIntensity  = Num(s, L"Intensity", d.raysIntensity, 0, 5);
    c.raysDensity    = Num(s, L"Density", d.raysDensity, 0, 20);
    c.raysDistance   = Num(s, L"MaxDistance", d.raysDistance, 5, 300);
    c.raysFocus      = Num(s, L"Focus", d.raysFocus, 0, 0.95f);
    c.raysSaturation = Num(s, L"Saturation", d.raysSaturation, 0, 1);
    c.raysHaze       = Num(s, L"Haze", d.raysHaze, 0, 1);
    c.raysThreshold  = Num(s, L"Threshold", d.raysThreshold, 0, 1);
    s = L"Fog";
    c.fogOn = On(s, L"Enabled", true);
    c.fogStart   = Num(s, L"Start", d.fogStart, 0, 1000);
    c.fogDensity = Num(s, L"Density", d.fogDensity, 0, 20);
    c.fogHeight  = Num(s, L"Height", d.fogHeight, 0, 1000);
    c.fogMax     = Num(s, L"MaxOpacity", d.fogMax, 0, 1);
    c.fogCaves   = Num(s, L"ReduceInCaves", d.fogCaves, 0, 1);
    c.fogSaturation = Num(s, L"Saturation", d.fogSaturation, 0, 4);
    c.fogAuto    = On(s, L"AutoColor", true);
    Color(s, c.fogColor);
    s = L"DepthOfField";
    c.dofOn = On(s, L"Enabled", true);
    c.dofBlur       = Num(s, L"MaxBlur", d.dofBlur, 0, 12);
    c.dofRange      = Num(s, L"SharpRange", d.dofRange, 0, 20);
    c.dofTransition = Num(s, L"Transition", d.dofTransition, 0.05f, 50);
    c.dofMinFocus   = Num(s, L"MinFocus", d.dofMinFocus, 0.5f, 500);
    c.dofSpeed      = Num(s, L"FocusSpeed", d.dofSpeed, 0.1f, 50);
    c.dofPause        = On(s, L"PauseOnAction", false);
    c.dofPauseSeconds = Num(s, L"PauseSeconds", d.dofPauseSeconds, 0.5f, 60);

    s = L"Bloom";
    c.bloomOn  = On(s, L"Enabled", true);
    c.bloomKey = Key(Text(s, L"ToggleKey"), d.bloomKey);
    c.bloomIntensity  = Num(s, L"Intensity", d.bloomIntensity, 0, 5);
    c.bloomThreshold  = Num(s, L"Threshold", d.bloomThreshold, 0, 4);
    c.bloomSoftness   = Num(s, L"Softness", d.bloomSoftness, 0, 1);
    c.bloomSize       = Num(s, L"Size", d.bloomSize, 0, 1);
    c.bloomSaturation = Num(s, L"Saturation", d.bloomSaturation, 0, 2);
    c.bloomGame       = Num(s, L"GameBloom", d.bloomGame, 0, 1);
    for (int i = 0; i < 3; ++i) c.bloomColor[i] = d.bloomColor[i];
    Color(s, c.bloomColor);

    s = L"AutoExposure";
    c.expoOn  = On(s, L"Enabled", true);
    c.expoKey = Key(Text(s, L"ToggleKey"), d.expoKey);
    c.expoStrength = Num(s, L"Strength", d.expoStrength, 0, 1);
    c.expoMin      = Num(s, L"MinEV", d.expoMin, -6, 0);
    c.expoMax      = Num(s, L"MaxEV", d.expoMax, 0, 6);
    c.expoCompensation = Num(s, L"Compensation", d.expoCompensation, -4, 4);
    c.expoUp       = Num(s, L"SpeedUp", d.expoUp, 0.05f, 30);
    c.expoDown     = Num(s, L"SpeedDown", d.expoDown, 0.05f, 30);
    c.expoLow      = Num(s, L"LowPercentile", d.expoLow, 0, 98);
    c.expoHigh     = std::max(Num(s, L"HighPercentile", d.expoHigh, 1, 100), c.expoLow + 1);
    c.expoCenter   = Num(s, L"CenterWeight", d.expoCenter, 0, 1);

    std::wstring p = Text(L"General", L"Preset");
    for (auto& ch : p) ch = towlower(ch);
    if (p == L"low")         { c.preset = "Low";    c.slices = 1; c.steps = 4; c.denoise = 2; c.history = 20; c.dofTaps = 8; c.raysSteps = 12; }
    else if (p == L"high")   { c.preset = "High";   c.slices = 3; c.steps = 8; c.denoise = 3; c.history = 16; c.dofTaps = 24; c.raysSteps = 32; }
    else if (p == L"custom") {
        c.preset = "Custom"; s = L"Quality";
        c.slices  = (int)Num(s, L"Slices", 2, 1, 8);
        c.steps   = (int)Num(s, L"Steps", 5, 2, 16);
        c.denoise = (int)Num(s, L"DenoisePasses", 3, 0, 3);
        c.history = (int)Num(s, L"HistoryFrames", 16, 1, 64);
        c.dofTaps = (int)Num(s, L"BlurSamples", 16, 4, 64);
        c.raysSteps = (int)Num(s, L"GodRaySteps", 20, 4, 64);
    } else                   { c.preset = "Medium"; c.slices = 2; c.steps = 6; c.denoise = 3; c.history = 16; c.dofTaps = 16; c.raysSteps = 20; }

    s = L"Debug";
    c.debugView  = (int)Num(s, L"View", 0, 0, 13);
    c.logTimings = On(s, L"LogTimings", true);
    c.skyDepth   = Num(s, L"SkyDepth", d.skyDepth, 0.9f, 1.0f);
    c.captureDir = Text(s, L"CaptureFolder");
    if (c.captureDir.empty()) c.captureDir = g_logs + L"\\pk-graphics-captures";
}
}  // namespace

namespace config {
void Init(const std::wstring& gameDir) {
    g_logs = gameDir + L"\\mods\\logs";
    g_ini  = gameDir + L"\\mods\\config\\pk-graphics.ini";
    g_cmd  = gameDir + L"\\mods\\config\\pk-graphics.cmd";
    HANDLE f = CreateFileW(g_ini.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, 0, nullptr);
    if (f != INVALID_HANDLE_VALUE) {
        DWORD n; WriteFile(f, kDefault, (DWORD)strlen(kDefault), &n, nullptr);
        CloseHandle(f);
        LOG_INFO("Default settings written to mods\\config\\pk-graphics.ini");
    } else {
        // Files made by an older version: show the new settings, touch nothing else.
        const struct { const wchar_t* name; const char* text; } sections[] = {{L"Bloom", BLOOM}, {L"AutoExposure", AUTO_EXPOSURE}};
        for (auto& x : sections) {
            wchar_t b[8];
            if (GetPrivateProfileSectionW(x.name, b, 8, g_ini.c_str())) continue;
            f = CreateFileW(g_ini.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
            if (f != INVALID_HANDLE_VALUE) {
                const std::string t = std::string("\r\n\r\n") + x.text;
                DWORD n; WriteFile(f, t.data(), (DWORD)t.size(), &n, nullptr);
                CloseHandle(f);
                LOG_INFO("New settings added to mods\\config\\pk-graphics.ini: [%ls].", x.name);
            }
        }
    }
}
bool Poll(Config& out) {
    WIN32_FILE_ATTRIBUTE_DATA a = {};
    if (!GetFileAttributesExW(g_ini.c_str(), GetFileExInfoStandard, &a)) a.ftLastWriteTime = {};
    if (!g_first && CompareFileTime(&a.ftLastWriteTime, &g_time) == 0) return false;
    g_first = false; g_time = a.ftLastWriteTime;
    Load(out);
    return true;
}
std::string PollCommand() {
    HANDLE f = CreateFileW(g_cmd.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE) return {};
    char b[64] = {}; DWORD n = 0;
    ReadFile(f, b, 63, &n, nullptr);
    CloseHandle(f);
    DeleteFileW(g_cmd.c_str());
    std::string s(b, n);
    while (!s.empty() && (unsigned char)s.back() <= ' ') s.pop_back();
    return s;
}
}  // namespace config
