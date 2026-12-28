#include "common.hlsli"
// Ambient occlusion and one bounce of colored light, in a single march.
// Each slice around the pixel keeps a 32-sector mask of blocked directions.
// Light is only added for sectors that were still open, so thin objects do not
// block everything behind them. Based on published methods (visibility bitmask,
// Therrien et al. 2023; slice angles, Jimenez et al. 2016). Own implementation.
Texture2D<float>  tDist   : register(t2);
Texture2D<float4> tNormal : register(t3);
Texture2D<float4> tColor  : register(t4);

uint Sectors(float lo, float hi)
{
    int a = (int)round(saturate(lo) * 32), e = (int)round(saturate(hi) * 32);
    int n = e - a;
    if (n <= 0) return 0;
    return (n >= 32 ? 0xFFFFFFFFu : ((1u << n) - 1u)) << a;
}

float4 PSMain(VsOut i) : SV_Target   // rgb = bounced light, a = visibility
{
    int2 px = int2(i.pos.xy);
    float w = tDist.Load(int3(px, 0));
    if (w <= 0 || w > Ao2.w) return float4(0, 0, 0, 1);

    Camera c = ReadCamera(tCam);
    float2 uv = HalfUv(px);
    float3 n = tNormal.Load(int3(px, 0)).xyz;
    float3 rel = RelPos(c, uv, w);
    float3 v = -normalize(rel);
    rel += n * (w * 0.002);

    const float aoRadius = Ao.z, giRadius = max(Gi.z, Ao.z);
    const bool  gi = Gi.x > 0.5;
    const float radius = gi ? giRadius : aoRadius;
    float pxRadius = radius / w / c.invP.y * 0.5 * HalfRes.y;
    pxRadius = min(pxRadius, HalfRes.y * 0.35);
    if (pxRadius < 1.5) return float4(0, 0, 0, 1);

    const int slices = (int)Quality.x, steps = (int)Quality.y;
    float n1 = Ign(px, Frame.x), n2 = Ign(px + float2(47.0, 17.0), Frame.x + 11.0), n3 = Ign(px + float2(13.0, 71.0), Frame.x + 5.0);
    float3 light = 0;
    float  vis = 0;

    [loop] for (int s = 0; s < slices; ++s)
    {
        float phi = (s + n1) * PI / slices;
        float2 dir = float2(cos(phi), sin(phi));
        float3 dirW = c.right * dir.x - c.up * dir.y;
        float3 t = normalize(dirW - v * dot(dirW, v));
        float3 axis = cross(t, v);
        float3 pn = n - axis * dot(n, axis);
        float  pl = length(pn);
        float  gamma = sign(dot(t, pn)) * acos(clamp(dot(pn, v) / max(pl, 1e-4), -1, 1));
        uint aoMask = 0, giMask = 0;

        [loop] for (int k = 0; k < steps * 2; ++k)
        {
            float side = (k & 1) ? -1.0 : 1.0;
            float f = ((k >> 1) + n2) / steps;
            float off = max(f * f * pxRadius, (k >> 1) + 1.0);
            int2 q = int2(floor(px + 0.5 + dir * side * off));
            if (any(q < 0) || any(q >= int2(HalfRes.xy))) continue;
            float sw = tDist.Load(int3(q, 0));
            if (sw <= 0) continue;
            float3 delta = RelPos(c, HalfUv(q), sw) - rel;
            float  dist = length(delta);
            if (dist < 1e-3) continue;
            float3 front = delta / dist;
            // Samples far behind or in front must not act as an endless wall.
            float3 back = normalize(delta - v * Gi.w);
            float hf = side * acos(clamp(dot(front, v), -1, 1));
            float hb = side * acos(clamp(dot(back, v), -1, 1));
            float a0 = saturate((hf - gamma + PI * 0.5) / PI), a1 = saturate((hb - gamma + PI * 0.5) / PI);
            uint bits = Sectors(min(a0, a1), max(a0, a1));

            if (dist < aoRadius * (0.55 + 0.45 * n3)) aoMask |= bits;
            if (gi && dist < giRadius)
            {
                uint fresh = bits & ~giMask;
                giMask |= bits;
                if (fresh)
                {
                    float3 sn = tNormal.Load(int3(q, 0)).xyz;
                    float facing = saturate(dot(sn, -front) * 2.0);
                    float mip = clamp(log2(off * 0.15), 0, 4);
                    float3 col = tColor.SampleLevel(sLinear, (q + 0.5) * HalfRes.zw, mip).rgb;
                    light += min(col, 4) * (countbits(fresh) / 32.0) * saturate(dot(n, front)) * facing
                           * (1 - smoothstep(giRadius * 0.6, giRadius, dist));
                }
            }
        }
        vis += 1 - countbits(aoMask) / 32.0;
    }
    float fade = 1 - smoothstep(Ao2.z, Ao2.w, w);
    return float4(light / slices * 2.0 * fade, lerp(1, vis / slices, fade));
}
