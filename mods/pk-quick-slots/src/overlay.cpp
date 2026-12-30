// The drawing works like in PK Compass (see mods/pk-compass/src/main.cpp): a hook on Present, Dear ImGui,
// DirectX state restored. The mods all hook the same function: MinHook chains the hooks, and the loader
// removes them in reverse order. Any error turns the drawing off; the keys keep working.
#include "overlay.h"

#include <windows.h>
#include <d3d11.h>
#include <dxgi1_2.h>
#include <wincodec.h>
#include <algorithm>
#include <atomic>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <mutex>
#include <string>
#include <vector>

#include "MinHook.h"
#include "image.h"
#include "imgui.h"
#include "imgui_impl_dx11.h"
#include "logger.h"

// For testing without the game: fake mouse. Stays 0 in the game.
struct FakeMouse { LONG active, x, y, right, width, height; };
extern "C" __declspec(dllexport) volatile FakeMouse PK_QuickSlotsTestMouse = {};

namespace overlay {
namespace {

using PresentFn  = HRESULT(STDMETHODCALLTYPE*)(IDXGISwapChain*, UINT, UINT);
using Present1Fn = HRESULT(STDMETHODCALLTYPE*)(IDXGISwapChain1*, UINT, UINT, const DXGI_PRESENT_PARAMETERS*);
PresentFn  g_present  = nullptr;
Present1Fn g_present1 = nullptr;
constexpr int kVtPresent = 8, kVtPresent1 = 22;  // positions in the table (fixed)
void* g_targets[2] = {};

constexpr ULONGLONG kDuration = 80;    // no news from the interface for this long: hidden
constexpr ULONGLONG kRedTime = 350, kMessageTime = 2500;

std::atomic<bool> g_drawingOn{false};
std::atomic<int>  g_inProgress{0};
std::atomic_flag  g_busy = ATOMIC_FLAG_INIT;
thread_local bool t_inPresent = false;

std::atomic<ULONGLONG> g_seen{0};
std::atomic<float> g_x{0.955f}, g_y{0.925f}, g_size{1.0f};
std::atomic<bool> g_sideBySide{false};
std::atomic<int> g_width{1280}, g_height{720};  // of the last image drawn

std::mutex g_lock;  // protects what follows
View g_views[kSlots];  // we hold a reference on their icons
bool g_backpackOpen = false;
std::string g_keyText[kSlots];
ULONGLONG g_redSince[kSlots] = {}, g_messageSince = 0;
const char* g_message = nullptr;
int g_messageSlot = 0;

template <class T> void FreeAll(T*& p) {
    if (p) { p->Release(); p = nullptr; }
}

// --- Places ---------------------------------------------------------------

struct Zone { float x0, y0, x1, y1, scale; };

// Same calculation for the drawing and for the mouse. The last slot is at the chosen place; the
// first one is above it, or on its left. Always whole on the screen.
Zone Place(int slot, float w, float h) {
    const float e = std::max(0.3f, std::min(w / 1280.0f, h / 720.0f) * g_size);
    const float side = std::round(78.0f * e), step = side + std::round(14.0f * e);
    const float badge = 10.0f * e;  // the key goes a little beyond the corner
    const bool row = g_sideBySide;
    const float before = step * (kSlots - 1);
    const float minX = row ? before : 0.0f, minY = (row ? 0.0f : before) + badge;
    const float x = std::max(minX, std::min(g_x * w - side * 0.5f, w - side - badge));
    const float y = std::max(minY, std::min(g_y * h - side * 0.5f, h - side));
    const float back = step * (kSlots - 1 - slot);
    const float x0 = std::floor(row ? x - back : x), y0 = std::floor(row ? y : y - back);
    return {x0, y0, x0 + side, y0 + side, e};
}

// Name of a key, as written on this keyboard, short enough for the badge.
std::string KeyText(const pk::Keys& keys) {
    const pk::KeyName* k = keys.key[0] ? keys.key[0] : keys.key[1];
    if (!k) return "";
    if (k->scan) {
        const UINT vk = MapVirtualKeyW(k->scan, MAPVK_VSC_TO_VK);
        const UINT c = MapVirtualKeyW(vk, MAPVK_VK_TO_CHAR) & 0x7FFF;
        if (c > 32 && c < 256) {
            const wchar_t wide[2] = {(wchar_t)c, 0};
            char text[8] = {};
            WideCharToMultiByte(CP_UTF8, 0, wide, -1, text, sizeof(text), nullptr, nullptr);
            return text;
        }
        return k->name;
    }
    std::string s = k->name;
    const std::pair<const char*, const char*> shorter[] = {
        {"MouseButton", "M"}, {"MouseLeft", "LMB"}, {"MouseRight", "RMB"}, {"MouseMiddle", "MMB"}, {"LeftShift", "Shift"},
        {"RightShift", "RShift"}, {"LeftCtrl", "Ctrl"}, {"RightCtrl", "RCtrl"}, {"LeftAlt", "Alt"}, {"RightAlt", "RAlt"},
        {"Numpad", "Num"}, {"CapsLock", "Caps"}, {"Arrow", ""}};
    for (const auto& p : shorter)
        if (s.compare(0, strlen(p.first), p.first) == 0) return p.second + s.substr(strlen(p.first));
    return s;
}

// --- Drawing --------------------------------------------------------------

ID3D11Device*        g_device  = nullptr;
ID3D11DeviceContext* g_context = nullptr;
ID3D11BlendState*    g_multiplied = nullptr;  // for colors already multiplied by the opacity
int g_errors = 0;

void TurnOff(const char* reason) {
    if (g_drawingOn.exchange(false)) LOG_ERROR("Slots hidden: %s. The keys still work.", reason);
}

// Picture of the slot, at its exact size on screen.
::Image g_slotImage;
ID3D11ShaderResourceView* g_slotView = nullptr;
int g_slotSide = 0;

bool LoadSlotImage() {
    HMODULE self = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       (LPCWSTR)&LoadSlotImage, &self);
    HRSRC r = FindResourceW(self, MAKEINTRESOURCEW(101), (LPCWSTR)RT_RCDATA);
    HGLOBAL g = r ? LoadResource(self, r) : nullptr;
    void* bytes = g ? LockResource(g) : nullptr;
    if (!bytes) return false;
    IWICImagingFactory* factory = nullptr;
    IWICStream* stream = nullptr;
    IWICBitmapDecoder* decoder = nullptr;
    IWICBitmapFrameDecode* frame = nullptr;
    IWICFormatConverter* rgba = nullptr;
    UINT w = 0, h = 0;
    bool ok = SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory))) &&
              SUCCEEDED(factory->CreateStream(&stream)) &&
              SUCCEEDED(stream->InitializeFromMemory((BYTE*)bytes, SizeofResource(self, r))) &&
              SUCCEEDED(factory->CreateDecoderFromStream(stream, nullptr, WICDecodeMetadataCacheOnDemand, &decoder)) &&
              SUCCEEDED(decoder->GetFrame(0, &frame)) && SUCCEEDED(factory->CreateFormatConverter(&rgba)) &&
              SUCCEEDED(rgba->Initialize(frame, GUID_WICPixelFormat32bppRGBA, WICBitmapDitherTypeNone, nullptr, 0,
                                         WICBitmapPaletteTypeCustom)) &&
              SUCCEEDED(rgba->GetSize(&w, &h)) && w && h;
    if (ok) {
        g_slotImage.width_ = (int)w;
        g_slotImage.height_ = (int)h;
        g_slotImage.rgba.resize((size_t)w * h * 4);
        ok = SUCCEEDED(rgba->CopyPixels(nullptr, w * 4, (UINT)g_slotImage.rgba.size(), g_slotImage.rgba.data()));
    }
    FreeAll(rgba);
    FreeAll(frame);
    FreeAll(decoder);
    FreeAll(stream);
    FreeAll(factory);
    if (!ok) g_slotImage = {};
    return ok;
}

ID3D11ShaderResourceView* SlotPicture(int side) {
    if (g_slotSide == side) return g_slotView;
    FreeAll(g_slotView);
    g_slotSide = side;  // also after a failure: do not try again on every frame
    if (!g_slotImage.width_) return nullptr;
    const ::Image im = side < g_slotImage.width_ ? Reduce(g_slotImage, side, side) : g_slotImage;
    D3D11_TEXTURE2D_DESC d = {};
    d.Width = (UINT)im.width_;
    d.Height = (UINT)im.height_;
    d.MipLevels = d.ArraySize = 1;
    d.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    d.SampleDesc.Count = 1;
    d.Usage = D3D11_USAGE_IMMUTABLE;
    d.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    const D3D11_SUBRESOURCE_DATA contents = {im.rgba.data(), d.Width * 4, 0};
    ID3D11Texture2D* t = nullptr;
    if (SUCCEEDED(g_device->CreateTexture2D(&d, &contents, &t))) g_device->CreateShaderResourceView(t, nullptr, &g_slotView);
    FreeAll(t);
    return g_slotView;
}

void CloseImGui() {
    FreeAll(g_slotView);
    g_slotSide = 0;
    FreeAll(g_multiplied);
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
    D3D11_BLEND_DESC b = {};
    b.RenderTarget[0].BlendEnable = TRUE;
    b.RenderTarget[0].SrcBlend = b.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE;
    b.RenderTarget[0].DestBlend = b.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA;
    b.RenderTarget[0].BlendOp = b.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
    b.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    if (FAILED(g_device->CreateBlendState(&b, &g_multiplied))) return false;
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.LogFilename = nullptr;
    io.ConfigFlags |= ImGuiConfigFlags_NoMouse | ImGuiConfigFlags_NoKeyboard | ImGuiConfigFlags_NoMouseCursorChange;
    char win[MAX_PATH] = {0};
    GetWindowsDirectoryA(win, MAX_PATH);
    const std::string font = std::string(win) + "\\Fonts\\georgiab.ttf";
    if (GetFileAttributesA(font.c_str()) == INVALID_FILE_ATTRIBUTES || !io.Fonts->AddFontFromFileTTF(font.c_str()))
        io.Fonts->AddFontDefaultVector();
    return ImGui_ImplDX11_Init(g_device, g_context);
}

void UseMultiplied(const ImDrawList*, const ImDrawCmd*) {
    const float factor[4] = {};
    g_context->OMSetBlendState(g_multiplied, factor, 0xFFFFFFFF);
}

struct Frame {  // what Draw needs, copied so that the interface thread never waits for it
    View views[kSlots];
    std::string key[kSlots];
    bool red[kSlots] = {};
    bool backpackOpen = false;
    const char* message = nullptr;
    int messageSlot = 0;
};

void CutCorners(ImDrawList* dl, const Zone& z, float inset, ImU32 color, float line = 0) {
    const float c = 5.0f * z.scale, x0 = z.x0 + inset, y0 = z.y0 + inset, x1 = z.x1 - inset, y1 = z.y1 - inset;
    const ImVec2 p[8] = {{x0 + c, y0}, {x1 - c, y0}, {x1, y0 + c}, {x1, y1 - c}, {x1 - c, y1}, {x0 + c, y1}, {x0, y1 - c}, {x0, y0 + c}};
    if (line > 0) dl->AddPolyline(p, 8, color, ImDrawFlags_Closed, line);
    else dl->AddConvexPolyFilled(p, 8, color);
}

void Outlined(ImDrawList* dl, float size, ImVec2 at, const char* text, float edge) {
    ImFont* f = ImGui::GetFont();
    for (int y = -1; y <= 1; ++y)
        for (int x = -1; x <= 1; ++x)
            if (x || y) dl->AddText(f, size, ImVec2(at.x + x * edge, at.y + y * edge), IM_COL32(40, 28, 18, 255), text);
    dl->AddText(f, size, at, IM_COL32(255, 255, 255, 255), text);
}

void DrawSlot(ImDrawList* dl, const Zone& z, const View& v, const std::string& key, bool red) {
    const float e = z.scale, side = z.x1 - z.x0;
    ImFont* f = ImGui::GetFont();
    if (ID3D11ShaderResourceView* picture = SlotPicture((int)side)) {
        dl->AddImage((ImTextureID)(intptr_t)picture, ImVec2(z.x0, z.y0), ImVec2(z.x1, z.y1));
    } else {
        CutCorners(dl, z, 0, IM_COL32(101, 65, 6, 255));
        CutCorners(dl, z, 3.5f * e, IM_COL32(232, 226, 209, 255));
    }
    const float edge = side * 0.05f;  // border of the picture
    const bool available = v.count > 0;
    if (v.icon) {
        const float in = side * 0.09f;
        const int light = available ? 255 : 90;  // the opacity follows: colors are already multiplied by it
        dl->AddCallback(UseMultiplied, nullptr);
        dl->AddImage((ImTextureID)(intptr_t)v.icon, ImVec2(z.x0 + in, z.y0 + in), ImVec2(z.x1 - in, z.y1 - in),
                     ImVec2(v.uv[0], v.uv[1]), ImVec2(v.uv[2], v.uv[3]), IM_COL32(light, light, light, light));
        dl->AddCallback(ImGui::GetPlatformIO().DrawCallback_ResetRenderState, nullptr);
    }
    if (v.cooldown > 0) {
        const float top = z.y0 + edge, bottom = z.y1 - edge;
        dl->AddRectFilled(ImVec2(z.x0 + edge, bottom - (bottom - top) * std::min(1.0f, v.cooldown)), ImVec2(z.x1 - edge, bottom),
                          IM_COL32(45, 35, 25, 120));
    }
    if (red) CutCorners(dl, z, edge, IM_COL32(200, 30, 20, 110));
    if (v.inHand) CutCorners(dl, z, 1.5f * e, IM_COL32(255, 205, 70, 255), 3.0f * e);
    else if (v.hover) CutCorners(dl, z, 1.5f * e, IM_COL32(255, 245, 215, 255), 2.0f * e);

    if (v.filled) {
        char text[16];
        snprintf(text, sizeof(text), "%d", v.count);
        const float body = 18.0f * e;
        const ImVec2 t = f->CalcTextSizeA(body, FLT_MAX, 0.0f, text);
        Outlined(dl, body, ImVec2(z.x1 - edge - t.x - 3.0f * e, z.y1 - edge - t.y - 1.0f * e), text, std::max(1.0f, e));
    }
    if (!key.empty()) {
        const float body = 14.0f * e, high = 18.0f * e;
        const ImVec2 t = f->CalcTextSizeA(body, FLT_MAX, 0.0f, key.c_str());
        const float wide = std::max(high, t.x + 8.0f * e);
        const float x1 = z.x1 + 8.0f * e, y0 = z.y0 - 6.0f * e;
        dl->AddRectFilled(ImVec2(x1 - wide, y0), ImVec2(x1, y0 + high), IM_COL32(110, 100, 90, 255), 3.0f * e);
        dl->AddRectFilled(ImVec2(x1 - wide + e, y0 + e), ImVec2(x1 - e, y0 + high - e), IM_COL32(236, 230, 218, 255), 2.5f * e);
        dl->AddText(f, body, ImVec2(x1 - (wide + t.x) * 0.5f, y0 + (high - t.y) * 0.5f), IM_COL32(60, 46, 34, 255), key.c_str());
    }
}

void Draw(float w, float h, const Frame& frame) {
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    const char* message = frame.message;
    int at = frame.messageSlot;
    for (int i = 0; i < kSlots; ++i) {
        DrawSlot(dl, Place(i, w, h), frame.views[i], frame.key[i], frame.red[i]);
        if (!message && frame.backpackOpen && frame.views[i].hover) {
            message = frame.views[i].filled ? "Right-click to empty" : "Drag a potion or a scroll here";
            at = i;
        }
    }
    if (!message) return;
    // On the left of the slot, or on its right if there is no room.
    const Zone z = Place(at, w, h);
    ImFont* f = ImGui::GetFont();
    const float body = 17.0f * z.scale, margin = 6.0f * z.scale, gap = 14.0f * z.scale;
    const ImVec2 t = f->CalcTextSizeA(body, FLT_MAX, 0.0f, message);
    const float first = Place(0, w, h).x0;
    float x = first - gap - margin - t.x;
    if (x < margin) x = Place(kSlots - 1, w, h).x1 + gap + margin;
    const float y = (z.y0 + z.y1 - t.y) * 0.5f;
    dl->AddRectFilled(ImVec2(x - margin, y - margin * 0.5f), ImVec2(x + t.x + margin, y + t.y + margin * 0.5f), IM_COL32(40, 30, 24, 225), 5.0f * z.scale);
    dl->AddText(f, body, ImVec2(x, y), IM_COL32(250, 244, 228, 255), message);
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
    if (++g_errors == 1) LOG_WARN("Slots: %s failed (0x%08lX), retrying.", what, (unsigned long)hr);
    if (g_errors >= 30) TurnOff("too many errors in a row");
}

void DrawImage(IDXGISwapChain* sc, const Frame& frame) {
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
    g_width = (int)desc.Width;
    g_height = (int)desc.Height;

    ImGuiIO& io = ImGui::GetIO();
    io.DisplaySize = ImVec2((float)desc.Width, (float)desc.Height);
    io.DeltaTime = 1.0f / 60.0f;
    ImGui_ImplDX11_NewFrame();
    ImGui::NewFrame();
    Draw(io.DisplaySize.x, io.DisplaySize.y, frame);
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

void DrawGuarded(IDXGISwapChain* sc, const Frame& frame) {
    __try {
        DrawImage(sc, frame);
    } __except (Filter(GetExceptionCode())) {
        TurnOff("internal error");
    }
}

void BeforePresentCall(IDXGISwapChain* sc, UINT flags) {
    if (!g_drawingOn || (flags & DXGI_PRESENT_TEST) || GetTickCount64() - g_seen > kDuration) return;
    if (g_busy.test_and_set(std::memory_order_acquire)) return;
    Frame frame;
    {
        std::lock_guard<std::mutex> lock(g_lock);
        const ULONGLONG now = GetTickCount64();
        for (int i = 0; i < kSlots; ++i) {
            frame.views[i] = g_views[i];
            if (frame.views[i].icon) frame.views[i].icon->AddRef();
            frame.key[i] = g_keyText[i];
            frame.red[i] = now - g_redSince[i] < kRedTime;
        }
        frame.backpackOpen = g_backpackOpen;
        if (g_message && now - g_messageSince < kMessageTime) { frame.message = g_message; frame.messageSlot = g_messageSlot; }
    }
    DrawGuarded(sc, frame);
    for (View& v : frame.views) FreeAll(v.icon);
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
    wc.lpszClassName = L"PkQuickSlotsDummyWindow";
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
        LOG_ERROR("Slots: could not hook Present (%s).", MH_StatusToString(st));
        return false;
    }
    hooked = target_;
    return true;
}

}  // namespace

bool Install() {
    void *present, *present1;
    if (!FindPresent(present, present1)) {
        LOG_ERROR("Slots: Present not found.");
        return false;
    }
    if (!LoadSlotImage()) LOG_WARN("Picture of the slot not readable: using a drawn one.");
    if (!Hook(present, (void*)&OnPresent, (void**)&g_present, g_targets[0])) return false;
    if (present1 && present1 != present) Hook(present1, (void*)&OnPresent1, (void**)&g_present1, g_targets[1]);
    g_drawingOn = true;
    return true;
}

void Remove() {
    g_drawingOn = false;
    for (void*& c : g_targets)
        if (c) { MH_DisableHook(c); c = nullptr; }
    for (int i = 0; i < 100 && g_inProgress > 0; ++i) Sleep(5);
    if (g_inProgress == 0) CloseImGui();
    std::lock_guard<std::mutex> lock(g_lock);
    for (View& v : g_views) FreeAll(v.icon);
}

void Adjust(const settings::Settings& s) {
    g_x = s.x;
    g_y = s.y;
    g_size = s.size;
    g_sideBySide = s.sideBySide;
    std::lock_guard<std::mutex> lock(g_lock);
    for (int i = 0; i < kSlots; ++i) g_keyText[i] = KeyText(s.key[i]);
}

void Show(const View (&views)[kSlots], bool backpackOpen) {
    std::lock_guard<std::mutex> lock(g_lock);
    for (int i = 0; i < kSlots; ++i) {
        if (views[i].icon) views[i].icon->AddRef();
        FreeAll(g_views[i].icon);
        g_views[i] = views[i];
    }
    g_backpackOpen = backpackOpen;
    g_seen = GetTickCount64();
}

void Refuse(int slot, const char* reason) {
    std::lock_guard<std::mutex> lock(g_lock);
    g_redSince[slot] = GetTickCount64();
    if (!reason) return;
    g_message = reason;
    g_messageSlot = slot;
    g_messageSince = GetTickCount64();
}

void Accept() {
    std::lock_guard<std::mutex> lock(g_lock);
    g_message = nullptr;
}

int SlotUnderMouse(bool& rightButton) {
    rightButton = false;
    POINT p;
    float w, h;
    if (PK_QuickSlotsTestMouse.active) {
        p = {PK_QuickSlotsTestMouse.x, PK_QuickSlotsTestMouse.y};
        rightButton = PK_QuickSlotsTestMouse.right != 0;
        w = (float)PK_QuickSlotsTestMouse.width;
        h = (float)PK_QuickSlotsTestMouse.height;
    } else {
        const HWND window = GetForegroundWindow();
        DWORD pid = 0;
        RECT r;
        GetWindowThreadProcessId(window, &pid);
        if (pid != GetCurrentProcessId() || !GetCursorPos(&p) || !ScreenToClient(window, &p) || !GetClientRect(window, &r)) return -1;
        w = (float)r.right;
        h = (float)r.bottom;
        rightButton = (GetAsyncKeyState(GetSystemMetrics(SM_SWAPBUTTON) ? VK_LBUTTON : VK_RBUTTON) & 0x8000) != 0;
    }
    if (!g_drawingOn || w <= 0 || h <= 0) return -1;
    for (int i = 0; i < kSlots; ++i) {
        const Zone z = Place(i, w, h);
        if (p.x >= z.x0 && p.x < z.x1 && p.y >= z.y0 && p.y < z.y1) return i;
    }
    return -1;
}

uint32_t IconSize() {
    const Zone z = Place(0, (float)g_width, (float)g_height);
    return (uint32_t)std::max(16.0f, std::round((z.x1 - z.x0) * 0.82f));
}

}  // namespace overlay

void PkQuickSlots_AssertFail(const char* expr, const char* file, int line) {
    LOG_ERROR("ImGui check failed: %s (%s:%d)", expr, file, line);
    RaiseException(0xE0504B53, 0, 0, nullptr);  // caught by DrawGuarded
}
