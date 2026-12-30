// Draws a block world the way Portal Knights does (same pass order, same
// constant layout, ring buffer with offsets) and loads pk-graphics.dll in it.
// Checks: DirectX state restored, interface untouched, resize, shader reload,
// broken shader, effects off = original image. Writes test captures.
#pragma warning(disable : 4996)   // getenv
#include <windows.h>
#include <d3d11_1.h>
#include <d3d11sdklayers.h>
#include <d3dcompiler.h>
#include <dxgi1_2.h>
#include <cfloat>
#include <cmath>
#include <functional>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <map>
#include <string>
#include <vector>

#define CHECK(c, ...) do { if (!(c)) { printf("FAIL line %d: ", __LINE__); printf(__VA_ARGS__); printf("\n"); ++g_fail; } } while (0)
int g_fail = 0;
struct V3 { float x, y, z; };
V3 operator+(V3 a, V3 b) { return {a.x+b.x, a.y+b.y, a.z+b.z}; }
V3 operator*(V3 a, float s) { return {a.x*s, a.y*s, a.z*s}; }
float dot(V3 a, V3 b) { return a.x*b.x + a.y*b.y + a.z*b.z; }
V3 cross(V3 a, V3 b) { return {a.y*b.z-a.z*b.y, a.z*b.x-a.x*b.z, a.x*b.y-a.y*b.x}; }
V3 norm(V3 a) { return a * (1 / std::sqrt(dot(a, a))); }
struct Vtx { V3 p, n, c; };
struct V4 { float x, y, z, w; };

const char kHlsl[] = R"(
#ifdef QUAD
#define INST b8
#define QUADS b0
#else
#define INST b0
#define QUADS b8
#endif
#ifdef PIXEL
#define PF b0
#define PL b1
#undef INST
#define INST b9
#define VW b10
#else
#define PF b11
#define PL b12
#define VW b1
#endif
cbuffer Inst : register(INST) { float4 off; };
cbuffer View : register(VW) { float4 vp[4]; float4 sh[12]; float4 rowZ; float4 ambient; float4 rest[7]; };
struct VI { float3 p:POSITION; float3 n:NORMAL; float3 c:COLOR; };
struct VO { float4 pos:SV_Position; float4 wp:TEXCOORD0; float3 n:TEXCOORD1; float3 c:TEXCOORD2; float3 amb:TEXCOORD3; float3 s0:TEXCOORD4; float3 s1:TEXCOORD5; float3 s2:TEXCOORD6; float3 s3:TEXCOORD7; };
VO VSWorld(VI i) { VO o; float4 p=float4(i.p*off.w+off.xyz,1); o.pos=float4(dot(vp[0],p),dot(vp[1],p),dot(vp[2],p),dot(vp[3],p)); o.wp=float4(p.xyz,dot(rowZ,p)); o.n=i.n; o.c=i.c; o.amb=ambient.rgb; float4 k=float4(p.xyz+i.n*.05,1); o.s0=float3(dot(sh[0],k),dot(sh[1],k),dot(sh[2],k)); o.s1=float3(dot(sh[3],k),dot(sh[4],k),dot(sh[5],k)); o.s2=float3(dot(sh[6],k),dot(sh[7],k),dot(sh[8],k)); o.s3=float3(dot(sh[9],k),dot(sh[10],k),dot(sh[11],k)); return o; }
float4 VSShadow(VI i) : SV_Position { float4 p=float4(i.p,1); return float4(dot(vp[0],p),dot(vp[1],p),dot(vp[2],p),1); }
cbuffer VF : register(PF) { float4 f[8]; }; cbuffer LF : register(PL) { float4 l[5]; };
Texture2D tSh : register(t2); SamplerComparisonState sSh : register(s2);
float Shadow(VO v) { float3 q[4]={v.s0,v.s1,v.s2,v.s3}; [unroll] for (int i=0;i<4;++i) { float2 c=float2(i&1,i>>1)*.5+.25; if (all(abs(q[i].xy-c)<.24)) return tSh.SampleCmpLevelZero(sSh,q[i].xy,q[i].z); } return 1; }
)" R"(
float4 PSWorld(VO i) : SV_Target { float3 n=normalize(i.n); float s=saturate(dot(n,l[0].xyz)); 
  float3 c=i.c*(l[1].rgb*s*Shadow(i)+i.amb*(0.75+0.25*n.y)); return float4(lerp(c,f[7].rgb,clamp(i.wp.w*f[6].x+f[6].y,0,f[7].w)),1); }
struct QO { float4 pos:SV_Position; float2 uv:TEXCOORD0; };
cbuffer Q : register(QUADS) { float4 q0, q1, q2, q3, q4; };
QO VSQuad(uint id:SV_VertexID) { QO o; float2 t=float2(id&1,id>>1); o.pos=float4(lerp(q0.xy,q0.zw,t),q1.x,1); o.uv=float2(t.x,1-t.y); return o; }
Texture2D tSrc : register(t0); SamplerState sSrc : register(s0);
float4 PSCopy(QO i) : SV_Target { return tSrc.Sample(sSrc,i.uv); }
float4 PSFlat(QO i) : SV_Target { return q2; }
float4 PSCut(QO i) : SV_Target { return float4(saturate(tSrc.Sample(sSrc,i.uv).rgb-q2.rgb)*q2.w,1); }
Texture2D tGlow : register(t1); float4 PSGlow(QO i) : SV_Target { return float4(q2.rgb+saturate(tGlow.Sample(sSrc,i.uv).rgb),1); }
float4 PSSky(QO i) : SV_Target { float2 n=float2(i.uv.x*2-1,1-i.uv.y*2); float3 d=normalize(q2.xyz+q3.xyz*n.x+q4.xyz*n.y); float t=saturate(d.y*1.6+.1);
  float3 c=lerp(float3(.78,.62,.68),float3(.45,.5,.72),t); c+=.08*sin(d.x*7+d.z*3)*sin(d.y*9); return float4(c,1); }
)";

ID3D11Device* dev; ID3D11DeviceContext* ctx; ID3D11DeviceContext1* c1; IDXGISwapChain* sc; HWND wnd; bool dropDepth = true, splitScene = true;
UINT MS = 1; DXGI_FORMAT FMT = DXGI_FORMAT_R16G16B16A16_FLOAT;   // as in the game
bool gameBloom = true; float gameTint = 0, lamp = 0; ID3D11Texture2D* glowT[5]; ID3D11RenderTargetView *glowR[5], *flatR; ID3D11ShaderResourceView* glowS[5]; ID3D11BlendState* bAdd;
float flatV = -1;   // auto exposure test: a plain gray scene of this display value
ID3D11ComputeShader* gameCs; ID3D11UnorderedAccessView* gameUav;
ID3D11Texture2D *sceneT, *depthT, *shT, *flatT; ID3D11RenderTargetView *sceneR, *backR; ID3D11ShaderResourceView *sceneS, *shS; ID3D11DepthStencilView *depthV, *shV;
ID3D11Buffer *ring, *vb; UINT ringAt = 0, vcount = 0, W = 1920, H = 1080;
std::map<std::string, ID3D11DeviceChild*> sh; ID3D11InputLayout* il;
ID3D11BlendState *bOff, *bOn; ID3D11DepthStencilState *dOn, *dRead, *dNone; ID3D11RasterizerState* rs; ID3D11SamplerState *sLin, *sCmp;
template <class T> void Rel(T*& p) { if (p) { p->Release(); p = nullptr; } }

ID3DBlob* Comp(const char* e, const char* t) {
    ID3DBlob *b = nullptr, *er = nullptr; const bool quad = strcmp(e, "VSWorld") && strcmp(e, "PSWorld") && strcmp(e, "VSShadow");
    const D3D_SHADER_MACRO mac[3] = {{quad ? "QUAD" : "MESH", "1"}, {e[0] == 'P' && !quad ? "PIXEL" : "OTHER", "1"}, {}};
    D3DCompile(kHlsl, sizeof kHlsl - 1, "t", mac, nullptr, e, t, 0, 0, &b, &er);
    if (!b) { printf("%s\n", er ? (char*)er->GetBufferPointer() : "?"); exit(2); } return b;
}
void Sized() {
    Rel(sceneT); Rel(depthT); Rel(flatT); Rel(sceneR); Rel(sceneS); Rel(flatR); Rel(depthV); Rel(backR);
    ID3D11Texture2D* bb; sc->GetBuffer(0, __uuidof(ID3D11Texture2D), (void**)&bb); dev->CreateRenderTargetView(bb, nullptr, &backR); bb->Release();
    D3D11_TEXTURE2D_DESC d = {W, H, 1, 1, FMT, {1, 0}, D3D11_USAGE_DEFAULT, D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE, 0, 0};
    dev->CreateTexture2D(&d, nullptr, &flatT); dev->CreateShaderResourceView(flatT, nullptr, &sceneS); dev->CreateRenderTargetView(flatT, nullptr, &flatR); d.SampleDesc.Count = MS;
    if (MS > 1) dev->CreateTexture2D(&d, nullptr, &sceneT); else { sceneT = flatT; sceneT->AddRef(); }
    dev->CreateRenderTargetView(sceneT, nullptr, &sceneR);
    d.Format = DXGI_FORMAT_R24G8_TYPELESS; d.BindFlags = D3D11_BIND_DEPTH_STENCIL | D3D11_BIND_SHADER_RESOURCE; dev->CreateTexture2D(&d, nullptr, &depthT);
    D3D11_DEPTH_STENCIL_VIEW_DESC v = {DXGI_FORMAT_D24_UNORM_S8_UINT, MS > 1 ? D3D11_DSV_DIMENSION_TEXTURE2DMS : D3D11_DSV_DIMENSION_TEXTURE2D}; dev->CreateDepthStencilView(depthT, &v, &depthV);
}
UINT Push(const void* p, UINT size) {   // like the game: one big buffer, 256-byte steps
    UINT need = (size + 255) & ~255u; if (ringAt + need > (1u << 20)) ringAt = 0;
    D3D11_MAPPED_SUBRESOURCE m; ctx->Map(ring, 0, ringAt ? D3D11_MAP_WRITE_NO_OVERWRITE : D3D11_MAP_WRITE_DISCARD, 0, &m);
    memcpy((char*)m.pData + ringAt, p, size); ctx->Unmap(ring, 0); UINT at = ringAt; ringAt += need; return at;
}
void Vs(UINT slot, const void* p, UINT size) { UINT f = Push(p, size) / 16, n = ((size + 255) & ~255u) / 16; c1->VSSetConstantBuffers1(slot, 1, &ring, &f, &n); }
void Ps(UINT slot, const void* p, UINT size) { UINT f = Push(p, size) / 16, n = ((size + 255) & ~255u) / 16; c1->PSSetConstantBuffers1(slot, 1, &ring, &f, &n); }
void Pipe(const char* vs, const char* ps, ID3D11BlendState* b, ID3D11DepthStencilState* d, bool mesh) {
    ctx->VSSetShader((ID3D11VertexShader*)sh[vs], nullptr, 0); ctx->PSSetShader(ps ? (ID3D11PixelShader*)sh[ps] : nullptr, nullptr, 0);
    const float one[4] = {1, 1, 1, 1}; ctx->OMSetBlendState(b, one, ~0u); ctx->OMSetDepthStencilState(d, 0); ctx->RSSetState(rs);
    ctx->IASetInputLayout(mesh ? il : nullptr); ctx->IASetPrimitiveTopology(mesh ? D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST : D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
}

// ---- State comparison around a draw where the mod inserts its passes ----
struct Snap { std::vector<const void*> p; std::vector<UINT> n; };
Snap Take() {
    Snap s; ID3D11RenderTargetView* r[8]; ID3D11DepthStencilView* d; ctx->OMGetRenderTargets(8, r, &d);
    for (auto* x : r) { s.p.push_back(x); if (x) x->Release(); } s.p.push_back(d); if (d) d->Release();
    ID3D11ShaderResourceView* v[32]; ctx->PSGetShaderResources(0, 32, v); for (auto* x : v) { s.p.push_back(x); if (x) x->Release(); }
    ctx->VSGetShaderResources(0, 32, v); for (auto* x : v) { s.p.push_back(x); if (x) x->Release(); }
    ID3D11SamplerState* m[16]; ctx->PSGetSamplers(0, 16, m); for (auto* x : m) { s.p.push_back(x); if (x) x->Release(); }
    ID3D11Buffer* b[14]; UINT f[14], n[14];
    c1->PSGetConstantBuffers1(0, 14, b, f, n); for (int i = 0; i < 14; ++i) { s.p.push_back(b[i]); if (b[i]) { s.n.push_back(f[i]); s.n.push_back(n[i]); b[i]->Release(); } }
    c1->VSGetConstantBuffers1(0, 14, b, f, n); for (int i = 0; i < 14; ++i) { s.p.push_back(b[i]); if (b[i]) { s.n.push_back(f[i]); s.n.push_back(n[i]); b[i]->Release(); } }
    ID3D11VertexShader* a1; ID3D11PixelShader* a2; ID3D11GeometryShader* a3; ctx->VSGetShader(&a1, 0, 0); ctx->PSGetShader(&a2, 0, 0); ctx->GSGetShader(&a3, 0, 0);
    s.p.insert(s.p.end(), {a1, a2, a3}); Rel(a1); Rel(a2); Rel(a3);
    ID3D11BlendState* bs; float fac[4]; UINT mask; ctx->OMGetBlendState(&bs, fac, &mask); s.p.push_back(bs); s.n.push_back(mask); for (float x : fac) s.n.push_back(*(UINT*)&x); Rel(bs);
    ID3D11DepthStencilState* ds; UINT ref; ctx->OMGetDepthStencilState(&ds, &ref); s.p.push_back(ds); s.n.push_back(ref); Rel(ds);
    ID3D11RasterizerState* rr; ctx->RSGetState(&rr); s.p.push_back(rr); Rel(rr);
    D3D11_VIEWPORT vp[16]; UINT nv = 16; ctx->RSGetViewports(&nv, vp); s.n.push_back(nv); for (UINT i = 0; i < nv; ++i) for (int k = 0; k < 6; ++k) s.n.push_back(((UINT*)&vp[i])[k]);
    D3D11_RECT rc[16]; UINT nr = 16; ctx->RSGetScissorRects(&nr, rc); s.n.push_back(nr);
    ID3D11InputLayout* l; ctx->IAGetInputLayout(&l); s.p.push_back(l); Rel(l); D3D11_PRIMITIVE_TOPOLOGY t; ctx->IAGetPrimitiveTopology(&t); s.n.push_back(t);
    ID3D11ComputeShader* cs; ctx->CSGetShader(&cs, 0, 0); s.p.push_back(cs); Rel(cs);
    ID3D11UnorderedAccessView* ua[4]; ctx->CSGetUnorderedAccessViews(0, 4, ua); for (auto* x : ua) { s.p.push_back(x); if (x) x->Release(); }
    ctx->CSGetShaderResources(0, 8, v); for (int i = 0; i < 8; ++i) { s.p.push_back(v[i]); if (v[i]) v[i]->Release(); }
    c1->CSGetConstantBuffers1(0, 4, b, f, n); for (int i = 0; i < 4; ++i) { s.p.push_back(b[i]); if (b[i]) { s.n.push_back(f[i]); s.n.push_back(n[i]); b[i]->Release(); } }
    ID3D11Buffer* vbx; UINT st, of; ctx->IAGetVertexBuffers(0, 1, &vbx, &st, &of); s.p.push_back(vbx); s.n.push_back(st); s.n.push_back(of); Rel(vbx);
    return s;
}
void CheckedDraw(UINT n, const char* where) {
    Snap a = Take(); ctx->Draw(n, 0); Snap b = Take();
    static int told = 0;
    if ((a.p != b.p || a.n != b.n) && told++ < 3) {
        for (size_t i = 0; i < a.p.size(); ++i) if (a.p[i] != b.p[i]) printf("  object %zu changed\n", i);
        CHECK(false, "DirectX state changed at %s", where);
    }
}

// ---- World ----
std::vector<Vtx> mesh;
void Box(V3 a, V3 b, V3 c) {
    const V3 n[6] = {{1,0,0},{-1,0,0},{0,1,0},{0,-1,0},{0,0,1},{0,0,-1}};
    for (auto& m : n) {
        V3 u = std::fabs(m.y) > .5f ? V3{1,0,0} : V3{0,1,0}, v = cross(m, u); V3 q[4]; V3 mid = (a + b) * .5f, half = (b + a * -1) * .5f;
        for (int k = 0; k < 4; ++k) { V3 d = m + u * (k & 1 ? 1.f : -1.f) + v * (k & 2 ? 1.f : -1.f); q[k] = {mid.x + d.x*half.x, mid.y + d.y*half.y, mid.z + d.z*half.z}; }
        for (int k : {0, 1, 2, 2, 1, 3}) mesh.push_back({q[k], m, c});
    }
}
unsigned Rnd() { static unsigned s = 7; return s = s * 1664525 + 1013904223, s >> 8; }
float Hgt(int x, int z) { return std::floor(4 + 3 * std::sin(x * .13f) * std::cos(z * .11f) + 2 * std::sin(x * .05f + z * .07f)); }
void World() {
    for (int x = -100; x < 100; ++x) for (int z = -20; z < 180; ++z) {
        float h = Hgt(x, z); float t = (Rnd() % 100) / 700.f; Box({(float)x, h - 3, (float)z}, {x + 1.f, h, z + 1.f}, {.16f + t, .42f + t, .30f});
        if (Rnd() % 5 == 0 && z < 50 && z > -5) for (int k = 0; k < 5; ++k) { float a = x + (Rnd() % 100) / 110.f, b = z + (Rnd() % 100) / 110.f, g = .4f + (Rnd() % 100) / 160.f; Box({a, h, b}, {a + .07f, h + g, b + .07f}, {.22f, .62f, .42f}); }
    }
    V3 stone = {.34f, .46f, .58f};
    for (int k = 0; k < 5; ++k) { float x = -40.f + k * 22, z = 85.f + (k * 37) % 50, h = 22.f + (float)((k * 13) % 17); Box({x, 0, z}, {x + 11, h, z + 11}, stone); for (int m = 0; m < 6; ++m) Box({x + m * 2, h, z}, {x + m * 2 + 1, h + 1.5f, z + 1}, stone); Box({x + 4, h - 8, z - .1f}, {x + 7, h - 4, z + 1}, {.08f, .08f, .1f}); }
    Box({-60, 0, 100}, {60, 14, 104}, stone);
    for (int k = 0; k < 26; ++k) { float x = -50.f + Rnd() % 100, z = 14.f + Rnd() % 70, h = Hgt((int)x, (int)z); Box({x, h, z}, {x + .8f, h + 3, z + .8f}, {.3f, .2f, .13f}); for (int m = 0; m < 6; ++m) { float r = 2.8f - m * .45f; Box({x + .4f - r, h + 2.2f + m, z + .4f - r}, {x + .4f + r, h + 2.8f + m, z + .4f + r}, {.09f, .32f, .26f}); } }
    float g = Hgt(-6, 9);   // a red wall and a white one: colored bounce, plus a covered corner
    Box({-9, g - 2, 12}, {-3, g + 4, 13}, {.8f, .78f, .75f}); Box({-9, g - 2, 7}, {-8, g + 4, 12}, {.85f, .12f, .08f}); Box({-9, g + 4, 6}, {-3, g + 4.5f, 13}, {.5f, .4f, .3f});
    Box({200, 0, 0}, {240, 1, 40}, stone); Box({200, 9, 0}, {240, 14, 40}, stone); Box({200, 0, 39}, {240, 12, 40}, stone); Box({200, 0, 0}, {240, 12, 1}, stone); Box({200, 0, 0}, {201, 12, 40}, stone); Box({239, 0, 0}, {240, 12, 40}, stone);
    for (int k = 0; k < 10; ++k) { float x = 205.f + k * 3, z = 8.f + (k * 7) % 25; Box({x, 1, z}, {x + 1.5f, 3.f + k % 4, z + 1.5f}, {.5f, .45f, .4f}); }
}

struct Cam { V3 pos; float yaw, pitch; };
void Matrices(const Cam& c, V4* vp, V4& rowZ, V3& f, V3& r, V3& u) {
    f = {std::sin(c.yaw) * std::cos(c.pitch), std::sin(c.pitch), std::cos(c.yaw) * std::cos(c.pitch)}; r = norm(cross({0, 1, 0}, f)); u = cross(f, r);
    const float py = 1 / std::tan(30.f / 57.29578f), px = py * H / W, n = .1f, fr = 1000, a = fr / (fr - n), b = -n * fr / (fr - n);
    auto row = [&](V3 v, float s) { return V4{v.x * s, v.y * s, v.z * s, -dot(v, c.pos) * s}; };
    vp[0] = row(r, px); vp[1] = row(u, py); vp[3] = row(f, 1); vp[2] = {vp[3].x * a, vp[3].y * a, vp[3].z * a, vp[3].w * a + b}; rowZ = vp[3];
}
const V3 kSun = norm({.55f, .6f, -.45f});
void Frame(const Cam& cam, bool ui, bool uiOnly = false) {
    if (ringAt > (1u << 19)) ringAt = 1u << 20;   // start again between two images: in the middle, constants still in use would be lost
    struct { V4 vp[4], sh[12], rowZ, amb, rest[7]; } v = {}; static_assert(sizeof v == 400);
    V3 f, r, u; Matrices(cam, v.vp, v.rowZ, f, r, u);
    v.amb = {.42f, .42f, .52f, 0};
    V3 lz = kSun * -1, lx = norm(cross({0, 1, 0}, lz)), ly = cross(lz, lx);
    ID3D11ShaderResourceView* none[3] = {}; ctx->PSSetShaderResources(0, 3, none);
    ctx->OMSetRenderTargets(0, nullptr, shV); ctx->ClearDepthStencilView(shV, D3D11_CLEAR_DEPTH, 1, 0);
    UINT st = sizeof(Vtx), of = 0; ctx->IASetVertexBuffers(0, 1, &vb, &st, &of);
    for (int i = 0; i < 4; ++i) {
        const float ext[4] = {12, 34, 90, 220}, e = ext[i]; V3 ctr = cam.pos + f * (e * .7f); float cx = dot(ctr, lx), cy = dot(ctr, ly), cz = dot(ctr, lz);
        float ox = (i & 1) * .5f + .25f, oy = (i >> 1) * .5f + .25f, s = .25f / e;
        v.sh[i*3] = {lx.x*s, lx.y*s, lx.z*s, ox - cx*s}; v.sh[i*3+1] = {ly.x*s, ly.y*s, ly.z*s, oy - cy*s}; v.sh[i*3+2] = {lz.x/600, lz.y/600, lz.z/600, .5f - cz/600 - .0004f};
        struct { V4 vp[4], x[12]; } sv = {}; const float k = 1 / e;
        sv.vp[0] = {lx.x*k, lx.y*k, lx.z*k, -cx*k}; sv.vp[1] = {-ly.x*k, -ly.y*k, -ly.z*k, cy*k}; sv.vp[2] = {lz.x/600, lz.y/600, lz.z/600, .5f - cz/600};
        D3D11_VIEWPORT p = {(i & 1) * 2048.f, (i >> 1) * 2048.f, 2048, 2048, 0, 1}; ctx->RSSetViewports(1, &p);
        Pipe("VSShadow", nullptr, bOff, dOn, true); Vs(1, &sv, sizeof sv); ctx->Draw(vcount, 0);
    }
    D3D11_VIEWPORT p = {0, 0, (float)W, (float)H, 0, 1}; const float bg[4] = {.5f, .5f, .6f, 1};
    ctx->OMSetRenderTargets(1, &sceneR, depthV); ctx->ClearRenderTargetView(sceneR, bg); ctx->ClearDepthStencilView(depthV, D3D11_CLEAR_DEPTH | D3D11_CLEAR_STENCIL, 1, 0); ctx->RSSetViewports(1, &p);
    Pipe("VSWorld", "PSWorld", bOff, dOn, true);
    V4 inst = {0, 0, 0, 1}, pf[8] = {}, pl[5] = {}; pf[6] = {.002f, -.1f, 0, 0}; pf[7] = {.68f, .48f, .37f, .35f}; pl[0] = {kSun.x, kSun.y, kSun.z, 0}; pl[1] = {.85f, .75f, .6f, 0};
    Vs(0, &inst, 16); Vs(1, &v, sizeof v); Ps(0, pf, sizeof pf); Ps(1, pl, sizeof pl);
    ctx->PSSetShaderResources(2, 1, &shS); ctx->PSSetSamplers(2, 1, &sCmp); ctx->PSSetSamplers(0, 1, &sLin);
    // Far terrain comes first: same slot and size, other layout. Must be ignored.
    if (!uiOnly) {
        V4 lod[25] = {{.1f, .9f, .2f, 0}, v.rowZ, v.vp[0], v.vp[1], v.vp[2], v.vp[3]};
        ctx->VSSetShader((ID3D11VertexShader*)sh["VSShadow"], nullptr, 0); Vs(1, lod, sizeof lod); ctx->Draw(3, vcount - 3);
        Pipe("VSWorld", "PSWorld", bOff, dOn, true); Vs(1, &v, sizeof v);
        // The game takes its targets off and puts them back in the middle of the opaque scene.
        const UINT half = splitScene ? vcount / 6 * 3 : vcount; ctx->Draw(half, 0);
        if (splitScene) { ctx->OMSetRenderTargets(0, nullptr, nullptr); ctx->OMSetRenderTargets(1, &sceneR, depthV); ctx->Draw(vcount - half, half); }
    }
    const float ty = std::tan(30.f / 57.29578f), tx = ty * W / H;
    V4 q[5] = {{-1, -1, 1, 1}, {.99999f}, {f.x, f.y, f.z, 0}, {r.x*tx, r.y*tx, r.z*tx, 0}, {u.x*ty, u.y*ty, u.z*ty, 0}};
    Pipe("VSQuad", "PSSky", bOff, dRead, false); Vs(0, q, sizeof q); Ps(0, q, sizeof q); ctx->Draw(4, 0);
    V4 water[5] = {{.3f, -1, .6f, -.8f}, {.95f}, {.2f, .4f, .8f, .35f}};
    Pipe("VSQuad", "PSFlat", bOn, dRead, false); Vs(0, water, sizeof water); Ps(0, water, sizeof water); CheckedDraw(4, "first transparent draw");
    if (lamp > 0) { V4 a[5] = {{.45f, .3f, .5f, .4f}, {}, {lamp, lamp * .6f, lamp * .2f, 1}}; Pipe("VSQuad", "PSFlat", bOff, dNone, false); Vs(0, a, sizeof a); Ps(0, a, sizeof a); ctx->Draw(4, 0); }
    if (flatV >= 0) {   // plain scene, with a darker square whose value tells the exposure
        V4 a[5] = {{-1, -1, 1, 1}, {}, {flatV, flatV, flatV, 1}}, b[5] = {{-.1f, -.1f, .1f, .1f}, {}, {.2f, .2f, .2f, 1}};
        Pipe("VSQuad", "PSFlat", bOff, dNone, false); Vs(0, a, sizeof a); Ps(0, a, sizeof a); ctx->Draw(4, 0); Vs(0, b, sizeof b); Ps(0, b, sizeof b); ctx->Draw(4, 0);
    }
    // The game drops its depth here: from now on it may hold anything.
    if (dropDepth) { c1->DiscardView(depthV); ctx->ClearDepthStencilView(depthV, D3D11_CLEAR_DEPTH, .97f, 0); }
    if (MS > 1) ctx->ResolveSubresource(flatT, 0, sceneT, 0, FMT);
    {   // Bloom, drawn as the game does: cut, 5 sizes down, back up, then one draw that also carries the tint of the screen.
        auto to = [&](ID3D11RenderTargetView* t, UINT w, UINT h) { ID3D11ShaderResourceView* no[2] = {}; ctx->PSSetShaderResources(0, 2, no); ctx->OMSetRenderTargets(0, nullptr, nullptr); ctx->OMSetRenderTargets(1, &t, nullptr); D3D11_VIEWPORT b = {0, 0, (float)w, (float)h, 0, 1}; ctx->RSSetViewports(1, &b); };
        V4 g[5] = {{-1, -1, 1, 1}, {}, {.7f, .7f, .7f, .5f}}, tint[5] = {{-1, -1, 1, 1}, {}, {gameTint, gameTint, gameTint, 0}};
        to(glowR[0], 1024, 1024); Pipe("VSQuad", "PSCut", bOff, dNone, false); Vs(0, g, sizeof g); Ps(0, g, sizeof g); ctx->PSSetShaderResources(0, 1, &sceneS); ctx->Draw(4, 0);
        for (int i = 1; i < 5; ++i) { to(glowR[i], 1024 >> i, 1024 >> i); Pipe("VSQuad", "PSCopy", bOff, dNone, false); ctx->PSSetShaderResources(0, 1, &glowS[i - 1]); ctx->Draw(4, 0); }
        for (int i = 4; i--;) { to(glowR[i], 1024 >> i, 1024 >> i); Pipe("VSQuad", "PSCopy", bAdd, dNone, false); ctx->PSSetShaderResources(0, 1, &glowS[i + 1]); ctx->Draw(4, 0); }
        if (!gameBloom) { const float no[4] = {}; ctx->ClearRenderTargetView(glowR[0], no); }
        to(flatR, W, H); Pipe("VSQuad", "PSGlow", bAdd, dNone, false); Vs(0, tint, sizeof tint); Ps(0, tint, sizeof tint); ctx->PSSetShaderResources(1, 1, &glowS[0]); CheckedDraw(4, "bloom of the game");
        ctx->PSSetShaderResources(0, 3, none);
    }
    ctx->OMSetRenderTargets(1, &backR, nullptr); V4 full[5] = {{-1, -1, 1, 1}};
    Pipe("VSQuad", "PSCopy", bOff, dNone, false); Vs(0, full, sizeof full); Ps(0, full, sizeof full); ctx->PSSetShaderResources(0, 1, &sceneS); CheckedDraw(4, "composition");
    if (ui) for (int k = 0; k < 6; ++k) { V4 h[5] = {{-.96f + k * .06f, .88f, -.92f + k * .06f, .95f}, {}, {1, .1f, .1f, 1}}; Pipe("VSQuad", "PSFlat", bOn, dNone, false); Vs(0, h, sizeof h); Ps(0, h, sizeof h); ctx->Draw(4, 0); }
    ctx->PSSetShaderResources(0, 3, none);
}
std::vector<BYTE> Read() {
    ID3D11Texture2D *bb, *s; sc->GetBuffer(0, __uuidof(ID3D11Texture2D), (void**)&bb); D3D11_TEXTURE2D_DESC d; bb->GetDesc(&d); d.Usage = D3D11_USAGE_STAGING; d.BindFlags = 0; d.CPUAccessFlags = D3D11_CPU_ACCESS_READ; d.MiscFlags = 0;
    dev->CreateTexture2D(&d, nullptr, &s); ctx->CopyResource(s, bb); D3D11_MAPPED_SUBRESOURCE m; ctx->Map(s, 0, D3D11_MAP_READ, 0, &m); std::vector<BYTE> o(d.Width * d.Height * 4);
    for (UINT y = 0; y < d.Height; ++y) memcpy(&o[y * d.Width * 4], (BYTE*)m.pData + y * m.RowPitch, d.Width * 4); ctx->Unmap(s, 0); s->Release(); bb->Release(); return o;
}
double Diff(const std::vector<BYTE>& a, const std::vector<BYTE>& b) { if (a.size() != b.size()) return 999; double s = 0; for (size_t i = 0; i < a.size(); ++i) s += std::abs(a[i] - b[i]); return s / a.size(); }
std::wstring dir;
void Write(const wchar_t* rel, const std::string& t) { std::ofstream(dir + rel, std::ios::binary) << t; }
void Pump() { MSG m; while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&m); }
void Run(int n, const Cam& c, float yawStep = 0) { Cam k = c; for (int i = 0; i < n; ++i) { Pump(); Frame(k, true); sc->Present(0, 0); k.yaw += yawStep; } }
std::string Log() { std::ifstream f(dir + L"\\mods\\logs\\pk-graphics.log"); return {std::istreambuf_iterator<char>(f), {}}; }
void WaitFor(const char* text, const Cam& c) { for (int i = 0; i < 600 && Log().find(text) == std::string::npos; ++i) { Run(1, c); Sleep(15); } CHECK(Log().find(text) != std::string::npos, "log never said: %s", text); }

// ---- Auto exposure ----
// Answers of Windows replaced in this process only: the test window is never in front, and must not take the mouse.
bool fakeFront = false, fakeCursor = false; int fakeKey = 0;
HWND WINAPI FakeFront() { return fakeFront ? wnd : nullptr; }
BOOL WINAPI FakeCursor(CURSORINFO* c) { c->flags = fakeCursor ? CURSOR_SHOWING : 0; c->hCursor = nullptr; c->ptScreenPos = {}; return TRUE; }
SHORT WINAPI FakeKey(int k) { return k == fakeKey ? (SHORT)0x8000 : 0; }
void Replace(const char* name, void* with) {
    BYTE* at = (BYTE*)GetProcAddress(GetModuleHandleW(L"user32.dll"), name); BYTE jump[12] = {0x48, 0xB8, 0, 0, 0, 0, 0, 0, 0, 0, 0xFF, 0xE0}; memcpy(jump + 2, &with, 8);
    DWORD old; CHECK(at && VirtualProtect(at, 12, PAGE_EXECUTE_READWRITE, &old), "%s cannot be replaced", name); if (!at) return;
    memcpy(at, jump, 12); VirtualProtect(at, 12, old, &old); FlushInstructionCache(GetCurrentProcess(), at, 12);
}
double Now() { LARGE_INTEGER a, f; QueryPerformanceCounter(&a); QueryPerformanceFrequency(&f); return (double)a.QuadPart / f.QuadPart; }
// Exposure really seen on the screen, in EV.
double Ev(const Cam& c) {
    Pump(); Frame(c, true); auto p = Read(); sc->Present(0, 0); double s = 0; int n = 0;
    for (UINT y = H / 2 - 30; y < H / 2 + 30; ++y) for (UINT x = W / 2 - 50; x < W / 2 + 50; ++x) { s += p[(y * W + x) * 4 + 1]; ++n; }
    return 2.2 * std::log2(s / n / 255 / .2);
}
double Hold(double seconds, const Cam& c, int pause = 4) { const double t = Now(); double e; do { e = Ev(c); Sleep(pause); } while (Now() - t < seconds); return e; }
void ExposureTest(const Cam& a, const Cam& far_, const std::function<void(const char*)>& ini, bool time) {
#define ONLY "[AmbientOcclusion]\r\nEnabled=0\r\n[GlobalIllumination]\r\nEnabled=0\r\n[ColoredShadows]\r\nEnabled=0\r\n[Fog]\r\nEnabled=0\r\n[DepthOfField]\r\nEnabled=0\r\n[GodRays]\r\nEnabled=0\r\n[Bloom]\r\nEnabled=0\r\n[AutoExposure]\r\n"
    auto set = [&](const char* more) { ini((std::string(ONLY) + more).c_str()); Sleep(550); Run(3, a); };
    auto shot = [&](const Cam& c) { Pump(); Frame(c, true); auto p = Read(); sc->Present(0, 0); return p; };
    auto want = [](double v, double k = .6, double lo = -1, double hi = 1.5) { return std::min(std::max(k * (-2 - 2.2 * std::log2(v)), lo), hi); };
    auto near_ = [](double x, double y, double by, const char* what) { printf("  %-46s %+.3f (wanted %+.3f)\n", what, x, y); CHECK(std::fabs(x - y) <= by, "%s: %.3f instead of %.3f", what, x, y); };

    double t;
    if (!time) {
    set("Enabled=0\r\n"); auto off = shot(a);
    set("Strength=0\r\n"); Hold(.8, a); CHECK(Diff(off, shot(a)) == 0, "strength 0 changes the image");
    set("MinEV=0\r\nMaxEV=0\r\n"); Hold(.8, a); CHECK(Diff(off, shot(a)) == 0, "0 EV changes the image");
    set("Compensation=1\r\n"); Hold(2, a); auto on = shot(a); CHECK(Diff(off, on) > 1, "the exposure changes nothing");
    double ui = 0; for (UINT y = 40; y < 55; ++y) for (UINT x = 45; x < 65; ++x) for (int k = 0; k < 3; ++k) ui += std::abs(on[(y * W + x) * 4 + k] - off[(y * W + x) * 4 + k]); CHECK(ui == 0, "exposure on the interface (%.0f)", ui);
    int cut = 0; for (size_t i = 0; i < on.size(); ++i) cut += i % 4 != 3 && on[i] == 255 && off[i] < 250; CHECK(cut == 0, "%d values newly cut at white", cut);

    set(""); flatV = .3f; Hold(5, a); near_(Hold(.1, a), want(.3), .16, "dark scene");
    flatV = .02f; Hold(5, a); near_(Hold(.1, a), 1.5, .03, "very dark scene: limit"); flatV = .95f; Hold(3, a); near_(Hold(.1, a), want(.95), .16, "very bright scene");

    } else { set("");
    // Same speed at any frame rate. Level reached after a given time.
    double early[2][2];
    for (int k = 0; k < 2; ++k) { flatV = .3f; Hold(5, a, k ? 45 : 1); flatV = .55f; early[k][0] = Hold(.5, a, k ? 45 : 1); Hold(2.5, a, k ? 45 : 1); flatV = .3f; early[k][1] = Hold(1, a, k ? 45 : 1); }
    near_(early[1][0], early[0][0], .12, "to light, after 0.5 s: 20 fps and fast"); near_(early[1][1], early[0][1], .10, "to darkness, after 1 s: 20 fps and fast");
    flatV = .3f; Hold(5, a); const double dark = Ev(a); flatV = .55f; const double light = Hold(3, a); flatV = .3f; Hold(6, a); flatV = .55f; t = Now(); double up; while (Ev(a) > light + .08 && Now() - t < 5); up = Now() - t;
    Hold(3, a); flatV = .3f; t = Now(); while (Ev(a) < dark - .20 && Now() - t < 9); printf("  adapted to light in %.2f s, to darkness in %.2f s\n", up, Now() - t);
    CHECK(up > .6 && up < 1.6, "to light in %.2f s", up); CHECK(Now() - t > 1.2 && Now() - t < 4, "to darkness in %.2f s", Now() - t);

    // Flashes and small changes.
    Hold(5, a); const double calm = Ev(a); double move = 0;
    flatV = .6f; for (t = Now(); Now() - t < .06;) move = std::max(move, std::fabs(Ev(a) - calm)); flatV = .3f; for (t = Now(); Now() - t < .8;) move = std::max(move, std::fabs(Ev(a) - calm));
    printf("  flash of 0.06 s and 2.2 EV: moves by %.3f EV\n", move); CHECK(move < .25, "a flash moves the exposure by %.3f EV", move);
    flatV = .3f; Hold(4, a); double lo = 9, hi = -9; for (t = Now(); Now() - t < 4;) { flatV = .3f * (1 + .035f * (float)std::sin((Now() - t) * 9)); const double e = Ev(a) ; lo = std::min(lo, e); hi = std::max(hi, e); }
    flatV = .3f; printf("  torch (+-0.1 EV): moves by %.3f EV\n", hi - lo); CHECK(hi - lo < .06, "a torch makes the image pump by %.3f EV", hi - lo);

    } if (!time) {
    // At once after a teleport, a loading screen, the key.
    flatV = .3f; Hold(5, a); flatV = .55f; near_((Ev(far_), Ev(far_)), want(.55), .06, "teleport: second image");
    flatV = .3f; Hold(5, far_); for (t = Now(); Now() - t < .7;) { sc->Present(0, 0); Sleep(5); } flatV = .55f; near_((Ev(far_), Ev(far_)), want(.55), .06, "after a loading: second image");

    // Menu: the mouse cursor appears. Then the camera moves with a visible cursor.
    fakeFront = true; flatV = .3f; Hold(5, a); const double before = Ev(a); fakeCursor = true; Hold(.1, a); flatV = .55f; near_(Hold(2, a), before, .03, "menu open: value held");
    Cam turned = a; turned.yaw += .1f; Ev(turned); near_(Hold(2.5, turned), want(.55), .2, "camera moves with a cursor: goes on");
    fakeCursor = false; Hold(.2, a); flatV = .3f; Hold(5, a); fakeCursor = true; Hold(.6, a); flatV = .55f; Hold(.6, a); fakeCursor = false; near_(Hold(2.5, a), want(.55), .2, "menu closed: goes on");
    fakeKey = 0x7A; Run(2, a); fakeKey = 0; near_(Hold(.7, a), 0, .01, "F11: off"); fakeKey = 0x7A; Run(2, a); fakeKey = 0; Hold(.8, a); near_(Ev(a), want(.55), .06, "F11: on"); fakeFront = false;

    ini("[Debug]\r\nView=12\r\n"); Sleep(550); flatV = -1; Hold(1, a); Hold(1, far_); }
    flatV = -1;
    ini("");
}

// ---- Bloom ----
void BloomTest(const Cam& a, const std::function<void(const char*)>& ini) {
#define NOTHING "[AmbientOcclusion]\r\nEnabled=0\r\n[GlobalIllumination]\r\nEnabled=0\r\n[ColoredShadows]\r\nEnabled=0\r\n[Fog]\r\nEnabled=0\r\n[DepthOfField]\r\nEnabled=0\r\n[GodRays]\r\nEnabled=0\r\n[AutoExposure]\r\nEnabled=0\r\n[Bloom]\r\n"
    auto shot = [&] { Run(3, a); Pump(); Frame(a, true); auto p = Read(); sc->Present(0, 0); return p; };
    auto set = [&](const char* more) { ini((std::string(NOTHING) + more).c_str()); Sleep(550); Run(3, a); };
    // Mean brightness of a square, in shares of the screen.
    auto at = [&](const std::vector<BYTE>& p, double u, double v) { double s = 0; int n = 0; for (int y = -10; y < 10; ++y) for (int x = -10; x < 10; ++x) for (int k = 0; k < 3; ++k) { s += p[(((int)(v * H) + y) * W + (int)(u * W) + x) * 4 + k]; ++n; } return s / n; };
    const double lx = .7375, ly = .325; lamp = 3; gameTint = .1f;   // the tint must survive: the game fades its screen with it
    set("Enabled=0\r\n"); auto game = shot(); gameBloom = false; auto none = shot(); gameBloom = true;
    CHECK(Diff(game, none) > .3, "the test draws no bloom (%.3f)", Diff(game, none));
    set("Intensity=0\r\n"); CHECK(Diff(none, shot()) == 0, "the bloom of the game is not removed cleanly (%.4f)", Diff(none, shot()));
    CHECK(Log().find("Bloom of the game found") != std::string::npos, "bloom of the game not reported");
    set("Intensity=0\r\nGameBloom=1\r\n"); CHECK(Diff(game, shot()) == 0, "the bloom of the game is not kept whole (%.4f)", Diff(game, shot()));
    set("Intensity=0\r\nGameBloom=0.5\r\n"); { auto half = shot(); const double all = Diff(game, none), part = Diff(half, none); printf("  half of the bloom of the game: %.2f of %.2f\n", part, all); CHECK(part > all * .35 && part < all * .65, "half: %.3f of %.3f", part, all); }
    set(""); auto ours = shot(); printf("  near the lamp: none %.1f, game %.1f, ours %.1f. further: %.1f, %.1f, %.1f\n", at(none, lx + .05, ly), at(game, lx + .05, ly), at(ours, lx + .05, ly), at(none, lx + .15, ly), at(game, lx + .15, ly), at(ours, lx + .15, ly));
    CHECK(at(ours, lx + .05, ly) > at(none, lx + .05, ly) + 3, "no glow around the lamp");
    double ui = 0; for (UINT y = 40; y < 55; ++y) for (UINT x = 45; x < 65; ++x) for (int k = 0; k < 3; ++k) ui += std::abs(ours[(y * W + x) * 4 + k] - none[(y * W + x) * 4 + k]); CHECK(ui == 0, "bloom on the interface (%.0f)", ui);
    set("Threshold=4\r\nSoftness=0\r\n"); CHECK(Diff(none, shot()) < .01, "glow below the threshold (%.3f)", Diff(none, shot()));
    set("Size=0\r\n"); auto tight = shot(); set("Size=1\r\n"); auto wide = shot(); printf("  size 0 and 1: at 0.02 %.1f %.1f, at 0.12 %.1f %.1f\n", at(tight, lx + .02, ly), at(wide, lx + .02, ly), at(tight, lx + .12, ly), at(wide, lx + .12, ly)); CHECK(at(wide, lx + .12, ly) > at(tight, lx + .12, ly), "the size changes nothing");
    set(""); fakeFront = true; fakeKey = 0x73; Run(2, a); fakeKey = 0; CHECK(Diff(game, shot()) == 0, "F4: not the image of the game (%.4f)", Diff(game, shot()));
    fakeKey = 0x73; Run(2, a); fakeKey = 0; CHECK(Diff(ours, shot()) < .01, "F4 twice: another image"); fakeFront = false;
    ini(""); lamp = 0; gameTint = 0;
}

int wmain(int argc, wchar_t** argv) {
    wchar_t exe[MAX_PATH]; GetModuleFileNameW(nullptr, exe, MAX_PATH); dir = exe; dir.resize(dir.find_last_of(L'\\'));
    const bool captures = argc > 1 && !wcscmp(argv[1], L"captures");
    if (argc > 1 && !wcscmp(argv[1], L"msaa")) MS = 4;
    if (argc > 1 && !wcscmp(argv[1], L"mods")) FMT = DXGI_FORMAT_R8G8B8A8_UNORM;   // another format, just in case
    Replace("GetForegroundWindow", (void*)&FakeFront); Replace("GetCursorInfo", (void*)&FakeCursor); Replace("GetAsyncKeyState", (void*)&FakeKey);
    const std::string preset = argc > 2 ? [&] { std::string t; for (wchar_t* q = argv[2]; *q; ++q) t += (char)*q; return t; }() : "Medium";
    for (auto* d : {L"\\mods", L"\\mods\\config", L"\\mods\\logs", L"\\mods\\config\\pk-graphics"}) CreateDirectoryW((dir + d).c_str(), nullptr);
    DeleteFileW((dir + L"\\mods\\logs\\pk-graphics.log").c_str());
    auto ini = [&](const char* more) { Write(L"\\mods\\config\\pk-graphics.ini", "[General]\r\nPreset=" + preset + "\r\n" + more); };
    ini("[AutoExposure]\r\nEnabled=0\r\n[Debug]\r\nNameShaders=1\r\n");   // an image that adapts cannot be compared: see ExposureTest
    const bool upgrade = argc > 1 && !wcscmp(argv[1], L"exposure"); if (upgrade) ini("[Fog]\r\nStart=61\r\n[Debug]\r\nNameShaders=1");   // file of an older version, no line end
    HMODULE dll = LoadLibraryW((dir + L"\\pk-graphics.dll").c_str()); CHECK(dll, "DLL not loaded (%lu)", GetLastError()); if (!dll) return 1;
    auto init = (bool (*)())GetProcAddress(dll, "PK_ModInit"); auto stop = (void (*)())GetProcAddress(dll, "PK_ModShutdown"); CHECK(init && init(), "PK_ModInit");
    if (upgrade) {
        const std::wstring f = dir + L"\\mods\\config\\pk-graphics.ini"; auto num = [&](const wchar_t* s, const wchar_t* k) { wchar_t b[32]; GetPrivateProfileStringW(s, k, L"-99", b, 32, f.c_str()); return _wtof(b); };
        CHECK(num(L"Fog", L"Start") == 61 && num(L"Debug", L"NameShaders") == 1 && num(L"AutoExposure", L"Strength") == .6 && num(L"AutoExposure", L"CenterWeight") == .5 && num(L"Bloom", L"Threshold") == .54, "settings of an older version not completed");
    }

    // Other mods of this repository, loaded after this one as in the game.
    std::vector<HMODULE> others;
    if (argc > 1 && !wcscmp(argv[1], L"mods"))
        for (auto* n : {L"PK_Compass.dll", L"PK_Craft.dll", L"PK_Sort.dll", L"PK_Stash.dll"}) {
            HMODULE m = LoadLibraryW((dir + L"\\" + n).c_str()); CHECK(m, "%ls not found", n); if (!m) continue;
            printf("%ls: %s\n", n, ((bool (*)())GetProcAddress(m, "PK_ModInit"))() ? "active" : "inactive"); others.push_back(m);
        }
    printf("ReShade: %s\n", GetModuleHandleW(L"dxgi.dll") && GetProcAddress(GetModuleHandleW(L"dxgi.dll"), "ReShadeRegisterAddon") ? "loaded" : "no");
    WNDCLASSW wc = {}; wc.lpfnWndProc = DefWindowProcW; wc.lpszClassName = L"pkgtest"; RegisterClassW(&wc);
    RECT rc = {0, 0, (LONG)W, (LONG)H}; AdjustWindowRect(&rc, WS_POPUP, FALSE);
    wnd = CreateWindowExW(WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW, L"pkgtest", L"pk-graphics test", WS_POPUP, 0, 0, W, H, nullptr, nullptr, nullptr, nullptr);   // never shown
    DXGI_SWAP_CHAIN_DESC sd = {}; sd.BufferCount = 1; sd.BufferDesc = {W, H, {0, 1}, DXGI_FORMAT_R8G8B8A8_UNORM}; sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT; sd.OutputWindow = wnd; sd.SampleDesc.Count = 1; sd.Windowed = TRUE;
    HRESULT hr = D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, D3D11_CREATE_DEVICE_DEBUG, nullptr, 0, D3D11_SDK_VERSION, &sd, &sc, &dev, nullptr, &ctx);
    const bool debug = SUCCEEDED(hr) && !captures;
    if (!debug) { Rel(sc); Rel(dev); Rel(ctx); hr = D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, &sd, &sc, &dev, nullptr, &ctx); }
    CHECK(SUCCEEDED(hr), "device 0x%lx", hr); printf("DirectX debug layer: %s\n", debug ? "yes" : "no");
    ctx->QueryInterface(__uuidof(ID3D11DeviceContext1), (void**)&c1);
    for (auto* e : {"VSWorld", "VSShadow", "VSQuad"}) { ID3DBlob* b = Comp(e, "vs_4_0"); dev->CreateVertexShader(b->GetBufferPointer(), b->GetBufferSize(), nullptr, (ID3D11VertexShader**)&sh[e]);
        if (!strcmp(e, "VSWorld")) { D3D11_INPUT_ELEMENT_DESC d[3] = {{"POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0}, {"NORMAL", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 12}, {"COLOR", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 24}}; dev->CreateInputLayout(d, 3, b->GetBufferPointer(), b->GetBufferSize(), &il); } b->Release(); }
    for (auto* e : {"PSWorld", "PSCopy", "PSFlat", "PSSky", "PSCut", "PSGlow"}) { ID3DBlob* b = Comp(e, "ps_4_0"); dev->CreatePixelShader(b->GetBufferPointer(), b->GetBufferSize(), nullptr, (ID3D11PixelShader**)&sh[e]); b->Release(); }
    World(); vcount = (UINT)mesh.size(); D3D11_BUFFER_DESC bd = {vcount * (UINT)sizeof(Vtx), D3D11_USAGE_IMMUTABLE, D3D11_BIND_VERTEX_BUFFER}; D3D11_SUBRESOURCE_DATA in = {mesh.data()}; dev->CreateBuffer(&bd, &in, &vb);
    bd = {1u << 20, D3D11_USAGE_DYNAMIC, D3D11_BIND_CONSTANT_BUFFER, D3D11_CPU_ACCESS_WRITE}; hr = dev->CreateBuffer(&bd, nullptr, &ring); CHECK(SUCCEEDED(hr), "ring 0x%lx", hr);
    D3D11_BLEND_DESC b = {}; b.RenderTarget[0].RenderTargetWriteMask = 15; dev->CreateBlendState(&b, &bOff); b.RenderTarget[0] = {TRUE, D3D11_BLEND_SRC_ALPHA, D3D11_BLEND_INV_SRC_ALPHA, D3D11_BLEND_OP_ADD, D3D11_BLEND_ONE, D3D11_BLEND_ZERO, D3D11_BLEND_OP_ADD, 15}; dev->CreateBlendState(&b, &bOn);
    b.RenderTarget[0] = {TRUE, D3D11_BLEND_ONE, D3D11_BLEND_ONE, D3D11_BLEND_OP_ADD, D3D11_BLEND_ONE, D3D11_BLEND_ONE, D3D11_BLEND_OP_ADD, 7}; dev->CreateBlendState(&b, &bAdd);
    for (UINT i = 0; i < 5; ++i) { D3D11_TEXTURE2D_DESC g = {1024u >> i, 1024u >> i, 1, 1, FMT, {1, 0}, D3D11_USAGE_DEFAULT, D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE}; dev->CreateTexture2D(&g, nullptr, &glowT[i]); dev->CreateRenderTargetView(glowT[i], nullptr, &glowR[i]); dev->CreateShaderResourceView(glowT[i], nullptr, &glowS[i]); }
    D3D11_DEPTH_STENCIL_DESC dd = {TRUE, D3D11_DEPTH_WRITE_MASK_ALL, D3D11_COMPARISON_LESS_EQUAL}; dev->CreateDepthStencilState(&dd, &dOn); dd.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO; dev->CreateDepthStencilState(&dd, &dRead); dd.DepthEnable = FALSE; dev->CreateDepthStencilState(&dd, &dNone);
    D3D11_RASTERIZER_DESC rd = {D3D11_FILL_SOLID, D3D11_CULL_NONE}; rd.DepthClipEnable = FALSE; dev->CreateRasterizerState(&rd, &rs);
    D3D11_SAMPLER_DESC sm = {D3D11_FILTER_MIN_MAG_MIP_LINEAR, D3D11_TEXTURE_ADDRESS_CLAMP, D3D11_TEXTURE_ADDRESS_CLAMP, D3D11_TEXTURE_ADDRESS_CLAMP}; sm.MaxLOD = 99; sm.ComparisonFunc = D3D11_COMPARISON_NEVER; dev->CreateSamplerState(&sm, &sLin); sm.Filter = D3D11_FILTER_COMPARISON_MIN_MAG_LINEAR_MIP_POINT; sm.ComparisonFunc = D3D11_COMPARISON_LESS_EQUAL; dev->CreateSamplerState(&sm, &sCmp);
    D3D11_TEXTURE2D_DESC td = {4096, 4096, 1, 1, DXGI_FORMAT_R16_TYPELESS, {1, 0}, D3D11_USAGE_DEFAULT, D3D11_BIND_DEPTH_STENCIL | D3D11_BIND_SHADER_RESOURCE}; dev->CreateTexture2D(&td, nullptr, &shT);
    D3D11_DEPTH_STENCIL_VIEW_DESC dv = {DXGI_FORMAT_D16_UNORM, D3D11_DSV_DIMENSION_TEXTURE2D}; dev->CreateDepthStencilView(shT, &dv, &shV); D3D11_SHADER_RESOURCE_VIEW_DESC sv = {DXGI_FORMAT_R16_UNORM, D3D11_SRV_DIMENSION_TEXTURE2D}; sv.Texture2D.MipLevels = 1; dev->CreateShaderResourceView(shT, &sv, &shS);
    Sized();
    {   // something in the compute stage, to see it come back
        const char* code = "RWStructuredBuffer<uint> u : register(u0); [numthreads(1,1,1)] void main() { u[0] = 1; }"; ID3DBlob* c = nullptr; D3DCompile(code, strlen(code), "c", nullptr, nullptr, "main", "cs_5_0", 0, 0, &c, nullptr);
        dev->CreateComputeShader(c->GetBufferPointer(), c->GetBufferSize(), nullptr, &gameCs); c->Release(); ID3D11Buffer* u; D3D11_BUFFER_DESC ud = {64, D3D11_USAGE_DEFAULT, D3D11_BIND_UNORDERED_ACCESS, 0, D3D11_RESOURCE_MISC_BUFFER_STRUCTURED, 4}; dev->CreateBuffer(&ud, nullptr, &u); dev->CreateUnorderedAccessView(u, nullptr, &gameUav); u->Release();
        ctx->CSSetShader(gameCs, nullptr, 0); ctx->CSSetUnorderedAccessViews(0, 1, &gameUav, nullptr); UINT f = 16, n = 16; c1->CSSetConstantBuffers1(0, 1, &ring, &f, &n);
    }

    const Cam meadow = {{0, Hgt(0, -8) + 3.2f, -8}, 0, .02f}, corner = {{-3.5f, Hgt(-6, 9) + 2.2f, 5.f}, -.55f, -.1f}, cave = {{206, 4, 5}, .9f, 0}, sun = {{-14, Hgt(-14, 58) + 2.f, 58}, 2.25f, .22f};
    WaitFor("Shaders compiled", meadow); WaitFor("Camera found", meadow); WaitFor("Sunlight found", meadow);
    if (captures) {
        const std::pair<const char*, Cam> views[] = {{"meadow", meadow}, {"corner", corner}, {"cave", cave}, {"sun", sun}};
        lamp = 3;
        for (auto& v : views) {
            ini((std::string(getenv("PKG_INI") ? getenv("PKG_INI") : "") + "\r\n[Debug]\r\nCaptureFolder=captures-" + std::string(v.first) + "\r\n").c_str()); Run(1, v.second); Sleep(600); Run(120, v.second);
            for (int i = 0; i < 40; ++i) { Run(1, v.second); Sleep(8); }   // real time, for the slow values
            Write(L"\\mods\\config\\pk-graphics.cmd", "capture"); Sleep(520); const size_t before = Log().size();
            for (int i = 0; i < 400 && Log().find("finished", before) == std::string::npos; ++i) { Run(1, v.second); Sleep(4); }
        }
        if (preset != "x") { const DWORD t = GetTickCount(); while (GetTickCount() - t < 1500) Run(1, meadow, .002f); }
    } else if (argc > 1 && !wcscmp(argv[1], L"measure")) {
        auto shot = [&](const Cam& c) { Pump(); Frame(c, true); auto p = Read(); sc->Present(0, 0); return p; };
        auto worst = [](const std::vector<BYTE>& a, const std::vector<BYTE>& b) { int n = 0; for (size_t i = 0; i < a.size(); ++i) n += std::abs(a[i] - b[i]) > 6; return 100.0 * n / a.size(); };
        if (argc < 4) for (auto& v : {std::pair<const char*, Cam>{"meadow", meadow}, {"corner", corner}}) {
            Run(150, v.second); double f = 0, w = 0; auto a = shot(v.second); const auto still = a;
            for (int i = 0; i < 12; ++i) { auto b = shot(v.second); f += Diff(a, b) / 12; w += worst(a, b) / 12; a = b; }
            printf("%s, still camera: change per frame %.4f, pixels moving by more than 6/255: %.4f%%\n", v.first, f, w);
            Cam m = v.second; m.yaw -= .4f; for (int i = 0; i < 40; ++i) { m.yaw += .01f; Run(1, m); }   // fast turn, back to the same view
            for (int n : {1, 4, 10, 30}) { static int at = 0; if (n == 1) at = 0; std::vector<BYTE> b; while (at < n) { b = shot(v.second); ++at; } printf("  %2d images after a turn: difference %.4f, visible %.4f%%\n", n, Diff(b, still), worst(b, still)); }
        }
        const DWORD t = GetTickCount(); int n = 0; while (GetTickCount() - t < 4000) { Run(1, meadow, .002f); ++n; } printf("%.0f images per second\n", n / 4.0);
    } else if (argc > 1 && !wcscmp(argv[1], L"bloom")) {
        BloomTest(sun, ini);
    } else if (argc > 1 && !wcsncmp(argv[1], L"exposure", 8)) {
        ExposureTest(meadow, cave, ini, !wcscmp(argv[1], L"exposure-time"));
    } else {
        Run(20, meadow); Frame(meadow, true); auto on = Read(); sc->Present(0, 0);
        dropDepth = false; Run(20, meadow); Frame(meadow, true); auto kept = Read(); sc->Present(0, 0); dropDepth = true; Run(20, meadow);
        CHECK(Diff(on, kept) < .1, "the dropped depth changes the image (%.3f)", Diff(on, kept)); printf("difference with dropped depth: %.3f\n", Diff(on, kept));
        splitScene = false; Run(150, meadow); Frame(meadow, true); auto whole = Read(); sc->Present(0, 0); splitScene = true; Run(150, meadow); Frame(meadow, true); auto split = Read(); sc->Present(0, 0);
        CHECK(Diff(whole, split) < .1, "a scene drawn in two parts changes the image (%.3f)", Diff(whole, split)); printf("difference with split scene: %.3f\n", Diff(whole, split));
        ini("Enabled=0\r\n"); Sleep(600); Run(20, meadow); Frame(meadow, true); auto off = Read(); sc->Present(0, 0);
        CHECK(Diff(on, off) > 1, "effects change nothing (%.3f)", Diff(on, off)); printf("difference on/off: %.2f\n", Diff(on, off));
        double ui = 0; for (UINT y = 40; y < 55; ++y) for (UINT x = 45; x < 65; ++x) for (int k = 0; k < 3; ++k) ui += std::abs(on[(y * W + x) * 4 + k] - off[(y * W + x) * 4 + k]); CHECK(ui == 0, "interface pixels changed (%.0f)", ui);
        g_fail += 0; auto off2 = off; ini("[AmbientOcclusion]\r\nEnabled=0\r\n[GlobalIllumination]\r\nEnabled=0\r\n[ColoredShadows]\r\nEnabled=0\r\n[Fog]\r\nEnabled=0\r\n[DepthOfField]\r\nEnabled=0\r\n[GodRays]\r\nEnabled=0\r\n[Bloom]\r\nEnabled=0\r\n[AutoExposure]\r\nEnabled=0\r\n"); Sleep(600); Run(20, meadow); Frame(meadow, true); off2 = Read(); sc->Present(0, 0);
        CHECK(Diff(off, off2) == 0, "all effects at 0 still change the image (%.4f)", Diff(off, off2));
        ini(""); Sleep(600); Run(10, meadow);
        for (auto s : {std::pair<UINT, UINT>{1280, 720}, {1601, 901}, {1920, 1080}}) {   // odd size on purpose
            ctx->OMSetRenderTargets(0, nullptr, nullptr); Rel(backR); hr = sc->ResizeBuffers(0, s.first, s.second, DXGI_FORMAT_UNKNOWN, 0); CHECK(SUCCEEDED(hr), "ResizeBuffers 0x%lx: something still holds the screen image", hr); W = s.first; H = s.second; Sized(); Run(12, meadow);
        }
        // Shader files on disk: complete set, then an edit, then a broken file.
        std::ifstream probe(dir + L"\\shaders\\common.hlsli"); CHECK(probe.good(), "shader sources not found");
        WIN32_FIND_DATAW fd; HANDLE h = FindFirstFileW((dir + L"\\shaders\\*.hlsl*").c_str(), &fd); do CopyFileW((dir + L"\\shaders\\" + fd.cFileName).c_str(), (dir + L"\\mods\\config\\pk-graphics\\" + fd.cFileName).c_str(), FALSE); while (FindNextFileW(h, &fd)); FindClose(h);
        WaitFor("Shaders reloaded", meadow); Write(L"\\mods\\config\\pk-graphics\\fog.hlsl", "this is not a shader"); WaitFor("reload failed", meadow); Run(10, meadow); Frame(meadow, true); auto back = Read(); sc->Present(0, 0); CHECK(Diff(back, off) > 1, "effects lost after a broken shader");
        h = FindFirstFileW((dir + L"\\mods\\config\\pk-graphics\\*").c_str(), &fd); do DeleteFileW((dir + L"\\mods\\config\\pk-graphics\\" + fd.cFileName).c_str()); while (FindNextFileW(h, &fd)); FindClose(h);
        for (int i = 0; i < 30; ++i) { Frame(meadow, true, true); sc->Present(0, 0); }   // menu: no terrain
        Run(10, meadow);
    }
    if (argc < 2 || wcscmp(argv[1], L"measure"))
        if (debug) { ID3D11InfoQueue* q; if (SUCCEEDED(dev->QueryInterface(__uuidof(ID3D11InfoQueue), (void**)&q))) { std::map<std::string, int> seen; for (UINT64 i = 0; i < q->GetNumStoredMessages(); ++i) { SIZE_T n = 0; q->GetMessage(i, nullptr, &n); std::vector<char> m(n); auto* p = (D3D11_MESSAGE*)m.data(); q->GetMessage(i, p, &n); if (p->Severity <= D3D11_MESSAGE_SEVERITY_WARNING) ++seen[p->pDescription]; } for (auto& s : seen) printf("  [%d] %.300s\n", s.second, s.first.c_str()); CHECK(seen.empty(), "%zu DirectX messages", seen.size()); q->Release(); } }
    CHECK(Log().find("ERROR") == std::string::npos || !captures, "errors in the log");
    for (size_t i = others.size(); i--;) ((void (*)())GetProcAddress(others[i], "PK_ModShutdown"))();
    stop(); Frame(meadow, true); sc->Present(0, 0);   // the game goes on after the mod stops
    printf(g_fail ? "%d FAILURE(S)\n" : "ALL TESTS PASSED\n", g_fail);
    return g_fail != 0;
}
