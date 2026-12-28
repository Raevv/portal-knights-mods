#ifndef PKG_GODRAYS
#define PKG_GODRAYS
// How much the air glows when looking near the sun. 1 = straight at it.
float SunFocus(float3 dir)
{
    float g = Shaft2.y, c = dot(dir, normalize(GameSun[0].xyz));
    float hg = (1 - g) * (1 - g) / max(1 + g * g - 2 * g * c, 1e-3);   // Henyey-Greenstein, peak = 1
    return lerp(pow(hg, 1.5), 1, 0.03);                                // a little light from every side
}
float3 ShaftColor()
{
    float3 sun = max(GameSun[1].xyz, 0);
    float  peak = max(sun.r, max(sun.g, sun.b));
    // Fades out while the sun goes under the horizon.
    float  up = smoothstep(-0.12, 0.02, normalize(GameSun[0].xyz).y);
    return max(lerp(Lum(sun).xxx, sun, Shaft2.z), 0) * min(1, 1.5 / max(peak, 1e-3)) * up;
}
#endif
