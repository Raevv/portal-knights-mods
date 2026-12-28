#include "common.hlsli"
// Slow values kept from frame to frame.
// texel 0: sky color, outdoor factor. texel 1: focus distance, fog base height, -, ready.
Texture2D<float>  tDepth : register(t2);
Texture2D<float4> tSky   : register(t3);
Texture2D<float4> tPrev  : register(t4);
Texture2D<float>  tShadow : register(t5);

float4 PSMain(VsOut i) : SV_Target
{
    Camera c = ReadCamera(tCam);
    float4 p0 = tPrev.Load(int3(0,0,0)), p1 = tPrev.Load(int3(1,0,0));
    bool ready = p1.w > 0.5 && Finite(p0) && Finite(p1);
    float dt = Frame.y;
    if (i.pos.x < 1)
    {
        uint mw, mh, levels; tSky.GetDimensions(0, mw, mh, levels);
        float4 s = tSky.SampleLevel(sLinear, 0.5, levels - 1);
        float seen = smoothstep(0.0005, 0.01, s.a);
        float3 now = s.rgb / max(s.a, 1e-4);
        float3 gameFog = ToLinear(saturate(GameFrag[7].rgb));
        float3 start = seen > 0 ? now : (Flags.y > 0.5 ? gameFog : 0.35);
        float3 sky = ready ? lerp(p0.rgb, now, seen * (1 - exp(-dt / 1.2))) : start;

        // Outside when some sky is visible, or when the sun reaches the ground.
        float lit = 0, n = 0;
        if (Flags.x > 0.5)
            [loop] for (int k = 0; k < 64; ++k)
            {
                float2 uv = (float2(k % 8, k / 8) + 0.5) / 8;
                float d = tDepth.Load(int3(uv * Res.xy, 0));
                if (IsSky(d)) continue;
                lit += SunVisibility(tShadow, RelPos(c, uv, ViewDist(c, d)) + c.pos, float3(0, 1, 0)); n += 1;
            }
        float outside = max(smoothstep(0.001, 0.02, s.a), smoothstep(0.05, 0.25, lit / max(n, 1)));
        float rate = outside > p0.a ? 1.0 : 3.0;
        return float4(sky, ready ? lerp(p0.a, outside, 1 - exp(-dt / rate)) : outside);
    }
    // Focus: what the crosshair points at, a few taps averaged as 1/distance.
    float inv = 0;
    static const float2 taps[5] = { float2(0,0), float2(1,0), float2(-1,0), float2(0,1), float2(0,-1) };
    [unroll] for (int k = 0; k < 5; ++k)
    {
        float d = tDepth.Load(int3((0.5 + taps[k] * float2(0.006, 0.01)) * Res.xy, 0));
        inv += IsSky(d) ? 0 : 1 / ViewDist(c, d);
    }
    float focus = clamp(1 / max(inv / 5, 1e-3), Dof2.x, 1000);
    // Blend in 1/distance so near and far changes feel equally smooth.
    float f = ready ? 1 / lerp(1 / p1.x, 1 / focus, 1 - exp(-dt * Dof2.w)) : focus;
    float base = ready ? lerp(p1.y, c.pos.y, 1 - exp(-dt / 6.0)) : c.pos.y;
    if (abs(base - c.pos.y) > 60) base = c.pos.y;
    return float4(f, base, 0, 1);
}
