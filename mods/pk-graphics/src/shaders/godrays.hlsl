#include "common.hlsli"
#include "godrays.hlsli"
// Sun rays in the air. Each pixel walks from the camera to the scene and asks
// the game's own shadow map whether the sun reaches that point, so trees and
// walls cut the light even when the sun is off screen.
Texture2D<float> tDist   : register(t2);   // half resolution distance, 0 = sky
Texture2D<float> tShadow : register(t3);
Texture2D<float2> tValue : register(t3);   // blur passes

// 0 to 1 = lit, below 0 = outside the shadow map
float SunAt(float3 world)
{
    float4 p = float4(world, 1);
    static const float2 centers[4] = { float2(.25,.25), float2(.75,.25), float2(.25,.75), float2(.75,.75) };
    [unroll] for (int i = 0; i < 4; ++i)
    {
        float3 q = float3(dot(WorldToShadow[i*3], p), dot(WorldToShadow[i*3+1], p), dot(WorldToShadow[i*3+2], p));
        float2 d = abs(q.xy - centers[i]);
        if (max(d.x, d.y) < 0.24 && q.z > 0 && q.z < 1) return tShadow.SampleCmpLevelZero(sShadow, q.xy, q.z);
    }
    return -1;
}

// x = light gathered, y = share of the walk that is in the sun
float2 PSMarch(VsOut i) : SV_Target
{
    Camera c = ReadCamera(tCam);
    if (!c.valid || Flags.x < 0.5 || Flags.y < 0.5) return 0;
    int2 p = int2(i.pos.xy);
    float w = tDist.Load(int3(p, 0));
    float3 ray = RelPos(c, HalfUv(p), 1);
    float  perW = length(ray), end = w > 0 ? min(w * perW, Shaft.w) : Shaft.w;
    float3 dir = ray / perW;
    const int steps = (int)Shaft2.x;
    float jitter = Ign(p, 0), sigma = Shaft.z * 0.02;
    float lit = 0, known = 0, all = 0;
    [loop] for (int k = 0; k < steps; ++k)
    {
        // Short steps near the camera, longer ones far away.
        float t = (k + jitter) / steps, next = (k + 1.0) / steps, prev = k / (float)steps;
        float s = end * t * t, len = end * (next * next - prev * prev);
        float a = len * sigma * exp(-s * sigma);
        float v = SunAt(c.pos + dir * s);
        all += a;
        if (v >= 0) { lit += v * a; known += a; }
    }
    // Beyond the shadow map: assume the same share of sun as in the known part.
    // The threshold separates the beams from the general haze.
    float share = known > 0 ? lit / known : 0;
    return float2(all * pow(share, 1 + Shaft3.x), share);
}

// Removes the grain of the walk without crossing object edges.
float2 Blur(int2 p, int2 axis)
{
    float  w = tDist.Load(int3(p, 0));
    float2 v = tValue.Load(int3(p, 0));
    if (w <= 0) w = 1000;
    float2 sum = v; float ws = 1;
    [unroll] for (int k = -4; k <= 4; ++k)
    {
        if (k == 0) continue;
        int2 q = p + axis * k;
        if (any(q < 0) || any(q >= int2(HalfRes.xy))) continue;
        float sw = tDist.Load(int3(q, 0));
        if (sw <= 0) sw = 1000;
        // Far surfaces beyond the walk all look the same to it.
        float a = min(w, Shaft.w), b = min(sw, Shaft.w);
        float g = exp(-k * k / 10.0) * saturate(1 - abs(a - b) / (0.12 * a + 0.3));
        sum += tValue.Load(int3(q, 0)) * g; ws += g;
    }
    return sum / ws;
}
float2 PSBlurX(VsOut i) : SV_Target { return Blur(int2(i.pos.xy), int2(1, 0)); }
float2 PSBlurY(VsOut i) : SV_Target { return Blur(int2(i.pos.xy), int2(0, 1)); }
