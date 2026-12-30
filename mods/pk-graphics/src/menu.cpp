// Settings shown in the "Mods" tab of the game. The loader draws them and writes pk-graphics.ini;
// config.cpp reads it again while playing. Same names and defaults as in config.cpp.
#include "PKSettings.h"

namespace {
#define CUSTOM "General.Preset=Custom"

constexpr PKSetting kSettings[] = {
    pk::Toggle("All effects", "General", "Enabled", "1"),
    pk::Choice("Quality", "General", "Preset", "Medium", "Low|Medium|High|Custom"),
    pk::Key("Key: effects on / off", "General", "ToggleKey", "F9"),
    pk::Slider("Occlusion: slices", "Quality", "Slices", "2", 1, 8, 1, CUSTOM),
    pk::Slider("Occlusion: steps", "Quality", "Steps", "5", 2, 16, 1, CUSTOM),
    pk::Slider("Noise removal passes", "Quality", "DenoisePasses", "3", 0, 3, 1, CUSTOM),
    pk::Slider("Frames in memory", "Quality", "HistoryFrames", "16", 1, 64, 1, CUSTOM),
    pk::Slider("Blur samples", "Quality", "BlurSamples", "16", 4, 64, 1, CUSTOM),
    pk::Slider("God ray steps", "Quality", "GodRaySteps", "20", 4, 64, 1, CUSTOM),

#define ON "GodRays.Enabled=1"
    pk::Header("God rays"),
    pk::Toggle("Enabled", "GodRays", "Enabled", "1"),
    pk::Slider("Strength", "GodRays", "Intensity", "1.0", 0, 5, 0.05f, ON),
    pk::Slider("Air density", "GodRays", "Density", "1.0", 0, 5, 0.05f, ON),
    pk::Slider("Distance (blocks)", "GodRays", "MaxDistance", "80", 5, 300, 1, ON),
    pk::Slider("Focus around the sun", "GodRays", "Focus", "0.7", 0, 0.95f, 0.01f, ON),
    pk::Slider("Sun color", "GodRays", "Saturation", "1.0", 0, 1, 0.01f, ON),
    pk::Slider("Haze in full sun", "GodRays", "Haze", "0.1", 0, 1, 0.01f, ON),
    pk::Slider("Shade needed (lower = more rays)", "GodRays", "Threshold", "0.3", 0, 1, 0.01f, ON),
#undef ON

#define ON "AmbientOcclusion.Enabled=1"
    pk::Header("Ambient occlusion"),
    pk::Toggle("Enabled", "AmbientOcclusion", "Enabled", "1"),
    pk::Slider("Strength", "AmbientOcclusion", "Intensity", "1.0", 0, 4, 0.05f, ON),
    pk::Slider("Size (blocks)", "AmbientOcclusion", "Radius", "2.0", 0.1f, 10, 0.1f, ON),
    pk::Slider("Strength in sunlight", "AmbientOcclusion", "InSunlight", "0.35", 0, 1, 0.01f, ON),
    pk::Slider("Darkest corner (0 = black)", "AmbientOcclusion", "Darkest", "0.22", 0, 1, 0.01f, ON),
    pk::Slider("Contrast", "AmbientOcclusion", "Contrast", "2.7", 0.2f, 5, 0.05f, ON),
    pk::Slider("Distance (blocks)", "AmbientOcclusion", "MaxDistance", "160", 10, 500, 1, ON),
#undef ON

#define ON "GlobalIllumination.Enabled=1"
    pk::Header("Bounced light"),
    pk::Toggle("Enabled", "GlobalIllumination", "Enabled", "1"),
    pk::Slider("Strength", "GlobalIllumination", "Intensity", "4.5", 0, 20, 0.1f, ON),
    pk::Slider("Reach (blocks)", "GlobalIllumination", "Radius", "8", 0.5f, 20, 0.5f, ON),
    pk::Slider("Extra bounces", "GlobalIllumination", "ExtraBounces", "0.6", 0, 1, 0.01f, ON),
    pk::Slider("Object thickness (blocks)", "GlobalIllumination", "Thickness", "0.6", 0.05f, 5, 0.05f, ON),
#undef ON

#define ON "ColoredShadows.Enabled=1"
    pk::Header("Colored shadows"),
    pk::Toggle("Enabled", "ColoredShadows", "Enabled", "1"),
    pk::Slider("Strength", "ColoredShadows", "Strength", "0.55", 0, 1, 0.01f, ON),
    pk::Slider("Saturation", "ColoredShadows", "Saturation", "1.5", 0, 3, 0.05f, ON),
    pk::Toggle("Color of the sky", "ColoredShadows", "AutoColor", "1", ON),
    pk::Color("Shadows", "ColoredShadows", "Color", "110,95,200", ON "&ColoredShadows.AutoColor=0"),
#undef ON

#define ON "Fog.Enabled=1"
    pk::Header("Fog"),
    pk::Toggle("Enabled", "Fog", "Enabled", "1"),
    pk::Slider("Start (blocks)", "Fog", "Start", "50", 0, 300, 1, ON),
    pk::Slider("Density", "Fog", "Density", "1.0", 0, 5, 0.05f, ON),
    pk::Slider("Height (blocks, 0 = everywhere)", "Fog", "Height", "45", 0, 200, 1, ON),
    pk::Slider("Maximum opacity", "Fog", "MaxOpacity", "0.7", 0, 1, 0.01f, ON),
    pk::Slider("Saturation", "Fog", "Saturation", "1.6", 0, 4, 0.05f, ON),
    pk::Slider("Less fog in caves", "Fog", "ReduceInCaves", "1", 0, 1, 0.01f, ON),
    pk::Toggle("Color of the world", "Fog", "AutoColor", "1", ON),
    pk::Color("Fog", "Fog", "Color", "184,178,199", ON "&Fog.AutoColor=0"),
#undef ON

#define ON "DepthOfField.Enabled=1"
    pk::Header("Distant blur"),
    pk::Toggle("Enabled", "DepthOfField", "Enabled", "1"),
    pk::Slider("Strength", "DepthOfField", "MaxBlur", "2.5", 0, 12, 0.1f, ON),
    pk::Slider("Sharp zone", "DepthOfField", "SharpRange", "0.6", 0, 5, 0.05f, ON),
    pk::Slider("Transition", "DepthOfField", "Transition", "2.0", 0.05f, 10, 0.05f, ON),
    pk::Slider("Nearest focus (blocks)", "DepthOfField", "MinFocus", "12", 0.5f, 100, 0.5f, ON),
    pk::Slider("Focus speed", "DepthOfField", "FocusSpeed", "3", 0.1f, 20, 0.1f, ON),
    pk::Toggle("Pause while fighting or building", "DepthOfField", "PauseOnAction", "0", ON),
    pk::Slider("Pause (seconds)", "DepthOfField", "PauseSeconds", "4", 0.5f, 30, 0.5f, ON "&DepthOfField.PauseOnAction=1"),
#undef ON

#define ON "Bloom.Enabled=1"
    pk::Header("Bloom"),
    pk::Toggle("Enabled", "Bloom", "Enabled", "1"),
    pk::Key("Key: this bloom / the game's", "Bloom", "ToggleKey", "F4", ON),
    pk::Slider("Strength", "Bloom", "Intensity", "0.9", 0, 5, 0.05f, ON),
    pk::Slider("Threshold (lower = more glow)", "Bloom", "Threshold", "0.54", 0, 2, 0.01f, ON),
    pk::Slider("Soft threshold", "Bloom", "Softness", "0.33", 0, 1, 0.01f, ON),
    pk::Slider("Size", "Bloom", "Size", "0.15", 0, 1, 0.01f, ON),
    pk::Slider("Saturation", "Bloom", "Saturation", "1.0", 0, 2, 0.05f, ON),
    pk::Color("Bloom", "Bloom", "Color", "255,255,255", ON),
    pk::Slider("Game's own bloom kept", "Bloom", "GameBloom", "0", 0, 1, 0.01f, ON),
#undef ON

#define ON "AutoExposure.Enabled=1"
    pk::Header("Auto exposure"),
    pk::Toggle("Enabled", "AutoExposure", "Enabled", "1"),
    pk::Key("Key: auto exposure on / off", "AutoExposure", "ToggleKey", "F11", ON),
    pk::Slider("Strength", "AutoExposure", "Strength", "0.6", 0, 1, 0.01f, ON),
    pk::Slider("Darkens at most (EV)", "AutoExposure", "MinEV", "-1.0", -4, 0, 0.05f, ON),
    pk::Slider("Brightens at most (EV)", "AutoExposure", "MaxEV", "1.5", 0, 4, 0.05f, ON),
    pk::Slider("Darker / brighter (EV)", "AutoExposure", "Compensation", "0.0", -2, 2, 0.05f, ON),
    pk::Slider("Seconds to get used to light", "AutoExposure", "SpeedUp", "1.0", 0.1f, 10, 0.1f, ON),
    pk::Slider("Seconds to get used to darkness", "AutoExposure", "SpeedDown", "3.0", 0.1f, 10, 0.1f, ON),
    pk::Slider("Darkest part ignored (%)", "AutoExposure", "LowPercentile", "50", 0, 90, 1, ON),
    pk::Slider("Brightest part ignored above (%)", "AutoExposure", "HighPercentile", "95", 10, 100, 1, ON),
    pk::Slider("Weight of the center", "AutoExposure", "CenterWeight", "0.5", 0, 1, 0.01f, ON),
#undef ON
};
}  // namespace

PK_SETTINGS("PK Graphics", "pk-graphics.ini", kSettings)
