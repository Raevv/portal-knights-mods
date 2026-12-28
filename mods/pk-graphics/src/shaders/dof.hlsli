#ifndef PKG_DOF
#define PKG_DOF
// Blur radius in pixels. Only what lies beyond the focus gets blurred.
float BlurSize(Camera c, float d, float focus)
{
    float w = IsSky(d) ? 2000 : ViewDist(c, d);
    float start = focus * (1 + Dof.z);
    return Dof.y * Res.y / 1080 * Dof2.y * smoothstep(0, 1, saturate((w - start) / (start * Dof.w)));
}
#endif
