#include "capture.h"
#include <windows.h>
#include <wincodec.h>
#include <atomic>
#include <thread>
#include <vector>
#include "logger.h"
#include "renderer.h"

namespace {
struct Step { const wchar_t* name; bool applied; int view; int solo; int wait; };
const Step kSteps[] = {
    {L"01-effects-on", true, -1, 0, 30}, {L"02-effects-off", false, -1, 0, 4},
    {L"03-only-occlusion", true, -1, 1, 4}, {L"04-only-bounce", true, -1, 2, 4}, {L"05-only-shadow-color", true, -1, 3, 4},
    {L"06-only-fog", true, -1, 4, 4}, {L"07-only-blur", true, -1, 5, 4}, {L"08-only-god-rays", true, -1, 6, 4},
    {L"10-depth", true, 1, 0, 4}, {L"11-normals", true, 2, 0, 4}, {L"12-occlusion", true, 3, 0, 4}, {L"13-bounce", true, 4, 0, 4},
    {L"14-sunlight", true, 5, 0, 4}, {L"15-fog", true, 6, 0, 4}, {L"16-blur", true, 7, 0, 4}, {L"17-sky-color", true, 8, 0, 4},
    {L"18-world-grid", true, 9, 0, 4}, {L"19-history", true, 10, 0, 4},
    {L"20-god-rays", true, 11, 0, 4}, {L"21-exposure", true, 12, 0, 4}, {L"22-only-exposure", true, -1, 7, 4},
    {L"23-bloom", true, 13, 0, 4}, {L"24-only-bloom", true, -1, 8, 4}};
constexpr int kCount = sizeof(kSteps) / sizeof(kSteps[0]);
int g_step = -1, g_wait = 0;
std::wstring g_dir, g_stamp;
std::atomic<int> g_writing{0};

void Apply(int i) {
    if (i < 0) { renderer::SetApplied(true); renderer::SetOverrideView(-1); renderer::SetSolo(0); return; }
    renderer::SetApplied(kSteps[i].applied); renderer::SetOverrideView(kSteps[i].view); renderer::SetSolo(kSteps[i].solo);
    g_wait = kSteps[i].wait;
}

bool WritePng(const std::wstring& path, UINT w, UINT h, std::vector<BYTE>& bgra) {
    const HRESULT co = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    IWICImagingFactory* f = nullptr; IWICStream* s = nullptr; IWICBitmapEncoder* e = nullptr; IWICBitmapFrameEncode* fr = nullptr;
    WICPixelFormatGUID pf = GUID_WICPixelFormat32bppBGR;
    bool ok = SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&f))) &&
              SUCCEEDED(f->CreateStream(&s)) && SUCCEEDED(s->InitializeFromFilename(path.c_str(), GENERIC_WRITE)) &&
              SUCCEEDED(f->CreateEncoder(GUID_ContainerFormatPng, nullptr, &e)) && SUCCEEDED(e->Initialize(s, WICBitmapEncoderNoCache)) &&
              SUCCEEDED(e->CreateNewFrame(&fr, nullptr)) && SUCCEEDED(fr->Initialize(nullptr)) && SUCCEEDED(fr->SetSize(w, h)) &&
              SUCCEEDED(fr->SetPixelFormat(&pf));
    if (ok && pf == GUID_WICPixelFormat24bppBGR) {
        const UINT stride = (w * 3 + 3) & ~3u;
        std::vector<BYTE> t((size_t)stride * h);
        for (UINT y = 0; y < h; ++y) for (UINT x = 0; x < w; ++x) memcpy(&t[(size_t)y * stride + x * 3], &bgra[((size_t)y * w + x) * 4], 3);
        ok = SUCCEEDED(fr->WritePixels(h, stride, (UINT)t.size(), t.data()));
    } else if (ok) ok = SUCCEEDED(fr->WritePixels(h, w * 4, (UINT)bgra.size(), bgra.data()));
    ok = ok && SUCCEEDED(fr->Commit()) && SUCCEEDED(e->Commit());
    if (fr) fr->Release();
    if (e) e->Release();
    if (s) s->Release();
    if (f) f->Release();
    if (SUCCEEDED(co)) CoUninitialize();
    return ok;
}

bool Grab(ID3D11Device* dev, ID3D11DeviceContext* ctx, ID3D11Texture2D* bb, const std::wstring& path) {
    D3D11_TEXTURE2D_DESC d; bb->GetDesc(&d);
    const bool rgba = d.Format == DXGI_FORMAT_R8G8B8A8_UNORM || d.Format == DXGI_FORMAT_R8G8B8A8_UNORM_SRGB || d.Format == DXGI_FORMAT_R8G8B8A8_TYPELESS;
    const bool bgr = d.Format == DXGI_FORMAT_B8G8R8A8_UNORM || d.Format == DXGI_FORMAT_B8G8R8A8_UNORM_SRGB || d.Format == DXGI_FORMAT_B8G8R8A8_TYPELESS;
    if ((!rgba && !bgr) || d.SampleDesc.Count != 1) { LOG_WARN("Capture: screen format %d is not supported.", (int)d.Format); return false; }
    d.Usage = D3D11_USAGE_STAGING; d.BindFlags = 0; d.CPUAccessFlags = D3D11_CPU_ACCESS_READ; d.MiscFlags = 0;
    ID3D11Texture2D* st = nullptr;
    if (FAILED(dev->CreateTexture2D(&d, nullptr, &st))) return false;
    ctx->CopyResource(st, bb);
    D3D11_MAPPED_SUBRESOURCE m;
    const bool ok = SUCCEEDED(ctx->Map(st, 0, D3D11_MAP_READ, 0, &m));
    if (ok) {
        std::vector<BYTE> px((size_t)d.Width * d.Height * 4);
        for (UINT y = 0; y < d.Height; ++y) {
            memcpy(&px[(size_t)y * d.Width * 4], (BYTE*)m.pData + (size_t)y * m.RowPitch, (size_t)d.Width * 4);
            if (rgba) for (UINT x = 0; x < d.Width; ++x) std::swap(px[((size_t)y * d.Width + x) * 4], px[((size_t)y * d.Width + x) * 4 + 2]);
        }
        ctx->Unmap(st, 0);
        ++g_writing;
        std::thread([path, w = d.Width, h = d.Height, px = std::move(px)]() mutable {
            if (!WritePng(path, w, h, px)) LOG_WARN("Capture could not be written: %ls", path.c_str());
            --g_writing;
        }).detach();
    }
    st->Release();
    return ok;
}
}  // namespace

namespace capture {
void Start(const std::wstring& dir) {
    if (g_step >= 0) return;
    g_dir = dir;
    CreateDirectoryW(dir.c_str(), nullptr);
    SYSTEMTIME t; GetLocalTime(&t);
    wchar_t b[64]; swprintf_s(b, L"%04d%02d%02d-%02d%02d%02d", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
    g_stamp = b; g_step = 0;
    Apply(0);
    LOG_INFO("Capture series %ls started.", b);
}
bool Running() { return g_step >= 0; }
void OnPresent(ID3D11Device* dev, ID3D11DeviceContext* ctx, ID3D11Texture2D* bb) {
    if (g_step < 0 || --g_wait > 0) return;
    if (!Grab(dev, ctx, bb, g_dir + L"\\" + g_stamp + L"-" + kSteps[g_step].name + L".png") || ++g_step >= kCount) {
        LOG_INFO("Capture series %ls finished (%d images).", g_stamp.c_str(), g_step);
        g_step = -1;
    }
    Apply(g_step);
}
void Finish() { for (int i = 0; i < 400 && g_writing > 0; ++i) Sleep(10); }
}
