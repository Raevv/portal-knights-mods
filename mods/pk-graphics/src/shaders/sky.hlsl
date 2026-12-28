#include "common.hlsli"
// Small image of the sky only (a = share of sky). Its mips give soft sky colors.
Texture2D<float>  tDepth : register(t2);
Texture2D<float4> tColor : register(t3);
float4 PSMain(VsOut i) : SV_Target
{
    int2 p = int2(i.pos.xy) * 8;
    float4 sum = 0;
    [unroll] for (int y = 1; y < 8; y += 2)
        [unroll] for (int x = 1; x < 8; x += 2)
        {
            int2 q = min(p + int2(x, y), int2(Res.xy) - 1);
            if (IsSky(tDepth.Load(int3(q, 0)))) sum += float4(ToLinear(tColor.Load(int3(q, 0)).rgb), 1);
        }
    return sum / 16;
}
