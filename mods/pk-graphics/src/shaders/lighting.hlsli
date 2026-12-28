#ifndef PKG_LIGHTING
#define PKG_LIGHTING
Texture2D<float>  tDepth  : register(t2);
Texture2D<float4> tColor  : register(t3);
Texture2D<float4> tLight  : register(t4);
Texture2D<float>  tDist   : register(t5);
Texture2D<float4> tNormal : register(t6);
Texture2D<float>  tShadow : register(t7);
Texture2D<float4> tState  : register(t8);

struct Surface { float3 rel; float3 n; float w; float4 light; };

// Full resolution value from the four nearest half resolution texels that
// belong to the same surface: no halo around objects.
Surface Resolve(Camera c, int2 p, float d)
{
    Surface s;
    s.w = ViewDist(c, d);
    s.rel = RelPos(c, (p + 0.5) * Res.zw, s.w);
    int2 b = p / 2; float2 f = (p & 1) * 0.5;
    float4 sum = 0; float3 n = 0; float ws = 0, best = 1e9; float4 bv = float4(0,0,0,1); float3 bn = -normalize(s.rel);
    [unroll] for (int k = 0; k < 4; ++k)
    {
        int2 o = int2(k & 1, k >> 1), q = min(b + o, int2(HalfRes.xy) - 1);
        float sw = tDist.Load(int3(q, 0));
        if (sw <= 0) continue;
        float3 sn = tNormal.Load(int3(q, 0)).xyz;
        float4 v = tLight.Load(int3(q, 0));
        float plane = abs(dot(RelPos(c, HalfUv(q), sw) - s.rel, sn));
        float k2 = (o.x ? f.x : 1 - f.x) * (o.y ? f.y : 1 - f.y) + 0.001;
        k2 *= saturate(1 - plane / (0.03 + 0.008 * s.w)) + 1e-5;
        sum += v * k2; n += sn * k2; ws += k2;
        if (plane < best) { best = plane; bv = v; bn = sn; }
    }
    s.light = ws > 1e-4 ? sum / ws : bv;
    s.n = ws > 1e-4 && dot(n, n) > 1e-8 ? normalize(n) : bn;
    return s;
}

float3 SkyTint()   // hue of the shadows (sky or chosen color), brightness removed
{
    float3 sky = TintColor.w > 0.5 ? tState.Load(int3(0, 0, 0)).rgb : TintColor.rgb;
    float3 t = sky / max(Lum(sky), 0.02);
    return clamp(lerp(1, t, Tint.z), 0.25, 2.4);
}
#endif
