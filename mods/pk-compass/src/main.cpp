// PK Compass: shows a compass on top of Portal Knights (DirectX 11).
//
// How it works: for every frame, the game calls IDXGISwapChain::Present to
// send it to the screen. We hook that call: the compass is drawn first,
// then the game carries on as usual.
//
// The compass reads the camera, the NPCs and the players (game.cpp) but never writes to the
// game's data. It never looks at the mouse or keyboard. If something fails, it turns itself off and the game goes on.
#include <windows.h>
#include <d3d11.h>
#include <dxgi1_2.h>
#include <algorithm>
#include <atomic>
#include <string>

#include "MinHook.h"
#include "compass.h"
#include "config.h"
#include "game.h"
#include "images.h"
#include "PKMod.h"
#include "logger.h"
#include "imgui.h"
#include "imgui_impl_dx11.h"

namespace {

// --- Hooked functions -----------------------------------------------------

using PresentFn       = HRESULT(STDMETHODCALLTYPE*)(IDXGISwapChain*, UINT, UINT);
using Present1Fn      = HRESULT(STDMETHODCALLTYPE*)(IDXGISwapChain1*, UINT, UINT, const DXGI_PRESENT_PARAMETERS*);
using ResizeBuffersFn = HRESULT(STDMETHODCALLTYPE*)(IDXGISwapChain*, UINT, UINT, UINT, DXGI_FORMAT, UINT);

PresentFn       g_origPresent       = nullptr;
Present1Fn      g_origPresent1      = nullptr;
ResizeBuffersFn g_origResizeBuffers = nullptr;

// Position of the functions in the swap chain's virtual table (fixed).
constexpr int kVtPresent = 8, kVtResizeBuffers = 13, kVtPresent1 = 22;

// --- Compass state --------------------------------------------------------

std::atomic<bool> g_enabled{false};
std::atomic<int>  g_callsInFlight{0};
std::atomic_flag  g_renderBusy = ATOMIC_FLAG_INIT;
thread_local bool t_insidePresent = false;  // one Present can call another

ID3D11Device*        g_device  = nullptr;
ID3D11DeviceContext* g_context = nullptr;
LARGE_INTEGER g_lastTime = {};
UINT g_width = 0, g_height = 0;
int  g_errorsInARow = 0;
bool g_firstFrameLogged = false;

constexpr int kMaxErrorsInARow = 30;

void DisableHud(const char* reason) {
    if (g_enabled.exchange(false))
        LOG_ERROR("Compass disabled: %s. The game goes on without it.", reason);
}

template <class T> void SafeRelease(T*& p) {
    if (p) { p->Release(); p = nullptr; }
}

// --- Dear ImGui ------------------------------------------------------------

void ShutdownImGui() {
    images::Release();
    if (ImGui::GetCurrentContext()) {
        if (ImGui::GetIO().BackendRendererUserData) ImGui_ImplDX11_Shutdown();
        ImGui::DestroyContext();
    }
    SafeRelease(g_context);
    SafeRelease(g_device);
}

bool InitImGui(ID3D11Device* device) {
    g_device = device;
    g_device->AddRef();
    g_device->GetImmediateContext(&g_context);

    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;  // no file created by ImGui
    io.LogFilename = nullptr;
    io.ConfigFlags |= ImGuiConfigFlags_NoMouse | ImGuiConfigFlags_NoKeyboard |
                      ImGuiConfigFlags_NoMouseCursorChange;

    wchar_t win[MAX_PATH] = {0};
    char font[MAX_PATH * 3] = {0};
    GetWindowsDirectoryW(win, MAX_PATH);
    const std::wstring fontPath = std::wstring(win) + L"\\Fonts\\segoeuib.ttf";
    if (GetFileAttributesW(fontPath.c_str()) != INVALID_FILE_ATTRIBUTES)
        WideCharToMultiByte(CP_UTF8, 0, fontPath.c_str(), -1, font, sizeof(font), nullptr, nullptr);
    if (!font[0] || !io.Fonts->AddFontFromFileTTF(font)) {
        LOG_WARN("Segoe UI font not found, using the built-in font.");
        io.Fonts->AddFontDefaultVector();
    }

    if (!ImGui_ImplDX11_Init(g_device, g_context)) return false;
    QueryPerformanceCounter(&g_lastTime);
    LOG_INFO("Dear ImGui %s ready.", IMGUI_VERSION);
    return true;
}

// --- Drawing --------------------------------------------------------------

// Keeps the icons from one frame to the next so that they fade in and out
// smoothly instead of flickering.
CompassIcon g_icons[game::Snapshot::kMaxIcons];
int g_iconCount = 0;

void UpdateIcons(const game::Snapshot& snap, float dt, const Config& cfg) {
    bool present[game::Snapshot::kMaxIcons] = {};
    for (int s = 0; s < snap.iconCount; ++s) {
        const game::Icon& icon = snap.icons[s];
        if (icon.kind == game::IconKind::Player ? !cfg.players : !cfg.npcs) continue;
        int i = 0;
        while (i < g_iconCount && g_icons[i].icon.entity != icon.entity) ++i;
        if (i == g_iconCount) {
            if (g_iconCount == game::Snapshot::kMaxIcons) continue;
            g_icons[g_iconCount++] = CompassIcon{};
        }
        g_icons[i].icon = icon;
        present[i] = true;
    }
    int kept = 0;
    for (int i = 0; i < g_iconCount; ++i) {
        CompassIcon c = g_icons[i];
        c.fade = std::clamp(c.fade + (present[i] ? dt : -dt) * 4.0f, 0.0f, 1.0f);
        if (present[i] || c.fade > 0.0f) g_icons[kept++] = c;
    }
    g_iconCount = kept;
}

// The compass fades in and out. If a read fails for less than
// 0.2 s, the last values are kept to avoid flickering.
void DrawHud(float width, float height, float dt) {
    static game::Snapshot snap;
    static float fade = 0.0f, missing = 1.0f;
    static bool wasFound = false;
    static int loggedNpcs = -1, loggedPlayers = -1, loggedShops = 0, loggedQuests = 0;

    const Config& cfg = GetConfig();
    static game::Snapshot now;
    if (game::Read(now)) {
        snap = now;
        missing = 0.0f;
        images::Update(g_device, g_context, now);
    } else {
        missing += dt;
    }
    const bool found = missing < 0.2f;
    if (found != wasFound) {
        wasFound = found;
        if (found) LOG_INFO("Camera found, heading %.1f degrees.", snap.heading);
        else       LOG_INFO("No camera (menu or loading), compass hidden.");
    }
    if (!found) snap.iconCount = 0;

    int npcs = 0, players = 0, shops = 0, quests = 0;
    for (int i = 0; i < snap.iconCount; ++i) {
        ++(snap.icons[i].kind == game::IconKind::Player ? players : npcs);
        shops += snap.icons[i].image == game::Image::Shop;
        quests += snap.icons[i].glow != game::Glow::None;
    }
    if (npcs != loggedNpcs || players != loggedPlayers) {
        loggedNpcs = npcs;
        loggedPlayers = players;
        LOG_INFO("On the island: %d NPC(s), %d other player(s).", npcs, players);
    }

    if (shops != loggedShops || quests != loggedQuests) {
        loggedShops = shops;
        loggedQuests = quests;
        LOG_INFO("Among them: %d merchant(s), %d with a quest.", shops, quests);
    }

    UpdateIcons(snap, dt, cfg);
    static CompassIcon sorted[game::Snapshot::kMaxIcons];
    std::copy(g_icons, g_icons + g_iconCount, sorted);
    std::sort(sorted, sorted + g_iconCount,
              [](const CompassIcon& a, const CompassIcon& b) { return a.icon.distance > b.icon.distance; });
    // NorthOffset turns the letters. The icons must stay on their target.
    for (int i = 0; i < g_iconCount; ++i) sorted[i].icon.bearing -= cfg.north;

    fade = std::clamp(fade + (found && cfg.show ? dt : -dt) * 5.0f, 0.0f, 1.0f);
    DrawCompass(width, height, snap.heading - cfg.north, fade, cfg, sorted, g_iconCount);
}

// ImGui restores almost all of the DirectX state, except the following.
struct SavedState {
    ID3D11RenderTargetView* rtv[D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT] = {};
    ID3D11DepthStencilView* dsv = nullptr;
    ID3D11HullShader*    hs = nullptr;
    ID3D11DomainShader*  ds = nullptr;
    ID3D11ComputeShader* cs = nullptr;

    void Save(ID3D11DeviceContext* c) {
        c->OMGetRenderTargets(D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT, rtv, &dsv);
        c->HSGetShader(&hs, nullptr, nullptr);
        c->DSGetShader(&ds, nullptr, nullptr);
        c->CSGetShader(&cs, nullptr, nullptr);
    }
    void Restore(ID3D11DeviceContext* c) {
        c->OMSetRenderTargets(D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT, rtv, dsv);
        c->HSSetShader(hs, nullptr, 0);
        c->DSSetShader(ds, nullptr, 0);
        c->CSSetShader(cs, nullptr, 0);
        for (auto& r : rtv) SafeRelease(r);
        SafeRelease(dsv);
        SafeRelease(hs);
        SafeRelease(ds);
        SafeRelease(cs);
    }
};

void NoteError(const char* what, HRESULT hr) {
    if (++g_errorsInARow == 1) LOG_WARN("%s failed (0x%08lX), trying again.", what, (unsigned long)hr);
    if (g_errorsInARow >= kMaxErrorsInARow) DisableHud("too many errors in a row");
}

void RenderFrame(IDXGISwapChain* sc) {
    ID3D11Device* device = nullptr;
    HRESULT hr = sc->GetDevice(__uuidof(ID3D11Device), (void**)&device);
    if (FAILED(hr)) { NoteError("GetDevice (DirectX 11)", hr); return; }

    if (device != g_device) {  // first frame, or graphics card reset
        if (g_device) LOG_INFO("New DirectX device, starting over.");
        ShutdownImGui();
        if (!InitImGui(device)) {
            device->Release();
            DisableHud("could not start Dear ImGui");
            return;
        }
    }
    device->Release();  // g_device keeps its own reference

    ID3D11Texture2D* buffer = nullptr;
    hr = sc->GetBuffer(0, __uuidof(ID3D11Texture2D), (void**)&buffer);
    if (FAILED(hr)) { NoteError("GetBuffer", hr); return; }

    D3D11_TEXTURE2D_DESC desc;
    buffer->GetDesc(&desc);

    // The view is created and released on every frame: we never keep a
    // reference to the game's image, so nothing blocks resizing or
    // switching to full screen.
    ID3D11RenderTargetView* view = nullptr;
    hr = g_device->CreateRenderTargetView(buffer, nullptr, &view);
    buffer->Release();
    if (FAILED(hr)) { NoteError("CreateRenderTargetView", hr); return; }

    if (desc.Width != g_width || desc.Height != g_height) {
        g_width = desc.Width;
        g_height = desc.Height;
        LOG_INFO("Image size: %u x %u (DXGI format %d).", g_width, g_height, (int)desc.Format);
    }

    LARGE_INTEGER now, freq;
    QueryPerformanceCounter(&now);
    QueryPerformanceFrequency(&freq);
    const float dt = (float)((double)(now.QuadPart - g_lastTime.QuadPart) / (double)freq.QuadPart);
    g_lastTime = now;

    ImGuiIO& io = ImGui::GetIO();
    io.DisplaySize = ImVec2((float)desc.Width, (float)desc.Height);
    io.DeltaTime = std::clamp(dt, 0.0001f, 0.25f);

    ImGui_ImplDX11_NewFrame();
    ImGui::NewFrame();
    DrawHud(io.DisplaySize.x, io.DisplaySize.y, io.DeltaTime);
    ImGui::Render();

    SavedState saved;
    saved.Save(g_context);
    g_context->OMSetRenderTargets(1, &view, nullptr);
    ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
    saved.Restore(g_context);
    view->Release();

    g_errorsInARow = 0;
    if (!g_firstFrameLogged) {
        g_firstFrameLogged = true;
        LOG_INFO("First frame drawn.");
    }
}

// Safety net: a memory error in the compass does not close the game.
int CrashFilter(DWORD code) {
    return code == EXCEPTION_STACK_OVERFLOW ? EXCEPTION_CONTINUE_SEARCH : EXCEPTION_EXECUTE_HANDLER;
}

void OnCrash(DWORD code) {
    LOG_ERROR("Exception 0x%08lX while drawing.", code);
    DisableHud("internal error");
}

void RenderFrameGuarded(IDXGISwapChain* sc) {
    __try {
        RenderFrame(sc);
    } __except (CrashFilter(GetExceptionCode())) {
        OnCrash(GetExceptionCode());
    }
}

void BeforePresent(IDXGISwapChain* sc, UINT flags) {
    if (!g_enabled || (flags & DXGI_PRESENT_TEST)) return;
    if (g_renderBusy.test_and_set(std::memory_order_acquire)) return;
    RenderFrameGuarded(sc);
    g_renderBusy.clear(std::memory_order_release);
}

// --- Hooks ----------------------------------------------------------------

HRESULT STDMETHODCALLTYPE HookPresent(IDXGISwapChain* sc, UINT sync, UINT flags) {
    ++g_callsInFlight;
    const bool outer = !t_insidePresent;
    t_insidePresent = true;
    if (outer) BeforePresent(sc, flags);
    const HRESULT hr = g_origPresent(sc, sync, flags);
    if (outer) t_insidePresent = false;
    --g_callsInFlight;
    return hr;
}

HRESULT STDMETHODCALLTYPE HookPresent1(IDXGISwapChain1* sc, UINT sync, UINT flags,
                                       const DXGI_PRESENT_PARAMETERS* params) {
    ++g_callsInFlight;
    const bool outer = !t_insidePresent;
    t_insidePresent = true;
    if (outer) BeforePresent(sc, flags);
    const HRESULT hr = g_origPresent1(sc, sync, flags, params);
    if (outer) t_insidePresent = false;
    --g_callsInFlight;
    return hr;
}

HRESULT STDMETHODCALLTYPE HookResizeBuffers(IDXGISwapChain* sc, UINT count, UINT w, UINT h,
                                            DXGI_FORMAT format, UINT flags) {
    ++g_callsInFlight;
    // Nothing to release here (see RenderFrame): only the result is noted.
    const HRESULT hr = g_origResizeBuffers(sc, count, w, h, format, flags);
    if (SUCCEEDED(hr))
        LOG_INFO("ResizeBuffers: %u x %u requested, OK.", w, h);
    else
        LOG_WARN("ResizeBuffers: %u x %u requested, failed 0x%08lX.", w, h, (unsigned long)hr);
    --g_callsInFlight;
    return hr;
}

// --- Setup ----------------------------------------------------------------

struct Targets { void* present; void* present1; void* resize; };

// Creates a tiny invisible swap chain, only to read the address of the functions.
bool FindTargets(Targets& out) {
    WNDCLASSEXW wc = {sizeof(wc)};
    wc.lpfnWndProc = DefWindowProcW;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"PkCompassDummyWindow";
    RegisterClassExW(&wc);
    HWND hwnd = CreateWindowExW(0, wc.lpszClassName, L"", WS_OVERLAPPEDWINDOW, 0, 0, 64, 64,
                                nullptr, nullptr, wc.hInstance, nullptr);
    if (!hwnd) {
        LOG_ERROR("Could not create the temporary window (error %lu).", GetLastError());
        UnregisterClassW(wc.lpszClassName, wc.hInstance);
        return false;
    }

    DXGI_SWAP_CHAIN_DESC sd = {};
    sd.BufferCount = 1;
    sd.BufferDesc.Width = sd.BufferDesc.Height = 64;
    sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.OutputWindow = hwnd;
    sd.SampleDesc.Count = 1;
    sd.Windowed = TRUE;

    IDXGISwapChain* sc = nullptr;
    ID3D11Device* dev = nullptr;
    ID3D11DeviceContext* ctx = nullptr;
    HRESULT hr = E_FAIL;
    for (D3D_DRIVER_TYPE type : {D3D_DRIVER_TYPE_HARDWARE, D3D_DRIVER_TYPE_WARP}) {
        hr = D3D11CreateDeviceAndSwapChain(nullptr, type, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION,
                                           &sd, &sc, &dev, nullptr, &ctx);
        if (SUCCEEDED(hr)) break;
    }

    out = {};
    if (SUCCEEDED(hr)) {
        void** vt = *(void***)sc;
        out.present = vt[kVtPresent];
        out.resize  = vt[kVtResizeBuffers];
        IDXGISwapChain1* sc1 = nullptr;
        if (SUCCEEDED(sc->QueryInterface(__uuidof(IDXGISwapChain1), (void**)&sc1))) {
            out.present1 = (*(void***)sc1)[kVtPresent1];
            sc1->Release();
        }
    } else {
        LOG_ERROR("Could not create the temporary swap chain (0x%08lX).", (unsigned long)hr);
    }
    SafeRelease(sc);
    SafeRelease(ctx);
    SafeRelease(dev);
    DestroyWindow(hwnd);
    UnregisterClassW(wc.lpszClassName, wc.hInstance);
    return out.present && out.resize;
}

void LogTarget(const char* name, void* address) {
    HMODULE mod = nullptr;
    wchar_t path[MAX_PATH] = L"?";
    if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           (LPCWSTR)address, &mod))
        GetModuleFileNameW(mod, path, MAX_PATH);
    LOG_INFO("%s found in %ls (+0x%llX).", name, path,
             (unsigned long long)((char*)address - (char*)mod));
}

bool CreateHook(const char* name, void* target, void* hookFn, void** original) {
    LogTarget(name, target);
    const MH_STATUS st = MH_CreateHook(target, hookFn, original);
    if (st != MH_OK) LOG_ERROR("Could not hook %s: %s.", name, MH_StatusToString(st));
    return st == MH_OK;
}

bool InstallHooks() {
    Targets t;
    if (!FindTargets(t)) return false;

    MH_STATUS st = MH_Initialize();
    if (st != MH_OK) {
        LOG_ERROR("MinHook does not start: %s.", MH_StatusToString(st));
        return false;
    }
    bool ok = CreateHook("Present", t.present, (void*)&HookPresent, (void**)&g_origPresent) &&
              CreateHook("ResizeBuffers", t.resize, (void*)&HookResizeBuffers, (void**)&g_origResizeBuffers);
    // Present1 is an optional variant: it does not matter if it fails.
    if (ok && t.present1 && t.present1 != t.present)
        CreateHook("Present1", t.present1, (void*)&HookPresent1, (void**)&g_origPresent1);

    if (ok) {
        g_enabled = true;
        st = MH_EnableHook(MH_ALL_HOOKS);
        ok = st == MH_OK;
        if (!ok) LOG_ERROR("Could not enable the hooks: %s.", MH_StatusToString(st));
    }
    if (!ok) {
        // Everything is turned off, but the trampolines stay in memory: a call
        // from the game could still be going through them.
        g_enabled = false;
        MH_DisableHook(MH_ALL_HOOKS);
    }
    return ok;
}

}  // namespace

void PkCompass_AssertFail(const char* expr, const char* file, int line) {
    LOG_ERROR("ImGui check failed: %s (%s:%d)", expr, file, line);
    RaiseException(0xE0504B48, 0, 0, nullptr);  // caught by RenderFrameGuarded
}

PK_MOD_EXPORT void PK_GetModInfo(PKModInfo* info) {
    if (!info) return;
    info->name        = "PK Compass";
    info->version     = "0.6.0";
    info->author      = "Raevv";
    info->description = "Compass at the top of the screen, with NPC and player icons (read only).";
}

PK_MOD_EXPORT bool PK_ModInit() {
    Logger::Initialize(false, "pk_compass.log");
    LOG_INFO("PK Compass 0.6.0: starting.");
    game::Init();  // if this fails, the compass simply stays hidden
    if (!InstallHooks()) {
        LOG_ERROR("Compass not installed. The game goes on without it.");
        return false;
    }
    LOG_INFO("Hooks ready, waiting for the first frame.");
    return true;
}

PK_MOD_EXPORT void PK_ModShutdown() {
    g_enabled = false;
    MH_DisableHook(MH_ALL_HOOKS);
    for (int i = 0; i < 100 && g_callsInFlight > 0; ++i) Sleep(5);
    if (g_callsInFlight == 0) {
        MH_Uninitialize();
        ShutdownImGui();
    }
    LOG_INFO("Compass stopped.");
    Logger::Shutdown();
}
