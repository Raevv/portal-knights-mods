#include "common.hlsli"
// Bloom: light spreading around what is really bright. Takes the place of the game's own.
//   PSBright  keeps what is above the threshold, half size
//   PSDown    halves the size, 7 sizes in all
//   PSUp      adds each size to the one above, from the smallest to the largest
//   PSApply   puts the result on the scene
//   PSKeep    lowers the game's own bloom, just before the game adds it
Texture2D<float4> tSrc   : register(t2);
Texture2D<float4> tGlow  : register(t3);

// Soft threshold on the strongest channel, so that a red lamp counts as much as a white one.
float3 Bright(float3 scene)
{
    scene = min(max(scene, 0), 8);
    float x = max(scene.r, max(scene.g, scene.b)), soft = Bloom.z * Bloom.w + 1e-4;
    float k = clamp(x - Bloom.z + soft, 0, 2 * soft);
    float kept = max(k * k / (4 * soft), x - Bloom.z) / max(x, 1e-4);
    return ToLinear(scene) * kept;
}
float4 PSBright(VsOut i) : SV_Target
{
    // Four groups of pixels, the brightest ones held back: a lone bright pixel must not flicker.
    float3 sum = 0; float ws = 0;
    [unroll] for (int k = 0; k < 4; ++k)
    {
        float3 c = tSrc.SampleLevel(sLinear, i.uv + (float2(k & 1, k >> 1) * 2 - 1) * Res.zw, 0).rgb;
        c = Finite(float4(c, 1)) ? Bright(c) : 0;
        float w = 1 / (1 + Lum(c));
        sum += c * w; ws += w;
    }
    return float4(sum / ws, 1);
}

float2 Texel() { float w, h; tSrc.GetDimensions(w, h); return 1 / float2(w, h); }
float3 At(float2 uv) { return tSrc.SampleLevel(sLinear, uv, 0).rgb; }

float4 PSDown(VsOut i) : SV_Target
{
    // A wide box and a narrow one, overlapping: no squares, and nothing jumps when the camera moves.
    float2 t = Texel(), uv = i.uv;
    float3 inner = At(uv + t * float2(-1,-1)) + At(uv + t * float2(1,-1)) + At(uv + t * float2(-1,1)) + At(uv + t * float2(1,1));
    float3 cross_ = At(uv + t * float2(-2,0)) + At(uv + t * float2(2,0)) + At(uv + t * float2(0,-2)) + At(uv + t * float2(0,2));
    float3 corner = At(uv + t * float2(-2,-2)) + At(uv + t * float2(2,-2)) + At(uv + t * float2(-2,2)) + At(uv + t * float2(2,2));
    return float4(inner * 0.125 + At(uv) * 0.125 + cross_ * 0.0625 + corner * 0.03125, 1);
}
float4 PSUp(VsOut i) : SV_Target   // added to the size above
{
    float2 t = Texel(), uv = i.uv;
    float3 c = At(uv) * 4;
    c += (At(uv + t * float2(-1,0)) + At(uv + t * float2(1,0)) + At(uv + t * float2(0,-1)) + At(uv + t * float2(0,1))) * 2;
    c += At(uv + t * float2(-1,-1)) + At(uv + t * float2(1,-1)) + At(uv + t * float2(-1,1)) + At(uv + t * float2(1,1));
    return float4(c / 16 * Bloom2.x, 1);
}

float4 PSApply(VsOut i) : SV_Target
{
    float4 col = tSrc.Load(int3(i.pos.xy, 0));
    float3 glow = tGlow.SampleLevel(sLinear, i.uv, 0).rgb * Bloom2.y;   // same amount of light at any size
    glow = max(lerp(Lum(glow).xxx, glow, Bloom2.z), 0) * BloomColor.rgb * Bloom.y;
    if (Debug.x == 13) return float4(ToScene(glow), col.a);
    if (Lum(glow) < 1e-5) return col;   // untouched, to the last bit
    float3 o = ToScene(ToLinear(col.rgb) + glow) + (Ign(i.pos.xy, 0) - 0.5) / 255 * saturate(Lum(glow) * 200);
    return float4(o, col.a);
}

float4 PSKeep(VsOut i) : SV_Target { return float4(0, 0, 0, Bloom2.w); }   // blended: image * alpha
