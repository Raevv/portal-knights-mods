#include "common.hlsli"
#include "dof.hlsli"
Texture2D<float>  tDepth : register(t2);
Texture2D<float4> tColor : register(t3);
Texture2D<float4> tState : register(t4);
float4 PSMain(VsOut i) : SV_Target
{
    Camera c = ReadCamera(tCam);
    float focus = tState.Load(int3(1,0,0)).x;
    float4 center = tColor.Load(int3(i.pos.xy, 0));
    float r = BlurSize(c, tDepth.Load(int3(i.pos.xy, 0)), focus);
    if (!c.valid || r < 0.4) return center;
    float3 sum = ToLinear(center.rgb); float ws = 1;
    const int taps = (int)Dof2.z;
    float rot = Ign(i.pos.xy, 0) * 2 * PI;
    [loop] for (int k = 0; k < taps; ++k)
    {
        float dist = sqrt((k + 0.5) / taps) * r;
        float a = k * 2.3999632 + rot;
        float2 uv = i.uv + float2(cos(a), sin(a)) * dist * Res.zw;
        float sr = BlurSize(c, tDepth.SampleLevel(sPoint, uv, 0), focus);
        float w = saturate(sr - dist + 1);   // sharp objects never bleed into the blur
        sum += ToLinear(tColor.SampleLevel(sLinear, uv, 0).rgb) * w; ws += w;
    }
    return float4(ToScene(sum / ws), center.a);
}
