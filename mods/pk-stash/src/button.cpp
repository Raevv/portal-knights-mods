// Adapted copy of mods/pk-sort/src/button.cpp: text, message and fade out.
// The drawing works like in PK Compass (see mods/pk-compass/src/main.cpp): a hook on
// Present, Dear ImGui, DirectX state restored. The mods all hook
// the same function: MinHook chains the hooks, and the loader removes them
// in reverse order. Any error turns the button off; the key keeps working.
#include "button.h"

#include <windows.h>
#include <d3d11.h>
#include <dxgi1_2.h>
#include <algorithm>
#include <atomic>
#include <cfloat>
#include <cmath>
#include <memory>
#include <mutex>
#include <string>

#include "MinHook.h"
#include "image.h"
#include "imgui.h"
#include "imgui_impl_dx11.h"
#include "logger.h"

// For testing without the game: fake mouse. Stays 0 in the game.
struct FakeMouse { LONG active, x, y, lower, width_, height_; };
extern "C" __declspec(dllexport) volatile FakeMouse PK_StashTestMouse = {};

namespace button {
namespace {

using PresentFn  = HRESULT(STDMETHODCALLTYPE*)(IDXGISwapChain*, UINT, UINT);
using Present1Fn = HRESULT(STDMETHODCALLTYPE*)(IDXGISwapChain1*, UINT, UINT, const DXGI_PRESENT_PARAMETERS*);
PresentFn  g_present  = nullptr;
Present1Fn g_present1 = nullptr;
constexpr int kVtPresent = 8, kVtPresent1 = 22;  // positions in the table (fixed)
void* g_targets[2] = {};

constexpr ULONGLONG kDuration = 80;         // no news from the inventory for this long: hidden
constexpr ULONGLONG kMessage = 4000;     // how long the result is shown

std::atomic<bool> g_drawingOn{false};
std::atomic<int>  g_inProgress{0};
std::atomic_flag  g_busy = ATOMIC_FLAG_INIT;
thread_local bool t_inPresent = false;

// Written by the game's thread, read by the drawing one.
std::atomic<ULONGLONG> g_seen{0};
std::atomic<int>  g_aspect{0};
std::atomic<bool> g_hover{false}, g_press{false};
std::atomic<bool>  g_show{true};
std::atomic<float> g_x{0.95f}, g_y{0.5f}, g_size{1.0f};

// Image chosen by the user, or nullptr.
std::mutex g_imageLock;
std::shared_ptr<const ::Image> g_image;
std::string g_message;  // under g_imageLock
ULONGLONG g_messageA = 0;
std::atomic<float> g_proportion{0.0f};  // width / height; 0 = no image

struct Zone { float x0, y0, x1, y1, scale; };

// Same calculation for the drawing and for the click.
Zone Compute(float w, float h) {
    const float e = std::max(0.3f, std::min(w / 1280.0f, h / 720.0f) * g_size);
    const float shape = g_proportion;
    const float bh = std::round((shape > 0.0f ? 48.0f : 40.0f) * e);
    const float bw = std::round(shape > 0.0f ? bh * shape : 108.0f * e);
    const float x = std::clamp(g_x * w - bw * 0.5f, 0.0f, std::max(0.0f, w - bw));
    const float y = std::clamp(g_y * h - bh * 0.5f, 0.0f, std::max(0.0f, h - bh));
    return {std::floor(x), std::floor(y), std::floor(x + bw), std::floor(y + bh), e};
}

// --- Mouse (game thread) --------------------------------------------------

bool ReadMouse(POINT& p, bool& lower, float& w, float& h) {
    if (PK_StashTestMouse.active) {
        p = {PK_StashTestMouse.x, PK_StashTestMouse.y};
        lower = PK_StashTestMouse.lower != 0;
        w = (float)PK_StashTestMouse.width_;
        h = (float)PK_StashTestMouse.height_;
        return true;
    }
    const HWND window = GetForegroundWindow();
    DWORD pid = 0;
    GetWindowThreadProcessId(window, &pid);
    RECT r;
    if (pid != GetCurrentProcessId() || !GetCursorPos(&p) || !ScreenToClient(window, &p) || !GetClientRect(window, &r))
        return false;
    w = (float)r.right;
    h = (float)r.bottom;
    lower = (GetAsyncKeyState(GetSystemMetrics(SM_SWAPBUTTON) ? VK_RBUTTON : VK_LBUTTON) & 0x8000) != 0;
    return w > 0 && h > 0;
}

// --- Drawing --------------------------------------------------------------

ID3D11Device*        g_device  = nullptr;
ID3D11DeviceContext* g_context = nullptr;
int g_errors = 0;

template <class T> void FreeAll(T*& p) {
    if (p) { p->Release(); p = nullptr; }
}

void TurnOff(const char* reason_) {
    if (g_drawingOn.exchange(false)) LOG_ERROR("Button disabled: %s. The key still works.", reason_);
}

// The image at its exact size on screen, in three computed versions.
enum { kNormalLook, kBright, kGray, kLooks };
ID3D11ShaderResourceView* g_textures[kLooks] = {};
std::shared_ptr<const ::Image> g_texturesFrom;
int g_texturesW = 0, g_texturesH = 0;

void FreeTextures() {
    for (auto& t : g_textures) FreeAll(t);
    g_texturesFrom.reset();
}

bool PrepareTextures(const std::shared_ptr<const ::Image>& image, int w, int h) {
    if (g_texturesFrom == image && g_texturesW == w && g_texturesH == h) return g_textures[kNormalLook] != nullptr;
    FreeTextures();
    g_texturesFrom = image;  // even on failure: do not try again on every frame
    g_texturesW = w;
    g_texturesH = h;
    const ::Image base = Reduce(*image, w, h);
    for (int v = 0; v < kLooks; ++v) {
        ::Image im = base;
        for (size_t i = 0; i < im.rgba.size(); i += 4) {
            uint8_t* p = &im.rgba[i];
            const int gray = (p[0] * 3 + p[1] * 6 + p[2]) / 10;
            for (int k = 0; k < 3; ++k)
                p[k] = v == kBright ? (uint8_t)(p[k] + (255 - p[k]) * 22 / 100) : v == kGray ? (uint8_t)(gray * 7 / 10 + 30) : p[k];
        }
        D3D11_TEXTURE2D_DESC d = {};
        d.Width = (UINT)w; d.Height = (UINT)h;
        d.MipLevels = d.ArraySize = 1;
        d.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        d.SampleDesc.Count = 1;
        d.Usage = D3D11_USAGE_IMMUTABLE;
        d.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        const D3D11_SUBRESOURCE_DATA contents = {im.rgba.data(), (UINT)w * 4, 0};
        ID3D11Texture2D* t = nullptr;
        HRESULT hr = g_device->CreateTexture2D(&d, &contents, &t);
        if (SUCCEEDED(hr)) hr = g_device->CreateShaderResourceView(t, nullptr, &g_textures[v]);
        FreeAll(t);
        if (FAILED(hr)) {
            for (auto& x : g_textures) FreeAll(x);
            LOG_WARN("Button: DirectX rejected the image (0x%08lX), using the normal button.", (unsigned long)hr);
            return false;
        }
    }
    return true;
}

void CloseImGui() {
    FreeTextures();
    if (ImGui::GetCurrentContext()) {
        if (ImGui::GetIO().BackendRendererUserData) ImGui_ImplDX11_Shutdown();
        ImGui::DestroyContext();
    }
    FreeAll(g_context);
    FreeAll(g_device);
}

bool OpenImGui(ID3D11Device* device) {
    g_device = device;
    g_device->AddRef();
    g_device->GetImmediateContext(&g_context);
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.LogFilename = nullptr;
    io.ConfigFlags |= ImGuiConfigFlags_NoMouse | ImGuiConfigFlags_NoKeyboard | ImGuiConfigFlags_NoMouseCursorChange;
    char win[MAX_PATH] = {0};
    GetWindowsDirectoryA(win, MAX_PATH);
    const std::string uiFont = std::string(win) + "\\Fonts\\georgiab.ttf";
    if (GetFileAttributesA(uiFont.c_str()) == INVALID_FILE_ATTRIBUTES || !io.Fonts->AddFontFromFileTTF(uiFont.c_str()))
        io.Fonts->AddFontDefaultVector();
    return ImGui_ImplDX11_Init(g_device, g_context);
}

// Light plate with cut corners, like the game's buttons.
void Draw(float w, float h) {
    const Zone z = Compute(w, h);
    const Aspect aspect = (Aspect)g_aspect.load();
    const bool hover = g_hover && aspect != Aspect::TurnedOff, press = hover && g_press;
    const float e = z.scale, corner = 9.0f * e, lower = 4.0f * e;
    ImDrawList* dl = ImGui::GetForegroundDrawList();

    std::shared_ptr<const ::Image> image;
    std::string message;
    {
        std::lock_guard<std::mutex> lock(g_imageLock);
        image = g_image;
        if (GetTickCount64() - g_messageA < kMessage) message = g_message;
    }
    if (!message.empty()) {  // under the button, on a dark background, without leaving the screen
        ImFont* f = ImGui::GetFont();
        const float body = 18.0f * e, margin = 6.0f * e;
        const ImVec2 m = f->CalcTextSizeA(body, FLT_MAX, 0.0f, message.c_str());
        const float mx = std::clamp((z.x0 + z.x1 - m.x) * 0.5f, margin, std::max(margin, w - m.x - margin)), my = z.y1 + 10.0f * e;
        dl->AddRectFilled(ImVec2(mx - margin, my - margin * 0.5f), ImVec2(mx + m.x + margin, my + m.y + margin * 0.5f), IM_COL32(40, 30, 24, 215), 5.0f * e);
        dl->AddText(f, body, ImVec2(mx, my), IM_COL32(250, 244, 228, 255), message.c_str());
    }
    const int iw = (int)(z.x1 - z.x0), ih = (int)(z.y1 - z.y0);
    if (image && iw > 0 && ih > 0 && PrepareTextures(image, iw, ih)) {
        const float movedNow = press ? std::max(1.0f, std::round(2.0f * e)) : 0.0f;
        const int v = aspect == Aspect::TurnedOff ? kGray : hover && !press ? kBright : kNormalLook;
        dl->AddImage((ImTextureID)(intptr_t)g_textures[v], ImVec2(z.x0, z.y0 + movedNow), ImVec2(z.x1, z.y1 + movedNow));
        return;
    }
    auto plate = [&](float x0, float y0, float x1, float y1, ImU32 color) {
        const ImVec2 p[8] = {{x0 + corner, y0}, {x1 - corner, y0}, {x1, y0 + corner}, {x1, y1 - corner},
                             {x1 - corner, y1}, {x0 + corner, y1}, {x0, y1 - corner}, {x0, y0 + corner}};
        dl->AddConvexPolyFilled(p, 8, color);
    };
    ImU32 background = IM_COL32(243, 237, 222, 255), edgeOf = IM_COL32(176, 160, 132, 255), ink = IM_COL32(84, 58, 42, 255);
    if (aspect == Aspect::TurnedOff) { background = IM_COL32(170, 166, 158, 255); edgeOf = IM_COL32(120, 116, 108, 255); }
    else if (hover) background = IM_COL32(255, 252, 240, 255);
    const float d = press ? lower * 0.6f : 0.0f;
    plate(z.x0, z.y0 + d, z.x1, z.y1, edgeOf);
    plate(z.x0 + 1.5f * e, z.y0 + 1.5f * e + d, z.x1 - 1.5f * e, z.y1 - lower + d, background);

    const char* text_ = aspect == Aspect::InProgress ? "Stashing..." : aspect == Aspect::TurnedOff ? "Disabled" : "Stash";
    ImFont* uiFont = ImGui::GetFont();
    float size_ = 20.0f * e;
    ImVec2 t = uiFont->CalcTextSizeA(size_, FLT_MAX, 0.0f, text_);
    const float place = z.x1 - z.x0 - 2.0f * corner;
    if (t.x > place) { size_ *= place / t.x; t = uiFont->CalcTextSizeA(size_, FLT_MAX, 0.0f, text_); }
    dl->AddText(uiFont, size_, ImVec2(std::floor((z.x0 + z.x1 - t.x) * 0.5f), std::floor((z.y0 + z.y1 - lower - t.y) * 0.5f + d)),
                ink, text_);
}

// ImGui restores almost all of the DirectX state, except the following.
struct DxState {
    ID3D11RenderTargetView* rtv[D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT] = {};
    ID3D11DepthStencilView* dsv = nullptr;
    ID3D11HullShader* hs = nullptr;
    ID3D11DomainShader* ds = nullptr;
    ID3D11ComputeShader* cs = nullptr;
    void SaveState(ID3D11DeviceContext* c) {
        c->OMGetRenderTargets(D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT, rtv, &dsv);
        c->HSGetShader(&hs, nullptr, nullptr);
        c->DSGetShader(&ds, nullptr, nullptr);
        c->CSGetShader(&cs, nullptr, nullptr);
    }
    void PutBack(ID3D11DeviceContext* c) {
        c->OMSetRenderTargets(D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT, rtv, dsv);
        c->HSSetShader(hs, nullptr, 0);
        c->DSSetShader(ds, nullptr, 0);
        c->CSSetShader(cs, nullptr, 0);
        for (auto& r : rtv) FreeAll(r);
        FreeAll(dsv);
        FreeAll(hs);
        FreeAll(ds);
        FreeAll(cs);
    }
};

void ErrorText(const char* what, HRESULT hr) {
    if (++g_errors == 1) LOG_WARN("Button: %s failed (0x%08lX), retrying.", what, (unsigned long)hr);
    if (g_errors >= 30) TurnOff("too many errors in a row");
}

void DrawImage(IDXGISwapChain* sc) {
    ID3D11Device* device = nullptr;
    HRESULT hr = sc->GetDevice(__uuidof(ID3D11Device), (void**)&device);
    if (FAILED(hr)) return ErrorText("GetDevice", hr);
    if (device != g_device) {
        CloseImGui();
        if (!OpenImGui(device)) {
            device->Release();
            return TurnOff("Dear ImGui failed to start");
        }
    }
    device->Release();

    ID3D11Texture2D* image = nullptr;
    hr = sc->GetBuffer(0, __uuidof(ID3D11Texture2D), (void**)&image);
    if (FAILED(hr)) return ErrorText("GetBuffer", hr);
    D3D11_TEXTURE2D_DESC desc;
    image->GetDesc(&desc);
    // View released on every frame: nothing blocks resizing.
    ID3D11RenderTargetView* view = nullptr;
    hr = g_device->CreateRenderTargetView(image, nullptr, &view);
    image->Release();
    if (FAILED(hr)) return ErrorText("CreateRenderTargetView", hr);

    ImGuiIO& io = ImGui::GetIO();
    io.DisplaySize = ImVec2((float)desc.Width, (float)desc.Height);
    io.DeltaTime = 1.0f / 60.0f;
    ImGui_ImplDX11_NewFrame();
    ImGui::NewFrame();
    Draw(io.DisplaySize.x, io.DisplaySize.y);
    ImGui::Render();
    DxState state_;
    state_.SaveState(g_context);
    g_context->OMSetRenderTargets(1, &view, nullptr);
    ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
    state_.PutBack(g_context);
    view->Release();
    g_errors = 0;
}

int Filter(DWORD code) { return code == EXCEPTION_STACK_OVERFLOW ? EXCEPTION_CONTINUE_SEARCH : EXCEPTION_EXECUTE_HANDLER; }

void DrawGuarded(IDXGISwapChain* sc) {
    __try {
        DrawImage(sc);
    } __except (Filter(GetExceptionCode())) {
        TurnOff("internal error");
    }
}

void BeforePresentCall(IDXGISwapChain* sc, UINT flags) {
    if (!g_drawingOn || !g_show || (flags & DXGI_PRESENT_TEST) || GetTickCount64() - g_seen > kDuration) return;
    if (g_busy.test_and_set(std::memory_order_acquire)) return;
    DrawGuarded(sc);
    g_busy.clear(std::memory_order_release);
}

// --- Hooks ----------------------------------------------------------------

HRESULT STDMETHODCALLTYPE OnPresent(IDXGISwapChain* sc, UINT sync, UINT flags) {
    ++g_inProgress;
    const bool outside = !t_inPresent;
    t_inPresent = true;
    if (outside) BeforePresentCall(sc, flags);
    const HRESULT hr = g_present(sc, sync, flags);
    if (outside) t_inPresent = false;
    --g_inProgress;
    return hr;
}

HRESULT STDMETHODCALLTYPE OnPresent1(IDXGISwapChain1* sc, UINT sync, UINT flags, const DXGI_PRESENT_PARAMETERS* p) {
    ++g_inProgress;
    const bool outside = !t_inPresent;
    t_inPresent = true;
    if (outside) BeforePresentCall(sc, flags);
    const HRESULT hr = g_present1(sc, sync, flags, p);
    if (outside) t_inPresent = false;
    --g_inProgress;
    return hr;
}

// A tiny invisible swap chain, only to read the address of the functions.
bool FindPresent(void*& present, void*& present1) {
    WNDCLASSEXW wc = {sizeof(wc)};
    wc.lpfnWndProc = DefWindowProcW;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"PkStashDummyWindow";
    RegisterClassExW(&wc);
    HWND window = CreateWindowExW(0, wc.lpszClassName, L"", WS_OVERLAPPEDWINDOW, 0, 0, 64, 64, nullptr, nullptr,
                                   wc.hInstance, nullptr);
    DXGI_SWAP_CHAIN_DESC sd = {};
    sd.BufferCount = 1;
    sd.BufferDesc.Width = sd.BufferDesc.Height = 64;
    sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.OutputWindow = window;
    sd.SampleDesc.Count = 1;
    sd.Windowed = TRUE;
    IDXGISwapChain* sc = nullptr;
    ID3D11Device* dev = nullptr;
    ID3D11DeviceContext* ctx = nullptr;
    HRESULT hr = E_FAIL;
    if (window)
        for (D3D_DRIVER_TYPE type : {D3D_DRIVER_TYPE_HARDWARE, D3D_DRIVER_TYPE_WARP}) {
            hr = D3D11CreateDeviceAndSwapChain(nullptr, type, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, &sd, &sc, &dev,
                                               nullptr, &ctx);
            if (SUCCEEDED(hr)) break;
        }
    present = present1 = nullptr;
    if (SUCCEEDED(hr)) {
        present = (*(void***)sc)[kVtPresent];
        IDXGISwapChain1* sc1 = nullptr;
        if (SUCCEEDED(sc->QueryInterface(__uuidof(IDXGISwapChain1), (void**)&sc1))) {
            present1 = (*(void***)sc1)[kVtPresent1];
            sc1->Release();
        }
    }
    FreeAll(sc);
    FreeAll(ctx);
    FreeAll(dev);
    if (window) DestroyWindow(window);
    UnregisterClassW(wc.lpszClassName, wc.hInstance);
    return present != nullptr;
}

bool Hook(void* target_, void* hookFn, void** original, void*& hooked) {
    MH_STATUS st = MH_CreateHook(target_, hookFn, original);
    if (st == MH_OK) st = MH_EnableHook(target_);
    if (st != MH_OK) {
        LOG_ERROR("Button: could not hook Present (%s).", MH_StatusToString(st));
        return false;
    }
    hooked = target_;
    return true;
}

}  // namespace

// MinHook was already started by transfer::Install().
bool Install() {
    void *present, *present1;
    if (!FindPresent(present, present1)) {
        LOG_ERROR("Button: Present not found.");
        return false;
    }
    if (!Hook(present, (void*)&OnPresent, (void**)&g_present, g_targets[0])) return false;
    if (present1 && present1 != present) Hook(present1, (void*)&OnPresent1, (void**)&g_present1, g_targets[1]);
    g_drawingOn = true;
    LOG_INFO("Button ready: it shows up when the backpack is open.");
    return true;
}

void Remove() {
    g_drawingOn = false;
    for (void*& c : g_targets)
        if (c) { MH_DisableHook(c); c = nullptr; }
    for (int i = 0; i < 100 && g_inProgress > 0; ++i) Sleep(5);
    if (g_inProgress == 0) CloseImGui();
}

void FollowImage(const std::wstring& path_) {
    static FILETIME known_ = {};
    static bool first_ = true;
    WIN32_FILE_ATTRIBUTE_DATA d = {};
    const bool exists = GetFileAttributesExW(path_.c_str(), GetFileExInfoStandard, &d) != 0;
    if (!first_ && CompareFileTime(&d.ftLastWriteTime, &known_) == 0) return;
    if (first_ && !exists) { first_ = false; return; }
    first_ = false;
    known_ = d.ftLastWriteTime;

    auto image = std::make_shared<::Image>();
    const bool readImage = exists && ReadImage(path_, *image);
    const float shape = readImage ? (float)image->width_ / image->height_ : 0.0f;
    const bool rightOne = readImage && shape >= 0.2f && shape <= 6.0f;
    {
        std::lock_guard<std::mutex> lock(g_imageLock);
        g_image = rightOne ? image : nullptr;
        g_proportion = rightOne ? shape : 0.0f;
    }
    if (rightOne) LOG_INFO("Button image loaded (%d x %d without margins).", image->width_, image->height_);
    else LOG_WARN("Button image missing, unreadable or too stretched: using the normal button.");
}

void Adjust(const settings::Settings& r) {
    g_show = r.button;
    g_x = r.buttonX;
    g_y = r.buttonY;
    g_size = r.buttonSize;
}

bool Image(bool visible, Aspect aspect) {
    static bool wasDown = true, pressInside = false;
    const ULONGLONG t = GetTickCount64();
    if (t - g_seen > kDuration) { wasDown = true; pressInside = false; }  // the button just appeared
    if (!visible || !g_drawingOn || !g_show) {
        g_seen = 0;
        g_hover = g_press = false;
        return false;
    }
    g_seen = t;
    g_aspect = (int)aspect;

    POINT p;
    bool lower, click = false;
    float w, h;
    if (!ReadMouse(p, lower, w, h)) {  // another window is in front
        wasDown = true;
        pressInside = false;
        g_hover = g_press = false;
        return false;
    }
    const Zone z = Compute(w, h);
    const bool inside = p.x >= z.x0 && p.x < z.x1 && p.y >= z.y0 && p.y < z.y1;
    // A real click: pressed and then released on the button.
    if (lower && !wasDown) pressInside = inside;
    if (!lower) {
        click = wasDown && pressInside && inside;
        pressInside = false;
    }
    wasDown = lower;
    g_hover = inside;
    g_press = pressInside;
    return click && aspect != Aspect::TurnedOff;
}

void Message(const std::string& text_) {
    std::lock_guard<std::mutex> lock(g_imageLock);
    g_message = text_;
    g_messageA = GetTickCount64();
}

}  // namespace button

void PkStash_AssertFail(const char* expr, const char* file, int line) {
    LOG_ERROR("ImGui check failed: %s (%s:%d)", expr, file, line);
    RaiseException(0xE0504B53, 0, 0, nullptr);  // caught by DrawGuarded
}
