#include "blocks.h"

#include <windows.h>
#include <compressapi.h>
#include <wincodec.h>
#include <cstring>
#include <sstream>
#include <thread>

namespace {
template <class T> void Rel(T*& p) { if (p) { p->Release(); p = nullptr; } }

bool ReadGray(IWICImagingFactory* factory, const std::wstring& path, std::vector<uint8_t>& px, int size) {
    IWICBitmapDecoder* dec = nullptr; IWICBitmapFrameDecode* frame = nullptr; IWICFormatConverter* conv = nullptr; IWICBitmapScaler* scale = nullptr;
    UINT w = 0, h = 0;
    bool ok = SUCCEEDED(factory->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnLoad, &dec)) &&
              SUCCEEDED(dec->GetFrame(0, &frame)) && SUCCEEDED(frame->GetSize(&w, &h)) && w && h && w <= 8192 && h <= 8192;
    IWICBitmapSource* from = frame;
    if (ok && ((int)w != size || (int)h != size)) {          // a picture edited at another size still works
        ok = SUCCEEDED(factory->CreateBitmapScaler(&scale)) && SUCCEEDED(scale->Initialize(frame, size, size, WICBitmapInterpolationModeFant));
        from = scale;
    }
    ok = ok && SUCCEEDED(factory->CreateFormatConverter(&conv)) &&
         SUCCEEDED(conv->Initialize(from, GUID_WICPixelFormat8bppGray, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom));
    if (ok) { px.resize((size_t)size * size); ok = SUCCEEDED(conv->CopyPixels(nullptr, size, (UINT)px.size(), px.data())); }
    Rel(conv); Rel(scale); Rel(frame); Rel(dec);
    return ok;
}

uint64_t Sum(const void* data, size_t n) { const uint8_t* p = (const uint8_t*)data; uint64_t h = 0xCBF29CE484222325ull; for (size_t i = 0; i < n; ++i) h = (h ^ p[i]) * 0x100000001B3ull; return h; }
constexpr uint32_t kMagic = 0x31484B50;                      // "PKH1"
struct Head { char id[16]; uint32_t version, size, bytes, reserved; uint64_t sum; };
}  // namespace

bool BlockList::Load(const std::string& blockText, const std::string& worldText, std::string& error) {
    blocks.clear(); worlds.clear();
    std::map<std::string, int> index;
    std::istringstream a(blockText), b(worldText);
    std::string line;
    while (std::getline(a, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty() || line[0] == ';') continue;
        std::istringstream s(line); Block k; std::string recipe;
        if (!(s >> k.usual >> k.id >> recipe) || k.id.size() > 15 || !k.recipe.Read(recipe)) continue;
        std::getline(s >> std::ws, k.name);
        k.recipe.depth = k.usual;
        const std::string all = recipe + "|" + std::to_string((int)(k.usual * 1000 + 0.5f)) + "|" + std::to_string(kSculptVersion);
        const uint64_t h = Sum(all.data(), all.size()); k.version = (uint32_t)(h ^ h >> 32);
        index[k.id] = (int)blocks.size(); blocks.push_back(k);
    }
    while (std::getline(b, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty() || line[0] == ';') continue;
        std::istringstream s(line);
        if (line.compare(0, 6, "world ") == 0) {
            World w; std::string word, k[3]; s >> word >> k[0] >> k[1] >> k[2]; w.key = strtoull(k[0].c_str(), nullptr, 16); w.normalKey = strtoull(k[1].c_str(), nullptr, 16); w.specularKey = strtoull(k[2].c_str(), nullptr, 16); std::getline(s >> std::ws, w.name);
            worlds.push_back(w); continue;
        }
        Place p; std::string id;
        if (worlds.empty() || !(s >> p.x >> p.y >> p.size >> p.loop >> id) || !index.count(id)) continue;
        // Each texture fills whole cells of 128 pixels, with a margin of 16: anything else would write outside.
        if (p.x < 16 || p.y < 16 || (p.x & 127) != 16 || (p.y & 127) != 16 || p.size < 16 || (p.size & 127) != 96 || p.x + p.size + 16 > HeightAtlas::kSize ||
            p.y + p.size + 16 > HeightAtlas::kSize || p.loop < 1) continue;
        p.block = index[id]; worlds.back().places.push_back(p);
    }
    if (blocks.empty() || worlds.empty()) { error = "blocks.txt or worlds.txt is missing or unreadable"; return false; }
    return true;
}
const World* BlockList::Find(uint64_t key) const { for (const World& w : worlds) if (w.key == key) return &w; return nullptr; }

// ---- Heights kept on disk ----
bool HeightStore::Has(const Block& b, int size) const { auto i = all.find(b.id); return i != all.end() && i->second.version == b.version && i->second.size == (uint32_t)size; }
void HeightStore::Put(const Block& b, int size, const std::vector<uint8_t>& h) {
    std::vector<uint8_t> d(h.size()); Entry e; e.version = b.version; e.size = size;
    for (int y = 0; y < size; ++y) for (int x = 0; x < size; ++x) { const size_t i = (size_t)y * size + x; d[i] = h[i] - (x ? h[i - 1] : y ? h[i - size] : 0); }      // neighbors look alike: much smaller
    COMPRESSOR_HANDLE c = nullptr; SIZE_T n = 0;
    if (!CreateCompressor(COMPRESS_ALGORITHM_XPRESS_HUFF, nullptr, &c)) return;
    e.packed.resize(d.size() + d.size() / 8 + 1024);
    if (Compress(c, d.data(), d.size(), e.packed.data(), e.packed.size(), &n)) { e.packed.resize(n); e.packed.shrink_to_fit(); all[b.id] = std::move(e); }
    CloseCompressor(c);
}
bool HeightStore::Read(const Block& b, int size, std::vector<uint8_t>& h) const {
    if (!Has(b, size)) return false;
    const Entry& e = all.find(b.id)->second; DECOMPRESSOR_HANDLE c = nullptr; SIZE_T n = 0; h.resize((size_t)size * size);
    if (!CreateDecompressor(COMPRESS_ALGORITHM_XPRESS_HUFF, nullptr, &c)) return false;
    const bool ok = Decompress(c, e.packed.data(), e.packed.size(), h.data(), h.size(), &n) && n == h.size(); CloseDecompressor(c);
    if (ok) for (int y = 0; y < size; ++y) for (int x = 0; x < size; ++x) { const size_t i = (size_t)y * size + x; h[i] += x ? h[i - 1] : y ? h[i - size] : 0; }
    return ok;
}
void HeightStore::Load(const std::wstring& path) {
    all.clear(); std::vector<uint8_t> f; HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) return;
    const DWORD size = GetFileSize(h, nullptr); DWORD n = 0;
    if (size >= 8 && size < (200u << 20)) { f.resize(size); if (!ReadFile(h, f.data(), size, &n, nullptr) || n != size) f.clear(); }
    CloseHandle(h);
    uint32_t start[2]; if (f.size() < 8) return; memcpy(start, f.data(), 8); if (start[0] != kMagic) return;
    size_t at = 8;
    for (uint32_t i = 0; i < start[1] && f.size() - at >= sizeof(Head); ++i) {
        Head k; memcpy(&k, &f[at], sizeof k); at += sizeof k;
        if (k.bytes > f.size() - at || k.size < 16 || k.size > 2048 || k.id[15]) return;
        if (Sum(&f[at], k.bytes) == k.sum) { Entry& e = all[k.id]; e.version = k.version; e.size = k.size; e.packed.assign(f.begin() + at, f.begin() + at + k.bytes); }
        at += k.bytes;
    }
}
bool HeightStore::Save(const std::wstring& path) const {
    std::vector<uint8_t> f(8); const uint32_t start[2] = {kMagic, (uint32_t)all.size()}; memcpy(f.data(), start, 8);
    for (auto& a : all) {
        Head k = {}; memcpy(k.id, a.first.data(), std::min<size_t>(a.first.size(), 15)); k.version = a.second.version; k.size = a.second.size; k.bytes = (uint32_t)a.second.packed.size(); k.sum = Sum(a.second.packed.data(), a.second.packed.size());
        f.insert(f.end(), (uint8_t*)&k, (uint8_t*)&k + sizeof k); f.insert(f.end(), a.second.packed.begin(), a.second.packed.end());
    }
    // Written aside, then put in place at once: the game can be closed at any moment.
    const std::wstring part = path + L".part"; const size_t folder = path.find_last_of(L'\\'); if (folder != std::wstring::npos) CreateDirectoryW(path.substr(0, folder).c_str(), nullptr);
    HANDLE h = CreateFileW(part.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr); DWORD n = 0;
    if (h == INVALID_HANDLE_VALUE) return false;
    const bool ok = WriteFile(h, f.data(), (DWORD)f.size(), &n, nullptr) && n == f.size(); CloseHandle(h);
    if (ok && MoveFileExW(part.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING)) return true;
    DeleteFileW(part.c_str()); return false;
}

bool HasPicture(const Block& b, const std::wstring& pictures) { return GetFileAttributesW((pictures + L"\\" + std::wstring(b.id.begin(), b.id.end()) + L".png").c_str()) != INVALID_FILE_ATTRIBUTES; }

std::unique_ptr<HeightAtlas> BuildAtlas(const BlockList& list, const World& world, const HeightStore& store, const std::wstring& pictures) {
    auto out = std::make_unique<HeightAtlas>(); out->world = &world;
    constexpr int N = HeightAtlas::kSize;
    out->mip[0].assign((size_t)N * N, 255);
    std::atomic<size_t> next{0}; std::atomic<int> bad{-1};
    auto work = [&] {
        CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        IWICImagingFactory* factory = nullptr;
        if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory)))) factory = nullptr;
        std::vector<uint8_t> px;
        for (size_t i; (i = next++) < world.places.size();) {
            const Place& p = world.places[i]; const Block& k = list.blocks[p.block];
            const bool picture = HasPicture(k, pictures);
            if (!picture && k.recipe.kind == "none") continue;                                             // flat on purpose
            if (picture ? !factory || !ReadGray(factory, pictures + L"\\" + std::wstring(k.id.begin(), k.id.end()) + L".png", px, p.size) : !store.Read(k, p.size, px)) { bad = p.block; continue; }
            for (int y = -16; y < p.size + 16; ++y) {        // the margin repeats the other side
                const uint8_t* s = &px[(size_t)((y + p.size) % p.size) * p.size]; uint8_t* d = &out->mip[0][(size_t)(p.y + y) * N + p.x];
                memcpy(d, s, p.size); memcpy(d - 16, s + p.size - 16, 16); memcpy(d + p.size, s, 16);
            }
        }
        Rel(factory); CoUninitialize();
    };
    std::vector<std::thread> threads; for (int i = 0; i < 3; ++i) threads.emplace_back(work);
    for (auto& t : threads) t.join();
    if (bad >= 0) out->missing = list.blocks[bad].id;
    for (int m = 1; m < HeightAtlas::kMips; ++m) {
        const int w = N >> m; const std::vector<uint8_t>& s = out->mip[m - 1]; std::vector<uint8_t>& d = out->mip[m]; d.resize((size_t)w * w);
        for (int y = 0; y < w; ++y) {
            const uint8_t *a = &s[(size_t)y * 2 * (w * 2)], *b = a + w * 2; uint8_t* o = &d[(size_t)y * w];
            for (int x = 0; x < w; ++x) o[x] = (uint8_t)((a[x * 2] + a[x * 2 + 1] + b[x * 2] + b[x * 2 + 1] + 2) >> 2);
        }
    }
    return out;
}
