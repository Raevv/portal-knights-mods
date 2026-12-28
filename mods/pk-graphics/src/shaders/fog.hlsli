#ifndef PKG_FOG
#define PKG_FOG
float FogAmount(Camera c, float3 rel, float4 st0, float4 st1)
{
    float dist = length(rel);
    float far = max(dist - Fog.y, 0);
    if (far <= 0) return 0;
    float optical = Fog.z * 0.01 * far * far / (far + 25);   // eases in, no visible front
    if (Fog.w > 0.5)   // thinner with height: average density along the ray
    {
        float h0 = max((c.pos.y - st1.y) / Fog.w, -1), h1 = max((c.pos.y + rel.y - st1.y) / Fog.w, -1);
        float dh = h1 - h0;
        optical *= abs(dh) < 1e-3 ? exp(-h0) : (exp(-h0) - exp(-h1)) / dh;
    }
    float f = (1 - exp(-optical)) * Fog2.x;
    return f * lerp(1, st0.a, Fog2.z);
}

// Color of the air. Each world of the game has its own fog color, which follows
// the time of day: it leads. A share of the sky behind the object lets far
// shapes melt into it.
float3 FogTone(Texture2D<float4> sky, float2 uv, float4 st0)
{
    if (Fog2.y < 0.5) return FogColor.rgb;
    uint mw, mh, levels; sky.GetDimensions(0, mw, mh, levels);
    float4 sum = float4(st0.rgb, 1) * 0.02;
    [unroll] for (int m = 3; m < 7; ++m)
        sum += sky.SampleLevel(sLinear, uv, min(m, levels - 1.0)) * (m == 3 ? 0.5 : 1);
    float3 behind = sum.rgb / sum.a;
    float3 tone = Flags.y > 0.5 ? lerp(ToLinear(max(GameFrag[7].rgb, 0)), behind, 0.3) : behind;
    float l = Lum(tone);
    return max(l + (tone - l) * Fog2.w, 0);   // richer hue, same brightness
}
#endif
