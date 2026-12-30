// PK Graphics: ambient occlusion, bounced light, colored shadows, distance fog
// and depth of field for Portal Knights (DirectX 11).
//
// How it works: the game draws its scene into an off-screen image, composes it
// to the screen, then draws its interface. We follow its DirectX calls to find
//   1. the first transparent draw of the scene (occlusion, light, shadows go here)
//   2. the draw that composes the scene to the screen (fog, then blur, then auto exposure go here)
// The interface is drawn afterwards, so it is never touched.
// The camera and the sun come from the constants the game gives its terrain
// shader. Nothing in the game's memory or files is modified.
#include <windows.h>
#include <d3d11_1.h>
#include <dxgi1_2.h>
#include <atomic>
#include <cstdio>
#include <mutex>
#include <string>
#include <unordered_map>

#include "MinHook.h"
#include "PKMod.h"
#include "capture.h"
#include "config.h"
#include "logger.h"
#include "renderer.h"
#include "shaders.h"

#define PKG_VERSION "0.6.0"

namespace {
template <class T> void Rel(T*& p) { if (p) { p->Release(); p = nullptr; } }

using PresentFn  = HRESULT(STDMETHODCALLTYPE*)(IDXGISwapChain*, UINT, UINT);
using Present1Fn = HRESULT(STDMETHODCALLTYPE*)(IDXGISwapChain1*, UINT, UINT, const DXGI_PRESENT_PARAMETERS*);
using ResizeFn   = HRESULT(STDMETHODCALLTYPE*)(IDXGISwapChain*, UINT, UINT, UINT, DXGI_FORMAT, UINT);
using DrawFn     = void(STDMETHODCALLTYPE*)(ID3D11DeviceContext*, UINT, UINT);
using DrawIdxFn  = void(STDMETHODCALLTYPE*)(ID3D11DeviceContext*, UINT, UINT, INT);
using DrawInstFn = void(STDMETHODCALLTYPE*)(ID3D11DeviceContext*, UINT, UINT, UINT, UINT);
using DrawIdxInstFn = void(STDMETHODCALLTYPE*)(ID3D11DeviceContext*, UINT, UINT, UINT, INT, UINT);
using SetRtFn    = void(STDMETHODCALLTYPE*)(ID3D11DeviceContext*, UINT, ID3D11RenderTargetView* const*, ID3D11DepthStencilView*);
using SetCb1Fn   = void(STDMETHODCALLTYPE*)(ID3D11DeviceContext1*, UINT, UINT, ID3D11Buffer* const*, const UINT*, const UINT*);
using DropFn     = void(STDMETHODCALLTYPE*)(ID3D11DeviceContext1*, ID3D11View*);
using MakeVsFn   = HRESULT(STDMETHODCALLTYPE*)(ID3D11Device*, const void*, SIZE_T, ID3D11ClassLinkage*, ID3D11VertexShader**);
using MakePsFn   = HRESULT(STDMETHODCALLTYPE*)(ID3D11Device*, const void*, SIZE_T, ID3D11ClassLinkage*, ID3D11PixelShader**);

PresentFn g_present; Present1Fn g_present1; ResizeFn g_resize;
DrawFn g_draw; DrawIdxFn g_drawIdx; DrawInstFn g_drawInst; DrawIdxInstFn g_drawIdxInst; SetRtFn g_setRt; SetCb1Fn g_setVsCb1; DropFn g_drop;
MakeVsFn g_makeVs; MakePsFn g_makePs;

std::atomic<bool> g_enabled{false};
std::atomic<int>  g_inFlight{0};
thread_local bool t_inPresent = false, t_ours = false;

Config g_cfg; std::wstring g_gameDir;
bool g_userOn = true, g_keyWasDown = false, g_expoOn = true, g_expoKeyWasDown = false, g_bloomOn = true, g_bloomKeyWasDown = false;
DWORD g_lastPoll = 0, g_lastStats = 0, g_thread = 0;

ID3D11Device* g_dev = nullptr; ID3D11DeviceContext* g_ctx = nullptr;   // the game's, held while in use
IUnknown* g_backId = nullptr; UINT g_backW = 0, g_backH = 0;           // identity only, no reference kept
void* g_hookedVt = nullptr;

// ---- What we know about the current frame ----
struct Frame {
    ID3D11Texture2D* color = nullptr; ID3D11RenderTargetView* colorView = nullptr; ID3D11Texture2D* depth = nullptr;
    bool inScene = false, onBack = false, freshCb = false, lightDone = false, composed = false, bloomDone = false;
    void* smallImage = nullptr;   // last image of another size drawn after the scene, identity only
    int draws = 0, sceneDraws = 0;
    void Clear() { Rel(color); Rel(colorView); Rel(depth); *this = Frame{}; }
} g_f;

// ---- Trace of one frame, for development ----
FILE* g_trace = nullptr; bool g_traceNext = false; int g_line = 0;
std::mutex g_idMutex; std::unordered_map<void*, std::string> g_ids;

std::string IdOf(void* p) {
    std::lock_guard<std::mutex> l(g_idMutex);
    auto it = g_ids.find(p);
    if (it != g_ids.end()) return it->second;
    char b[32]; snprintf(b, sizeof b, "?%p", p); return b;
}
void Remember(void* p, const void* code, SIZE_T size) {
    if (size < 20) return;
    char b[33]; const BYTE* h = (const BYTE*)code + 4;
    for (int i = 0; i < 16; ++i) snprintf(b + i * 2, 3, "%02x", h[i]);
    std::lock_guard<std::mutex> l(g_idMutex); g_ids[p] = b;
}
std::string Describe(ID3D11View* v) {
    if (!v) return "-";
    ID3D11Resource* r = nullptr; v->GetResource(&r);
    ID3D11Texture2D* t = nullptr; char b[96] = "other";
    if (r && SUCCEEDED(r->QueryInterface(__uuidof(ID3D11Texture2D), (void**)&t))) {
        D3D11_TEXTURE2D_DESC d; t->GetDesc(&d);
        snprintf(b, sizeof b, "%ux%u f%d x%u b%x @%p", d.Width, d.Height, (int)d.Format, d.SampleDesc.Count, d.BindFlags, (void*)t);
        t->Release();
    }
    Rel(r); return b;
}
void TraceDraw(const char* kind, UINT n) {
    ID3D11VertexShader* vs = nullptr; ID3D11PixelShader* ps = nullptr;
    g_ctx->VSGetShader(&vs, nullptr, nullptr); g_ctx->PSGetShader(&ps, nullptr, nullptr);
    ID3D11BlendState* bs = nullptr; FLOAT f[4]; UINT m; g_ctx->OMGetBlendState(&bs, f, &m);
    ID3D11DepthStencilState* ds = nullptr; UINT ref; g_ctx->OMGetDepthStencilState(&ds, &ref);
    D3D11_BLEND_DESC bd = {}; if (bs) bs->GetDesc(&bd);
    D3D11_DEPTH_STENCIL_DESC dd = {}; if (ds) ds->GetDesc(&dd);
    ID3D11ShaderResourceView* sv[4] = {}; g_ctx->PSGetShaderResources(0, 4, sv);
    ID3D11DeviceContext1* c1 = nullptr; UINT cn[4] = {};
    if (SUCCEEDED(g_ctx->QueryInterface(__uuidof(ID3D11DeviceContext1), (void**)&c1))) {
        ID3D11Buffer* b[4] = {}; UINT first[4]; c1->VSGetConstantBuffers1(0, 4, b, first, cn);
        for (auto& x : b) Rel(x);
        c1->Release();
    }
    const auto& r = bd.RenderTarget[0];
    fprintf(g_trace, "%5d %s n=%u vs=%s ps=%s blend=%d(%d,%d) mask=%x z=%d/%d/%d cb=%u,%u,%u,%u", ++g_line, kind, n, IdOf(vs).c_str(), IdOf(ps).c_str(),
            bs ? r.BlendEnable : 0, r.SrcBlend, r.DestBlend, bs ? r.RenderTargetWriteMask : 15, ds ? dd.DepthEnable : 1, ds ? dd.DepthWriteMask : 1,
            ds ? dd.DepthFunc : 2, cn[0], cn[1], cn[2], cn[3]);
    for (int i = 0; i < 4; ++i) if (sv[i]) fprintf(g_trace, " t%d=[%s]", i, Describe(sv[i]).c_str());
    fputc('\n', g_trace);
    for (auto& s : sv) Rel(s);
    Rel(vs); Rel(ps); Rel(bs); Rel(ds);
}
void TraceNote(const char* text) { if (g_trace) fprintf(g_trace, "      === %s\n", text); }

// ---- Safety net: an error turns the effects off, the game goes on ----
void TurnOff(const char* why, unsigned long code) {
    g_enabled = false;
    LOG_ERROR("%s (0x%08lX). Effects are off until the next start.", why, code);
}
int Filter(DWORD code) { return code == EXCEPTION_STACK_OVERFLOW ? EXCEPTION_CONTINUE_SEARCH : EXCEPTION_EXECUTE_HANDLER; }
template <class F> void Guarded(F&& f) {
    t_ours = true;
    __try { f(); } __except (Filter(GetExceptionCode())) { TurnOff("Internal error", GetExceptionCode()); }
    t_ours = false;
}

bool Mine(ID3D11DeviceContext* c) { return !t_ours && c == g_ctx && g_enabled && GetCurrentThreadId() == g_thread; }
bool EffectsOn() { return g_cfg.enabled && g_userOn; }

IUnknown* Identity(IUnknown* p) {
    IUnknown* u = nullptr;
    if (p && SUCCEEDED(p->QueryInterface(__uuidof(IUnknown), (void**)&u))) u->Release();
    return u;
}

// ---- Frame tracking ----
void DoLight() {
    if (g_f.lightDone) return;
    g_f.lightDone = true;
    TraceNote("occlusion, light and shadows inserted here");
    if (EffectsOn()) renderer::AfterOpaque({g_f.color, g_f.colorView, g_f.depth});
}

void OnSetTargets(UINT n, ID3D11RenderTargetView* const* views, ID3D11DepthStencilView* dsv) {
    ID3D11RenderTargetView* rt = n && views ? views[0] : nullptr;
    ID3D11Texture2D *ct = nullptr, *dt = nullptr; ID3D11Resource* r = nullptr;
    D3D11_TEXTURE2D_DESC cd = {}, dd = {};
    if (rt) { rt->GetResource(&r); if (r) r->QueryInterface(__uuidof(ID3D11Texture2D), (void**)&ct); Rel(r); }
    if (dsv) { dsv->GetResource(&r); if (r) r->QueryInterface(__uuidof(ID3D11Texture2D), (void**)&dt); Rel(r); }
    if (ct) ct->GetDesc(&cd);
    if (dt) dt->GetDesc(&dd);

    const bool same = g_f.color && ct == g_f.color && dt == g_f.depth;
    // Moving on to another target without having met a transparent draw: last chance.
    // No target at all means nothing: with some settings the game takes its targets off and puts
    // them back many times in the middle of the scene, and half of it would be missing here.
    if (g_f.color && !same && (ct || dt) && renderer::TerrainCaptured()) DoLight();
    g_f.inScene = false;
    g_f.onBack = ct && g_backId && Identity(ct) == g_backId;
    if (same) g_f.inScene = true;
    else if (ct && dt && !g_f.onBack && cd.Width == g_backW && cd.Height == g_backH && dd.Width == cd.Width && dd.Height == cd.Height &&
             !renderer::TerrainCaptured()) {
        g_f.color = (Rel(g_f.color), ct); ct->AddRef();
        g_f.colorView = (Rel(g_f.colorView), rt); rt->AddRef();
        g_f.depth = (Rel(g_f.depth), dt); dt->AddRef();
        g_f.inScene = true;
    }
    if (ct && !dt && (cd.Width != g_backW || cd.Height != g_backH)) g_f.smallImage = ct;
    g_f.freshCb = false;
    if (g_trace) fprintf(g_trace, "      --- targets [%s] depth [%s]%s%s\n", Describe(rt).c_str(), Describe(dsv).c_str(),
                         g_f.inScene ? " SCENE" : "", g_f.onBack ? " SCREEN" : "");
    Rel(ct); Rel(dt);
}

// The game makes its bloom in a chain of small images, then adds the largest to the whole scene in one draw.
// Anything that does not look exactly like that draw is left alone.
void FindGameBloom() {
    ID3D11RenderTargetView* rt = nullptr; ID3D11DepthStencilView* ds = nullptr; ID3D11ShaderResourceView* sv = nullptr;
    g_ctx->PSGetShaderResources(1, 1, &sv);
    ID3D11Resource* r = nullptr; ID3D11Texture2D *bloom = nullptr, *to = nullptr;
    if (sv) { sv->GetResource(&r); if (r) r->QueryInterface(__uuidof(ID3D11Texture2D), (void**)&bloom); Rel(r); }
    if (bloom && bloom == g_f.smallImage) {
        g_ctx->OMGetRenderTargets(1, &rt, &ds);
        if (rt && !ds) { rt->GetResource(&r); if (r) r->QueryInterface(__uuidof(ID3D11Texture2D), (void**)&to); Rel(r); }
        ID3D11BlendState* bs = nullptr; FLOAT f[4]; UINT m; g_ctx->OMGetBlendState(&bs, f, &m);
        if (to && bs) {
            D3D11_TEXTURE2D_DESC d, b; to->GetDesc(&d); bloom->GetDesc(&b);
            D3D11_BLEND_DESC bd; bs->GetDesc(&bd); const auto& x = bd.RenderTarget[0];
            if (d.Width == g_backW && d.Height == g_backH && d.SampleDesc.Count == 1 && b.SampleDesc.Count == 1 && (b.BindFlags & D3D11_BIND_RENDER_TARGET) &&
                x.BlendEnable && x.SrcBlend == D3D11_BLEND_ONE && x.DestBlend == D3D11_BLEND_ONE && x.BlendOp == D3D11_BLEND_OP_ADD) {
                g_f.bloomDone = true;
                TraceNote("the game adds its bloom");
                if (EffectsOn()) renderer::LowerGameBloom(bloom);
            }
        }
        Rel(bs); Rel(to); Rel(rt); Rel(ds);
    }
    Rel(bloom); Rel(sv);
}

void OnDraw() {
    ++g_f.draws;
    if (g_f.inScene) {
        ++g_f.sceneDraws;
        if (g_f.freshCb && renderer::WantsTerrain()) {
            ID3D11DeviceContext1* c1 = nullptr;
            if (SUCCEEDED(g_ctx->QueryInterface(__uuidof(ID3D11DeviceContext1), (void**)&c1))) {
                const bool had = renderer::TerrainCaptured();
                renderer::CaptureTerrain(c1); c1->Release();
                if (!had && renderer::TerrainCaptured()) TraceNote("terrain constants captured");
            }
        }
        g_f.freshCb = false;
        if (!g_f.lightDone && renderer::TerrainCaptured()) {
            ID3D11BlendState* bs = nullptr; FLOAT f[4]; UINT m; g_ctx->OMGetBlendState(&bs, f, &m);
            bool blended = false;
            if (bs) { D3D11_BLEND_DESC d; bs->GetDesc(&d); blended = d.RenderTarget[0].BlendEnable != 0; bs->Release(); }
            if (blended) {
                ID3D11DepthStencilState* ds = nullptr; UINT ref; g_ctx->OMGetDepthStencilState(&ds, &ref);
                bool writes = true;
                if (ds) { D3D11_DEPTH_STENCIL_DESC d; ds->GetDesc(&d); writes = d.DepthEnable && d.DepthWriteMask != D3D11_DEPTH_WRITE_MASK_ZERO; ds->Release(); }
                if (!writes) DoLight();
            }
        }
    } else if (g_f.onBack && !g_f.composed && g_f.depth && renderer::TerrainCaptured()) {
        // The composition reads the finished scene from texture slot 0.
        ID3D11ShaderResourceView* sv = nullptr; g_ctx->PSGetShaderResources(0, 1, &sv);
        if (sv) {
            ID3D11Resource* r = nullptr; sv->GetResource(&r);
            ID3D11Texture2D* t = nullptr;
            if (r) r->QueryInterface(__uuidof(ID3D11Texture2D), (void**)&t);
            if (t) {
                D3D11_TEXTURE2D_DESC d; t->GetDesc(&d);
                if (d.Width == g_backW && d.Height == g_backH && (d.BindFlags & D3D11_BIND_RENDER_TARGET)) {
                    g_f.composed = true;
                    TraceNote("fog and blur inserted here");
                    if (EffectsOn()) renderer::BeforeComposite(t, g_f.depth);
                }
                t->Release();
            }
            Rel(r); sv->Release();
        }
    } else if (g_f.smallImage && !g_f.onBack && !g_f.bloomDone && !g_f.composed && renderer::TerrainCaptured()) FindGameBloom();
}

struct Count { Count() { ++g_inFlight; } ~Count() { --g_inFlight; } };

void STDMETHODCALLTYPE HookDraw(ID3D11DeviceContext* c, UINT n, UINT s) {
    Count k; if (Mine(c)) Guarded([&] { OnDraw(); if (g_trace) TraceDraw("Draw", n); });
    g_draw(c, n, s);
}
void STDMETHODCALLTYPE HookDrawIdx(ID3D11DeviceContext* c, UINT n, UINT s, INT b) {
    Count k; if (Mine(c)) Guarded([&] { OnDraw(); if (g_trace) TraceDraw("DrawIndexed", n); });
    g_drawIdx(c, n, s, b);
}
void STDMETHODCALLTYPE HookDrawInst(ID3D11DeviceContext* c, UINT n, UINT i, UINT s, UINT si) {
    Count k; if (Mine(c)) Guarded([&] { OnDraw(); if (g_trace) TraceDraw("DrawInstanced", n); });
    g_drawInst(c, n, i, s, si);
}
void STDMETHODCALLTYPE HookDrawIdxInst(ID3D11DeviceContext* c, UINT n, UINT i, UINT s, INT b, UINT si) {
    Count k; if (Mine(c)) Guarded([&] { OnDraw(); if (g_trace) TraceDraw("DrawIndexedInstanced", n); });
    g_drawIdxInst(c, n, i, s, b, si);
}
void STDMETHODCALLTYPE HookSetRt(ID3D11DeviceContext* c, UINT n, ID3D11RenderTargetView* const* v, ID3D11DepthStencilView* d) {
    Count k; if (Mine(c)) Guarded([&] { OnSetTargets(n, v, d); });
    g_setRt(c, n, v, d);
}
// At the end of its scene the game drops the depth: reading it later gives holes and pieces of old images.
void STDMETHODCALLTYPE HookDrop(ID3D11DeviceContext1* c, ID3D11View* v) {
    Count k;
    if (v && !t_ours && g_f.depth && g_enabled && GetCurrentThreadId() == g_thread) Guarded([&] {
        ID3D11Resource* r = nullptr; v->GetResource(&r);
        if (r && Identity(r) == Identity(g_f.depth)) {
            TraceNote("the game drops the scene depth");
            if (renderer::TerrainCaptured()) DoLight();
            if (EffectsOn() && renderer::TerrainCaptured()) renderer::KeepDepth(g_f.color, g_f.depth);
        }
        Rel(r);
    });
    g_drop(c, v);
}
// Only the terrain and its far version put 512 bytes in vertex slot 1.
void STDMETHODCALLTYPE HookSetVsCb1(ID3D11DeviceContext1* c, UINT slot, UINT n, ID3D11Buffer* const* b, const UINT* first, const UINT* num) {
    Count k; g_setVsCb1(c, slot, n, b, first, num);
    if (t_ours || !g_f.inScene || !num || GetCurrentThreadId() != g_thread) return;
    if (slot <= 1 && slot + n > 1 && b && b[1 - slot]) g_f.freshCb = num[1 - slot] == 32;
}

HRESULT STDMETHODCALLTYPE HookMakeVs(ID3D11Device* d, const void* code, SIZE_T size, ID3D11ClassLinkage* l, ID3D11VertexShader** out) {
    const HRESULT hr = g_makeVs(d, code, size, l, out);
    if (SUCCEEDED(hr) && out && *out) Remember(*out, code, size);
    return hr;
}
HRESULT STDMETHODCALLTYPE HookMakePs(ID3D11Device* d, const void* code, SIZE_T size, ID3D11ClassLinkage* l, ID3D11PixelShader** out) {
    const HRESULT hr = g_makePs(d, code, size, l, out);
    if (SUCCEEDED(hr) && out && *out) Remember(*out, code, size);
    return hr;
}

bool Hook(const char* name, void* target, void* detour, void** original) {
    MH_STATUS st = MH_CreateHook(target, detour, original);
    if (st == MH_OK) st = MH_EnableHook(target);
    if (st != MH_OK) LOG_ERROR("Hook on %s failed: %s.", name, MH_StatusToString(st));
    return st == MH_OK;
}

// Hooks the drawing functions of the game's own context, once it is known.
bool HookContext() {
    void** vt = *(void***)g_ctx;
    if (g_hookedVt) return true;
    ID3D11DeviceContext1* c1 = nullptr;
    if (FAILED(g_ctx->QueryInterface(__uuidof(ID3D11DeviceContext1), (void**)&c1))) return false;
    void** vt1 = *(void***)c1; c1->Release();
    const bool ok = Hook("DrawIndexed", vt[12], (void*)&HookDrawIdx, (void**)&g_drawIdx) && Hook("Draw", vt[13], (void*)&HookDraw, (void**)&g_draw) &&
                    Hook("DrawIndexedInstanced", vt[20], (void*)&HookDrawIdxInst, (void**)&g_drawIdxInst) &&
                    Hook("DrawInstanced", vt[21], (void*)&HookDrawInst, (void**)&g_drawInst) &&
                    Hook("OMSetRenderTargets", vt[33], (void*)&HookSetRt, (void**)&g_setRt) &&
                    Hook("DiscardView", vt1[118], (void*)&HookDrop, (void**)&g_drop) &&
                    Hook("VSSetConstantBuffers1", vt1[119], (void*)&HookSetVsCb1, (void**)&g_setVsCb1);
    if (ok) g_hookedVt = vt;
    return ok;
}

// ---- Once per frame ----
void Poll() {
    const DWORD now = GetTickCount();
    auto pressed = [](int key, bool& was) {
        if (!key) return false;
        DWORD pid = 0; GetWindowThreadProcessId(GetForegroundWindow(), &pid);
        const bool down = pid == GetCurrentProcessId() && (GetAsyncKeyState(key) & 0x8000), now = down && !was;
        was = down; return now;
    };
    if (pressed(g_cfg.toggleKey, g_keyWasDown)) { g_userOn = !g_userOn; LOG_INFO("Effects %s.", g_userOn ? "on" : "off"); }
    if (pressed(g_cfg.expoKey, g_expoKeyWasDown)) { g_expoOn = !g_expoOn; renderer::SetExposureOn(g_expoOn); LOG_INFO("Auto exposure %s.", g_expoOn ? "on" : "off"); }
    if (pressed(g_cfg.bloomKey, g_bloomKeyWasDown)) { g_bloomOn = !g_bloomOn; renderer::SetBloomOn(g_bloomOn); LOG_INFO("Bloom: %s.", g_bloomOn ? "PK Graphics" : "the game's"); }
    if (now - g_lastPoll > 500) {
        g_lastPoll = now;
        if (config::Poll(g_cfg)) { renderer::SetConfig(g_cfg); LOG_INFO("Settings loaded, preset %s.", g_cfg.preset.c_str()); }
        const std::string cmd = config::PollCommand();
        if (cmd == "capture") capture::Start(g_cfg.captureDir);
        else if (cmd == "trace") g_traceNext = true;
        else if (!cmd.empty()) LOG_WARN("Unknown command: %s", cmd.c_str());
    }
    if (g_cfg.logTimings && now - g_lastStats > 20000) { g_lastStats = now; renderer::LogStats(); }
}

void Release() {
    g_f.Clear(); renderer::Shutdown(); Rel(g_ctx); Rel(g_dev); g_backId = nullptr;
}

void OnPresent(IDXGISwapChain* sc) {
    ID3D11Device* dev = nullptr;
    if (FAILED(sc->GetDevice(__uuidof(ID3D11Device), (void**)&dev))) return;
    if (dev != g_dev) {
        Release();
        g_dev = dev; dev->AddRef(); dev->GetImmediateContext(&g_ctx);
        g_thread = GetCurrentThreadId();
        config::Poll(g_cfg); renderer::SetConfig(g_cfg);
        if (!renderer::Init(g_dev, g_ctx) || !HookContext()) { dev->Release(); TurnOff("Start-up failed", 0); return; }
    }
    dev->Release();
    g_thread = GetCurrentThreadId();

    ID3D11Texture2D* bb = nullptr;
    if (SUCCEEDED(sc->GetBuffer(0, __uuidof(ID3D11Texture2D), (void**)&bb))) {
        D3D11_TEXTURE2D_DESC d; bb->GetDesc(&d);
        if (d.Width != g_backW || d.Height != g_backH) LOG_INFO("Screen: %ux%u, format %d.", d.Width, d.Height, (int)d.Format);
        g_backW = d.Width; g_backH = d.Height; g_backId = Identity(bb);
        capture::OnPresent(g_dev, g_ctx, bb);
        bb->Release();
    }
    if (g_trace) {
        fprintf(g_trace, "      === end of frame, %d draws, %d in the scene\n", g_f.draws, g_f.sceneDraws);
        fclose(g_trace); g_trace = nullptr; LOG_INFO("Frame trace written.");
    }
    g_f.Clear();
    renderer::EndFrame();
    if (renderer::Failed()) { TurnOff("Rendering failed", 0); return; }
    Poll();
    if (g_traceNext) {
        g_traceNext = false; g_line = 0;
        _wfopen_s(&g_trace, (g_gameDir + L"\\mods\\logs\\pk-graphics-trace.txt").c_str(), L"w");
    }
}

HRESULT STDMETHODCALLTYPE HookPresent(IDXGISwapChain* sc, UINT sync, UINT flags) {
    Count k; const bool outer = !t_inPresent; t_inPresent = true;
    if (outer && g_enabled && !(flags & DXGI_PRESENT_TEST)) Guarded([&] { OnPresent(sc); });
    const HRESULT hr = g_present(sc, sync, flags);
    if (outer) t_inPresent = false;
    return hr;
}
HRESULT STDMETHODCALLTYPE HookPresent1(IDXGISwapChain1* sc, UINT sync, UINT flags, const DXGI_PRESENT_PARAMETERS* p) {
    Count k; const bool outer = !t_inPresent; t_inPresent = true;
    if (outer && g_enabled && !(flags & DXGI_PRESENT_TEST)) Guarded([&] { OnPresent(sc); });
    const HRESULT hr = g_present1(sc, sync, flags, p);
    if (outer) t_inPresent = false;
    return hr;
}
HRESULT STDMETHODCALLTYPE HookResize(IDXGISwapChain* sc, UINT n, UINT w, UINT h, DXGI_FORMAT f, UINT flags) {
    Count k;
    Guarded([&] { g_f.Clear(); });   // never hold a reference that would block a resize
    g_backId = nullptr;
    return g_resize(sc, n, w, h, f, flags);
}

// A tiny hidden swap chain gives the addresses of the functions to follow.
bool FindTargets(void** out /* present, resize, present1, makeVs, makePs */) {
    WNDCLASSEXW wc = {sizeof(wc)};
    wc.lpfnWndProc = DefWindowProcW; wc.hInstance = GetModuleHandleW(nullptr); wc.lpszClassName = L"PkGraphicsDummyWindow";
    RegisterClassExW(&wc);
    HWND hwnd = CreateWindowExW(0, wc.lpszClassName, L"", WS_OVERLAPPEDWINDOW, 0, 0, 64, 64, nullptr, nullptr, wc.hInstance, nullptr);
    DXGI_SWAP_CHAIN_DESC sd = {};
    sd.BufferCount = 1; sd.BufferDesc.Width = sd.BufferDesc.Height = 64; sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT; sd.OutputWindow = hwnd; sd.SampleDesc.Count = 1; sd.Windowed = TRUE;
    IDXGISwapChain* sc = nullptr; ID3D11Device* dev = nullptr; HRESULT hr = E_FAIL;
    for (D3D_DRIVER_TYPE t : {D3D_DRIVER_TYPE_HARDWARE, D3D_DRIVER_TYPE_WARP}) {
        hr = D3D11CreateDeviceAndSwapChain(nullptr, t, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, &sd, &sc, &dev, nullptr, nullptr);
        if (SUCCEEDED(hr)) break;
    }
    if (SUCCEEDED(hr)) {
        void** vt = *(void***)sc; out[0] = vt[8]; out[1] = vt[13];
        IDXGISwapChain1* s1 = nullptr;
        if (SUCCEEDED(sc->QueryInterface(__uuidof(IDXGISwapChain1), (void**)&s1))) { out[2] = (*(void***)s1)[22]; s1->Release(); }
        void** dv = *(void***)dev; out[3] = dv[12]; out[4] = dv[15];
    } else LOG_ERROR("Temporary swap chain failed: 0x%08lX.", (unsigned long)hr);
    Rel(sc); Rel(dev);
    if (hwnd) DestroyWindow(hwnd);
    UnregisterClassW(wc.lpszClassName, wc.hInstance);
    return out[0] && out[1];
}
}  // namespace

PK_MOD_EXPORT void PK_GetModInfo(PKModInfo* info) {
    if (!info) return;
    info->name = "PK Graphics"; info->version = PKG_VERSION; info->author = "Raevv";
    info->description = "Ambient occlusion, bounced light, colored shadows, distance fog, depth of field, bloom and auto exposure.";
}

PK_MOD_EXPORT bool PK_ModInit() {
    Logger::Initialize(false, "pk-graphics.log");
    LOG_INFO("PK Graphics " PKG_VERSION " starting.");
    wchar_t exe[MAX_PATH] = {}; GetModuleFileNameW(nullptr, exe, MAX_PATH);
    g_gameDir = exe; g_gameDir.resize(g_gameDir.find_last_of(L"\\/"));
    HMODULE self = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCWSTR)&PK_ModInit, &self);
    config::Init(g_gameDir); config::Poll(g_cfg);
    shaders::Init(g_gameDir + L"\\mods\\config\\pk-graphics", self);
    if (GetModuleHandleW(L"dxgi.dll")) {
        // ReShade exports this function, whatever name its DLL has.
        if (GetProcAddress(GetModuleHandleW(L"dxgi.dll"), "ReShadeRegisterAddon"))
            LOG_WARN("ReShade is loaded. Turn off its occlusion, fog and blur, or they will add up with these.");
    }
    void* t[5] = {};
    if (!FindTargets(t)) return false;
    MH_STATUS st = MH_Initialize();
    if (st != MH_OK) { LOG_ERROR("MinHook failed: %s.", MH_StatusToString(st)); return false; }
    bool ok = Hook("ResizeBuffers", t[1], (void*)&HookResize, (void**)&g_resize) && Hook("Present", t[0], (void*)&HookPresent, (void**)&g_present);
    if (ok && t[2] && t[2] != t[0]) Hook("Present1", t[2], (void*)&HookPresent1, (void**)&g_present1);
    wchar_t names[8] = {};
    GetPrivateProfileStringW(L"Debug", L"NameShaders", L"0", names, 8, (g_gameDir + L"\\mods\\config\\pk-graphics.ini").c_str());
    if (ok && names[0] == L'1') { Hook("CreateVertexShader", t[3], (void*)&HookMakeVs, (void**)&g_makeVs); Hook("CreatePixelShader", t[4], (void*)&HookMakePs, (void**)&g_makePs); }
    if (!ok) { MH_DisableHook(MH_ALL_HOOKS); LOG_ERROR("PK Graphics is not active. The game goes on without it."); return false; }
    g_enabled = true;
    LOG_INFO("Hooks ready, waiting for the first image.");
    return true;
}

PK_MOD_EXPORT void PK_ModShutdown() {
    g_enabled = false;
    MH_DisableHook(MH_ALL_HOOKS);
    for (int i = 0; i < 100 && g_inFlight > 0; ++i) Sleep(5);
    if (g_inFlight == 0) {
        MH_Uninitialize();
        capture::Finish();
        renderer::LogStats();
        Release();
    }
    LOG_INFO("PK Graphics stopped.");
    Logger::Shutdown();
}
