#include "common.hlsli"
// Turns the game's world-to-clip matrix into camera position, axes and depth
// terms. Output: a 16x1 texture read by every other pass.
float4 PSMain(VsOut i) : SV_Target
{
    float4 r0 = ViewProj[0], r1 = ViewProj[1], r2 = ViewProj[2], r3 = ViewProj[3];
    float  lf = length(r3.xyz);
    float  lr = length(r0.xyz), lu = length(r1.xyz);
    if (lf < 1e-4 || lr < 1e-4 || lu < 1e-4) return 0;
    float3 f = r3.xyz / lf, r = r0.xyz / lr, u = r1.xyz / lu;
    float3 pos = -(f * (r3.w / lf) + r * (r0.w / lr) + u * (r1.w / lu));
    float  a = dot(r2.xyz, r3.xyz) / (lf * lf);
    float  b = r2.w - a * r3.w;
    switch ((int)i.pos.x)
    {
        case 0: return float4(pos, 1);
        case 1: return float4(r, lf / lr);
        case 2: return float4(u, lf / lu);
        case 3: return float4(f, a);
        case 4: return float4(b, -b / a, b / (1 - a), 0);   // near and far distances
    }
    return 0;
}
