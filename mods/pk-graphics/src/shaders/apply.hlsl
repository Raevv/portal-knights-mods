#include "common.hlsli"
#include "lighting.hlsli"
// Puts occlusion, bounced light and shadow color into the scene.
// The result is written as scene * mul + add, so it also works on
// multisampled targets.
struct Out { float4 add : SV_Target0; float4 mul : SV_Target1; };

Out PSMain(VsOut i)
{
    Out o; o.add = 0; o.mul = 1;
    int2 p = int2(i.pos.xy);
    float d = tDepth.Load(int3(p, 0));
    Camera c = ReadCamera(tCam);
    if (!c.valid || IsSky(d)) return o;

    float3 raw = tColor.Load(int3(p, 0)).rgb;
    float3 col = ToLinear(raw);
    Surface s = Resolve(c, p, d);
    if (s.w > Ao2.w) return o;
    float fade = 1 - smoothstep(Ao2.z, Ao2.w, s.w);
    float sun = SunShare(tShadow, s.rel + c.pos, s.n, col);
    float shade = 1 - sun;
    // Under a roof the sky no longer colors the shadows.
    float3 tint = lerp(1, SkyTint(), TintColor.w > 0.5 ? lerp(0.25, 1, tState.Load(int3(0, 0, 0)).a) : 1);
    float3 res = col;

    if (Tint.x > 0.5)   // shadows take the tint, at equal brightness
    {
        float k = Tint.y * smoothstep(0.35, 0.85, shade) * fade;   // lit surfaces keep their color
        float3 hue = lerp(1, tint, k);
        res *= hue * (Lum(col) + 1e-4) / (Lum(col * hue) + 1e-4);
        // Strongly colored surfaces barely react to a filter: mix in some plain tint.
        res = lerp(res, Lum(col) * tint, 0.15 * k);
    }
    if (Ao.x > 0.5)     // strongest in the shade, light touch in full sun
    {
        float k = Ao.y * lerp(1, Ao.w, sun);
        float open = pow(saturate(s.light.a), Ao2.x * k);
        float3 floorColor = Ao2.y * lerp(1, tint, Tint.x * Tint.w);   // never pure black or gray
        res *= lerp(floorColor, 1, open);
    }
    if (Gi.x > 0.5)
    {
        // The scene only holds lit color: use its hue and part of its brightness as albedo.
        float3 albedo = Albedo(col);
        res += s.light.rgb * albedo * Gi.y * lerp(0.45, 1, shade);
    }
    float3 target = ToScene(res);
    float3 mul = saturate(target / max(raw, 1.0 / 255));
    o.mul = float4(mul, 1);
    o.add = float4(max(target - raw * mul, 0), 0);
    return o;
}
