#include "common.hlsli"
// The game's depth, read directly by a shader, to a plain texture.
Texture2D<float> tDepth : register(t2);
float PSMain(VsOut i) : SV_Target { return tDepth.Load(int3(i.pos.xy, 0)); }
