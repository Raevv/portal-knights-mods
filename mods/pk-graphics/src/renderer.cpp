#include "renderer.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <unordered_map>
#include "logger.h"
#include "shaders.h"
#include "state_guard.h"

namespace {
template <class T> void Rel(T*& p) { if (p) { p->Release(); p = nullptr; } }

struct Tex {
    ID3D11Texture2D* tex = nullptr; ID3D11ShaderResourceView* srv = nullptr; ID3D11RenderTargetView* rtv = nullptr;
    void Free() { Rel(srv); Rel(rtv); Rel(tex); }
};

struct Constants {
    float res[4], halfRes[4], frame[4], ao[4], ao2[4], gi[4], tint[4], fog[4], fog2[4], fogColor[4], dof[4], dof2[4],
          quality[4], debug[4], flags[4], tintColor[4], gi2[4], shaft[4], shaft2[4], shaft3[4],
          expo[4], expo2[4], expo3[4], expo4[4], bloom[4], bloom2[4], bloomColor[4];
};

ID3D11Device* g_dev = nullptr;
ID3D11DeviceContext1* g_ctx = nullptr;
Config g_cfg;
bool g_failed = false, g_applied = true;
int  g_overrideView = -1, g_solo = 0;

// Full size
Tex g_color, g_depth;                 // copies the shaders can read
DXGI_FORMAT g_colorFmt = DXGI_FORMAT_UNKNOWN, g_depthFmt = DXGI_FORMAT_UNKNOWN; UINT g_depthSamples = 1, g_w = 0, g_h = 0;
Tex g_depthCopy;                      // only when the game's depth cannot be read directly
// Half size
Tex g_dist[2], g_normal, g_halfColor, g_raw, g_hist[2], g_histN[2], g_blur[2], g_rays[2];
ID3D11ShaderResourceView* g_lightView = nullptr;   // filtered light of this frame, not owned
Tex g_sky, g_cam[2], g_state[2];
int g_ping = 0;                       // current history index
int g_statePing = 0;
unsigned g_frame = 0;
bool g_historyValid = false;

ID3D11Buffer *g_cb = nullptr, *g_view = nullptr, *g_frag = nullptr, *g_light = nullptr;
ID3D11SamplerState *g_point = nullptr, *g_linear = nullptr;
ID3D11SamplerState* g_gameShadowSampler = nullptr; ID3D11ShaderResourceView* g_gameShadow = nullptr;
ID3D11BlendState *g_opaque = nullptr, *g_dual = nullptr, *g_alpha = nullptr, *g_add = nullptr, *g_scale = nullptr;
ID3D11DepthStencilState* g_noDepth = nullptr; ID3D11RasterizerState* g_raster = nullptr;

bool g_captured = false;              // terrain constants copied this frame
bool g_lightThisFrame = false, g_shadowThisFrame = false;
bool g_lightDone = false, g_processed = false, g_prepared = false;
bool g_depthReady = false, g_depthGone = false;   // our copy is filled; the game dropped its own
bool g_copyDiag = false;
float g_dt = 1 / 60.f, g_time = 0; LARGE_INTEGER g_last = {};
float g_dofFade = 1; double g_lastClick = -100;

// Auto exposure. Everything stays on the graphics card: the processor never reads the measure.
struct Buf { ID3D11Buffer* buf = nullptr; ID3D11ShaderResourceView* srv = nullptr; ID3D11UnorderedAccessView* uav = nullptr; void Free() { Rel(srv); Rel(uav); Rel(buf); } };
Buf g_bins, g_expo; Tex g_lum;

constexpr int kGlows = 7;
Tex g_glow[kGlows];                   // bloom, from half size down
bool g_bloomOn = true, g_gameBloomSeen = false;
bool g_expoOn = true, g_expoFailed = false, g_cursor = false;
float g_expoLast = -100, g_cursorSince = -100, g_expoMs = 0; int g_cursorCount = 0;

// Read back a few frames later, only to check that the data makes sense.
struct Check { ID3D11Buffer* buf = nullptr; bool pending = false; unsigned frame = 0; bool light = false; void* vs = nullptr; bool used = false; };
enum Kind { K_Unknown, K_Terrain, K_Other };
std::unordered_map<void*, Kind> g_kinds;   // by vertex shader, learned from the checks
Check g_checks[4];
bool g_viewOk = false, g_lightOk = false; int g_viewBad = 0;

// ---- GPU timings ----
enum Timer { T_Prepare, T_Trace, T_Denoise, T_Apply, T_Copy, T_Sky, T_Fog, T_Rays, T_Dof, T_Bloom, T_Exposure, T_Count };
const char* const kTimerNames[T_Count] = {"prepare", "occlusion+bounce", "denoise", "apply", "copies", "sky", "fog", "god rays", "blur", "bloom", "exposure"};
struct TimerFrame { ID3D11Query* disjoint = nullptr; ID3D11Query* q[T_Count][2] = {}; bool used[T_Count] = {}; bool open = false, pending = false; };
constexpr int kTimerFrames = 6;
TimerFrame g_timers[kTimerFrames]; int g_tf = 0;
double g_sum[T_Count] = {}; int g_num[T_Count] = {};

void TimerOpen() {
    TimerFrame& t = g_timers[g_tf];
    if (t.open || !t.disjoint) return;
    if (t.pending) {
        D3D11_QUERY_DATA_TIMESTAMP_DISJOINT dj;
        if (g_ctx->GetData(t.disjoint, &dj, sizeof dj, D3D11_ASYNC_GETDATA_DONOTFLUSH) != S_OK) return;
        for (int i = 0; i < T_Count; ++i) {
            UINT64 a = 0, b = 0;
            if (!t.used[i]) continue;
            if (g_ctx->GetData(t.q[i][0], &a, 8, D3D11_ASYNC_GETDATA_DONOTFLUSH) == S_OK &&
                g_ctx->GetData(t.q[i][1], &b, 8, D3D11_ASYNC_GETDATA_DONOTFLUSH) == S_OK && !dj.Disjoint && dj.Frequency) {
                const double ms = (double)(b - a) * 1000.0 / (double)dj.Frequency;
                g_sum[i] += ms; ++g_num[i];
                if (i == T_Exposure) g_expoMs += ((float)ms - g_expoMs) * 0.05f;
            }
        }
        t.pending = false;
    }
    for (bool& u : t.used) u = false;
    g_ctx->Begin(t.disjoint);
    t.open = true;
}
void TimerClose() {
    TimerFrame& t = g_timers[g_tf];
    if (t.open) { g_ctx->End(t.disjoint); t.open = false; t.pending = true; }
    g_tf = (g_tf + 1) % kTimerFrames;
}
struct Scope {
    int id; bool on;
    explicit Scope(int i) : id(i), on(g_timers[g_tf].open) { if (on) g_ctx->End(g_timers[g_tf].q[id][0]); }
    ~Scope() { if (on) { g_ctx->End(g_timers[g_tf].q[id][1]); g_timers[g_tf].used[id] = true; } }
};

// ---- Resources ----
bool Make(Tex& t, UINT w, UINT h, DXGI_FORMAT f, bool mips = false) {
    t.Free();
    D3D11_TEXTURE2D_DESC d = {};
    d.Width = std::max(w, 1u); d.Height = std::max(h, 1u); d.MipLevels = mips ? 0 : 1; d.ArraySize = 1; d.Format = f;
    d.SampleDesc.Count = 1; d.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
    d.MiscFlags = mips ? D3D11_RESOURCE_MISC_GENERATE_MIPS : 0;
    HRESULT hr = g_dev->CreateTexture2D(&d, nullptr, &t.tex);
    if (SUCCEEDED(hr)) hr = g_dev->CreateShaderResourceView(t.tex, nullptr, &t.srv);
    if (SUCCEEDED(hr)) {
        D3D11_RENDER_TARGET_VIEW_DESC rd = {}; rd.Format = f; rd.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2D;
        hr = g_dev->CreateRenderTargetView(t.tex, &rd, &t.rtv);
    }
    if (FAILED(hr)) { LOG_ERROR("Texture %ux%u (format %d) could not be created: 0x%08lX", w, h, (int)f, (unsigned long)hr); t.Free(); return false; }
    const float zero[4] = {};
    g_ctx->ClearRenderTargetView(t.rtv, zero);
    return true;
}

DXGI_FORMAT Typed(DXGI_FORMAT f) {
    switch (f) {
        case DXGI_FORMAT_R8G8B8A8_TYPELESS: return DXGI_FORMAT_R8G8B8A8_UNORM;
        case DXGI_FORMAT_B8G8R8A8_TYPELESS: return DXGI_FORMAT_B8G8R8A8_UNORM;
        case DXGI_FORMAT_B8G8R8X8_TYPELESS: return DXGI_FORMAT_B8G8R8X8_UNORM;
        case DXGI_FORMAT_R16G16B16A16_TYPELESS: return DXGI_FORMAT_R16G16B16A16_FLOAT;
        case DXGI_FORMAT_R10G10B10A2_TYPELESS: return DXGI_FORMAT_R10G10B10A2_UNORM;
        default: return f;
    }
}
bool HoldsGamma(DXGI_FORMAT f) {   // sRGB and float targets already give linear values
    switch (f) {
        case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB: case DXGI_FORMAT_B8G8R8A8_UNORM_SRGB: case DXGI_FORMAT_B8G8R8X8_UNORM_SRGB: return false;
        default: return true;
    }
}
bool DepthFormats(DXGI_FORMAT f, DXGI_FORMAT& typeless, DXGI_FORMAT& view) {
    switch (f) {
        case DXGI_FORMAT_R24G8_TYPELESS: case DXGI_FORMAT_D24_UNORM_S8_UINT:
            typeless = DXGI_FORMAT_R24G8_TYPELESS; view = DXGI_FORMAT_R24_UNORM_X8_TYPELESS; return true;
        case DXGI_FORMAT_R32_TYPELESS: case DXGI_FORMAT_D32_FLOAT:
            typeless = DXGI_FORMAT_R32_TYPELESS; view = DXGI_FORMAT_R32_FLOAT; return true;
        case DXGI_FORMAT_R32G8X24_TYPELESS: case DXGI_FORMAT_D32_FLOAT_S8X24_UINT:
            typeless = DXGI_FORMAT_R32G8X24_TYPELESS; view = DXGI_FORMAT_R32_FLOAT_X8X24_TYPELESS; return true;
        case DXGI_FORMAT_R16_TYPELESS: case DXGI_FORMAT_D16_UNORM:
            typeless = DXGI_FORMAT_R16_TYPELESS; view = DXGI_FORMAT_R16_UNORM; return true;
        default: return false;
    }
}

void FreeSized() {
    g_color.Free(); g_depth.Free(); g_depthCopy.Free(); g_lum.Free();
    for (Tex& t : g_glow) t.Free();
    for (Tex* t : {&g_dist[0], &g_dist[1], &g_normal, &g_halfColor, &g_raw, &g_hist[0], &g_hist[1], &g_histN[0], &g_histN[1],
                   &g_blur[0], &g_blur[1], &g_rays[0], &g_rays[1], &g_sky}) t->Free();
    g_w = g_h = 0; g_historyValid = false; g_depthReady = false;
}

bool EnsureSize(const D3D11_TEXTURE2D_DESC& c, const D3D11_TEXTURE2D_DESC& d) {
    const DXGI_FORMAT cf = Typed(c.Format);
    if (g_w == c.Width && g_h == c.Height && g_colorFmt == cf && g_depthFmt == d.Format && g_depthSamples == d.SampleDesc.Count && g_color.tex) return true;
    FreeSized();
    DXGI_FORMAT dt, dv;
    if (!DepthFormats(d.Format, dt, dv)) { LOG_ERROR("Unknown depth format %d.", (int)d.Format); return false; }
    const UINT hw = (c.Width + 1) / 2, hh = (c.Height + 1) / 2;
    bool ok = Make(g_color, c.Width, c.Height, cf);
    ok = ok && Make(g_depth, c.Width, c.Height, DXGI_FORMAT_R32_FLOAT);
    if (!(d.BindFlags & D3D11_BIND_SHADER_RESOURCE)) {
        D3D11_TEXTURE2D_DESC td = d;
        td.Format = dt; td.BindFlags = D3D11_BIND_SHADER_RESOURCE; td.MiscFlags = 0; td.CPUAccessFlags = 0; td.Usage = D3D11_USAGE_DEFAULT;
        ok = ok && SUCCEEDED(g_dev->CreateTexture2D(&td, nullptr, &g_depthCopy.tex));
    }
    for (int i = 0; i < 2 && ok; ++i)
        ok = Make(g_dist[i], hw, hh, DXGI_FORMAT_R32_FLOAT) && Make(g_hist[i], hw, hh, DXGI_FORMAT_R16G16B16A16_FLOAT) &&
             Make(g_histN[i], hw, hh, DXGI_FORMAT_R16_FLOAT) && Make(g_blur[i], hw, hh, DXGI_FORMAT_R16G16B16A16_FLOAT) && Make(g_rays[i], hw, hh, DXGI_FORMAT_R16G16_FLOAT, i == 0);
    ok = ok && Make(g_normal, hw, hh, DXGI_FORMAT_R16G16B16A16_FLOAT) && Make(g_halfColor, hw, hh, DXGI_FORMAT_R16G16B16A16_FLOAT, true) &&
         Make(g_raw, hw, hh, DXGI_FORMAT_R16G16B16A16_FLOAT) &&
         Make(g_sky, (c.Width + 7) / 8, (c.Height + 7) / 8, DXGI_FORMAT_R16G16B16A16_FLOAT, true);
    for (int i = 0; i < kGlows && ok; ++i) ok = Make(g_glow[i], c.Width >> (i + 1), c.Height >> (i + 1), DXGI_FORMAT_R16G16B16A16_FLOAT);
    if (!ok) { FreeSized(); return false; }
    g_w = c.Width; g_h = c.Height; g_colorFmt = cf; g_depthFmt = d.Format; g_depthSamples = d.SampleDesc.Count;
    LOG_INFO("Scene: %ux%u, color format %d, depth format %d, %ux samples.", g_w, g_h, (int)c.Format, (int)d.Format, d.SampleDesc.Count);
    return true;
}

// ---- Drawing ----
void Fill(Constants& k) {
    const Config& c = g_cfg;
    auto set = [](float* d, float a, float b, float e, float f) { d[0] = a; d[1] = b; d[2] = e; d[3] = f; };
    auto only = [](int id) { return g_solo == 0 || g_solo == id; };
    const UINT hw = (g_w + 1) / 2, hh = (g_h + 1) / 2;
    set(k.res, (float)g_w, (float)g_h, 1.f / g_w, 1.f / g_h);
    set(k.halfRes, (float)hw, (float)hh, 1.f / hw, 1.f / hh);
    set(k.frame, (float)(g_frame % 64), g_dt, g_time, HoldsGamma(g_colorFmt) ? 1.f : 0.f);
    set(k.ao, c.aoOn && only(1), c.aoIntensity, c.aoRadius, c.aoInSun);
    set(k.ao2, c.aoPower, c.aoDarkest, c.aoFar * 0.6f, c.aoFar);
    set(k.gi, c.giOn && only(2), c.giIntensity, c.giRadius, c.giThickness);
    set(k.tint, c.tintOn && only(3), c.tintStrength, c.tintSaturation, c.tintInAo);
    set(k.fog, c.fogOn && only(4), c.fogStart, c.fogDensity, c.fogHeight);
    set(k.fog2, c.fogMax, c.fogAuto, c.fogCaves, c.fogSaturation);
    for (int i = 0; i < 3; ++i) k.fogColor[i] = std::pow(c.fogColor[i], 2.2f);
    k.fogColor[3] = 1;
    set(k.dof, c.dofOn && only(5), c.dofBlur, c.dofRange, c.dofTransition);
    set(k.dof2, c.dofMinFocus, g_dofFade, (float)c.dofTaps, c.dofSpeed);
    set(k.quality, (float)c.slices, (float)c.steps, (float)c.denoise, (float)c.history);
    set(k.debug, (float)(g_overrideView >= 0 ? g_overrideView : c.debugView), 0, 0, 0);
    set(k.flags, g_shadowThisFrame && g_lightOk, g_lightThisFrame && g_lightOk, g_historyValid, c.skyDepth);
    for (int i = 0; i < 3; ++i) k.tintColor[i] = std::pow(c.tintColor[i], 2.2f);
    k.tintColor[3] = c.tintAuto;
    set(k.gi2, c.giBounces, 0, 0, 0);
    set(k.shaft, c.raysOn && only(6), c.raysIntensity, c.raysDensity, c.raysDistance);
    set(k.shaft2, (float)c.raysSteps, c.raysFocus, c.raysSaturation, c.raysHaze);
    set(k.shaft3, c.raysThreshold, 0, 0, 0);
    set(k.expo, c.expoStrength, c.expoMin, c.expoMax, c.expoCompensation);
    set(k.expo2, c.expoUp, c.expoDown, c.expoLow / 100, c.expoHigh / 100);
    set(k.expo3, c.expoCenter, g_cursor, (float)g_cursorCount, g_time - g_cursorSince);
    set(k.expo4, g_time - g_expoLast > 0.5f, g_expoMs, 0, 0);
    const float spread = 0.35f + 0.65f * c.bloomSize; float sizes = 0;
    for (int i = kGlows; i--;) sizes = 1 + spread * sizes;
    set(k.bloom, c.bloomOn && only(8), c.bloomIntensity * 1.5f, c.bloomThreshold, c.bloomSoftness);
    set(k.bloom2, spread, 1 / sizes, c.bloomSaturation, c.bloomGame);
    for (int i = 0; i < 3; ++i) k.bloomColor[i] = std::pow(c.bloomColor[i], 2.2f);
    k.bloomColor[3] = 1;
}

void Common(bool uploadOnly = false) {
    D3D11_MAPPED_SUBRESOURCE m;
    if (SUCCEEDED(g_ctx->Map(g_cb, 0, D3D11_MAP_WRITE_DISCARD, 0, &m))) {
        Constants k; Fill(k); memcpy(m.pData, &k, sizeof k); g_ctx->Unmap(g_cb, 0);
    }
    if (uploadOnly) return;
    ID3D11Buffer* cbs[4] = {g_cb, g_view, g_frag, g_light};
    ID3D11SamplerState* smp[3] = {g_point, g_linear, g_gameShadowSampler};
    g_ctx->PSSetConstantBuffers(0, 4, cbs); g_ctx->PSSetSamplers(0, 3, smp);
    g_ctx->IASetInputLayout(nullptr); g_ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    g_ctx->VSSetShader(shaders::Vertex(), nullptr, 0); g_ctx->GSSetShader(nullptr, nullptr, 0);
    g_ctx->HSSetShader(nullptr, nullptr, 0); g_ctx->DSSetShader(nullptr, nullptr, 0);
    g_ctx->OMSetDepthStencilState(g_noDepth, 0); g_ctx->RSSetState(g_raster);
}

void Run(Pass p, UINT w, UINT h, std::initializer_list<ID3D11RenderTargetView*> targets,
         std::initializer_list<ID3D11ShaderResourceView*> inputs, ID3D11BlendState* blend = nullptr) {
    ID3D11ShaderResourceView* srv[14] = {}; int n = 0;
    ID3D11ShaderResourceView* none[16] = {};
    g_ctx->PSSetShaderResources(0, 16, none);
    ID3D11RenderTargetView* rt[8] = {}; int r = 0;
    for (auto* t : targets) rt[r++] = t;
    g_ctx->OMSetRenderTargets(r, rt, nullptr);
    srv[n++] = p == P_Camera ? nullptr : g_cam[g_frame & 1].srv;
    srv[n++] = p == P_Camera ? nullptr : g_cam[~g_frame & 1].srv;
    for (auto* s : inputs) srv[n++] = s;
    g_ctx->PSSetShaderResources(0, n, srv);
    D3D11_VIEWPORT vp = {0, 0, (float)w, (float)h, 0, 1}; D3D11_RECT sc = {0, 0, (LONG)w, (LONG)h};
    g_ctx->RSSetViewports(1, &vp); g_ctx->RSSetScissorRects(1, &sc);
    const float f[4] = {};
    g_ctx->OMSetBlendState(blend ? blend : g_opaque, f, 0xFFFFFFFF);
    g_ctx->PSSetShader(shaders::Pixel(p), nullptr, 0);
    g_ctx->Draw(3, 0);
}

void CopyColor(ID3D11Texture2D* from) {
    D3D11_TEXTURE2D_DESC d; from->GetDesc(&d);
    if (d.SampleDesc.Count > 1) g_ctx->ResolveSubresource(g_color.tex, 0, from, 0, g_colorFmt);
    else g_ctx->CopySubresourceRegion(g_color.tex, 0, 0, 0, 0, from, 0, nullptr);
}

// Plausible camera? The game stores the view row twice, which makes a good check.
bool ViewLooksRight(const float* v) {
    for (int i = 0; i < 68; ++i) if (!std::isfinite(v[i])) return false;
    const float *r0 = v, *r1 = v + 4, *r3 = v + 12, *z = v + 64;
    auto len = [](const float* a) { return std::sqrt(a[0]*a[0] + a[1]*a[1] + a[2]*a[2]); };
    auto dot = [](const float* a, const float* b) { return a[0]*b[0] + a[1]*b[1] + a[2]*b[2]; };
    const float l0 = len(r0), l1 = len(r1), l3 = len(r3), lz = len(z);
    if (std::fabs(l3 - 1) > 0.02f || std::fabs(lz - 1) > 0.02f || l0 < 0.05f || l1 < 0.05f) return false;
    return std::fabs(dot(r0, r1)) < 0.02f * l0 * l1 && std::fabs(dot(r0, r3)) < 0.02f * l0 && std::fabs(dot(r1, r3)) < 0.02f * l1 &&
           std::fabs(std::fabs(dot(r3, z)) - 1) < 0.02f;
}
bool LightLooksRight(const float* l) {
    for (int i = 0; i < 20; ++i) if (!std::isfinite(l[i]) || std::fabs(l[i]) > 1e4f) return false;
    const float len = std::sqrt(l[0]*l[0] + l[1]*l[1] + l[2]*l[2]);
    return std::fabs(len - 1) < 0.05f && l[4] >= 0 && l[5] >= 0 && l[6] >= 0 && l[4] < 50 && l[5] < 50 && l[6] < 50;
}

void ReadChecks() {
    for (Check& k : g_checks) {
        if (!k.pending || g_frame - k.frame < 2) continue;
        D3D11_MAPPED_SUBRESOURCE m;
        const HRESULT hr = g_ctx->Map(k.buf, 0, D3D11_MAP_READ, D3D11_MAP_FLAG_DO_NOT_WAIT, &m);
        if (hr == DXGI_ERROR_WAS_STILL_DRAWING) continue;
        k.pending = false;
        if (FAILED(hr)) continue;
        float v[256]; memcpy(v, m.pData, sizeof v); g_ctx->Unmap(k.buf, 0);
        const bool view = ViewLooksRight(v), light = k.light && LightLooksRight(v + 192);
        const Kind before = g_kinds[k.vs];
        g_kinds[k.vs] = view ? K_Terrain : K_Other;
        if (before == K_Unknown) LOG_INFO("Vertex shader %p %s.", k.vs, view ? "draws the terrain" : "is not the terrain");
        if (!k.used && !view) continue;   // just another shader, nothing was lost
        if (view != g_viewOk) {
            LOG_INFO(view ? "Camera found in the game's data." : "Camera data not usable: effects paused.");
            if (view) {
                const float *r0 = v, *r1 = v + 4, *r2 = v + 8, *r3 = v + 12;
                const float a = r2[0]*r3[0] + r2[1]*r3[1] + r2[2]*r3[2], b = r2[3] - a * r3[3];
                const float py = std::sqrt(r1[0]*r1[0] + r1[1]*r1[1] + r1[2]*r1[2]);
                LOG_INFO("Vertical field of view %.1f degrees, near %.3f, far %.1f, forward %.2f %.2f %.2f.",
                         2 * std::atan(1 / py) * 57.29578f, -b / a, b / (1 - a), r3[0], r3[1], r3[2]);
                (void)r0;
            }
        }
        if (light != g_lightOk) {
            LOG_INFO(light ? "Sunlight found: direction %.2f %.2f %.2f, color %.2f %.2f %.2f." : "Sunlight data not usable (%.2f %.2f %.2f, %.2f %.2f %.2f).",
                     v[192], v[193], v[194], v[196], v[197], v[198]);
            const float* f = v + 128;
            LOG_INFO("Game ambient %.2f %.2f %.2f. Game fog: scale %.5f offset %.3f color %.2f %.2f %.2f max %.2f.",
                     v[68], v[69], v[70], f[24], f[25], f[28], f[29], f[30], f[31]);
        }
        g_viewOk = view; g_lightOk = light;
        g_viewBad = view ? 0 : g_viewBad + 1;
    }
}

void UpdatePause() {
    float target = 1;
    if (g_cfg.dofPause) {
        DWORD pid = 0; GetWindowThreadProcessId(GetForegroundWindow(), &pid);
        if (pid == GetCurrentProcessId() && ((GetAsyncKeyState(VK_LBUTTON) | GetAsyncKeyState(VK_RBUTTON)) & 0x8000)) g_lastClick = g_time;
        if (g_time - g_lastClick < g_cfg.dofPauseSeconds) target = 0;
    }
    const float step = g_dt / 0.4f;
    g_dofFade = target > g_dofFade ? std::min(target, g_dofFade + step) : std::max(target, g_dofFade - step);
}

// The game hides the mouse cursor while you play and shows it in its menus.
void UpdateCursor() {
    CURSORINFO ci = {sizeof ci}; DWORD pid = 0;
    GetWindowThreadProcessId(GetForegroundWindow(), &pid);
    const bool seen = pid == GetCurrentProcessId() && GetCursorInfo(&ci) && (ci.flags & CURSOR_SHOWING);
    if (seen && !g_cursor) { g_cursorSince = g_time; g_cursorCount = g_cursorCount % 1000 + 1; }
    g_cursor = seen;
}

bool MakeBuffer(Buf& b, UINT count, UINT stride) {
    D3D11_BUFFER_DESC d = {count * stride, D3D11_USAGE_DEFAULT, D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_UNORDERED_ACCESS, 0, D3D11_RESOURCE_MISC_BUFFER_STRUCTURED, stride};
    const bool ok = SUCCEEDED(g_dev->CreateBuffer(&d, nullptr, &b.buf)) && SUCCEEDED(g_dev->CreateShaderResourceView(b.buf, nullptr, &b.srv)) &&
                    SUCCEEDED(g_dev->CreateUnorderedAccessView(b.buf, nullptr, &b.uav));
    const UINT zero[4] = {};
    if (ok) g_ctx->ClearUnorderedAccessViewUint(b.uav, zero);
    return ok;
}

void Expose(ID3D11Texture2D* color, ID3D11RenderTargetView* target, bool debug) {
    const UINT w = (g_w + 7) / 8, h = (g_h + 7) / 8;
    if ((!g_bins.uav && !MakeBuffer(g_bins, 128, 4)) || (!g_expo.uav && !MakeBuffer(g_expo, 4, 16)) || (!g_lum.tex && !Make(g_lum, w, h, DXGI_FORMAT_R16_FLOAT))) {
        g_expoFailed = true; LOG_ERROR("Auto exposure is off: its resources could not be created. The other effects go on."); return;
    }
    Scope t(T_Exposure);
    ID3D11RenderTargetView* none = nullptr;
    Common(true);
    g_expoLast = g_time;
    g_ctx->OMSetRenderTargets(1, &none, nullptr);
    CopyColor(color);
    Run(P_ExpoReduce, w, h, {g_lum.rtv}, {g_color.srv});
    g_ctx->OMSetRenderTargets(1, &none, nullptr);
    {
        ComputeGuard guard(g_ctx);
        const UINT zero[4] = {};
        g_ctx->ClearUnorderedAccessViewUint(g_bins.uav, zero);
        ID3D11ShaderResourceView* in[3] = {g_cam[g_frame & 1].srv, nullptr, g_lum.srv}, *noIn[3] = {};
        ID3D11UnorderedAccessView* out[2] = {g_bins.uav, g_expo.uav}, *noOut[2] = {};
        ID3D11ShaderResourceView* nothing[16] = {};
        g_ctx->PSSetShaderResources(0, 16, nothing);
        g_ctx->CSSetConstantBuffers(0, 1, &g_cb);
        g_ctx->CSSetShaderResources(0, 3, in); g_ctx->CSSetUnorderedAccessViews(0, 2, out, nullptr);
        g_ctx->CSSetShader(shaders::Computer(C_Histogram), nullptr, 0); g_ctx->Dispatch((w + 7) / 8, (h + 7) / 8, 1);
        g_ctx->CSSetShader(shaders::Computer(C_Adapt), nullptr, 0); g_ctx->Dispatch(1, 1, 1);
        g_ctx->CSSetUnorderedAccessViews(0, 2, noOut, nullptr); g_ctx->CSSetShaderResources(0, 3, noIn);
    }
    Run(P_ExpoApply, g_w, g_h, {target}, {g_color.srv, g_expo.srv});
    if (debug) {
        g_ctx->OMSetRenderTargets(1, &none, nullptr);
        CopyColor(color);
        Run(P_ExpoDebug, g_w, g_h, {target}, {g_color.srv, g_expo.srv, g_bins.srv});
    }
}
// An error here must not take the other effects with it.
void ExposeSafely(ID3D11Texture2D* color, ID3D11RenderTargetView* target, bool debug) {
    __try { Expose(color, target, debug); }
    __except (GetExceptionCode() == EXCEPTION_STACK_OVERFLOW ? EXCEPTION_CONTINUE_SEARCH : EXCEPTION_EXECUTE_HANDLER) {
        g_expoFailed = true;
        LOG_ERROR("Auto exposure is off after an internal error (0x%08lX). The other effects go on.", GetExceptionCode());
    }
}

bool Usable() { return !g_failed && g_ctx && shaders::Ready() && g_captured && g_viewOk; }
bool BloomWanted() { return g_applied && g_cfg.bloomOn && g_bloomOn && (g_solo == 0 || g_solo == 8); }

// Camera texture, depth copy: shared by both stages.
bool Prepare(ID3D11Texture2D* color, ID3D11Texture2D* depth, bool refresh = false) {
    D3D11_TEXTURE2D_DESC cd, dd; color->GetDesc(&cd); depth->GetDesc(&dd);
    if (dd.Width != cd.Width || dd.Height != cd.Height) return false;
    if (!EnsureSize(cd, dd)) { g_failed = true; return false; }
    Common();
    if (!g_prepared) { Run(P_Camera, 16, 1, {g_cam[g_frame & 1].rtv}, {}); g_prepared = true; }
    if (g_depthReady && !refresh) return true;
    if (g_depthGone) return false;   // whatever the texture holds now is not this image
    // A shader reads the game's own texture.
    ID3D11Texture2D* from = depth;
    if (g_depthCopy.tex) { g_ctx->CopyResource(g_depthCopy.tex, depth); from = g_depthCopy.tex; }
    const bool ms = dd.SampleDesc.Count > 1;
    DXGI_FORMAT dt, dv; DepthFormats(dd.Format, dt, dv);
    D3D11_SHADER_RESOURCE_VIEW_DESC sd = {}; sd.Format = dv; sd.ViewDimension = ms ? D3D11_SRV_DIMENSION_TEXTURE2DMS : D3D11_SRV_DIMENSION_TEXTURE2D;
    if (!ms) sd.Texture2D.MipLevels = 1;
    ID3D11ShaderResourceView* view = nullptr;
    if (FAILED(g_dev->CreateShaderResourceView(from, &sd, &view))) { LOG_ERROR("The depth cannot be read."); g_failed = true; return false; }
    Run(ms ? P_DepthResolve : P_DepthCopy, g_w, g_h, {g_depth.rtv}, {view});
    view->Release();
    g_depthReady = true;
    return true;
}
}  // namespace

namespace renderer {
bool Init(ID3D11Device* device, ID3D11DeviceContext* context) {
    Shutdown();
    g_failed = false;
    if (device->GetFeatureLevel() < D3D_FEATURE_LEVEL_11_0) {
        LOG_ERROR("The game runs in feature level 0x%X: DirectX 11.0 is needed. Effects stay off.", device->GetFeatureLevel());
        g_failed = true; return false;
    }
    g_dev = device; g_dev->AddRef(); g_expoFailed = false; g_expoLast = -100;
    if (FAILED(context->QueryInterface(__uuidof(ID3D11DeviceContext1), (void**)&g_ctx))) { LOG_ERROR("DirectX 11.1 is not available."); g_failed = true; return false; }

    bool ok = true;
    auto buffer = [&](UINT size, D3D11_USAGE u, UINT bind, UINT cpu, ID3D11Buffer** b) {
        D3D11_BUFFER_DESC d = {size, u, bind, cpu, 0, 0};
        ok = ok && SUCCEEDED(g_dev->CreateBuffer(&d, nullptr, b));
    };
    buffer(sizeof(Constants), D3D11_USAGE_DYNAMIC, D3D11_BIND_CONSTANT_BUFFER, D3D11_CPU_ACCESS_WRITE, &g_cb);
    buffer(512, D3D11_USAGE_DEFAULT, D3D11_BIND_CONSTANT_BUFFER, 0, &g_view);
    buffer(256, D3D11_USAGE_DEFAULT, D3D11_BIND_CONSTANT_BUFFER, 0, &g_frag);
    buffer(256, D3D11_USAGE_DEFAULT, D3D11_BIND_CONSTANT_BUFFER, 0, &g_light);
    for (Check& k : g_checks) buffer(1024, D3D11_USAGE_STAGING, 0, D3D11_CPU_ACCESS_READ, &k.buf);

    D3D11_SAMPLER_DESC s = {}; s.AddressU = s.AddressV = s.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP; s.MaxLOD = D3D11_FLOAT32_MAX;
    s.ComparisonFunc = D3D11_COMPARISON_NEVER;
    s.Filter = D3D11_FILTER_MIN_MAG_MIP_POINT; ok = ok && SUCCEEDED(g_dev->CreateSamplerState(&s, &g_point));
    s.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR; ok = ok && SUCCEEDED(g_dev->CreateSamplerState(&s, &g_linear));

    D3D11_BLEND_DESC b = {}; auto& r = b.RenderTarget[0];
    r.RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    b.IndependentBlendEnable = FALSE;
    ok = ok && SUCCEEDED(g_dev->CreateBlendState(&b, &g_opaque));
    r.RenderTargetWriteMask = 7;   // the game's alpha is left alone
    r.BlendEnable = TRUE; r.BlendOp = r.BlendOpAlpha = D3D11_BLEND_OP_ADD; r.SrcBlendAlpha = D3D11_BLEND_ZERO; r.DestBlendAlpha = D3D11_BLEND_ONE;
    r.SrcBlend = D3D11_BLEND_ONE; r.DestBlend = D3D11_BLEND_SRC1_COLOR; ok = ok && SUCCEEDED(g_dev->CreateBlendState(&b, &g_dual));
    r.SrcBlend = D3D11_BLEND_SRC_ALPHA; r.DestBlend = D3D11_BLEND_INV_SRC_ALPHA; ok = ok && SUCCEEDED(g_dev->CreateBlendState(&b, &g_alpha));
    r.SrcBlend = D3D11_BLEND_ONE; r.DestBlend = D3D11_BLEND_ONE; ok = ok && SUCCEEDED(g_dev->CreateBlendState(&b, &g_add));
    r.SrcBlend = D3D11_BLEND_ZERO; r.DestBlend = D3D11_BLEND_SRC_ALPHA; ok = ok && SUCCEEDED(g_dev->CreateBlendState(&b, &g_scale));

    D3D11_DEPTH_STENCIL_DESC d = {}; d.DepthFunc = D3D11_COMPARISON_ALWAYS; ok = ok && SUCCEEDED(g_dev->CreateDepthStencilState(&d, &g_noDepth));
    D3D11_RASTERIZER_DESC rs = {}; rs.FillMode = D3D11_FILL_SOLID; rs.CullMode = D3D11_CULL_NONE; rs.DepthClipEnable = TRUE;
    ok = ok && SUCCEEDED(g_dev->CreateRasterizerState(&rs, &g_raster));
    for (int i = 0; i < 2 && ok; ++i) ok = Make(g_cam[i], 16, 1, DXGI_FORMAT_R32G32B32A32_FLOAT) && Make(g_state[i], 2, 1, DXGI_FORMAT_R32G32B32A32_FLOAT);

    for (auto& t : g_timers) {
        D3D11_QUERY_DESC q = {D3D11_QUERY_TIMESTAMP_DISJOINT, 0}; g_dev->CreateQuery(&q, &t.disjoint);
        q.Query = D3D11_QUERY_TIMESTAMP;
        for (auto& p : t.q) for (auto& x : p) if (FAILED(g_dev->CreateQuery(&q, &x))) Rel(t.disjoint);
    }
    if (!ok) { LOG_ERROR("Graphics resources could not be created."); g_failed = true; return false; }
    shaders::Start(g_dev);
    LOG_INFO("Renderer ready (feature level 0x%X).", g_dev->GetFeatureLevel());
    return true;
}

void Shutdown() {
    shaders::Stop();
    FreeSized();
    for (Tex* t : {&g_cam[0], &g_cam[1], &g_state[0], &g_state[1]}) t->Free();
    g_bins.Free(); g_expo.Free();
    for (Check& k : g_checks) { Rel(k.buf); k.pending = false; }
    for (auto& t : g_timers) { Rel(t.disjoint); for (auto& p : t.q) for (auto& x : p) Rel(x); t.open = t.pending = false; }
    Rel(g_cb); Rel(g_view); Rel(g_frag); Rel(g_light); Rel(g_point); Rel(g_linear); Rel(g_gameShadow); Rel(g_gameShadowSampler);
    Rel(g_opaque); Rel(g_dual); Rel(g_alpha); Rel(g_add); Rel(g_scale); Rel(g_noDepth); Rel(g_raster); Rel(g_ctx); Rel(g_dev);
    g_captured = g_viewOk = g_lightOk = false; g_kinds.clear();
}

void SetConfig(const Config& c) { g_cfg = c; }
bool TerrainCaptured() { return g_captured; }
void SetApplied(bool on) { g_applied = on; }
void SetOverrideView(int v) { g_overrideView = v; }
void SetSolo(int e) { g_solo = e; }
void SetExposureOn(bool on) { g_expoOn = on; }
void SetBloomOn(bool on) { g_bloomOn = on; }
bool Failed() { return g_failed; }
bool FrameWasProcessed() { return g_processed; }

bool WantsTerrain() { return !g_failed && g_ctx && !g_lightDone && (!g_captured || !g_shadowThisFrame); }

void CaptureTerrain(ID3D11DeviceContext1* ctx) {
    if (!WantsTerrain()) return;
    ID3D11VertexShader* vs = nullptr; ctx->VSGetShader(&vs, nullptr, nullptr);
    void* id = vs; Rel(vs);
    const Kind kind = g_kinds[id];
    if (kind == K_Other) return;
    if (kind == K_Unknown) for (Check& x : g_checks) if (x.pending && x.vs == id) return;   // answer on its way

    ID3D11Buffer *vb = nullptr, *pb[2] = {}; UINT vf = 0, vn = 0, pf[2] = {}, pn[2] = {};
    ctx->VSGetConstantBuffers1(1, 1, &vb, &vf, &vn);
    ctx->PSGetConstantBuffers1(0, 2, pb, pf, pn);
    auto copy = [&](ID3D11Buffer* dst, UINT at, ID3D11Buffer* src, UINT first, UINT size) {
        D3D11_BOX b = {first * 16, 0, 0, first * 16 + size, 1, 1};
        ctx->CopySubresourceRegion(dst, 0, at, 0, 0, src, 0, &b);
    };
    if (vb && vn >= 25) {
        const UINT size = std::min(vn * 16, 512u);
        const bool light = pb[0] && pb[1] && pn[0] >= 8 && pn[1] >= 5;
        const UINT fs = std::min(pn[0] * 16, 256u), ls = std::min(pn[1] * 16, 256u);
        Check* k = nullptr;
        // Known shaders are checked again now and then, new ones at once.
        if (kind == K_Unknown || (!g_captured && (g_frame % 16 == 0 || !g_viewOk)))
            for (Check& x : g_checks) if (!x.pending) { k = &x; break; }
        if (k) {
            copy(k->buf, 0, vb, vf, size);
            if (light) { copy(k->buf, 512, pb[0], pf[0], fs); copy(k->buf, 768, pb[1], pf[1], ls); }
            k->pending = true; k->frame = g_frame; k->light = light; k->vs = id; k->used = kind == K_Terrain;
        }
        if (kind == K_Terrain) {
            if (!g_captured) {
                copy(g_view, 0, vb, vf, size);
                g_lightThisFrame = light;
                if (light) { copy(g_frag, 0, pb[0], pf[0], fs); copy(g_light, 0, pb[1], pf[1], ls); }
                g_captured = true;
            }
            // Some terrain variants have no shadow map: take it from the first that does.
            ID3D11ShaderResourceView* sh = nullptr; ctx->PSGetShaderResources(2, 1, &sh);
            ID3D11SamplerState* sm = nullptr; ctx->PSGetSamplers(2, 1, &sm);
            bool ok = false;
            if (sh && sm) {
                D3D11_SAMPLER_DESC d; sm->GetDesc(&d);
                D3D11_SHADER_RESOURCE_VIEW_DESC v; sh->GetDesc(&v);
                ok = (d.Filter & 0x80) && v.ViewDimension == D3D11_SRV_DIMENSION_TEXTURE2D &&
                     (v.Format == DXGI_FORMAT_R16_UNORM || v.Format == DXGI_FORMAT_R24_UNORM_X8_TYPELESS || v.Format == DXGI_FORMAT_R32_FLOAT);
            }
            if (ok) { Rel(g_gameShadow); Rel(g_gameShadowSampler); g_gameShadow = sh; g_gameShadowSampler = sm; g_shadowThisFrame = true; sh = nullptr; sm = nullptr; }
            Rel(sh); Rel(sm);
        }
    }
    Rel(vb); Rel(pb[0]); Rel(pb[1]);
}

void AfterOpaque(const SceneInput& in) {
    if (g_lightDone || !Usable()) return;
    g_lightDone = true;
    StateGuard guard(g_ctx);
    TimerOpen();
    {
        Scope t(T_Prepare);
        ID3D11RenderTargetView* none = nullptr; g_ctx->OMSetRenderTargets(1, &none, nullptr);
        if (!Prepare(in.color, in.depth)) return;
        CopyColor(in.color);
        Common();
        Run(P_Prepare, (g_w + 1) / 2, (g_h + 1) / 2, {g_dist[g_ping].rtv, g_normal.rtv, g_halfColor.rtv},
            {g_depth.srv, g_color.srv, g_hist[1 - g_ping].srv, g_dist[1 - g_ping].srv});
        g_ctx->OMSetRenderTargets(1, &none, nullptr);
        if (g_cfg.giOn) g_ctx->GenerateMips(g_halfColor.srv);
    }
    const UINT w = (g_w + 1) / 2, h = (g_h + 1) / 2;
    const int now = g_ping, old = 1 - g_ping;
    ID3D11ShaderResourceView* light = g_hist[now].srv;
    if (g_cfg.aoOn || g_cfg.giOn) {
        { Scope t(T_Trace); Run(P_Ssgi, w, h, {g_raw.rtv}, {g_dist[now].srv, g_normal.srv, g_halfColor.srv}); }
        Scope t(T_Denoise);
        Run(P_Temporal, w, h, {g_hist[now].rtv, g_histN[now].rtv},
            {g_raw.srv, g_dist[now].srv, g_hist[old].srv, g_histN[old].srv, g_dist[old].srv, g_normal.srv});
        if (g_cfg.denoise > 0) { Run(P_DenoiseNear, w, h, {g_blur[0].rtv}, {g_hist[now].srv, g_dist[now].srv, g_normal.srv}); light = g_blur[0].srv; }
        if (g_cfg.denoise > 1) { Run(P_DenoiseWide, w, h, {g_blur[1].rtv}, {g_blur[0].srv, g_dist[now].srv, g_normal.srv}); light = g_blur[1].srv; }
        if (g_cfg.denoise > 2 && g_cfg.giOn) { Run(P_DenoiseLight, w, h, {g_blur[0].rtv}, {g_blur[1].srv, g_dist[now].srv, g_normal.srv}); light = g_blur[0].srv; }
    }
    g_lightView = light;
    const bool any = (g_cfg.aoOn && (g_solo == 0 || g_solo == 1)) || (g_cfg.giOn && (g_solo == 0 || g_solo == 2)) || (g_cfg.tintOn && (g_solo == 0 || g_solo == 3));
    if (g_applied && any) {
        Scope t(T_Apply);
        Run(P_Apply, g_w, g_h, {in.colorView},
            {g_depth.srv, g_color.srv, light, g_dist[now].srv, g_normal.srv, g_gameShadow, g_state[g_statePing].srv}, g_dual);
    }
    g_processed = true;
}

void KeepDepth(ID3D11Texture2D* color, ID3D11Texture2D* depth) {
    if (g_depthGone || !Usable()) return;
    {
        StateGuard guard(g_ctx);
        ID3D11RenderTargetView* none = nullptr; g_ctx->OMSetRenderTargets(1, &none, nullptr);
        Prepare(color, depth, true);
    }
    g_depthGone = true;
}

void LowerGameBloom(ID3D11Texture2D* bloom) {
    if (!Usable() || !BloomWanted() || g_cfg.bloomGame >= 1) return;
    D3D11_TEXTURE2D_DESC d; bloom->GetDesc(&d);
    D3D11_RENDER_TARGET_VIEW_DESC rd = {}; rd.Format = Typed(d.Format); rd.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2D;
    ID3D11RenderTargetView* view = nullptr;
    if (FAILED(g_dev->CreateRenderTargetView(bloom, &rd, &view))) return;
    if (!g_gameBloomSeen) { g_gameBloomSeen = true; LOG_INFO("Bloom of the game found (%ux%u, format %d): replaced.", d.Width, d.Height, (int)d.Format); }
    if (g_cfg.bloomGame <= 0) {
        const float black[4] = {0, 0, 0, 1};
        g_ctx->ClearRenderTargetView(view, black);
    } else {
        StateGuard guard(g_ctx);
        Common();
        Run(P_BloomKeep, d.Width, d.Height, {view}, {}, g_scale);
    }
    view->Release();
}

void BeforeComposite(ID3D11Texture2D* color, ID3D11Texture2D* depth) {
    if (!Usable()) return;
    D3D11_TEXTURE2D_DESC cd; color->GetDesc(&cd);
    if (cd.SampleDesc.Count != 1 || !(cd.BindFlags & D3D11_BIND_RENDER_TARGET)) return;
    StateGuard guard(g_ctx);
    TimerOpen();
    ID3D11RenderTargetView* none = nullptr; g_ctx->OMSetRenderTargets(1, &none, nullptr);
    ID3D11RenderTargetView* target = nullptr;
    D3D11_RENDER_TARGET_VIEW_DESC rd = {}; rd.Format = Typed(cd.Format); rd.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2D;
    if (FAILED(g_dev->CreateRenderTargetView(color, &rd, &target))) { LOG_ERROR("The final image cannot be modified."); g_failed = true; return; }
    if (Prepare(color, depth)) {
        const int st = 1 - g_statePing;
        {
            Scope t(T_Copy);
            CopyColor(color);
        }
        {
            Scope t(T_Sky);
            Run(P_Sky, (g_w + 7) / 8, (g_h + 7) / 8, {g_sky.rtv}, {g_depth.srv, g_color.srv});
            g_ctx->OMSetRenderTargets(1, &none, nullptr);
            g_ctx->GenerateMips(g_sky.srv);
            Run(P_State, 2, 1, {g_state[st].rtv}, {g_depth.srv, g_sky.srv, g_state[g_statePing].srv, g_gameShadow});
        }
        if (g_applied && g_cfg.fogOn && (g_solo == 0 || g_solo == 4)) {
            Scope t(T_Fog);
            Run(P_Fog, g_w, g_h, {target}, {g_depth.srv, g_sky.srv, g_state[st].srv}, g_alpha);
        }
        const int view = g_overrideView >= 0 ? g_overrideView : g_cfg.debugView;
        if (g_applied && g_cfg.raysOn && g_lightDone && g_gameShadow && (g_solo == 0 || g_solo == 6)) {
            Scope t(T_Rays);
            const UINT w = (g_w + 1) / 2, h = (g_h + 1) / 2; ID3D11ShaderResourceView* dist = g_dist[g_ping].srv;
            Run(P_Rays, w, h, {g_rays[0].rtv}, {dist, g_gameShadow});
            Run(P_RaysBlurX, w, h, {g_rays[1].rtv}, {dist, g_rays[0].srv});
            Run(P_RaysBlurY, w, h, {g_rays[0].rtv}, {dist, g_rays[1].srv});
            g_ctx->OMSetRenderTargets(1, &none, nullptr);
            g_ctx->GenerateMips(g_rays[0].srv);
            CopyColor(color);
            Run(P_RaysApply, g_w, g_h, {target}, {g_depth.srv, g_color.srv, dist, g_rays[0].srv});
        }
        if (g_applied && g_cfg.dofOn && view != 11 && g_dofFade > 0.01f && (g_solo == 0 || g_solo == 5)) {
            Scope t(T_Dof);
            g_ctx->OMSetRenderTargets(1, &none, nullptr);
            CopyColor(color);
            Run(P_Dof, g_w, g_h, {target}, {g_depth.srv, g_color.srv, g_state[st].srv});
        }
        if (view > 0 && view < 11 && g_lightDone) {
            g_ctx->OMSetRenderTargets(1, &none, nullptr);
            CopyColor(color);
            Run(P_Debug, g_w, g_h, {target}, {g_depth.srv, g_color.srv, g_lightView, g_dist[g_ping].srv, g_normal.srv, g_gameShadow,
                                              g_state[st].srv, g_sky.srv, g_histN[g_ping].srv});
        }
        // After fog and rays, so that they glow too. Before auto exposure, which must see the glow.
        if (BloomWanted() && g_cfg.bloomIntensity > 0 && (view == 0 || view == 13)) {
            Scope t(T_Bloom);
            g_ctx->OMSetRenderTargets(1, &none, nullptr);
            CopyColor(color);
            auto w = [](int i) { return std::max(g_w >> (i + 1), 1u); };
            auto h = [](int i) { return std::max(g_h >> (i + 1), 1u); };
            Run(P_BloomBright, w(0), h(0), {g_glow[0].rtv}, {g_color.srv});
            for (int i = 1; i < kGlows; ++i) Run(P_BloomDown, w(i), h(i), {g_glow[i].rtv}, {g_glow[i - 1].srv});
            for (int i = kGlows - 1; i--;) Run(P_BloomUp, w(i), h(i), {g_glow[i].rtv}, {g_glow[i + 1].srv}, g_add);
            Run(P_BloomApply, g_w, g_h, {target}, {g_color.srv, g_glow[0].srv});
        }
        // Last, on the finished scene: fog and rays are in it, the interface is not.
        if (g_applied && g_cfg.expoOn && g_expoOn && g_cfg.expoStrength > 0 && !g_expoFailed && shaders::ExposureReady() &&
            (g_solo == 0 || g_solo == 7) && (view == 0 || view == 12))
            ExposeSafely(color, target, view == 12);
        g_statePing = st;
        g_processed = true;
    }
    Rel(target);
}

void EndFrame() {
    if (!g_ctx) return;
    TimerClose();
    LARGE_INTEGER now, f; QueryPerformanceCounter(&now); QueryPerformanceFrequency(&f);
    if (g_last.QuadPart) g_dt = std::clamp((float)((double)(now.QuadPart - g_last.QuadPart) / f.QuadPart), 0.0005f, 0.25f);
    g_last = now; g_time += g_dt;
    ReadChecks();
    UpdatePause();
    UpdateCursor();
    shaders::Update();
    if (g_lightDone) { g_historyValid = true; g_ping = 1 - g_ping; } else g_historyValid = false;
    ++g_frame;
    g_captured = g_lightDone = g_processed = g_prepared = g_depthReady = g_depthGone = false;
    Rel(g_gameShadow); Rel(g_gameShadowSampler);
    g_shadowThisFrame = g_lightThisFrame = false;
}

void LogStats() {
    char line[512]; int n = 0; double total = 0;
    for (int i = 0; i < T_Count; ++i) {
        if (!g_num[i]) continue;
        const double ms = g_sum[i] / g_num[i]; total += ms;
        n += snprintf(line + n, sizeof line - n, "%s %.3f, ", kTimerNames[i], ms);
        g_sum[i] = 0; g_num[i] = 0;
    }
    if (n) LOG_INFO("GPU time in ms (%s): %stotal %.3f", g_cfg.preset.c_str(), line, total);
}
}  // namespace renderer
