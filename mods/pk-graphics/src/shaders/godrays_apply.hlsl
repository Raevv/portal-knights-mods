#include "common.hlsli"
#include "godrays.hlsli"
// Adds the rays to the finished scene.
Texture2D<float>  tDepth : register(t2);
Texture2D<float4> tColor : register(t3);
Texture2D<float>  tDist  : register(t4);
Texture2D<float2> tRays  : register(t5);
float4 PSMain(VsOut i) : SV_Target
{
    int2 p = int2(i.pos.xy);
    float4 col = tColor.Load(int3(p, 0));
    Camera c = ReadCamera(tCam);
    if (!c.valid) return col;
    float d = tDepth.Load(int3(p, 0)), w = min(IsSky(d) ? 1000 : ViewDist(c, d), Shaft.w);
    int2 b = p / 2; float2 f = (p & 1) * 0.5;
    float sum = 0, ws = 0;
    [unroll] for (int k = 0; k < 4; ++k)
    {
        int2 o = int2(k & 1, k >> 1), q = min(b + o, int2(HalfRes.xy) - 1);
        float sw = tDist.Load(int3(q, 0)); sw = min(sw <= 0 ? 1000 : sw, Shaft.w);
        float g = ((o.x ? f.x : 1 - f.x) * (o.y ? f.y : 1 - f.y) + 0.001) * (saturate(1 - abs(sw - w) / (0.12 * w + 0.3)) + 1e-3);
        sum += tRays.Load(int3(q, 0)).x * g; ws += g;
    }
    float rays = sum / ws;
    // Beams need shade around them. Where the air is lit everywhere there is
    // nothing to see but a veil over near objects: take it away.
    float around = 0;
    [unroll] for (int m = 4; m < 7; ++m) around += tRays.SampleLevel(sLinear, i.uv, m).y / 3;
    float open = lerp(Shaft2.w, max(Shaft2.w, 0.75), smoothstep(20, 70, w));   // the glow comes back far away
    rays *= lerp(1, open, smoothstep(0.55, 0.95, around));
    if (Debug.x == 11) return float4(rays.xxx, 1);
    float3 lin = ToLinear(col.rgb);
    float3 add = ShaftColor() * (rays * SunFocus(normalize(RelPos(c, i.uv, 1))) * Shaft.y);
    add *= 1 - 0.85 * saturate(Lum(lin));          // bright skies keep their detail
    float3 o = ToScene(lin + add) + (Ign(i.pos.xy, 0) - 0.5) / 255 * saturate(Lum(add) * 50);
    return float4(o, col.a);
}
