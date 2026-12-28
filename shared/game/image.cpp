#include "image.h"

#include <windows.h>
#include <wincodec.h>
#include <algorithm>

namespace {
template <class T> struct Com {
    T* p = nullptr;
    ~Com() { if (p) p->Release(); }
    T** operator&() { return &p; }
    T* operator->() { return p; }
};

// Keeps the visible part. A few lone pixels at the edge do not count.
void Crop(Image& im) {
    const int w = im.width_, h = im.height_;
    std::vector<int> columns(w), rows(h);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
            if (im.rgba[((size_t)y * w + x) * 4 + 3] > 128) { ++columns[x]; ++rows[y]; }
    const int minColumn = 1 + h / 100, minRow = 1 + w / 100;
    int x0 = 0, x1 = w, y0 = 0, y1 = h;
    while (x0 < x1 && columns[x0] < minColumn) ++x0;
    while (x1 > x0 && columns[x1 - 1] < minColumn) --x1;
    while (y0 < y1 && rows[y0] < minRow) ++y0;
    while (y1 > y0 && rows[y1 - 1] < minRow) --y1;
    if (x0 >= x1 || y0 >= y1) { im = {}; return; }  // fully transparent image
    Image r;
    r.width_ = x1 - x0;
    r.height_ = y1 - y0;
    r.rgba.resize((size_t)r.width_ * r.height_ * 4);
    for (int y = 0; y < r.height_; ++y)
        std::copy_n(&im.rgba[((size_t)(y + y0) * w + x0) * 4], (size_t)r.width_ * 4, &r.rgba[(size_t)y * r.width_ * 4]);
    im = std::move(r);
}
}  // namespace

bool ReadImage(const std::wstring& path_, Image& out) {
    Com<IWICImagingFactory> factory;
    Com<IWICBitmapDecoder> decoder;
    Com<IWICBitmapFrameDecode> image;
    Com<IWICFormatConverter> rgba;
    UINT w = 0, h = 0;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory))) ||
        FAILED(factory->CreateDecoderFromFilename(path_.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, &decoder)) ||
        FAILED(decoder->GetFrame(0, &image)) || FAILED(factory->CreateFormatConverter(&rgba)) ||
        FAILED(rgba->Initialize(image.p, GUID_WICPixelFormat32bppRGBA, WICBitmapDitherTypeNone, nullptr, 0,
                                WICBitmapPaletteTypeCustom)) ||
        FAILED(rgba->GetSize(&w, &h)) || w == 0 || h == 0 || w > 4096 || h > 4096)
        return false;
    Image im;
    im.width_ = (int)w;
    im.height_ = (int)h;
    im.rgba.resize((size_t)w * h * 4);
    if (FAILED(rgba->CopyPixels(nullptr, w * 4, (UINT)im.rgba.size(), im.rgba.data()))) return false;
    Crop(im);
    if (im.width_ == 0) return false;
    out = std::move(im);
    return true;
}

Image Reduce(const Image& s, int width_, int height_) {
    Image r;
    r.width_ = std::max(1, width_);
    r.height_ = std::max(1, height_);
    r.rgba.resize((size_t)r.width_ * r.height_ * 4);
    for (int y = 0; y < r.height_; ++y) {
        const int y0 = (int)((long long)y * s.height_ / r.height_);
        const int y1 = std::max(y0 + 1, (int)((long long)(y + 1) * s.height_ / r.height_));
        for (int x = 0; x < r.width_; ++x) {
            const int x0 = (int)((long long)x * s.width_ / r.width_);
            const int x1 = std::max(x0 + 1, (int)((long long)(x + 1) * s.width_ / r.width_));
            uint64_t c[3] = {}, a = 0;
            for (int v = y0; v < y1; ++v)
                for (int u = x0; u < x1; ++u) {
                    const uint8_t* p = &s.rgba[((size_t)v * s.width_ + u) * 4];
                    for (int k = 0; k < 3; ++k) c[k] += (uint64_t)p[k] * p[3];  // a transparent pixel adds no tint
                    a += p[3];
                }
            uint8_t* d = &r.rgba[((size_t)y * r.width_ + x) * 4];
            for (int k = 0; k < 3; ++k) d[k] = a ? (uint8_t)((c[k] + a / 2) / a) : 0;
            d[3] = (uint8_t)(a / ((uint64_t)(y1 - y0) * (x1 - x0)));
        }
    }
    return r;
}
