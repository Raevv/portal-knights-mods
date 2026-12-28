#include "common.hlsli"
// Half resolution distance, world normal rebuilt from depth, and linear color.
Texture2D<float>  tDepth : register(t2);
Texture2D<float4> tColor : register(t3);
Texture2D<float4> tHist     : register(t4);   // light found in the previous frame
Texture2D<float>  tPrevDist : register(t5);

struct Out { float dist : SV_Target0; float4 normal : SV_Target1; float4 color : SV_Target2; };

float3 At(Camera c, int2 p)
{
    p = clamp(p, 0, int2(Res.xy) - 1);
    return RelPos(c, (p + 0.5) * Res.zw, ViewDist(c, tDepth.Load(int3(p, 0))));
}

Out PSMain(VsOut i)
{
    Camera c = ReadCamera(tCam);
    int2 p = int2(i.pos.xy) * 2;
    float d = tDepth.Load(int3(p, 0));
    Out o;
    o.color = float4(ToLinear(tColor.SampleLevel(sLinear, (p + 1) * Res.zw, 0).rgb), 1);
    if (IsSky(d)) { o.dist = 0; o.normal = 0; o.color.rgb = 0; return o; }

    float3 pc = At(c, p);
    float3 l = At(c, p - int2(1,0)), l2 = At(c, p - int2(2,0)), r = At(c, p + int2(1,0)), r2 = At(c, p + int2(2,0));
    float3 t = At(c, p - int2(0,1)), t2 = At(c, p - int2(0,2)), b = At(c, p + int2(0,1)), b2 = At(c, p + int2(0,2));
    // Use the side whose slope continues straight: keeps block edges clean.
    float wl = abs(dot(2 * l - l2 - pc, c.fwd)), wr = abs(dot(2 * r - r2 - pc, c.fwd));
    float wt = abs(dot(2 * t - t2 - pc, c.fwd)), wb = abs(dot(2 * b - b2 - pc, c.fwd));
    float3 dx = wl < wr ? pc - l : r - pc;
    float3 dy = wt < wb ? pc - t : b - pc;
    float3 n = cross(dx, dy);
    n = dot(n, n) > 0 ? normalize(n) : -normalize(pc);
    if (dot(n, pc) > 0) n = -n;
    o.dist = dot(pc, c.fwd);
    o.normal = float4(n, 1);
    // Lit surfaces light others in turn: add what they received one frame ago.
    if (Gi.x > 0.5 && Gi2.x > 0 && Flags.z > 0.5)
    {
        Camera old = ReadCamera(tPrevCam);
        float3 q = Project(old, pc + c.pos - old.pos);
        int2 h = int2(q.xy * HalfRes.xy);
        if (old.valid && q.z > 0.05 && all(q.xy > 0) && all(q.xy < 1) && abs(tPrevDist.Load(int3(h, 0)) - q.z) < 0.05 * q.z + 0.1)
        {
            float4 light = tHist.Load(int3(h, 0));
            if (Finite(light)) o.color.rgb += clamp(light.rgb, 0, 2) * Albedo(o.color.rgb) * Gi2.x;
        }
    }
    return o;
}
