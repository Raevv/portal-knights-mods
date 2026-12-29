#include "images.h"

#include <windows.h>
#include <d3d11.h>
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <vector>

#include "logger.h"

namespace images {
namespace {

constexpr int kMaxLevels = 10;
constexpr const char* kNames[game::kImageCount] = {"NPC", "merchant", "tutorial", "boss key NPC", "boss key helper", "quest glow"};

struct Loaded {
    uintptr_t source = 0;  // the game's view this copy comes from
    int width = 0, levels = 0;
    ID3D11ShaderResourceView* view[kMaxLevels] = {};  // one per size: full, half, quarter...
};
Loaded g_images[game::kImageCount];

template <class T> void SafeRelease(T*& p) {
    if (p) { p->Release(); p = nullptr; }
}

void Free(Loaded& image) {
    for (auto& v : image.view) SafeRelease(v);
    image = Loaded{};
}

// Reads the pixels of the game's texture, as red, green, blue, opacity.
bool ReadPixels(ID3D11Device* device, ID3D11DeviceContext* context, ID3D11ShaderResourceView* source,
                const game::ImageSource& expected, std::vector<uint8_t>& px) {
    ID3D11Device* owner = nullptr;
    ID3D11Resource* resource = nullptr;
    ID3D11Texture2D *texture = nullptr, *staging = nullptr;
    ID3D11ShaderResourceView* view = nullptr;
    bool ok = false;
    if (SUCCEEDED(source->QueryInterface(__uuidof(ID3D11ShaderResourceView), (void**)&view))) {
        view->GetResource(&resource);
        if (resource && SUCCEEDED(resource->QueryInterface(__uuidof(ID3D11Texture2D), (void**)&texture))) {
            D3D11_TEXTURE2D_DESC d;
            texture->GetDesc(&d);
            const bool rgba = d.Format == DXGI_FORMAT_R8G8B8A8_UNORM || d.Format == DXGI_FORMAT_R8G8B8A8_UNORM_SRGB ||
                              d.Format == DXGI_FORMAT_R8G8B8A8_TYPELESS;
            const bool bgra = d.Format == DXGI_FORMAT_B8G8R8A8_UNORM || d.Format == DXGI_FORMAT_B8G8R8A8_UNORM_SRGB ||
                              d.Format == DXGI_FORMAT_B8G8R8A8_TYPELESS;
            if ((rgba || bgra) && d.Width == expected.width && d.Height == expected.height && d.ArraySize == 1 &&
                d.SampleDesc.Count == 1) {
                d.MipLevels = 1;
                d.Usage = D3D11_USAGE_STAGING;
                d.BindFlags = 0;
                d.MiscFlags = 0;
                d.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
                texture->GetDevice(&owner);
                D3D11_MAPPED_SUBRESOURCE m;
                bool sameDevice = false;
                if (owner && SUCCEEDED(device->CreateTexture2D(&d, nullptr, &staging))) {
                    ID3D11Device* ours = nullptr;
                    staging->GetDevice(&ours);
                    sameDevice = ours == owner;
                    SafeRelease(ours);
                }
                if (sameDevice) {
                    context->CopySubresourceRegion(staging, 0, 0, 0, 0, texture, 0, nullptr);
                    if (SUCCEEDED(context->Map(staging, 0, D3D11_MAP_READ, 0, &m))) {
                        px.resize((size_t)d.Width * d.Height * 4);
                        for (UINT y = 0; y < d.Height; ++y)
                            memcpy(&px[(size_t)y * d.Width * 4], (const char*)m.pData + (size_t)y * m.RowPitch, d.Width * 4);
                        context->Unmap(staging, 0);
                        if (bgra)
                            for (size_t i = 0; i < px.size(); i += 4) std::swap(px[i], px[i + 2]);
                        ok = true;
                    }
                }
            } else {
                LOG_WARN("Unexpected image: %u x %u, DXGI format %d.", d.Width, d.Height, (int)d.Format);
            }
        }
    }
    SafeRelease(staging);
    SafeRelease(owner);
    SafeRelease(texture);
    SafeRelease(resource);
    SafeRelease(view);
    return ok;
}

// Colors already multiplied by the opacity are never brighter than it. Dear ImGui
// expects the plain colors: without this, the edges would be too dark.
bool IsPremultiplied(const std::vector<uint8_t>& px) {
    for (size_t i = 0; i < px.size(); i += 4)
        if (std::max({px[i], px[i + 1], px[i + 2]}) > px[i + 3] + 2) return false;
    return true;
}

bool CreateViews(ID3D11Device* device, const std::vector<uint8_t>& px, int width, int height, bool premultiplied,
                 Loaded& out) {
    // Work with multiplied colors: transparent pixels then have no effect on the average.
    std::vector<float> level(px.size());
    for (size_t i = 0; i < px.size(); i += 4) {
        const float a = px[i + 3] / 255.0f;
        for (int c = 0; c < 3; ++c) level[i + c] = px[i + c] / 255.0f * (premultiplied ? 1.0f : a);
        level[i + 3] = a;
    }
    int w = width, h = height;
    while (out.levels < kMaxLevels) {
        std::vector<uint8_t> bytes((size_t)w * h * 4);
        for (size_t i = 0; i < bytes.size(); i += 4) {
            const float a = level[i + 3];
            for (int c = 0; c < 3; ++c)
                bytes[i + c] = (uint8_t)(std::min(1.0f, a > 0.002f ? level[i + c] / a : 1.0f) * 255.0f + 0.5f);
            bytes[i + 3] = (uint8_t)(std::min(1.0f, a) * 255.0f + 0.5f);
        }
        D3D11_TEXTURE2D_DESC d = {};
        d.Width = w; d.Height = h; d.MipLevels = d.ArraySize = 1;
        d.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        d.SampleDesc.Count = 1;
        d.Usage = D3D11_USAGE_IMMUTABLE;
        d.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        const D3D11_SUBRESOURCE_DATA data = {bytes.data(), (UINT)w * 4, 0};
        ID3D11Texture2D* texture = nullptr;
        if (FAILED(device->CreateTexture2D(&d, &data, &texture))) return false;
        const HRESULT hr = device->CreateShaderResourceView(texture, nullptr, &out.view[out.levels]);
        texture->Release();
        if (FAILED(hr)) return false;
        ++out.levels;
        if (w < 16 || h < 16) break;

        const int nw = w / 2, nh = h / 2;
        std::vector<float> next((size_t)nw * nh * 4);
        for (int y = 0; y < nh; ++y)
            for (int x = 0; x < nw; ++x)
                for (int c = 0; c < 4; ++c) {
                    const size_t i = ((size_t)y * 2 * w + x * 2) * 4 + c;
                    next[((size_t)y * nw + x) * 4 + c] =
                        (level[i] + level[i + 4] + level[i + (size_t)w * 4] + level[i + (size_t)w * 4 + 4]) * 0.25f;
                }
        level.swap(next);
        w = nw; h = nh;
    }
    out.width = width;
    return true;
}

bool Load(ID3D11Device* device, ID3D11DeviceContext* context, const game::ImageSource& from, const char* name, Loaded& out) {
    std::vector<uint8_t> px;
    if (!ReadPixels(device, context, (ID3D11ShaderResourceView*)from.view, from, px)) return false;
    const bool premultiplied = IsPremultiplied(px);
    if (!CreateViews(device, px, (int)from.width, (int)from.height, premultiplied, out)) return false;
    LOG_INFO("Game icon copied: %s, %u x %u%s.", name, from.width, from.height, premultiplied ? ", premultiplied" : "");
    return true;
}

// The address comes from the game's memory. If it is not what we expect, only this image is lost.
bool LoadGuarded(ID3D11Device* device, ID3D11DeviceContext* context, const game::ImageSource& from, const char* name,
                 Loaded& out) {
    __try {
        return Load(device, context, from, name, out);
    } __except (GetExceptionCode() == EXCEPTION_ACCESS_VIOLATION ? EXCEPTION_EXECUTE_HANDLER : EXCEPTION_CONTINUE_SEARCH) {
        return false;
    }
}

}  // namespace

void Update(ID3D11Device* device, ID3D11DeviceContext* context, const game::Snapshot& snap) {
    for (int i = 0; i < game::kImageCount; ++i) {
        const game::ImageSource& from = snap.images[i];
        Loaded& image = g_images[i];
        // In a menu, the last copy is kept: it is still right most of the time.
        if (!from.view || from.view == image.source) continue;
        Free(image);
        if (!LoadGuarded(device, context, from, kNames[i], image)) {
            Free(image);
            LOG_WARN("Could not copy the game icon: %s. A drawn figure replaces it.", kNames[i]);
        }
        image.source = from.view;  // also after a failure: do not try again on every frame
        return;
    }
}

unsigned long long Find(game::Image image, float pixels) {
    const Loaded& i = g_images[(int)image];
    if (!i.levels) return 0;
    int level = 0;
    while (level + 1 < i.levels && (float)(i.width >> (level + 1)) >= pixels) ++level;
    return (unsigned long long)(uintptr_t)i.view[level];
}

void Release() {
    for (Loaded& i : g_images) Free(i);
}

}  // namespace images
