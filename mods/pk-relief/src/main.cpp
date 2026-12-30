// PK Relief: relief (parallax occlusion mapping) on the blocks of Portal Knights (DirectX 11).
//
// The game asks DirectX to use one of its terrain shaders: we put a modified copy in its place, made by inserting
// our code into the game's own (patcher.cpp, shaders/relief.hlsl). Nothing in the game's files or memory is changed.
// If anything fails, the game's shader is used and the reason is in mods\logs\pk_relief.log.
#include <windows.h>
#include <d3d11_1.h>
#include <dxgi1_2.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <string>

#include "MinHook.h"
#include "PKMod.h"
#include "effect.h"
#include "imgui.h"
#include "imgui_impl_dx11.h"
#include "logger.h"

#define PKR_VERSION "0.6.0"

namespace {
template <class T> void Rel(T*& p) { if (p) { p->Release(); p = nullptr; } }

using PresentFn  = HRESULT(STDMETHODCALLTYPE*)(IDXGISwapChain*, UINT, UINT);
using Present1Fn = HRESULT(STDMETHODCALLTYPE*)(IDXGISwapChain1*, UINT, UINT, const DXGI_PRESENT_PARAMETERS*);
using MakePsFn   = HRESULT(STDMETHODCALLTYPE*)(ID3D11Device*, const void*, SIZE_T, ID3D11ClassLinkage*, ID3D11PixelShader**);
using SetPsFn    = void(STDMETHODCALLTYPE*)(ID3D11DeviceContext*, ID3D11PixelShader*, ID3D11ClassInstance* const*, UINT);
using DrawFn     = void(STDMETHODCALLTYPE*)(ID3D11DeviceContext*, UINT, UINT);
using DrawIdxFn  = void(STDMETHODCALLTYPE*)(ID3D11DeviceContext*, UINT, UINT, INT);
using DrawInstFn = void(STDMETHODCALLTYPE*)(ID3D11DeviceContext*, UINT, UINT, UINT, UINT);
using DrawIdxInstFn = void(STDMETHODCALLTYPE*)(ID3D11DeviceContext*, UINT, UINT, UINT, INT, UINT);
PresentFn g_present; Present1Fn g_present1; MakePsFn g_makePs;
// DirectX has several versions of each function of the context and puts one or the other in its table while it runs. Following only
// the one seen at the start can miss nearly all the draws, so every version gets its own hook: hence the number V everywhere.
constexpr int kVersions = 6;
SetPsFn g_setPs[kVersions]; DrawFn g_draw[kVersions]; DrawIdxFn g_drawIdx[kVersions]; DrawInstFn g_drawInst[kVersions]; DrawIdxInstFn g_drawIdxInst[kVersions];

std::atomic<bool> g_enabled{false};
std::atomic<int>  g_inFlight{0};
thread_local bool t_inPresent = false, t_ours = false;
thread_local int t_drawing = 0;
DWORD g_thread = 0;
ID3D11Device* g_dev = nullptr; ID3D11DeviceContext* g_ctx = nullptr;
bool g_hooked = false;

struct Count { Count() { ++g_inFlight; } ~Count() { --g_inFlight; } };

// ---- Safety net: an error brings the game's shaders back, the game goes on ----
void TurnOff(const char* why, unsigned long code) {
    g_enabled = false;
    LOG_ERROR("%s (0x%08lX). The game's own shaders are used until the next start.", why, code);
}
int Filter(DWORD code) { return code == EXCEPTION_STACK_OVERFLOW ? EXCEPTION_CONTINUE_SEARCH : EXCEPTION_EXECUTE_HANDLER; }
template <class F> void Guarded(F&& f) {
    const bool before = t_ours; t_ours = true;
    __try { f(); } __except (Filter(GetExceptionCode())) { TurnOff("Internal error", GetExceptionCode()); }
    t_ours = before;
}
bool Mine(ID3D11DeviceContext* c) { return !t_ours && c == g_ctx && g_enabled && GetCurrentThreadId() == g_thread; }

// ---- Settings ----
std::wstring g_ini, g_folder;
Settings g_set; ULONGLONG g_iniStamp = 0; DWORD g_lastIni = 0;

ULONGLONG IniStamp() {
    WIN32_FILE_ATTRIBUTE_DATA a = {};
    if (!GetFileAttributesExW(g_ini.c_str(), GetFileExInfoStandard, &a)) return 0;
    return (ULONGLONG)a.ftLastWriteTime.dwHighDateTime << 32 | a.ftLastWriteTime.dwLowDateTime;
}
float Number(const wchar_t* key, float usual, float lo, float hi) {
    wchar_t b[32] = {}; GetPrivateProfileStringW(L"Relief", key, L"", b, 32, g_ini.c_str());
    wchar_t* end = b; const float v = wcstof(b, &end);
    return end == b || v != v ? usual : std::clamp(v, lo, hi);
}
void WriteIfNew() {
    if (GetFileAttributesW(g_ini.c_str()) != INVALID_FILE_ATTRIBUTES) return;
    static const char text[] =
        "; PK Relief: relief on the blocks. Saved changes apply while the game is running.\r\n"
        "; Keys, only while the text is shown: numeric keypad with Num Lock, or Ctrl + a digit of the top row.\r\n"
        ";   . show or hide the text (or Ctrl+7)       1 relief on/off      4 height view     5 blocks with relief in red\r\n"
        ";   + / - depth of the block in the middle of the screen (or Ctrl+9 / Ctrl+8)       3 its usual depth again\r\n"
        ";   0 measure the GPU cost (3 seconds)\r\n"
        "\r\n[Relief]\r\n"
        "On=1\r\n; Multiplies the depth of every block\r\nStrength=1.0\r\n"
        "; Distance from the camera where the relief is gone, in blocks. It starts to fade a little after half of it\r\nDistance=44\r\n"
        "; Low, Medium or High: search steps\r\nQuality=Medium\r\n"
        "; Text and keys for the settings\r\nText=0\r\n"
        "\r\n; Your own depths, in blocks. Written by the + and - keys. Remove a line to get the usual depth back.\r\n[Depth]\r\n";
    HANDLE f = CreateFileW(g_ini.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE) return;
    DWORD n; WriteFile(f, text, sizeof text - 1, &n, nullptr); CloseHandle(f);
}
void ReadIni() {
    const ULONGLONG t = IniStamp();
    if (t == g_iniStamp) return;
    g_iniStamp = t;
    const Settings d;
    const bool textBefore = g_set.text;
    g_set.on = Number(L"On", 1, 0, 1) != 0; g_set.text = Number(L"Text", 0, 0, 1) != 0;
    if (textBefore && !g_set.text) g_set.view = 0;           // never stay in a test view without the keys to leave it
    g_set.strength = Number(L"Strength", d.strength, 0, 3);
    g_set.fadeEnd = Number(L"Distance", d.fadeEnd, 4, 200); g_set.fadeStart = g_set.fadeEnd * 0.55f;
    wchar_t q[16] = {}; GetPrivateProfileStringW(L"Relief", L"Quality", L"Medium", q, 16, g_ini.c_str());
    const wchar_t c = q[0] | 32;                             // small letter
    g_set.minLayers = c == L'l' ? 6.0f : c == L'h' ? 12.0f : 8.0f; g_set.maxLayers = c == L'l' ? 24.0f : c == L'h' ? 80.0f : 48.0f; g_set.refine = c == L'l' ? 4.0f : c == L'h' ? 6.0f : 5.0f;
    effect::Set(g_set); effect::ReadDepths();
}
void Save(const wchar_t* key, const wchar_t* value) { WritePrivateProfileStringW(L"Relief", key, value, g_ini.c_str()); g_iniStamp = IniStamp(); }

// ---- Keys ----
enum Key { K_ON, K_USUAL, K_HEIGHT, K_RED, K_MORE, K_LESS, K_MEASURE, K_TEXT, K_COUNT };
const struct { int pad, digit; } kKeys[K_COUNT] = {
    {VK_NUMPAD1, '1'}, {VK_NUMPAD3, '3'}, {VK_NUMPAD4, '4'}, {VK_NUMPAD5, '5'}, {VK_ADD, '9'}, {VK_SUBTRACT, '8'}, {VK_NUMPAD0, '0'}, {VK_DECIMAL, '7'}};

void Press(int k) {
    if (!g_set.text && k != K_TEXT) return;                  // no hidden key: the text explains them
    switch (k) {
        case K_ON: g_set.on = !g_set.on; Save(L"On", g_set.on ? L"1" : L"0"); LOG_INFO("Relief %s.", g_set.on ? "on" : "off"); break;
        case K_USUAL: effect::ChangeAimed(0); g_iniStamp = IniStamp(); break;
        case K_MORE: case K_LESS: effect::ChangeAimed(k == K_MORE ? 1 : -1); g_iniStamp = IniStamp(); break;
        case K_HEIGHT: g_set.view = g_set.view == 1 ? 0 : 1; break;
        case K_RED: g_set.view = g_set.view == 2 ? 0 : 2; break;
        case K_MEASURE: effect::Measure(); break;
        case K_TEXT: g_set.text = !g_set.text; if (!g_set.text) g_set.view = 0; Save(L"Text", g_set.text ? L"1" : L"0"); break;
    }
    effect::Set(g_set);
}
void PollKeys() {
    static bool down[K_COUNT] = {}; static DWORD repeat = 0;
    DWORD pid = 0; GetWindowThreadProcessId(GetForegroundWindow(), &pid);
    const bool front = pid == GetCurrentProcessId();
    const bool ctrl = (GetAsyncKeyState(VK_CONTROL) & 0x8000) && !(GetAsyncKeyState(VK_MENU) & 0x8000);
    for (int k = 0; k < K_COUNT; ++k) {
        const bool now = front && ((GetAsyncKeyState(kKeys[k].pad) & 0x8000) || (ctrl && (GetAsyncKeyState(kKeys[k].digit) & 0x8000)));
        if (now && !down[k]) { repeat = GetTickCount() + 400; Press(k); }
        else if (now && (k == K_MORE || k == K_LESS) && (int)(GetTickCount() - repeat) > 0) { repeat = GetTickCount() + 120; Press(k); }
        down[k] = now;
    }
}

// ---- Text on the screen ----
bool StartText() {
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = io.LogFilename = nullptr;
    io.ConfigFlags |= ImGuiConfigFlags_NoMouse | ImGuiConfigFlags_NoKeyboard | ImGuiConfigFlags_NoMouseCursorChange;
    char win[MAX_PATH] = {}; GetWindowsDirectoryA(win, MAX_PATH);
    const std::string font = std::string(win) + "\\Fonts\\segoeuib.ttf";
    if (GetFileAttributesA(font.c_str()) == INVALID_FILE_ATTRIBUTES || !io.Fonts->AddFontFromFileTTF(font.c_str())) io.Fonts->AddFontDefaultVector();
    return ImGui_ImplDX11_Init(g_dev, g_ctx);
}
void StopText() {
    if (!ImGui::GetCurrentContext()) return;
    if (ImGui::GetIO().BackendRendererUserData) ImGui_ImplDX11_Shutdown();
    ImGui::DestroyContext();
}
void Lines(float h) {
    const Status& s = effect::Get(); char b[300];
    const float size = std::max(17.0f, h / 54); float y = h * 0.30f; const float x = size;
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    auto line = [&](ImU32 color, const char* text) {
        ImFont* f = ImGui::GetFont(); const float w = f->CalcTextSizeA(size, 1e6f, 0, text).x;
        dl->AddRectFilled(ImVec2(x - size * .4f, y), ImVec2(x + w + size * .4f, y + size * 1.3f), IM_COL32(0, 0, 0, 170));
        dl->AddText(f, size, ImVec2(x, y + size * .12f), color, text);
        y += size * 1.3f;
    };
    const ImU32 white = IM_COL32(240, 240, 240, 255), grey = IM_COL32(185, 185, 185, 255), green = IM_COL32(120, 235, 130, 255), yellow = IM_COL32(255, 220, 110, 255), red = IM_COL32(255, 110, 90, 255);
    if (s.toMake) { snprintf(b, sizeof b, "PK Relief: preparing the blocks of this world, %d of %d (first visit only)", s.made, s.toMake); line(white, b); }
    if (!g_set.text) { if (!s.problem.empty()) line(yellow, ("PK Relief: " + s.problem).c_str()); return; }
    snprintf(b, sizeof b, "Relief %s   strength %.2f%s", g_set.on ? "ON" : "OFF", g_set.strength, g_set.view == 1 ? "   view: HEIGHT" : g_set.view == 2 ? "   view: RED = relief, blue = flat" : "");
    line(g_set.on ? green : grey, b);
    if (!s.terrainSeen) line(grey, "World: terrain not drawn yet");
    else if (s.world == 1) { snprintf(b, sizeof b, "World: %s   (%d textures with relief)", s.worldName.c_str(), s.textures); line(white, b); }
    else if (s.world >= 2) { snprintf(b, sizeof b, "World: %s   (preparing...)", s.worldName.c_str()); line(white, b); }
    else line(red, "Unknown world: no relief here (see pk_relief.log)");
    if (s.aimed.empty()) line(grey, "Block: aim at the ground or a wall");
    else {
        const int n = snprintf(b, sizeof b, "Block: %.120s   depth %.3f", s.aimed.c_str(), s.aimedDepth);
        if (std::fabs(s.aimedDepth - s.aimedUsual) > 0.0005f) snprintf(b + n, sizeof b - n, "   (usual %.3f)", s.aimedUsual);
        line(yellow, b);
    }
    if (s.measuring) line(white, "GPU: measuring, please do not move...");
    else {
        const int n = s.gpuKnown ? snprintf(b, sizeof b, "GPU terrain %.3f ms", s.terrainMs) : snprintf(b, sizeof b, "GPU terrain ...");
        if (s.costKnown) snprintf(b + n, sizeof b - n, "   relief cost %+.3f ms (%.3f / %.3f)", s.costMs, s.withMs, s.withoutMs);
        else snprintf(b + n, sizeof b - n, "   relief cost: press 0");
        line(white, b);
    }
    if (!s.problem.empty()) line(red, s.problem.c_str());
    line(grey, "+/- depth of this block  3 usual depth  1 on/off  4 height  5 red  0 cost  . hide   (keypad)");
}
void DrawText(IDXGISwapChain* sc) {
    ID3D11Texture2D* back = nullptr; ID3D11RenderTargetView* view = nullptr;
    if (FAILED(sc->GetBuffer(0, __uuidof(ID3D11Texture2D), (void**)&back))) return;
    D3D11_TEXTURE2D_DESC d; back->GetDesc(&d);
    const HRESULT hr = g_dev->CreateRenderTargetView(back, nullptr, &view);
    back->Release();
    if (FAILED(hr)) return;
    ImGuiIO& io = ImGui::GetIO(); io.DisplaySize = ImVec2((float)d.Width, (float)d.Height); io.DeltaTime = 1 / 60.0f;
    ImGui_ImplDX11_NewFrame(); ImGui::NewFrame(); Lines(io.DisplaySize.y); ImGui::Render();
    // ImGui puts back all the DirectX state it changes, except these.
    ID3D11RenderTargetView* rt[8] = {}; ID3D11DepthStencilView* ds = nullptr; ID3D11HullShader* hs = nullptr; ID3D11DomainShader* dsh = nullptr; ID3D11ComputeShader* cs = nullptr;
    g_ctx->OMGetRenderTargets(8, rt, &ds); g_ctx->HSGetShader(&hs, nullptr, nullptr); g_ctx->DSGetShader(&dsh, nullptr, nullptr); g_ctx->CSGetShader(&cs, nullptr, nullptr);
    g_ctx->OMSetRenderTargets(1, &view, nullptr);
    ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
    g_ctx->OMSetRenderTargets(8, rt, ds); g_ctx->HSSetShader(hs, nullptr, 0); g_ctx->DSSetShader(dsh, nullptr, 0); g_ctx->CSSetShader(cs, nullptr, 0);
    for (auto& r : rt) Rel(r);
    Rel(ds); Rel(hs); Rel(dsh); Rel(cs); Rel(view);
}

// ---- Hooks ----
void Watch();
template <int V> void STDMETHODCALLTYPE HookSetPs(ID3D11DeviceContext* c, ID3D11PixelShader* ps, ID3D11ClassInstance* const* ci, UINT n) {
    Count k;
    if (!Mine(c)) { g_setPs[V](c, ps, ci, n); return; }
    Watch();
    ID3D11PixelShader* use = ps;
    Guarded([&] { use = effect::Replace(ps); });
    g_setPs[V](c, g_enabled ? use : ps, ci, n);
    if (g_enabled) Guarded([&] { effect::AfterSet(use); });
}
// One version can call another one for the same draw: only the outer one counts.
struct Drawing { const bool outer; Drawing() : outer(t_drawing++ == 0) {} ~Drawing() { --t_drawing; } };
// The second argument of BeforeDraw repeats the same draw, below our own hook.
template <int V> void STDMETHODCALLTYPE HookDraw(ID3D11DeviceContext* c, UINT n, UINT s) {
    Count k; Drawing d; const UINT a[] = {n, s};
    if (d.outer && Mine(c)) Guarded([&] { effect::BeforeDraw([](ID3D11DeviceContext* x, const UINT* p) { g_draw[V](x, p[0], p[1]); }, a); });
    g_draw[V](c, n, s);
}
template <int V> void STDMETHODCALLTYPE HookDrawIdx(ID3D11DeviceContext* c, UINT n, UINT s, INT b) {
    Count k; Drawing d; const UINT a[] = {n, s, (UINT)b};
    if (d.outer && Mine(c)) Guarded([&] { effect::BeforeDraw([](ID3D11DeviceContext* x, const UINT* p) { g_drawIdx[V](x, p[0], p[1], (INT)p[2]); }, a); });
    g_drawIdx[V](c, n, s, b);
}
template <int V> void STDMETHODCALLTYPE HookDrawInst(ID3D11DeviceContext* c, UINT n, UINT i, UINT s, UINT si) {
    Count k; Drawing d; const UINT a[] = {n, i, s, si};
    if (d.outer && Mine(c)) Guarded([&] { effect::BeforeDraw([](ID3D11DeviceContext* x, const UINT* p) { g_drawInst[V](x, p[0], p[1], p[2], p[3]); }, a); });
    g_drawInst[V](c, n, i, s, si);
}
template <int V> void STDMETHODCALLTYPE HookDrawIdxInst(ID3D11DeviceContext* c, UINT n, UINT i, UINT s, INT b, UINT si) {
    Count k; Drawing d; const UINT a[] = {n, i, s, (UINT)b, si};
    if (d.outer && Mine(c)) Guarded([&] { effect::BeforeDraw([](ID3D11DeviceContext* x, const UINT* p) { g_drawIdxInst[V](x, p[0], p[1], p[2], (INT)p[3], p[4]); }, a); });
    g_drawIdxInst[V](c, n, i, s, b, si);
}

HRESULT STDMETHODCALLTYPE HookMakePs(ID3D11Device* d, const void* code, SIZE_T size, ID3D11ClassLinkage* l, ID3D11PixelShader** out) {
    Count k; const HRESULT hr = g_makePs(d, code, size, l, out);
    if (!t_ours && g_enabled && SUCCEEDED(hr) && out && *out) Guarded([&] { effect::ShaderMade(*out, code, size); });
    return hr;
}

bool Hook(const char* name, void* target, void* detour, void** original) {
    MH_STATUS st = MH_CreateHook(target, detour, original);
    if (st == MH_OK) st = MH_EnableHook(target);
    if (st != MH_OK) LOG_ERROR("Hook on %s failed: %s.", name, MH_StatusToString(st));
    return st == MH_OK;
}
#define EACH(f) {(void*)&f<0>, (void*)&f<1>, (void*)&f<2>, (void*)&f<3>, (void*)&f<4>, (void*)&f<5>}
struct Followed { int entry; const char* name; void* detour[kVersions]; void** original; void* target[kVersions]; int count; } g_followed[] = {   // entry: place in the table
    {9, "PSSetShader", EACH(HookSetPs), (void**)g_setPs, {}, 0}, {12, "DrawIndexed", EACH(HookDrawIdx), (void**)g_drawIdx, {}, 0}, {13, "Draw", EACH(HookDraw), (void**)g_draw, {}, 0},
    {20, "DrawIndexedInstanced", EACH(HookDrawIdxInst), (void**)g_drawIdxInst, {}, 0}, {21, "DrawInstanced", EACH(HookDrawInst), (void**)g_drawInst, {}, 0}};
constexpr int kFollowed = (int)(sizeof g_followed / sizeof g_followed[0]);
void* g_known[2][kFollowed] = {};                            // both versions of a small device of our own

bool Follow(Followed& f, void* target) {
    if (!target) return false;
    for (int i = 0; i < f.count; ++i) if (f.target[i] == target) return true;
    if (f.count >= kVersions) return false;
    const int i = f.count;
    f.target[i] = target; f.count = i + 1;                   // never tried twice, even if it fails
    if (!Hook(f.name, target, f.detour[i], &f.original[i])) return false;
    HMODULE m = nullptr; GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCWSTR)target, &m);
    LOG_INFO("%s, version %d followed (+%llX).", f.name, i + 1, (unsigned long long)((char*)target - (char*)m));
    return true;
}
// Adds the versions that appear while the game runs.
void Watch() {
    void** vt = *(void***)g_ctx;
    for (Followed& f : g_followed) { bool known = false; for (int i = 0; i < f.count; ++i) known |= f.target[i] == vt[f.entry]; if (!known) Follow(f, vt[f.entry]); }
}
bool HookContext() {
    if (g_hooked) { Watch(); return true; }
    bool ok = true; void** vt = *(void***)g_ctx;
    for (int i = 0; i < kFollowed; ++i) { ok = Follow(g_followed[i], vt[g_followed[i].entry]) && ok; for (auto& v : g_known) if (v[i]) Follow(g_followed[i], v[i]); }
    return g_hooked = ok;
}

void Release() { StopText(); if (g_dev) effect::Stop(); Rel(g_ctx); Rel(g_dev); }

void OnPresent(IDXGISwapChain* sc) {
    ID3D11Device* dev = nullptr;
    if (FAILED(sc->GetDevice(__uuidof(ID3D11Device), (void**)&dev))) return;
    g_thread = GetCurrentThreadId();
    if (dev != g_dev) {
        Release();
        g_dev = dev; dev->AddRef(); dev->GetImmediateContext(&g_ctx);
        if (!effect::Start(g_dev, g_ctx, g_folder, g_ini) || !StartText() || !HookContext()) { dev->Release(); TurnOff("Start-up failed", 0); return; }
        g_iniStamp = 0; ReadIni();
        LOG_INFO("Ready: relief %s, strength %.2f, distance %.0f blocks.", g_set.on ? "on" : "off", g_set.strength, g_set.fadeEnd);
    }
    dev->Release();
    Watch();
    effect::EndFrame(); effect::Poll(); PollKeys();
    if (GetTickCount() - g_lastIni > 500) { g_lastIni = GetTickCount(); ReadIni(); }
    // Without the text: only what a player must know. A problem is shown for 12 seconds.
    static std::string shown; static DWORD since = 0; const Status& s = effect::Get();
    if (s.problem != shown) { shown = s.problem; since = GetTickCount(); }
    if (g_set.text || s.toMake || (!shown.empty() && GetTickCount() - since < 12000)) DrawText(sc);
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

// A tiny hidden swap chain gives the addresses of the functions to follow.
bool FindTargets(void** out /* present, present1, makePs */) {
    WNDCLASSEXW wc = {sizeof(wc)};
    wc.lpfnWndProc = DefWindowProcW; wc.hInstance = GetModuleHandleW(nullptr); wc.lpszClassName = L"PkReliefDummyWindow";
    RegisterClassExW(&wc);
    HWND hwnd = CreateWindowExW(0, wc.lpszClassName, L"", WS_OVERLAPPEDWINDOW, 0, 0, 64, 64, nullptr, nullptr, wc.hInstance, nullptr);
    DXGI_SWAP_CHAIN_DESC sd = {};
    sd.BufferCount = 1; sd.BufferDesc.Width = sd.BufferDesc.Height = 64; sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT; sd.OutputWindow = hwnd; sd.SampleDesc.Count = 1; sd.Windowed = TRUE;
    IDXGISwapChain* sc = nullptr; ID3D11Device* dev = nullptr; ID3D11DeviceContext* ctx = nullptr; HRESULT hr = E_FAIL;
    for (D3D_DRIVER_TYPE t : {D3D_DRIVER_TYPE_HARDWARE, D3D_DRIVER_TYPE_WARP}) {
        hr = D3D11CreateDeviceAndSwapChain(nullptr, t, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, &sd, &sc, &dev, nullptr, &ctx);
        if (SUCCEEDED(hr)) break;
    }
    if (SUCCEEDED(hr)) {
        out[0] = (*(void***)sc)[8]; out[2] = (*(void***)dev)[15];
        IDXGISwapChain1* s1 = nullptr;
        if (SUCCEEDED(sc->QueryInterface(__uuidof(IDXGISwapChain1), (void**)&s1))) { out[1] = (*(void***)s1)[22]; s1->Release(); }
        // The usual versions of the drawing functions, then the ones DirectX puts in place when its state is exchanged.
        for (int i = 0; i < kFollowed; ++i) g_known[0][i] = (*(void***)ctx)[g_followed[i].entry];
        ID3D11Device1* d1 = nullptr; ID3D11DeviceContext1* c1 = nullptr; ID3DDeviceContextState *other = nullptr, *mine = nullptr; const D3D_FEATURE_LEVEL level = dev->GetFeatureLevel();
        if (SUCCEEDED(dev->QueryInterface(__uuidof(ID3D11Device1), (void**)&d1)) && SUCCEEDED(ctx->QueryInterface(__uuidof(ID3D11DeviceContext1), (void**)&c1)) &&
            SUCCEEDED(d1->CreateDeviceContextState(0, &level, 1, D3D11_SDK_VERSION, __uuidof(ID3D11Device1), nullptr, &other))) {
            c1->SwapDeviceContextState(other, &mine);
            for (int i = 0; i < kFollowed; ++i) g_known[1][i] = (*(void***)ctx)[g_followed[i].entry];
        }
        Rel(mine); Rel(other); Rel(c1); Rel(d1);
    } else LOG_ERROR("Temporary swap chain failed: 0x%08lX.", (unsigned long)hr);
    Rel(ctx); Rel(sc); Rel(dev);
    if (hwnd) DestroyWindow(hwnd);
    UnregisterClassW(wc.lpszClassName, wc.hInstance);
    return out[0] && out[2];
}
}  // namespace

void PkRelief_AssertFail(const char* expr, const char* file, int line) {
    LOG_ERROR("ImGui check failed: %s (%s:%d)", expr, file, line);
    RaiseException(0xE0504B50, 0, 0, nullptr);               // caught by Guarded
}

PK_MOD_EXPORT void PK_GetModInfo(PKModInfo* info) {
    if (!info) return;
    info->name = "PK Relief"; info->version = PKR_VERSION; info->author = "Raevv";
    info->description = "Relief on the blocks: stones, bricks, sand, grass... (parallax occlusion mapping).";
}
// Only for the test program: same as pressing the key.
PK_MOD_EXPORT void PK_ReliefTestKey(int k) { if (k >= 0 && k < K_COUNT) Press(k); }
PK_MOD_EXPORT const Status* PK_ReliefTestStatus() { return &effect::Get(); }

PK_MOD_EXPORT bool PK_ModInit() {
    Logger::Initialize(false, "pk_relief.log");
    LOG_INFO("PK Relief " PKR_VERSION " starting.");
    wchar_t exe[MAX_PATH] = {}; GetModuleFileNameW(nullptr, exe, MAX_PATH);
    std::wstring dir = exe; dir.resize(dir.find_last_of(L"\\/"));
    g_ini = dir + L"\\mods\\config\\pk_relief.ini"; g_folder = dir + L"\\mods\\config\\pk_relief";
    WriteIfNew();
    void* t[3] = {};
    if (!FindTargets(t)) return false;
    const MH_STATUS st = MH_Initialize();
    if (st != MH_OK) { LOG_ERROR("MinHook failed: %s.", MH_StatusToString(st)); return false; }
    g_enabled = true;                                        // before the hooks: the first shaders may come at once
    bool ok = Hook("CreatePixelShader", t[2], (void*)&HookMakePs, (void**)&g_makePs) && Hook("Present", t[0], (void*)&HookPresent, (void**)&g_present);
    if (ok && t[1] && t[1] != t[0]) Hook("Present1", t[1], (void*)&HookPresent1, (void**)&g_present1);
    if (!ok) { g_enabled = false; MH_DisableHook(MH_ALL_HOOKS); LOG_ERROR("PK Relief is not active. The game goes on without it."); return false; }
    LOG_INFO("Hooks ready, waiting for the first image.");
    return true;
}
PK_MOD_EXPORT void PK_ModShutdown() {
    g_enabled = false;
    MH_DisableHook(MH_ALL_HOOKS);
    for (int i = 0; i < 100 && g_inFlight > 0; ++i) Sleep(5);
    if (g_inFlight == 0) { MH_Uninitialize(); Release(); }
    LOG_INFO("PK Relief stopped.");
    Logger::Shutdown();
}
