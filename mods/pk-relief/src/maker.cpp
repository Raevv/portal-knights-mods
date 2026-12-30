#include "maker.h"

#include <windows.h>
#include <algorithm>
#include <cstring>
#include <mutex>

#include "logger.h"

namespace {
template <class T> void Rel(T*& p) { if (p) { p->Release(); p = nullptr; } }
bool IsColor(DXGI_FORMAT f) { return f == DXGI_FORMAT_R8G8B8A8_UNORM || f == DXGI_FORMAT_R8G8B8A8_UNORM_SRGB || f == DXGI_FORMAT_R8G8B8A8_TYPELESS; }
bool IsNormal(DXGI_FORMAT f) { return f == DXGI_FORMAT_BC3_UNORM || f == DXGI_FORMAT_BC3_UNORM_SRGB || f == DXGI_FORMAT_BC3_TYPELESS; }
}  // namespace

uint64_t Fingerprint(ID3D11Device* dev, ID3D11DeviceContext* ctx, ID3D11Texture2D* tex) {
    D3D11_TEXTURE2D_DESC d; tex->GetDesc(&d); UINT mip = 0;
    while (mip < d.MipLevels && (d.Width >> mip) > 256) ++mip;
    if (mip >= d.MipLevels || (d.Width >> mip) != 256 || (d.Height >> mip) != 256 || d.SampleDesc.Count != 1 || !(IsColor(d.Format) || IsNormal(d.Format))) return 0;
    const D3D11_TEXTURE2D_DESC sd = {256, 256, 1, 1, d.Format, {1, 0}, D3D11_USAGE_STAGING, 0, D3D11_CPU_ACCESS_READ, 0};
    ID3D11Texture2D* copy = nullptr; D3D11_MAPPED_SUBRESOURCE m; uint64_t h = 0;
    if (FAILED(dev->CreateTexture2D(&sd, nullptr, &copy))) return 0;
    ctx->CopySubresourceRegion(copy, 0, 0, 0, 0, tex, D3D11CalcSubresource(mip, 0, d.MipLevels), nullptr);
    if (SUCCEEDED(ctx->Map(copy, 0, D3D11_MAP_READ, 0, &m))) {
        h = 0xCBF29CE484222325ull;                           // a line of blocks of 4 x 4 is as long as a line of colors
        for (int y = 0; y < (IsColor(d.Format) ? 256 : 64); ++y) { const uint8_t* p = (const uint8_t*)m.pData + (size_t)y * m.RowPitch; for (int k = 0; k < 1024; ++k) h = (h ^ p[k]) * 0x100000001B3ull; }
        ctx->Unmap(copy, 0);
    }
    copy->Release();
    return h;
}

void HeightMaker::Start(ID3D11Device* d, ID3D11DeviceContext* c, const std::wstring& folder) {
    dev = d; ctx = c; file = folder + L"\\heights.bin"; pictures = folder + L"\\heights"; small_ = false; problem.clear(); failed.clear(); refused.clear(); checked = nullptr;
    store.Load(file); LOG_INFO("%zu height maps already made on this computer.", store.Count());
}
void HeightMaker::Stop() {
    stop = true; if (thread.joinable()) thread.join();
    for (Job& j : jobs) for (auto& t : j.copy) Rel(t);
    jobs.clear(); state = Idle; stop = false; checked = nullptr;
}

bool HeightMaker::Missing(const BlockList& list, const Place& p) const {
    const Block& b = list.blocks[p.block]; return b.recipe.kind != "none" && !store.Has(b, p.size) && !failed.count(b.id) && !HasPicture(b, pictures);
}
bool HeightMaker::Needs(const BlockList& list, const World& w) {
    if (checked != &w) { checked = &w; tries = 0; needs = !refused.count(&w) && std::any_of(w.places.begin(), w.places.end(), [&](const Place& p) { return Missing(list, p); }); }
    return needs;
}

void HeightMaker::See(const BlockList& list, const World& w) {
    if (state != Idle || small_ || !Needs(list, w) || (tries && GetTickCount() - last < 300)) return;
    last = GetTickCount(); ++tries;
    ID3D11ShaderResourceView* v[4] = {}; ID3D11Texture2D* tex[3] = {}; const int slot[3] = {0, 1, 3}; bool ok = true; uint64_t key[3] = {}; const uint64_t want[3] = {w.key, w.normalKey, w.specularKey};
    ctx->PSGetShaderResources(0, 4, v);
    for (int i = 0; i < 3; ++i) {
        ID3D11Resource* r = nullptr; if (v[slot[i]]) v[slot[i]]->GetResource(&r);
        if (r) { r->QueryInterface(__uuidof(ID3D11Texture2D), (void**)&tex[i]); r->Release(); }
        if (tex[i]) key[i] = Fingerprint(dev, ctx, tex[i]);
        ok = ok && key[i] == want[i];
    }
    for (auto& x : v) Rel(x);
    if (ok) {
        for (auto& t : tex) { D3D11_TEXTURE2D_DESC d; t->GetDesc(&d); if (d.Width != HeightAtlas::kSize || d.Height != HeightAtlas::kSize) small_ = true; }
        if (small_) {                                        // the game does it with less than 1 GB of graphics memory
            LOG_ERROR("The game uses smaller textures on this graphics card (less than 1 GB of memory). No relief.");
            problem = "No relief: the game uses smaller textures on this graphics card (less than 1 GB of memory)";
        }
    } else if (tries == 1 || tries == 40) LOG_WARN("Textures of \"%s\" not recognized, try %d: %016llX %016llX %016llX.", w.name.c_str(), tries, (unsigned long long)key[0], (unsigned long long)key[1], (unsigned long long)key[2]);
    if (!ok && tries >= 40) { refused.insert(&w); needs = false; problem = "Some blocks stay flat: the textures of this world are not the usual ones"; }
    if (ok && !small_) {
        std::set<int> once; jobs.clear(); bool good = true;
        for (const Place& p : w.places) {
            if (!Missing(list, p) || !once.insert(p.block).second) continue;
            Job j; j.block = &list.blocks[p.block]; j.pixels = (double)p.size / p.loop; j.tile.size = p.size;
            const bool use[3] = {j.block->recipe.NeedsColor(), true, j.block->recipe.NeedsSpecular()}; const D3D11_BOX box = {(UINT)p.x, (UINT)p.y, 0, (UINT)(p.x + p.size), (UINT)(p.y + p.size), 1};
            for (int i = 0; i < 3; ++i) if (use[i]) {
                D3D11_TEXTURE2D_DESC d; tex[i]->GetDesc(&d); d = {(UINT)p.size, (UINT)p.size, 1, 1, d.Format, {1, 0}, D3D11_USAGE_STAGING, 0, D3D11_CPU_ACCESS_READ, 0};
                if (FAILED(dev->CreateTexture2D(&d, nullptr, &j.copy[i]))) { good = false; continue; }
                ctx->CopySubresourceRegion(j.copy[i], 0, 0, 0, 0, tex[i], 0, &box);
            }
            jobs.push_back(std::move(j));
        }
        read = 0; made = 0; wait = 2; began = last; state = Copying;
        if (!good) { LOG_ERROR("Not enough memory to read the textures of the blocks."); problem = "Not enough memory to make the relief"; refused.insert(&w); Stop(); }
        else LOG_INFO("First visit of \"%s\": making the heights of %zu blocks.", w.name.c_str(), jobs.size());
    }
    for (auto& t : tex) Rel(t);
}

void HeightMaker::Step() {
    if (state != Copying || --wait > 0) return;
    for (int n = 0; n < 8 && read < jobs.size(); ++n, ++read) {          // a few per image: the game must stay smooth
        Job& j = jobs[read]; std::vector<uint8_t>* to[3] = {&j.tile.color, &j.tile.normal, &j.tile.specular};
        for (int i = 0; i < 3; ++i) if (j.copy[i]) {
            D3D11_MAPPED_SUBRESOURCE m; const HRESULT hr = ctx->Map(j.copy[i], 0, D3D11_MAP_READ, wait > -300 ? D3D11_MAP_FLAG_DO_NOT_WAIT : 0, &m);
            if (hr == DXGI_ERROR_WAS_STILL_DRAWING) return;
            if (SUCCEEDED(hr)) {
                const size_t line = (size_t)j.tile.size * 4, lines = i == 1 ? j.tile.size / 4 : j.tile.size; to[i]->resize(line * lines);
                for (size_t y = 0; y < lines; ++y) memcpy(to[i]->data() + y * line, (const uint8_t*)m.pData + y * m.RowPitch, line);
                ctx->Unmap(j.copy[i], 0);
            }
            Rel(j.copy[i]);
        }
    }
    if (read < jobs.size()) return;
    if (thread.joinable()) thread.join();
    state = Working; thread = std::thread([this] { Work(); });
}

void HeightMaker::Work() {
    // The large ones first: they take the longest. Behind the game: half of the processor at most, and only what it leaves.
    std::sort(jobs.begin(), jobs.end(), [](const Job& a, const Job& b) { return a.tile.size > b.tile.size; });
    std::atomic<size_t> next{0}; std::mutex m;
    auto work = [&] {
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_LOWEST);
        for (size_t i; !stop && (i = next++) < jobs.size();) {
            std::vector<uint8_t> h; try { h = Sculpt(jobs[i].block->recipe, jobs[i].pixels, jobs[i].tile, stop); } catch (const std::exception& e) { LOG_ERROR("%s: %s.", jobs[i].block->id.c_str(), e.what()); }
            if (stop) return;
            std::lock_guard<std::mutex> l(m);
            if (h.empty()) { failed.insert(jobs[i].block->id); LOG_ERROR("The heights of %s could not be made: it stays flat.", jobs[i].block->name.c_str()); } else store.Put(*jobs[i].block, jobs[i].tile.size, h);
            jobs[i].tile = TilePixels{jobs[i].tile.size}; ++made;
        }
    };
    const int n = std::clamp((int)std::thread::hardware_concurrency() / 2 - 1, 1, 6); std::vector<std::thread> pool;
    for (int i = 1; i < n; ++i) pool.emplace_back(work);
    work(); for (auto& t : pool) t.join();
    if (stop) return;
    const bool kept = store.Save(file); LOG_INFO("%zu height maps made in %.1f s with %d threads%s.", jobs.size(), (GetTickCount() - began) / 1000.0, n, kept ? "" : ", but they could not be kept on disk");
    checked = nullptr; state = Idle;
}
