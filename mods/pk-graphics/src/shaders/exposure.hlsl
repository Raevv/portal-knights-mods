#include "common.hlsli"
// Auto exposure: measures how bright the image is, adapts like the eye, then brightens or darkens it.
//   PSReduce    luminance of the image, an eighth of its size
//   CSHistogram how many pixels have each brightness (log2 of the linear luminance)
//   CSAdapt     brightness measured -> exposure in EV, slowly
//   PSApply     exposure put on the image, bright parts kept
//   PSDebug     histogram and values
// The measure is always made on the image before this effect, so it cannot react to itself.

#define BINS 128
static const float LOW_EV = -12, RANGE_EV = 16;   // brightness covered by the histogram: -12 to +4
static const float NEUTRAL = -2.0;                // brightness of an ordinary day in the game: left as it is
static const float DEAD_ZONE = 0.25;              // changes smaller than this are ignored, in EV
static const float CREEP = 8;                     // ... or followed this slowly (s), too slow to be seen
static const float SETTLE = 0.6;                  // after a jump, follow without delay for this long (s)
static const float KNEE = 0.6;                    // display value where the protection of bright parts begins

float BinEv(float bin) { return LOW_EV + RANGE_EV * bin / (BINS - 1); }
float EvBin(float ev)  { return saturate((ev - LOW_EV) / RANGE_EV) * (BINS - 1); }

// ---- 1. Small image ---------------------------------------------------------
Texture2D<float4> tColor : register(t2);
float PSReduce(VsOut i) : SV_Target
{
    float sum = 0;   // 16 bilinear reads cover 8x8 pixels
    [unroll] for (int k = 0; k < 16; ++k)
    {
        float2 at = i.uv + (float2(k % 4, k / 4) * 2 - 3) * Res.zw;
        sum += Lum(ToLinear(tColor.SampleLevel(sLinear, at, 0).rgb));
    }
    return clamp(sum / 16, 0, 16);
}

// ---- 2. Histogram -----------------------------------------------------------
Texture2D<float> tLum : register(t2);
RWStructuredBuffer<uint>   uBins  : register(u0);
RWStructuredBuffer<float4> uState : register(u1);
// uState[0]: EV applied, brightness followed, brightness smoothed, ready
// uState[1]: camera position, time left before calm
// uState[2]: camera direction, number of the cursor appearance already dismissed
// uState[3]: brightness measured, EV wanted, 1 while on hold, -

[numthreads(8, 8, 1)]
void CSHistogram(uint3 id : SV_DispatchThreadID)
{
    uint w, h; tLum.GetDimensions(w, h);
    if (id.x >= w || id.y >= h) return;
    float2 q = (id.xy + 0.5) / float2(w, h) * 2 - 1;
    uint weight = (uint)(lerp(1, exp(-1.5 * dot(q, q)), Expo3.x) * 64 + 0.5);
    // Shared between the two nearest bins, so that slow changes give a smooth measure.
    float at = EvBin(log2(max(tLum[id.xy], 1.0 / 4096)));
    uint bin = min((uint)at, BINS - 2);
    uint upper = (uint)(weight * (at - bin) + 0.5);
    InterlockedAdd(uBins[bin], weight - upper);
    InterlockedAdd(uBins[bin + 1], upper);
}

// ---- 3. Adaptation ----------------------------------------------------------
[numthreads(1, 1, 1)]
void CSAdapt()
{
    float total = 0;
    [loop] for (int i = 0; i < BINS; ++i) total += uBins[i];
    Camera c = ReadCamera(tCam);
    if (total < 1 || !c.valid) return;

    // Average without the darkest and the brightest parts.
    float lo = total * Expo2.z, hi = total * Expo2.w, seen = 0, sum = 0, kept = 0;
    [loop] for (int k = 0; k < BINS; ++k)
    {
        float n = uBins[k], part = max(min(seen + n, hi) - max(seen, lo), 0);
        sum += part * BinEv(k); kept += part; seen += n;
    }
    float now = kept > 0 ? sum / kept : NEUTRAL;

    float4 s0 = uState[0], s1 = uState[1], s2 = uState[2];
    float dt = Frame.y;
    bool ready = s0.w > 0.5 && Finite(s0) && Finite(s1) && Finite(s2);
    bool jump = !ready || Expo4.x > 0.5 || distance(c.pos, s1.xyz) > 20;
    float settle = jump ? SETTLE : max(s1.w - dt, 0);

    // A mouse cursor that appears means a menu, until the camera moves again:
    // the game can also be played with a visible cursor.
    bool hold = false;
    if (Expo3.y > 0.5 && settle <= 0)
    {
        bool moved = distance(c.pos, s1.xyz) > 0.15 || distance(c.fwd, s2.xyz) > 0.02;
        if (Expo3.w < 0.4) { hold = true; s1.xyz = c.pos; s2.xyz = c.fwd; }   // the camera may still be slowing down
        else if (s2.w != Expo3.z && !moved) hold = true;
        else s2.w = Expo3.z;
    }

    float ev = s0.x, follow = s0.y, smooth = s0.z;
    if (!hold)
    {
        // Smoothed twice (here and below): a flash is over before it shows.
        smooth = settle > 0 ? now : lerp(now, smooth, exp(-dt / 0.2));
        float d = smooth - follow;
        follow = settle > 0 ? smooth : follow + sign(d) * max(abs(d) - DEAD_ZONE, 0) + clamp(d, -DEAD_ZONE, DEAD_ZONE) * (1 - exp(-dt / CREEP));
        s1.xyz = c.pos; s2.xyz = c.fwd;
    }
    float goal = clamp(Expo.x * (NEUTRAL - follow + Expo.w), Expo.y, Expo.z);
    if (!hold)   // 95% of the way in the time chosen
        ev = settle > 0 ? goal : lerp(goal, ev, exp(-3 * dt / (goal < ev ? Expo2.x : Expo2.y)));

    uState[0] = float4(ev, follow, smooth, 1);
    uState[1] = float4(s1.xyz, settle);
    uState[2] = s2;
    uState[3] = float4(now, goal, hold ? 1 : 0, 0);
}

// ---- 4. Exposure ------------------------------------------------------------
StructuredBuffer<float4> tState : register(t3);
float4 PSApply(VsOut i) : SV_Target
{
    float4 c = tColor.Load(int3(i.pos.xy, 0));
    float ev = tState[0].x;
    if (!(abs(ev) > 0.001)) return c;
    float gain = Frame.w > 0.5 ? exp2(ev / 2.2) : exp2(ev);
    float x = max(c.r, max(c.g, c.b));
    float scale = gain;
    // Bright parts follow a curve instead of being cut at 1. Brightening: what was just below white
    // stays just below white. Darkening: white stays near white, and part of what was above it comes back.
    float y0 = KNEE * min(gain, 1), x0 = y0 / gain, white = gain >= 1 ? 1 : 1 + (1 / gain - 1) * 0.5;
    if (x > x0)
    {
        float s = gain * (white - x0) / (1 - y0), t = (x - x0) / (white - x0);
        float curve = t < 1 ? s * t / (1 + (s - 1) * t) : 1 + (t - 1) / s;
        scale = (y0 + (1 - y0) * curve) / x;
    }
    float3 o = max(c.rgb, 0) * scale;
    // Hides the steps left by the 8-bit screen. Nothing when the exposure does nothing.
    float2 p = i.pos.xy;
    float3 noise = float3(Ign(p, Frame.x), Ign(p + 37, Frame.x), Ign(p + 71, Frame.x)) - 0.5;
    return float4(max(o + noise / 255 * saturate(abs(ev) * 8), 0), c.a);
}

// ---- 5. Debug view ----------------------------------------------------------
StructuredBuffer<uint> tBins : register(t4);
static const uint GLYPHS[24] = { 0x7B6F, 0x2C97, 0x73E7, 0x73CF, 0x5BC9, 0x79CF, 0x79EF, 0x7249, 0x7BEF, 0x7BCF,   // 0-9
    0x0002, 0x05D0, 0x01C0, 0x0000, 0x4927, 0x5B6F, 0x5FED, 0x79E7, 0x5B6A, 0x796F, 0x7BED, 0x5BED, 0x6B6E, 0x79CF };  // . + - space L U M E V G A H D S
static const uint4 WORDS[5] = { uint4(14, 15, 16, 13), uint4(17, 18, 13, 13), uint4(19, 0, 20, 14), uint4(16, 23, 13, 13), uint4(21, 0, 14, 22) };  // LUM EV GOAL MS HOLD

bool Letter(uint g, int2 p)   // p: 3 x 5 dots
{
    if (any(p < 0) || p.x > 2 || p.y > 4) return false;
    return (GLYPHS[g] >> (14 - (p.y * 3 + p.x))) & 1;
}
bool TextLine(int2 p, int word, float v, bool number)
{
    if (p.x < 0 || p.y < 0 || p.y > 4) return false;
    int at = p.x / 4; p.x -= at * 4;
    if (at < 4) return Letter(WORDS[word][at], p);
    if (!number || at < 5 || at > 10) return false;
    uint n = (uint)(min(abs(v), 99.99) * 100 + 0.5);
    uint g = 13;
    if (at == 5) g = v < 0 ? 12 : 11;
    if (at == 6) g = n >= 1000 ? n / 1000 : 13;
    if (at == 7) g = (n / 100) % 10;
    if (at == 8) g = 10;
    if (at == 9) g = (n / 10) % 10;
    if (at == 10) g = n % 10;
    return Letter(g, p);
}
float4 PSDebug(VsOut i) : SV_Target
{
    float4 c = tColor.Load(int3(i.pos.xy, 0));
    float dot3 = max(floor(Res.y / 270), 1);   // size of one dot of text
    float2 size = float2(BINS, 100) * dot3, p = i.pos.xy - float2(0.03, 0.22) * Res.xy;
    if (any(p < 0) || any(p >= size)) return c;
    float3 back = c.rgb * 0.25;
    int2 q = int2(p / dot3);

    float4 s0 = tState[0], s3 = tState[3];
    if (q.y < 36)
    {
        int row = (q.y - 3) / 8; int2 at = int2(q.x - 3, (q.y - 3) % 8);
        if (q.y < 3) return float4(back, c.a);
        float v = row == 0 ? s3.x : row == 1 ? s0.x : row == 2 ? s3.y : Expo4.y;
        bool on = row < 4 && TextLine(at, row, v, true);
        if (row == 1 && s3.z > 0.5) on = on || TextLine(at - int2(56, 0), 4, 0, false);
        return float4(on ? 1 : back, c.a);
    }
    float total = 0, most = 1, before = 0;
    [loop] for (int k = 0; k < BINS; ++k) { float n = tBins[k]; total += n; most = max(most, n); if (k < q.x) before += n; }
    float n0 = tBins[q.x], share = (before + n0 * 0.5) / max(total, 1);
    if (q.x == (int)EvBin(s3.x)) return float4(1, 0.8, 0.1, c.a);    // measured now
    if (q.x == (int)EvBin(NEUTRAL)) return float4(0.2, 0.6, 1, c.a); // brightness left as it is
    bool bar = (100 - q.y) / 62.0 <= sqrt(n0 / most);
    float3 tone = share >= Expo2.z && share <= Expo2.w ? 0.9 : 0.4;  // gray: ignored parts
    return float4(bar ? tone : back, c.a);
}
