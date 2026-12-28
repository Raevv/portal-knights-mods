#include "common.hlsli"
// Blends the noisy result with the previous frames, following camera motion.
Texture2D<float4> tNow      : register(t2);
Texture2D<float>  tDist     : register(t3);
Texture2D<float4> tHist     : register(t4);
Texture2D<float>  tHistN    : register(t5);
Texture2D<float>  tPrevDist : register(t6);
Texture2D<float4> tNormal   : register(t7);

struct Out { float4 value : SV_Target0; float count : SV_Target1; };

Out PSMain(VsOut i)
{
    int2 p = int2(i.pos.xy);
    Out o;
    o.value = tNow.Load(int3(p, 0));
    o.count = 1;
    float w = tDist.Load(int3(p, 0));
    if (w <= 0 || Flags.z < 0.5) return o;
    Camera c = ReadCamera(tCam), pc = ReadCamera(tPrevCam);
    if (!pc.valid) return o;

    float3 rel = RelPos(c, HalfUv(p), w);
    float3 n = tNormal.Load(int3(p, 0)).xyz;
    float3 prevRel = rel + (c.pos - pc.pos);
    float3 pp = Project(pc, prevRel);
    if (pp.z <= 0.05 || any(pp.xy < 0) || any(pp.xy > 1)) return o;

    float2 h = (pp.xy * Res.xy - 0.5) * 0.5;
    int2 b = int2(floor(h));
    float2 f = h - b;
    float4 sum = 0; float cnt = 0, ws = 0;
    [unroll] for (int k = 0; k < 4; ++k)
    {
        int2 o2 = int2(k & 1, k >> 1), q = b + o2;
        if (any(q < 0) || any(q >= int2(HalfRes.xy))) continue;
        float pw = tPrevDist.Load(int3(q, 0));
        if (pw <= 0) continue;
        float3 qr = RelPos(pc, HalfUv(q), pw);
        float plane = abs(dot(qr - prevRel, n));
        float ww = (o2.x ? f.x : 1 - f.x) * (o2.y ? f.y : 1 - f.y);
        ww *= plane < 0.02 + 0.012 * w ? 1 : 0;
        sum += tHist.Load(int3(q, 0)) * ww;
        cnt += tHistN.Load(int3(q, 0)) * ww;
        ws += ww;
    }
    if (ws < 0.05) return o;
    sum /= ws; cnt /= ws;

    // Keep the history within what the neighborhood shows now: limits trails.
    float4 m = 0, m2 = 0;
    [unroll] for (int y = -1; y <= 1; ++y)
        [unroll] for (int x = -1; x <= 1; ++x)
        {
            float4 s = tNow.Load(int3(clamp(p + int2(x, y) * 2, 0, int2(HalfRes.xy) - 1), 0));
            m += s; m2 += s * s;
        }
    m /= 9;
    float4 sd = sqrt(max(m2 / 9 - m * m, 0)) * 1.5 + float4(0.02, 0.02, 0.02, 0.04);
    float4 clamped = clamp(sum, m - sd, m + sd);
    float moved = saturate(length(sum - clamped) * 4);

    cnt = min(cnt * (1 - 0.6 * moved) + 1, Quality.w);
    o.value = lerp(clamped, o.value, 1 / cnt);
    o.count = cnt;
    return o;
}
