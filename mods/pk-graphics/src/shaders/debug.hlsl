#include "common.hlsli"
#include "lighting.hlsli"
#include "fog.hlsli"
#include "dof.hlsli"
// Debug views. Same inputs as the lighting pass, plus the sky image.
Texture2D<float4> tSky : register(t9);
Texture2D<float>  tCount : register(t10);
float4 PSMain(VsOut i) : SV_Target
{
    int view = (int)Debug.x;
    int2 p = int2(i.pos.xy);
    float d = tDepth.Load(int3(p, 0));
    Camera c = ReadCamera(tCam);
    float4 st0 = tState.Load(int3(0,0,0)), st1 = tState.Load(int3(1,0,0));
    if (!c.valid) return float4(1, 0, 1, 1);
    if (view == 8) return float4(ToScene(FogTone(tSky, i.uv, st0)), 1);
    if (view == 7) return float4(BlurSize(c, d, st1.x).xxx / max(Dof.y * Res.y / 1080, 0.01), 1);
    if (IsSky(d)) return view == 1 ? float4(0.2, 0.3, 0.6, 1) : float4(0, 0, 0, 1);
    Surface s = Resolve(c, p, d);
    if (view == 1) return float4(frac(s.w / 10).xxx * 0.15 + (1 - exp(-s.w / 60)) * 0.85, 1);
    if (view == 2) return float4(s.n * 0.5 + 0.5, 1);
    if (view == 3) return float4(s.light.aaa, 1);
    if (view == 4) return float4(ToScene(s.light.rgb * 2), 1);
    if (view == 5) return float4(SunShare(tShadow, s.rel + c.pos, s.n, ToLinear(tColor.Load(int3(p, 0)).rgb)).xxx, 1);
    if (view == 6) return float4(FogAmount(c, s.rel, st0, st1).xxx, 1);
    if (view == 9) return float4(frac((s.rel + c.pos) / 4 + 0.001), 1);
    if (view == 10) return float4(tCount.Load(int3(p / 2, 0)).xxx / Quality.w, 1);
    return tColor.Load(int3(p, 0));
}
