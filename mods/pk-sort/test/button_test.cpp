// Tests the button without the game: a DirectX 11 window, the compass (PK_Compass.dll)
// and PK_Sort.dll loaded together, in the same order as the loader.
#include "fake_game.h"

#include <d3d11.h>
#include <dxgi1_2.h>

struct FakeMouse { LONG active, x, y, lower, width_, height_; };
static volatile FakeMouse* g_mouse = nullptr;
static ID3D11Device* g_dev = nullptr;
static ID3D11DeviceContext* g_ctx = nullptr;
static IDXGISwapChain* g_sc = nullptr;
static bool g_dxState = true;

struct View { int button = 0, red = 0, blue = 0, brown = 0; };  // pixels of the button, pixels of the compass N
static const int kBackground[3] = {64, 115, 166};

static View LookAt(const char* file_ = nullptr) {
    View v;
    ID3D11Texture2D *bb = nullptr, *st = nullptr;
    g_sc->GetBuffer(0, __uuidof(ID3D11Texture2D), (void**)&bb);
    D3D11_TEXTURE2D_DESC td;
    bb->GetDesc(&td);
    td.Usage = D3D11_USAGE_STAGING; td.BindFlags = 0; td.CPUAccessFlags = D3D11_CPU_ACCESS_READ; td.MiscFlags = 0;
    g_dev->CreateTexture2D(&td, nullptr, &st);
    g_ctx->CopyResource(st, bb);
    D3D11_MAPPED_SUBRESOURCE m;
    g_ctx->Map(st, 0, D3D11_MAP_READ, 0, &m);
    std::vector<unsigned char> px((size_t)td.Width * td.Height * 4);
    for (UINT y = 0; y < td.Height; ++y)
        for (UINT x = 0; x < td.Width; ++x) {
            const unsigned char* s = (unsigned char*)m.pData + (size_t)y * m.RowPitch + (size_t)x * 4;
            unsigned char* d = &px[((size_t)y * td.Width + x) * 4];
            d[0] = s[2]; d[1] = s[1]; d[2] = s[0]; d[3] = 255;
            const bool change = abs(s[0] - kBackground[0]) + abs(s[1] - kBackground[1]) + abs(s[2] - kBackground[2]) > 30;
            if (change && y > td.Height / 5) {
                ++v.button;
                if (s[2] > 200 && s[0] < 130) ++v.blue;     // arrows and border of the image
                if (s[0] > 200 && s[2] > 150) ++v.brown;     // light plate
            }
            if (y < td.Height / 5 && s[0] - s[1] > 80) ++v.red;
        }
    g_ctx->Unmap(st, 0);
    if (file_) {
        BITMAPINFOHEADER ih = {sizeof(ih), (LONG)td.Width, -(LONG)td.Height, 1, 32, BI_RGB};
        BITMAPFILEHEADER fileHeader = {0x4D42, (DWORD)(sizeof(fileHeader) + sizeof(ih) + px.size()), 0, 0, sizeof(fileHeader) + sizeof(ih)};
        std::ofstream f(file_, std::ios::binary);
        f.write((char*)&fileHeader, sizeof(fileHeader)); f.write((char*)&ih, sizeof(ih)); f.write((char*)px.data(), px.size());
    }
    st->Release(); bb->Release();
    return v;
}

// One frame of the game: the backpack if it is open, then Present.
static void FrameOnce(bool backpackOpen) {
    Interface(backpackOpen);
    ID3D11Texture2D* bb = nullptr;
    ID3D11RenderTargetView *rtv = nullptr, *after = nullptr;
    g_sc->GetBuffer(0, __uuidof(ID3D11Texture2D), (void**)&bb);
    g_dev->CreateRenderTargetView(bb, nullptr, &rtv);
    const float c[4] = {0.25f, 0.45f, 0.65f, 1};
    g_ctx->ClearRenderTargetView(rtv, c);
    g_ctx->OMSetRenderTargets(1, &rtv, nullptr);
    if (FAILED(g_sc->Present(0, 0))) g_dxState = false;
    g_ctx->OMGetRenderTargets(1, &after, nullptr);
    if (after != rtv) g_dxState = false;
    if (after) after->Release();
    g_ctx->OMSetRenderTargets(0, nullptr, nullptr);
    rtv->Release(); bb->Release();
    MSG msg;
    while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&msg);
    Sleep(2);
}
static void RunFrames(int n, bool isOpen = true) { while (n-- > 0) FrameOnce(isOpen); }
static void Mouse(int x, int y, bool lower) { g_mouse->x = x; g_mouse->y = y; g_mouse->lower = lower; RunFrames(3); }

int main() {
    CreateDirectoryA("mods", nullptr);
    CreateDirectoryA("mods\\config", nullptr);
    CreateDirectoryA("mods\\logs", nullptr);
    DeleteFileA("mods\\logs\\pk_sort.log");
    DeleteFileA("mods\\config\\pk_sort.ini");
    const char* kImage = "mods\\config\\pk_sort_button.png";
    DeleteFileA(kImage);
    PrepareFakeGame();
    // Camera, so that the compass shows up: looking north.
    Put(g_client, 0x59C20, Ptr(g_block));
    const float cam[3][4] = {{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}};
    memcpy((char*)g_client.data() + 0x59C50, cam, sizeof(cam));
    Put(g_state, 0x90, Ptr(g_client.data()));

    WNDCLASSW wc = {};
    wc.lpfnWndProc = DefWindowProcW;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"PkSortButtonTest";
    RegisterClassW(&wc);
    HWND w = CreateWindowExW(WS_EX_NOACTIVATE, wc.lpszClassName, L"Button test", WS_POPUP, 40, 40, 1280, 720, nullptr, nullptr, wc.hInstance, nullptr);
    ShowWindow(w, SW_SHOWNOACTIVATE);
    DXGI_SWAP_CHAIN_DESC d = {};
    d.BufferCount = 1;
    d.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    d.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    d.OutputWindow = w;
    d.SampleDesc.Count = 1;
    d.Windowed = TRUE;
    if (FAILED(D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, &d, &g_sc, &g_dev, nullptr, &g_ctx))) {
        printf("FAILED DirectX 11\n");
        return 1;
    }
    unsigned char* present = (*(unsigned char***)g_sc)[8];
    unsigned char byteCount[16];
    memcpy(byteCount, present, 16);

    HMODULE hud = LoadLibraryA("PK_Compass.dll");
    if (hud) ((bool (*)())GetProcAddress(hud, "PK_ModInit"))();
    else printf("(PK_Compass.dll missing: living together not tested)\n");
    FillIn();
    Launch();
    g_mouse = (volatile FakeMouse*)GetProcAddress(g_dll, "PK_SortTestMouse");
    g_mouse->width_ = 1280; g_mouse->height_ = 720; g_mouse->x = 100; g_mouse->y = 400;
    g_mouse->active = 1;

    RunFrames(120, false);
    View v = LookAt();
    Check("backpack closed: no button", v.button == 0);
    if (hud) Check("the compass shows up", v.red > 10);
    RunFrames(20);
    v = LookAt("button_visible.bmp");
    Check("backpack open: button visible", v.button > 2500);
    if (hud) Check("the compass too", v.red > 10);
    Check("button settings added", Ini("Button") == "1" && Ini("ButtonX") == "0.90");
    // The rest of the test measures the button at a place of its own.
    for (auto& s : {std::pair<const char*, const char*>{"ButtonX", "0.95"}, {"ButtonY", "0.5"}, {"ButtonSize", "1.0"}})
        WritePrivateProfileStringA("Sort", s.first, s.second, ".\\mods\\config\\pk_sort.ini");
    Sleep(1300);
    RunFrames(20);

    const int x = 1216, y = 360;
    const auto before = Totals();
    Mark();
    Mouse(300, 300, true); Mouse(300, 300, false);
    Check("click elsewhere: nothing", g_received == 0 && !Says("SORT"));
    Mouse(x, y, false);
    LookAt("button_hover.bmp");
    Check("hover only: nothing", g_received == 0);
    Mouse(x, y, true); Mouse(300, 300, false);
    Check("pressed then released elsewhere: nothing", g_received == 0);
    Mouse(300, 300, true); Mouse(x, y, true); Mouse(x, y, false);
    Check("item dropped on the button: nothing", g_received == 0 && !Says("SORT"));
    Sleep(1000); RunFrames(3);
    Mark();
    Mouse(x, y, true); Mouse(x, y, false);
    Check("click on the button: sorting starts", Says("SORT: start"));
    for (int i = 0; i < 1500 && !Says("SORT: SUCCESS") && !Says("SORT: stopped") && !Says("SORT: ITEM TOTALS"); ++i) FrameOnce(true);
    Check("sorting succeeded, totals unchanged", Says("SORT: SUCCESS") && Totals() == before && g_overwrites == 0 && g_outsideBackpack == 0);

    Put<uint32_t>(g_uiData, 0x1D8, 5);
    RunFrames(5);
    Check("other tab: hidden", LookAt().button == 0);
    Put<uint32_t>(g_uiData, 0x1D8, 0);
    Put<uint32_t>(g_hud, 0, 1);
    RunFrames(5);
    Check("creative mode: hidden", LookAt().button == 0);
    Put<uint32_t>(g_hud, 0, 0);
    RunFrames(5);
    Check("back in the backpack: visible", LookAt().button > 2500);
    RunFrames(1, false);
    Check("closing: hidden from the first frame without the backpack", LookAt().button == 0);

    // Opening: 0.2 s. Tab change: 0.3 s.
    const int64_t start = g_time + 1000000000;
    Put<int64_t>(g_bagUi, 0x00, start);
    Put<int64_t>(g_bagUi, 0xE8, start);
    bool tot = false;
    for (int ms = 0; ms < 200; ms += 20) {
        TimeNow(start + ms * 1000000LL);
        RunFrames(1);
        tot = tot || LookAt().button > 0;
    }
    Check("opening: hidden during the whole animation", !tot);
    TimeNow(start + 200000000);
    RunFrames(1);
    Check("opening: visible as soon as the animation ends", LookAt().button > 2500);
    Put<int64_t>(g_bagUi, 0xE8, g_time);
    Put<int32_t>(g_bagUi, 0xF0, -1);
    const int64_t tab = g_time;
    TimeNow(tab + 290000000);
    RunFrames(1);
    const bool during = LookAt().button > 0;
    TimeNow(tab + 300000000);
    RunFrames(1);
    Check("tab change: visible after 0.3 s", !during && LookAt().button > 2500);
    Put<int32_t>(g_bagUi, 0xF0, 0);

    // The game announces the next screen before changing.
    Put<uint32_t>(g_uiData, 0x1DC, 0x1B);
    RunFrames(1);
    Check("closing announced: hidden at once", LookAt().button == 0);
    Put<uint32_t>(g_uiData, 0x1DC, 0);
    int absent = 0;
    for (int i = 0; i < 60; ++i) { RunFrames(1); absent += LookAt().button == 0; }
    Check("backpack open: no flickering", absent == 0);

    SetWindowPos(w, nullptr, 0, 0, 1920, 1080, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    Check("resizing accepted", SUCCEEDED(g_sc->ResizeBuffers(0, 1920, 1080, DXGI_FORMAT_UNKNOWN, 0)));
    g_mouse->width_ = 1920; g_mouse->height_ = 1080;
    RunFrames(10);
    Check("button larger at 1920 x 1080", LookAt("button_1080.bmp").button > 6000);

    // User image, added while the game is running.
    Mark();
    Check("copy of the image", CopyFileA(BUTTON_IMAGE, kImage, FALSE) != 0);
    SetFileAttributesA(kImage, FILE_ATTRIBUTE_NORMAL);
    Sleep(900); RunFrames(5);
    v = LookAt("image_1080.bmp");
    Check("image shown instead of the plate", Says("Button image loaded") && v.blue > 700 && v.brown == 0 && v.button > 4000 && v.button < 5400);
    g_bag[0] = {2052, 3}; g_bag[28] = {1704, 2}; g_bag[27] = {2052, 4};
    Sleep(1000); RunFrames(3);
    Mark();
    Mouse(1824 - 45, 540, true); Mouse(1824 - 45, 540, false);
    Check("click right next to the image: nothing", !Says("SORT"));
    Mouse(1824 + 30, 540, false);
    LookAt("image_hover.bmp");
    Mouse(1824 + 30, 540, true); Mouse(1824 + 30, 540, false);
    Check("click on the image: sorting starts", Says("SORT: start"));
    for (int i = 0; i < 1500 && !Says("SORT: SUCCESS") && !Says("SORT: stopped") && !Says("SORT: ITEM TOTALS"); ++i) FrameOnce(true);
    Check("sorting succeeded with the image", Says("SORT: SUCCESS"));
    g_sc->ResizeBuffers(0, 1280, 720, DXGI_FORMAT_UNKNOWN, 0);
    g_mouse->width_ = 1280; g_mouse->height_ = 720;
    RunFrames(5);
    v = LookAt("image_720.bmp");
    Check("image reduced at 1280 x 720", v.blue > 250 && v.button > 1700 && v.button < 2400);
    g_sc->ResizeBuffers(0, 1920, 1080, DXGI_FORMAT_UNKNOWN, 0);
    g_mouse->width_ = 1920; g_mouse->height_ = 1080;
    { std::ofstream f(kImage, std::ios::binary); f << "not an image"; }
    Sleep(900); RunFrames(5);
    v = LookAt();
    Check("unreadable file: the plate comes back", v.blue == 0 && v.brown > 3000);
    CopyFileA(BUTTON_IMAGE, kImage, FALSE);
    Sleep(900); RunFrames(5);

    WritePrivateProfileStringA("Sort", "Enabled", "0", ".\\mods\\config\\pk_sort.ini");
    Sleep(700); RunFrames(5);
    v = LookAt("image_disabled.bmp");
    Check("sorting disabled: gray image", v.blue == 0 && v.brown == 0 && v.button > 3000);
    Mark();
    Mouse(1824, 540, true); Mouse(1824, 540, false);
    Check("Enabled=0: the button does nothing", !Says("SORT: start"));
    WritePrivateProfileStringA("Sort", "Button", "0", ".\\mods\\config\\pk_sort.ini");
    Sleep(700); RunFrames(5);
    Check("Button=0: hidden", LookAt().button == 0);
    Check("the game's DirectX state is intact", g_dxState);

    // The loader stops the mods in reverse order.
    ((void (*)())GetProcAddress(g_dll, "PK_ModShutdown"))();
    FreeLibrary(g_dll);
    RunFrames(10, false);
    if (hud) {
        Check("PK_Sort stopped: the compass goes on", LookAt().red > 10);
        ((void (*)())GetProcAddress(hud, "PK_ModShutdown"))();
        FreeLibrary(hud);
    }
    RunFrames(5, false);
    Check("Present restored exactly", memcmp(byteCount, present, 16) == 0);
    printf(g_failCount ? "%d failure(s)\n" : "All button tests pass.\n", g_failCount);
    return g_failCount ? 1 : 0;
}
