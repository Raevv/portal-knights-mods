#include "common.hlsli"
// Multisampled depth to a plain texture (first sample).
Texture2DMS<float> tDepthMs : register(t2);
float PSMain(VsOut i) : SV_Target { return tDepthMs.Load(int2(i.pos.xy), 0); }
