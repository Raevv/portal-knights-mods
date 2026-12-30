// PK Graphics shaders, version 5
// Shared constants and helpers.
#ifndef PKG_COMMON
#define PKG_COMMON

cbuffer Settings : register(b0)
{
    float4 Res;        // full size: w, h, 1/w, 1/h
    float4 HalfRes;    // half size: w, h, 1/w, 1/h
    float4 Frame;      // noise index, frame time (s), time (s), 1 when the scene holds display (gamma) values
    float4 Ao;         // enabled, intensity, radius (blocks), strength kept in sunlight
    float4 Ao2;        // power, darkest value, fade start, fade end (blocks)
    float4 Gi;         // enabled, intensity, radius (blocks), thickness (blocks)
    float4 Tint;       // enabled, strength, saturation, sky share in occluded areas
    float4 Fog;        // enabled, start, density, height falloff (blocks, 0 = off)
    float4 Fog2;       // max opacity, automatic color, reduce in caves, color saturation
    float4 FogColor;   // manual color, linear
    float4 Dof;        // enabled, max blur (pixels), sharp range (ratio), transition (ratio)
    float4 Dof2;       // minimum focus distance, fade 0..1, taps, focus speed
    float4 Quality;    // slices, steps per side, denoise passes, history length
    float4 Debug;      // debug view, unused, unused, unused
    float4 Flags;      // shadow map usable, light data usable, history usable, sky depth limit
    float4 TintColor;  // manual shadow color (linear), 1 = use the sky instead
    float4 Gi2;        // extra bounces (0 to 1), unused, unused, unused
    float4 Shaft;      // enabled, intensity, density, longest distance (blocks)
    float4 Shaft2;     // steps, focus around the sun, color saturation, haze kept in open air
    float4 Shaft3;     // threshold: how much shade the rays need around them
    float4 Expo;       // auto exposure: strength, lowest EV, highest EV, compensation (EV)
    float4 Expo2;      // seconds to adapt to light, to darkness, darkest and brightest part of the measure (0 to 1)
    float4 Expo3;      // center weight, mouse cursor visible, number of its appearances, seconds since the last one
    float4 Expo4;      // 1 = adapt at once, GPU time in ms, unused, unused
    float4 Bloom;      // enabled, intensity, threshold (display value), softness of the threshold
    float4 Bloom2;     // spread from one size to the next, 1 / sum of the sizes, color saturation, share of the game's own bloom kept
    float4 BloomColor; // tint, linear
};

// Raw copies of the game's own constants, taken while it draws the terrain.
cbuffer GameView : register(b1)
{
    float4 ViewProj[4];
    float4 WorldToShadow[12];   // 4 cascades of 3 rows
    float4 ViewRowZ;
    float4 GameAmbient;
    float4 GameViewRest[14];
};
cbuffer GameFragment : register(b2) { float4 GameFrag[16]; };
cbuffer GameLight    : register(b3) { float4 GameSun[16]; };

Texture2D<float4> tCam     : register(t0);
Texture2D<float4> tPrevCam : register(t1);

SamplerState sPoint  : register(s0);
SamplerState sLinear : register(s1);
SamplerComparisonState sShadow : register(s2);

static const float PI = 3.14159265;

struct VsOut { float4 pos : SV_Position; float2 uv : TEXCOORD0; };

float  Lum(float3 c)      { return dot(c, float3(0.2126, 0.7152, 0.0722)); }
float3 ToLinear(float3 c) { return Frame.w > 0.5 ? pow(max(c, 0), 2.2) : c; }
float3 ToScene(float3 c)  { return Frame.w > 0.5 ? pow(max(c, 0), 1.0 / 2.2) : c; }

// The scene only holds lit color: its hue and part of its brightness stand in for the surface color.
float3 Albedo(float3 lin) { return lin / (max(lin.r, max(lin.g, lin.b)) + 0.12) * 0.8; }

// ---- Camera ---------------------------------------------------------------
struct Camera { float3 pos; float3 right; float3 up; float3 fwd; float2 invP; float a; float b; bool valid; };

Camera ReadCamera(Texture2D<float4> t)
{
    float4 c0 = t.Load(int3(0,0,0)), c1 = t.Load(int3(1,0,0)), c2 = t.Load(int3(2,0,0)),
           c3 = t.Load(int3(3,0,0)), c4 = t.Load(int3(4,0,0));
    Camera c;
    c.pos = c0.xyz; c.valid = c0.w > 0.5;
    c.right = c1.xyz; c.up = c2.xyz; c.fwd = c3.xyz;
    c.invP = float2(c1.w, c2.w);
    c.a = c3.w; c.b = c4.x;
    return c;
}

bool  IsSky(float d)               { return d >= Flags.w; }
float ViewDist(Camera c, float d)  { return c.b / min(d - c.a, -1e-7); }
// Position relative to the camera: keeps precision far from the world origin.
float3 RelPos(Camera c, float2 uv, float w)
{
    float2 ndc = float2(uv.x * 2 - 1, 1 - uv.y * 2);
    return w * (c.fwd + c.right * (ndc.x * c.invP.x) + c.up * (ndc.y * c.invP.y));
}
// xy = uv, z = distance along the view axis
float3 Project(Camera c, float3 rel)
{
    float w = dot(rel, c.fwd);
    float2 ndc = float2(dot(rel, c.right) / c.invP.x, dot(rel, c.up) / c.invP.y) / max(w, 1e-4);
    return float3(ndc.x * 0.5 + 0.5, 0.5 - ndc.y * 0.5, w);
}

// Half resolution texel <-> the exact full resolution pixel it was read from.
float2 HalfUv(int2 p) { return (p * 2 + 0.5) * Res.zw; }

// ---- Sun shadows, read from the game's own shadow map --------------------
float SunVisibility(Texture2D<float> shadow, float3 world, float3 n)
{
    if (Flags.x < 0.5) return 1;
    float4 p = float4(world + n * 0.06, 1);
    static const float2 centers[4] = { float2(.25,.25), float2(.75,.25), float2(.25,.75), float2(.75,.75) };
    [unroll] for (int i = 0; i < 4; ++i)
    {
        float3 q = float3(dot(WorldToShadow[i*3], p), dot(WorldToShadow[i*3+1], p), dot(WorldToShadow[i*3+2], p));
        float2 d = abs(q.xy - centers[i]);
        if (max(d.x, d.y) < 0.24)
            return shadow.SampleCmpLevelZero(sShadow, q.xy, q.z);
    }
    return 1;
}

// Part of the light that comes straight from the sun, 0 (shade) to 1 (full sun).
float SunShare(Texture2D<float> shadow, float3 world, float3 n, float3 sceneLinear)
{
    if (Flags.y < 0.5) return smoothstep(0.12, 0.45, Lum(sceneLinear));
    float ndl = saturate(dot(n, normalize(GameSun[0].xyz)));
    if (ndl > 0) ndl *= SunVisibility(shadow, world, n);
    float sun = ndl * Lum(max(GameSun[1].xyz, 0));
    return sun / (sun + max(Lum(max(GameAmbient.xyz, 0)), 0.15));
}

bool Finite(float4 v) { return all((asuint(v) & 0x7F800000) != 0x7F800000); }
float Ign(float2 p, float offset)   // interleaved gradient noise (Jimenez 2014)
{
    p += 5.588238 * offset;
    return frac(52.9829189 * frac(dot(p, float2(0.06711056, 0.00583715))));
}
#endif
