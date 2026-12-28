#include "common.hlsli"
#include "fog.hlsli"
// Distance fog. Output is blended over the scene: rgb = color, a = opacity.
Texture2D<float>  tDepth : register(t2);
Texture2D<float4> tSky   : register(t3);
Texture2D<float4> tState : register(t4);
float4 PSMain(VsOut i) : SV_Target
{
    float d = tDepth.Load(int3(i.pos.xy, 0));
    Camera c = ReadCamera(tCam);
    if (!c.valid || IsSky(d)) return 0;
    float4 st0 = tState.Load(int3(0,0,0)), st1 = tState.Load(int3(1,0,0));
    float f = FogAmount(c, RelPos(c, i.uv, ViewDist(c, d)), st0, st1);
    float3 tone = ToScene(FogTone(tSky, i.uv, st0));
    tone += (Ign(i.pos.xy, 0) - 0.5) / 255;   // hides banding
    return float4(tone, saturate(f));
}
