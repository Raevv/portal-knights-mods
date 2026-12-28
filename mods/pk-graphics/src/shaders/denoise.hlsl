#include "common.hlsli"
// Edge-aware blur: only averages texels lying on the same surface.
Texture2D<float4> tValue  : register(t2);
Texture2D<float>  tDist   : register(t3);
Texture2D<float4> tNormal : register(t4);

float4 Blur(int2 p, int stride)
{
    float4 v = tValue.Load(int3(p, 0));
    float w = tDist.Load(int3(p, 0));
    if (w <= 0) return v;
    Camera c = ReadCamera(tCam);
    float3 n = tNormal.Load(int3(p, 0)).xyz, rel = RelPos(c, HalfUv(p), w);
    float4 sum = v * 4; float ws = 4;
    [unroll] for (int y = -1; y <= 1; ++y)
        [unroll] for (int x = -1; x <= 1; ++x)
        {
            if (x == 0 && y == 0) continue;
            int2 q = p + int2(x, y) * stride;
            if (any(q < 0) || any(q >= int2(HalfRes.xy))) continue;
            float sw = tDist.Load(int3(q, 0));
            if (sw <= 0) continue;
            float3 sn = tNormal.Load(int3(q, 0)).xyz;
            float plane = abs(dot(RelPos(c, HalfUv(q), sw) - rel, n));
            float k = (x == 0 || y == 0 ? 2.0 : 1.0) * saturate(1 - plane / (0.02 + 0.01 * w)) * pow(saturate(dot(n, sn)), 4);
            sum += tValue.Load(int3(q, 0)) * k; ws += k;
        }
    return sum / ws;
}
float4 PSNear(VsOut i) : SV_Target { return Blur(int2(i.pos.xy), 1); }
float4 PSWide(VsOut i) : SV_Target { return Blur(int2(i.pos.xy), 2); }
// Last pass for the bounced light only: occlusion keeps its fine detail.
float4 PSLight(VsOut i) : SV_Target { return float4(Blur(int2(i.pos.xy), 4).rgb, tValue.Load(int3(i.pos.xy, 0)).a); }
