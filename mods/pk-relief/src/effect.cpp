#include "effect.h"

#include <d3dcompiler.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <memory>
#include <mutex>
#include <thread>
#include <unordered_map>
#include <vector>

#include "blocks.h"
#include "logger.h"
#include "maker.h"
#include "patcher.h"

namespace {
struct TerrainId { uint64_t id; const char* name; };
#include "game_ids.inc"

constexpr UINT kTexture = 12, kSampler = 12, kBuffer = 10;   // places no pixel shader of the game uses (textures 12 and 13)

template <class T> void Rel(T*& p) { if (p) { p->Release(); p = nullptr; } }

// ---- Terrain shaders of the game ----
struct Entry {
    patcher::Bytes code; const char* name = ""; ID3D11PixelShader* patched = nullptr; bool refused = false;
};
std::mutex g_mutex;                                          // the game can make shaders on another thread
std::unordered_map<ID3D11PixelShader*, Entry> g_shaders;     // key: the game's shader. No reference kept.
std::atomic<bool> g_any{false};
std::unordered_map<ID3D11PixelShader*, bool> g_ours;         // modified ones, to know them when another mod puts them back

ID3D11Device* g_dev = nullptr; ID3D11DeviceContext* g_ctx = nullptr;
std::wstring g_folder, g_ini;
Settings g_set; Status g_st;
bool g_failed = false;
float g_sum = 0; int g_count = 0, g_skip = 0;                 // average of the terrain time; the images in flight are skipped after a change

ID3D11Buffer* g_buffer = nullptr; ID3D11SamplerState* g_sampler = nullptr;
patcher::Bytes g_code;                                       // our piece of shader, compiled. Empty = failed
constexpr int kFiles = 3; const wchar_t* const kNames[kFiles] = {L"\\relief.hlsl", L"\\blocks.txt", L"\\worlds.txt"};
ULONGLONG g_stamp[kFiles] = {}; DWORD g_lastPoll = 0;
bool g_terrain = false;                                      // the terrain is being drawn
ID3D11ShaderResourceView* g_lastAtlas = nullptr;             // only compared, within one image

struct Constants { float general[4], quality[4], view[4]; } g_const = {}, g_sent = {};

ULONGLONG Stamp(const std::wstring& path) {
    WIN32_FILE_ATTRIBUTE_DATA a = {};
    if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &a)) return 0;
    return ((ULONGLONG)a.ftLastWriteTime.dwHighDateTime << 32 | a.ftLastWriteTime.dwLowDateTime) ^ a.nFileSizeLow;
}

void Problem(const std::string& what) { g_st.problem = what; }

void DropPatched() {
    std::lock_guard<std::mutex> l(g_mutex);
    for (auto& e : g_shaders) { Rel(e.second.patched); e.second.refused = false; }
    g_ours.clear(); g_st.variants = 0;
}

// ---- Files ----
// They are in the DLL. A file of the same name in mods\\config\\pk_relief is used instead, to try changes while the game runs.
std::string ReadText(int file) {
    std::string text; HANDLE f = CreateFileW((g_folder + kNames[file]).c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (f != INVALID_HANDLE_VALUE) {
        const DWORD size = GetFileSize(f, nullptr); DWORD n = 0;
        if (size < (1u << 20)) { text.resize(size); if (!ReadFile(f, text.data(), size, &n, nullptr) || n != size) text.clear(); }
        CloseHandle(f); LOG_INFO("Using the file %ls of the config folder.", kNames[file] + 1);
        return text;
    }
    HMODULE me = nullptr; GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCWSTR)&kNames, &me);
    HRSRC r = FindResourceW(me, MAKEINTRESOURCEW(101 + file), MAKEINTRESOURCEW(10)); HGLOBAL h = r ? LoadResource(me, r) : nullptr;
    if (h) text.assign((const char*)LockResource(h), SizeofResource(me, r));
    return text;
}

// ---- Shader file ----
void LoadShader() {
    const std::string text = ReadText(0);
    DropPatched(); g_code.clear(); g_st.shaderOk = false;
    if (text.empty()) { LOG_ERROR("relief.hlsl is empty or unreadable. The game's own shaders are used."); Problem("relief.hlsl is empty: game shaders used"); return; }
    ID3DBlob *code = nullptr, *err = nullptr;
    const HRESULT hr = D3DCompile(text.data(), text.size(), "relief.hlsl", nullptr, nullptr, "main", "ps_4_0", D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &code, &err);
    if (SUCCEEDED(hr)) {
        const uint8_t* p = (const uint8_t*)code->GetBufferPointer();
        g_code.assign(p, p + code->GetBufferSize());
        g_st.shaderOk = true; g_st.problem.clear();
        LOG_INFO("relief.hlsl compiled.");
    } else {
        LOG_ERROR("relief.hlsl has an error, the game's own shaders are used until it is fixed: %.900s", err ? (const char*)err->GetBufferPointer() : "unknown error");
        Problem("Error in relief.hlsl: game shaders used (see pk_relief.log)");
    }
    Rel(code); Rel(err);
}

// ---- Worlds ----
BlockList g_list; std::map<std::string, float> g_depths;     // the player's own depths
struct Ready {                                               // a world on the graphics card
    const World* world = nullptr; ID3D11ShaderResourceView *heights = nullptr, *places = nullptr; ID3D11Texture2D* table = nullptr;
    void Free() { Rel(heights); Rel(places); Rel(table); world = nullptr; }
} g_ready[2];                                                // the current one and the one before
Ready* g_now = nullptr; const World* g_wanted = nullptr;
struct Worker : std::thread { using std::thread::operator=; ~Worker() { if (joinable()) detach(); } } g_worker;     // the game can close at any moment
std::atomic<bool> g_working{false}; HeightMaker g_maker;     // the heights are not there yet the first time a world is seen
std::unique_ptr<HeightAtlas> g_built; std::mutex g_builtMutex;

float DepthOf(const Block& b) { auto i = g_depths.find(b.id); return i == g_depths.end() ? b.usual : i->second; }

void FillTable(Ready& r) {
    std::vector<float> t(32 * 64 * 4, 0.0f); g_st.textures = 0;
    for (size_t i = 0; i < r.world->places.size(); ++i) {
        const Place& p = r.world->places[i]; const float depth = DepthOf(g_list.blocks[p.block]);
        g_st.textures += depth > 0;
        for (int y = (p.y - 16) / 128; y < (p.y + p.size + 16) / 128; ++y) for (int x = (p.x - 16) / 128; x < (p.x + p.size + 16) / 128; ++x) {
            float *a = &t[(size_t)(y * 32 + x) * 4], *b = &t[(size_t)((y + 32) * 32 + x) * 4];
            a[0] = p.x / 4096.0f; a[1] = p.y / 4096.0f; a[2] = p.size / 4096.0f; b[0] = depth; b[1] = (float)p.loop; b[2] = (float)(i + 1);
        }
    }
    if (r.table) { g_ctx->UpdateSubresource(r.table, 0, nullptr, t.data(), 32 * 16, 0); return; }
    const D3D11_TEXTURE2D_DESC d = {32, 64, 1, 1, DXGI_FORMAT_R32G32B32A32_FLOAT, {1, 0}, D3D11_USAGE_DEFAULT, D3D11_BIND_SHADER_RESOURCE, 0, 0};
    const D3D11_SUBRESOURCE_DATA s = {t.data(), 32 * 16, 0};
    if (SUCCEEDED(g_dev->CreateTexture2D(&d, &s, &r.table))) g_dev->CreateShaderResourceView(r.table, nullptr, &r.places);
}

void Want(const World* w) {
    if (w == g_wanted) return;
    g_wanted = w; g_now = nullptr; g_st.aimed.clear(); g_st.aimedId.clear();
    if (!w) return;
    g_st.worldName = w->name;
    for (Ready& r : g_ready) if (r.world == w) { g_now = &r; g_st.world = 1; FillTable(r); return; }
    g_st.world = 2;
}

// Starts the preparation of the wanted world, or puts a finished one on the graphics card.
void Advance() {
    g_maker.Step(); g_st.made = g_maker.Made(); g_st.toMake = g_maker.Busy() ? g_maker.Total() : 0;
    if (!g_maker.problem.empty()) { Problem(g_maker.problem); g_maker.problem.clear(); if (g_maker.TooSmall()) g_failed = true; }
    if (g_wanted && !g_now && !g_working && !g_maker.Busy()) {
        if (g_worker.joinable()) g_worker.join();
        std::unique_ptr<HeightAtlas> done;
        { std::lock_guard<std::mutex> l(g_builtMutex); done = std::move(g_built); }
        if (done && done->world == g_wanted) {
            Ready& r = g_ready[0].world && !g_ready[1].world ? g_ready[1] : g_ready[0].world ? (std::swap(g_ready[0], g_ready[1]), g_ready[1]) : g_ready[0];
            r.Free();
            D3D11_SUBRESOURCE_DATA data[HeightAtlas::kMips];
            for (int m = 0; m < HeightAtlas::kMips; ++m) data[m] = {done->mip[m].data(), (UINT)(HeightAtlas::kSize >> m), 0};
            const D3D11_TEXTURE2D_DESC d = {HeightAtlas::kSize, HeightAtlas::kSize, HeightAtlas::kMips, 1, DXGI_FORMAT_R8_UNORM, {1, 0}, D3D11_USAGE_IMMUTABLE, D3D11_BIND_SHADER_RESOURCE, 0, 0};
            ID3D11Texture2D* t = nullptr;
            if (SUCCEEDED(g_dev->CreateTexture2D(&d, data, &t))) { g_dev->CreateShaderResourceView(t, nullptr, &r.heights); t->Release(); }
            r.world = done->world; FillTable(r);
            if (!r.heights || !r.places) { LOG_ERROR("The height atlas could not be put on the graphics card."); Problem("Not enough graphics memory for the relief"); r.Free(); g_failed = true; return; }
            if (!done->missing.empty()) { LOG_ERROR("The heights of %s are missing or unreadable: that block stays flat.", done->missing.c_str()); if (g_st.problem.empty()) Problem("The heights of a block cannot be read (see pk_relief.log)"); }
            g_now = &r; g_st.world = 1;
            LOG_INFO("World \"%s\" ready: relief on %d textures of %zu.", r.world->name.c_str(), g_st.textures, r.world->places.size());
            return;
        }
        if (g_maker.Needs(g_list, *g_wanted)) { g_st.world = 3; return; }        // BeforeDraw takes the textures
        g_st.world = 2; g_working = true;
        g_worker = std::thread([w = g_wanted] {
            const DWORD t0 = GetTickCount(); auto a = BuildAtlas(g_list, *w, g_maker.store, g_folder + L"\\heights");
            LOG_INFO("Heights of \"%s\" prepared in %lu ms.", w->name.c_str(), GetTickCount() - t0);
            std::lock_guard<std::mutex> l(g_builtMutex); g_built = std::move(a); g_working = false;
        });
    }
}
void ForgetWorlds() {
    if (g_worker.joinable()) g_worker.join();
    g_maker.Stop(); g_built.reset(); g_working = false; g_now = nullptr; g_wanted = nullptr; g_lastAtlas = nullptr;
    for (Ready& r : g_ready) r.Free();
}
void LoadList() {
    ForgetWorlds(); std::string why; g_st.world = 0;
    if (!g_list.Load(ReadText(1), ReadText(2), why)) { LOG_ERROR("%s. No relief.", why.c_str()); Problem(why); return; }
    LOG_INFO("%zu textures, %zu worlds in the lists.", g_list.blocks.size(), g_list.worlds.size());
}

// Every world has its own atlas. The fingerprint of its smallest mip tells which one.
const GUID kTag = {0x6d1f0a5e, 0x71b2, 0x4c0e, {0x9b, 0x3a, 0x52, 0x1c, 0x7e, 0x40, 0xd8, 0x12}};
struct Tag { uint64_t key; int tries; DWORD when; };

void CheckAtlas() {
    ID3D11ShaderResourceView* s = nullptr;
    g_ctx->PSGetShaderResources(0, 1, &s);
    if (!s) return;
    s->Release();                                            // still held by the context
    if (s == g_lastAtlas) return;
    g_lastAtlas = s;
    ID3D11Resource* r = nullptr; ID3D11Texture2D* tex = nullptr;
    s->GetResource(&r);
    if (r) r->QueryInterface(__uuidof(ID3D11Texture2D), (void**)&tex);
    Rel(r);
    if (!tex) return;
    Tag t = {}; UINT size = sizeof t;
    const bool known = SUCCEEDED(tex->GetPrivateData(kTag, &size, &t)) && size == sizeof t;
    const World* w = known ? g_list.Find(t.key) : nullptr;
    // The picture may still be on its way to the graphics card the first times.
    if (!w && (!known || (t.tries < 6 && GetTickCount() - t.when > 1500))) {
        D3D11_TEXTURE2D_DESC d; tex->GetDesc(&d);
        t = {Fingerprint(g_dev, g_ctx, tex), (known ? t.tries : 0) + 1, GetTickCount()};
        tex->SetPrivateData(kTag, sizeof t, &t);
        w = g_list.Find(t.key);
        if (w) LOG_INFO("World: %s.", w->name.c_str());
        else LOG_WARN("Unknown terrain texture (%ux%u, format %d, %u mips, fingerprint %016llX), try %d.", d.Width, d.Height, (int)d.Format, d.MipLevels, (unsigned long long)t.key, t.tries);
    }
    tex->Release();
    Want(w);
    if (!w) g_st.world = -1;
}

bool g_sawTerrain = false; int g_withTerrain = 0;            // drawn since the last image sent to the screen; how many images with it

// ---- Which block is in the middle of the screen? ----
// A few times per second the terrain is drawn once more into a picture of one pixel, which receives the number of the texture.
struct Aim {
    ID3D11Texture2D *pic = nullptr, *depth = nullptr, *copy[3] = {}; ID3D11RenderTargetView* view = nullptr; ID3D11DepthStencilView* depthView = nullptr;
    ID3D11RasterizerState* fill = nullptr; ID3D11DepthStencilState *nearest = nullptr, *farthest = nullptr;
    int pause = 0, next = 0, age[3] = {}; bool waiting[3] = {}, active = false, drawn = false, told = false; int misses = 0, draws = 0;   // misses: -1 = one was found
    int presents = 0, searches = 0, answers = 0;             // for the log

    bool Start() {
        D3D11_TEXTURE2D_DESC d = {1, 1, 1, 1, DXGI_FORMAT_R32G32B32A32_FLOAT, {1, 0}, D3D11_USAGE_DEFAULT, D3D11_BIND_RENDER_TARGET, 0, 0};
        bool ok = SUCCEEDED(g_dev->CreateTexture2D(&d, nullptr, &pic)) && SUCCEEDED(g_dev->CreateRenderTargetView(pic, nullptr, &view));
        d.Usage = D3D11_USAGE_STAGING; d.BindFlags = 0; d.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        for (auto& c : copy) ok = ok && SUCCEEDED(g_dev->CreateTexture2D(&d, nullptr, &c));
        d = {1, 1, 1, 1, DXGI_FORMAT_D24_UNORM_S8_UINT, {1, 0}, D3D11_USAGE_DEFAULT, D3D11_BIND_DEPTH_STENCIL, 0, 0};
        ok = ok && SUCCEEDED(g_dev->CreateTexture2D(&d, nullptr, &depth)) && SUCCEEDED(g_dev->CreateDepthStencilView(depth, nullptr, &depthView));
        // Its own drawing rules. With those of the game (part of the screen left out, stencil) the only pixel can be refused.
        D3D11_RASTERIZER_DESC r = {D3D11_FILL_SOLID, D3D11_CULL_NONE}; r.DepthClipEnable = TRUE;
        D3D11_DEPTH_STENCIL_DESC z = {TRUE, D3D11_DEPTH_WRITE_MASK_ALL, D3D11_COMPARISON_LESS_EQUAL};
        ok = ok && SUCCEEDED(g_dev->CreateRasterizerState(&r, &fill)) && SUCCEEDED(g_dev->CreateDepthStencilState(&z, &nearest));
        z.DepthFunc = D3D11_COMPARISON_GREATER_EQUAL;
        return ok && SUCCEEDED(g_dev->CreateDepthStencilState(&z, &farthest));
    }
    // Once, in the log: how the game draws its terrain. It explains a block that is not found.
    void Tell(ID3D11RasterizerState* rs, ID3D11DepthStencilState* ds, UINT ref, ID3D11BlendState* bs, UINT mask, const D3D11_VIEWPORT& vp, ID3D11Predicate* pr) {
        D3D11_RASTERIZER_DESC r = {}; D3D11_DEPTH_STENCIL_DESC z = {}; D3D11_BLEND_DESC b = {}; if (rs) rs->GetDesc(&r); if (ds) ds->GetDesc(&z); if (bs) bs->GetDesc(&b);
        D3D11_RECT rc[8] = {}; UINT n = 8; g_ctx->RSGetScissorRects(&n, rc);
        LOG_INFO("Terrain drawing: scissor %d (%ld,%ld,%ld,%ld), stencil %d (function %d, reference %u), depth function %d, cull %d, multisample %d, blend %d, coverage %d, mask %08X, "
                 "view %.0f,%.0f %.0fx%.0f depth %.2f-%.2f, predicate %d.", r.ScissorEnable, rc[0].left, rc[0].top, rc[0].right, rc[0].bottom, z.StencilEnable, (int)z.FrontFace.StencilFunc, ref,
                 (int)z.DepthFunc, (int)r.CullMode, r.MultisampleEnable, b.RenderTarget[0].BlendEnable, b.AlphaToCoverageEnable, mask, vp.TopLeftX, vp.TopLeftY, vp.Width, vp.Height, vp.MinDepth, vp.MaxDepth, pr != nullptr);
    }
    void Stop() { Rel(view); Rel(depthView); Rel(pic); Rel(depth); for (auto& c : copy) Rel(c); Rel(fill); Rel(nearest); Rel(farthest); *this = Aim{}; }

    void Draw(effect::DrawCall draw, const UINT* args) {
        if (!active || !view || !g_now) return;
        D3D11_VIEWPORT vp[8]; UINT n = 8; g_ctx->RSGetViewports(&n, vp);
        if (!n) return;
        ID3D11RenderTargetView* rt[8] = {}; ID3D11DepthStencilView* ds = nullptr; g_ctx->OMGetRenderTargets(8, rt, &ds);
        ID3D11RasterizerState* rs = nullptr; ID3D11DepthStencilState* zs = nullptr; UINT ref = 0; ID3D11BlendState* bs = nullptr; FLOAT factor[4]; UINT mask = ~0u; ID3D11Predicate* pr = nullptr; BOOL when = FALSE;
        g_ctx->RSGetState(&rs); g_ctx->OMGetDepthStencilState(&zs, &ref); g_ctx->OMGetBlendState(&bs, factor, &mask); g_ctx->GetPredication(&pr, &when);
        if (!told) { told = true; Tell(rs, zs, ref, bs, mask, vp[0], pr); }
        D3D11_DEPTH_STENCIL_DESC zd = {}; if (zs) zs->GetDesc(&zd);
        const bool reversed = zs && (zd.DepthFunc == D3D11_COMPARISON_GREATER || zd.DepthFunc == D3D11_COMPARISON_GREATER_EQUAL);
        if (pr) g_ctx->SetPredication(nullptr, FALSE);
        if (!drawn) { const float none[4] = {}; g_ctx->ClearRenderTargetView(view, none); g_ctx->ClearDepthStencilView(depthView, D3D11_CLEAR_DEPTH | D3D11_CLEAR_STENCIL, reversed ? 0.0f : 1.0f, 0); drawn = true; }
        g_ctx->RSSetState(fill); g_ctx->OMSetDepthStencilState(reversed ? farthest : nearest, 0); g_ctx->OMSetBlendState(nullptr, nullptr, ~0u);
        const float before = g_const.view[0]; g_const.view[0] = 3; g_ctx->UpdateSubresource(g_buffer, 0, nullptr, &g_const, 0, 0);
        // Not OMSetRenderTargets: other mods follow it to know when the scene ends.
        g_ctx->OMSetRenderTargetsAndUnorderedAccessViews(1, &view, depthView, 0, D3D11_KEEP_UNORDERED_ACCESS_VIEWS, nullptr, nullptr);
        D3D11_VIEWPORT one = vp[0]; one.TopLeftX = -std::floor(vp[0].Width / 2); one.TopLeftY = -std::floor(vp[0].Height / 2); g_ctx->RSSetViewports(1, &one);
        draw(g_ctx, args); ++draws;
        g_ctx->OMSetRenderTargetsAndUnorderedAccessViews(8, rt, ds, 0, D3D11_KEEP_UNORDERED_ACCESS_VIEWS, nullptr, nullptr); g_ctx->RSSetViewports(n, vp);
        g_ctx->RSSetState(rs); g_ctx->OMSetDepthStencilState(zs, ref); g_ctx->OMSetBlendState(bs, factor, mask); if (pr) g_ctx->SetPredication(pr, when);
        Rel(rs); Rel(zs); Rel(bs); Rel(pr);
        g_const.view[0] = before; g_ctx->UpdateSubresource(g_buffer, 0, nullptr, &g_const, 0, 0);
        for (auto& r : rt) Rel(r);
        Rel(ds);
    }
    void EndFrame(bool wanted) {
        if (!view) return;
        // What is sent to the screen does not always hold a new picture of the terrain: a search that began stays open until the terrain comes.
        const bool searched = drawn;
        if (drawn && !waiting[next]) { g_ctx->CopyResource(copy[next], pic); waiting[next] = true; age[next] = 0; next = (next + 1) % 3; ++searches; }
        drawn = false;
        for (int i = 0; i < 3; ++i) {
            D3D11_MAPPED_SUBRESOURCE m;
            if (!waiting[i]) continue;
            const HRESULT hr = g_ctx->Map(copy[i], 0, D3D11_MAP_READ, ++age[i] < 60 ? D3D11_MAP_FLAG_DO_NOT_WAIT : 0, &m);
            if (hr != S_OK) { if (age[i] >= 60) waiting[i] = false; continue; }
            ++answers;
            float v[4]; memcpy(v, m.pData, 16); const float number = v[0]; g_ctx->Unmap(copy[i], 0); waiting[i] = false;
            const size_t k = number >= 1 && number < 4096 ? (size_t)std::lround(number) : 0;
            if (k && g_now && k <= g_now->world->places.size()) {
                const Block& b = g_list.blocks[g_now->world->places[k - 1].block];
                if (misses >= 0) { misses = -1; LOG_INFO("First block found in the middle of the screen: %s.", b.name.c_str()); }
                g_st.aimed = b.name; g_st.aimedId = b.id; g_st.aimedDepth = DepthOf(b); g_st.aimedUsual = b.usual;
            } else {
                g_st.aimed.clear(); g_st.aimedId.clear();
                if (misses >= 0 && ++misses == 150) LOG_WARN("No block found in the middle of the screen after 150 tries: value %.3f %.3f %.3f %.3f, %d terrain draws in the last try.", v[0], v[1], v[2], v[3], draws);
            }
        }
        if (searched) { active = false; pause = 0; draws = 0; }
        if (!wanted) active = false; else if (!active && ++pause >= 7) active = true;
        if (wanted && ++presents == 1500) LOG_INFO("Search of the aimed block: %d images sent to the screen, %d with terrain, %d searches, %d answers.", presents, g_withTerrain, searches, answers);
    }
} g_aim;

// ---- GPU time of the terrain ----
struct Clock {
    static constexpr int kFrames = 6, kRuns = 96;
    struct Slot { ID3D11Query *frame = nullptr, *mark[kRuns * 2] = {}; int runs = 0, kind = 0; bool used = false, open = false; } slot[kFrames];
    int now = 0; bool inRun = false, ok = false;

    bool Start() {
        const D3D11_QUERY_DESC a = {D3D11_QUERY_TIMESTAMP_DISJOINT, 0}, b = {D3D11_QUERY_TIMESTAMP, 0};
        ok = true;
        for (auto& s : slot) {
            ok = ok && SUCCEEDED(g_dev->CreateQuery(&a, &s.frame));
            for (auto& q : s.mark) ok = ok && SUCCEEDED(g_dev->CreateQuery(&b, &q));
        }
        return ok;
    }
    void Stop() { for (auto& s : slot) { Rel(s.frame); for (auto& q : s.mark) Rel(q); s = Slot{}; } inRun = ok = false; }
    void Begin() {
        Slot& s = slot[now];
        if (!ok || inRun || s.used) return;                  // "used" here: an old image is still not ready
        if (!s.open) { g_ctx->Begin(s.frame); s.open = true; s.runs = 0; }
        if (s.runs >= kRuns) return;
        g_ctx->End(s.mark[s.runs * 2]); inRun = true;
    }
    void End() {
        if (!inRun) return;
        Slot& s = slot[now]; g_ctx->End(s.mark[s.runs * 2 + 1]); ++s.runs; inRun = false;
    }
    // Calls f(kind, ms) for each finished image.
    template <class F> void NextFrame(int kind, F&& f) {
        if (!ok) return;
        End();
        Slot& c = slot[now];
        if (c.open) { g_ctx->End(c.frame); c.open = false; c.used = true; c.kind = kind; }
        now = (now + 1) % kFrames;
        for (int i = 0; i < kFrames; ++i) {
            Slot& s = slot[(now + i) % kFrames];
            if (!s.used) continue;
            D3D11_QUERY_DATA_TIMESTAMP_DISJOINT d;
            if (g_ctx->GetData(s.frame, &d, sizeof d, D3D11_ASYNC_GETDATA_DONOTFLUSH) != S_OK) break;
            UINT64 sum = 0; bool good = !d.Disjoint && d.Frequency;
            for (int k = 0; k < s.runs && good; ++k) {
                UINT64 a = 0, b = 0;
                good = g_ctx->GetData(s.mark[k * 2], &a, 8, D3D11_ASYNC_GETDATA_DONOTFLUSH) == S_OK &&
                       g_ctx->GetData(s.mark[k * 2 + 1], &b, 8, D3D11_ASYNC_GETDATA_DONOTFLUSH) == S_OK;
                if (b > a) sum += b - a;
            }
            s.used = false;
            if (good) f(s.kind, (float)(1000.0 * (double)sum / (double)d.Frequency));
        }
    }
} g_clock;

// Relief on and off in turns, a few images each: the difference is its cost.
constexpr int kTurn = 10, kTurns = 36;
int g_measureFrame = -1; std::vector<float> g_sample[2];
bool ForcedOff() { return g_measureFrame >= 0 && (g_measureFrame / kTurn) % 2; }
int SampleKind() {
    if (g_measureFrame < 0 || g_measureFrame % kTurn < 3) return 0;     // the first images of a turn do not count
    return ForcedOff() ? 2 : 1;
}
float Median(std::vector<float>& v) { std::nth_element(v.begin(), v.begin() + v.size() / 2, v.end()); return v[v.size() / 2]; }

bool ReliefOn() { return g_measureFrame >= 0 ? !ForcedOff() : g_set.on; }
// Also when off while the text is shown: the block in the middle of the screen is still named.
bool Active() { return !g_failed && !g_code.empty() && g_now && (ReliefOn() || (g_measureFrame < 0 && (g_set.view || g_aim.active))); }

ID3D11PixelShader* Patched(Entry& e) {
    if (e.patched || e.refused) return e.patched;
    patcher::Bytes made; std::string why;
    HRESULT hr = E_FAIL;
    if (patcher::Insert(e.code, g_code, made, why)) {
        hr = g_dev->CreatePixelShader(made.data(), made.size(), nullptr, &e.patched);
        if (FAILED(hr)) { char b[64]; snprintf(b, sizeof b, "DirectX refused it (0x%08lX)", (unsigned long)hr); why = b; }
    }
    if (FAILED(hr)) {
        e.refused = true; e.patched = nullptr;
        LOG_ERROR("Terrain shader %s cannot be modified: %s. The game's own is used.", e.name, why.c_str());
        Problem("A terrain shader cannot be modified (see pk_relief.log)");
        return nullptr;
    }
    ++g_st.variants; g_ours[e.patched] = true;
    LOG_INFO("Terrain shader %s modified.", e.name);
    return e.patched;
}
}  // namespace

namespace effect {
void ShaderMade(ID3D11PixelShader* ps, const void* code, SIZE_T size) {
    const uint64_t id = patcher::Id(code, size);
    const TerrainId* found = nullptr;
    for (const TerrainId& t : kTerrain) if (t.id == id) { found = &t; break; }
    if (!found && !g_any) return;
    std::lock_guard<std::mutex> l(g_mutex);
    auto it = g_shaders.find(ps);                            // same address as a shader the game has deleted since
    if (it != g_shaders.end()) { Rel(it->second.patched); g_shaders.erase(it); }
    if (!found) return;
    Entry& e = g_shaders[ps];
    e.code.assign((const uint8_t*)code, (const uint8_t*)code + size); e.name = found->name;
    g_any = true;
}

bool Start(ID3D11Device* dev, ID3D11DeviceContext* ctx, const std::wstring& folder, const std::wstring& ini) {
    g_dev = dev; g_ctx = ctx; g_folder = folder; g_ini = ini; g_failed = false;
    const D3D11_BUFFER_DESC b = {sizeof(Constants), D3D11_USAGE_DEFAULT, D3D11_BIND_CONSTANT_BUFFER, 0, 0, 0};
    D3D11_SAMPLER_DESC s = {}; s.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR; s.MaxLOD = D3D11_FLOAT32_MAX; s.MaxAnisotropy = 1;
    s.AddressU = s.AddressV = s.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP; s.ComparisonFunc = D3D11_COMPARISON_NEVER;
    if (FAILED(dev->CreateBuffer(&b, nullptr, &g_buffer)) || FAILED(dev->CreateSamplerState(&s, &g_sampler))) { LOG_ERROR("DirectX objects could not be made."); return false; }
    if (!g_clock.Start()) LOG_WARN("No GPU timer: the cost will not be shown.");
    if (!g_aim.Start()) { LOG_WARN("The block in the middle of the screen cannot be found."); g_aim.Stop(); }
    g_sent = {}; g_lastPoll = 0;
    for (int i = 0; i < kFiles; ++i) g_stamp[i] = Stamp(folder + kNames[i]);
    LoadShader(); LoadList(); g_maker.Start(dev, ctx, folder); ReadDepths();
    return true;
}

void Stop() {
    ForgetWorlds(); DropPatched(); g_clock.Stop(); g_aim.Stop();
    Rel(g_buffer); Rel(g_sampler);
    g_terrain = false; g_measureFrame = -1; g_dev = nullptr; g_ctx = nullptr;
}

void Poll() {
    const DWORD now = GetTickCount();
    if (now - g_lastPoll < 400) return;
    g_lastPoll = now;
    static ULONGLONG waiting[kFiles] = {};
    for (int i = 0; i < kFiles; ++i) {
        const ULONGLONG t = Stamp(g_folder + kNames[i]);
        if (t == g_stamp[i]) { waiting[i] = 0; continue; }
        if (t != waiting[i]) { waiting[i] = t; continue; }   // changed just now: let the editor finish writing
        g_stamp[i] = t; waiting[i] = 0;
        LOG_INFO("%ls changed, reading it again.", kNames[i] + 1);
        g_st.problem.clear();
        if (i == 0) LoadShader(); else LoadList();           // the pictures are read again too
    }
}

void Set(const Settings& s) { g_set = s; g_sum = 0; g_count = 0; g_skip = 8; }

void ReadDepths() {
    std::vector<wchar_t> b(32768); g_depths.clear();
    GetPrivateProfileSectionW(L"Depth", b.data(), (DWORD)b.size(), g_ini.c_str());
    for (const wchar_t* p = b.data(); *p; p += wcslen(p) + 1) {
        const wchar_t* e = wcschr(p, L'='); if (!e) continue;
        const float v = wcstof(e + 1, nullptr); std::string id; for (const wchar_t* q = p; q < e; ++q) if (*q > 32 && *q < 127) id += (char)*q;
        if (v >= 0 && v <= 0.5f) g_depths[id] = v;
    }
    if (g_now) FillTable(*g_now);
}

void ChangeAimed(int step) {
    if (g_st.aimedId.empty()) return;
    const std::string id = g_st.aimedId; float v = g_st.aimedUsual;
    if (step) { const float by = g_st.aimedDepth < 0.0395f || (step < 0 && g_st.aimedDepth < 0.0405f) ? 0.005f : 0.01f; v = std::clamp(std::round((g_st.aimedDepth + step * by) * 1000) / 1000, 0.0f, 0.5f); }
    const bool usual = std::fabs(v - g_st.aimedUsual) < 0.0005f;
    if (usual) g_depths.erase(id); else g_depths[id] = v;
    wchar_t text[16]; swprintf_s(text, L"%.3f", v);
    WritePrivateProfileStringW(L"Depth", std::wstring(id.begin(), id.end()).c_str(), usual ? nullptr : text, g_ini.c_str());
    g_st.aimedDepth = v; LOG_INFO("Depth of %s (%s): %.3f%s.", g_st.aimed.c_str(), id.c_str(), v, usual ? ", the usual one" : "");
    if (g_now) FillTable(*g_now);
}

void Measure() {
    if (g_measureFrame >= 0 || !g_clock.ok) return;
    g_measureFrame = 0; g_sample[0].clear(); g_sample[1].clear();
}

ID3D11PixelShader* Replace(ID3D11PixelShader* ps) {
    if (!ps || !g_any) { g_terrain = false; return ps; }
    std::lock_guard<std::mutex> l(g_mutex);
    auto it = g_shaders.find(ps);
    if (it == g_shaders.end()) { g_terrain = g_ours.count(ps) != 0; return ps; }
    g_terrain = true; g_st.terrainSeen = true;
    if (!Active()) return ps;
    ID3D11PixelShader* p = Patched(it->second);
    return p ? p : ps;
}

void AfterSet(ID3D11PixelShader*) {
    if (!g_terrain) { g_clock.End(); return; }
    if (!g_buffer || !Active()) return;
    ID3D11ShaderResourceView* v[2] = {g_now->heights, g_now->places};
    g_ctx->PSSetShaderResources(kTexture, 2, v);
    g_ctx->PSSetSamplers(kSampler, 1, &g_sampler);
    g_ctx->PSSetConstantBuffers(kBuffer, 1, &g_buffer);
}

void BeforeDraw(DrawCall draw, const UINT* args) {
    if (!g_terrain || !g_buffer) return;
    g_sawTerrain = true;
    const Ready* before = g_now;
    CheckAtlas();
    if (g_st.world == 3 && g_wanted && !g_working && !g_failed) g_maker.See(g_list, *g_wanted);
    if (Active() && g_now == before) {                       // a world found just now starts with the next image
        const float general[4] = {g_set.strength, g_set.fadeStart, std::max(g_set.fadeEnd, g_set.fadeStart + 0.1f), ReliefOn() ? 1.0f : 0.0f};
        const float quality[4] = {g_set.minLayers, std::max(g_set.minLayers, g_set.maxLayers), g_set.refine, 4096};
        const float view[4] = {g_measureFrame < 0 ? (float)g_set.view : 0, 0, 0, 0};
        memcpy(g_const.general, general, 16); memcpy(g_const.quality, quality, 16); memcpy(g_const.view, view, 16);
        if (memcmp(&g_const, &g_sent, sizeof g_const)) { g_ctx->UpdateSubresource(g_buffer, 0, nullptr, &g_const, 0, 0); g_sent = g_const; }
        g_aim.Draw(draw, args);
    }
    g_clock.Begin();
}

void EndFrame() {
    g_lastAtlas = nullptr;
    Advance();
    if (g_set.text && g_measureFrame < 0) g_withTerrain += g_sawTerrain;
    g_aim.EndFrame(g_set.text && g_measureFrame < 0);
    g_sawTerrain = false;
    g_clock.NextFrame(SampleKind(), [&](int kind, float ms) {
        if (kind && g_measureFrame >= 0) g_sample[kind - 1].push_back(ms);
        if (g_measureFrame < 0 && g_skip-- <= 0) { g_sum += ms; if (++g_count >= 30) { g_st.terrainMs = g_sum / g_count; g_st.gpuKnown = true; g_sum = 0; g_count = 0; } }
    });
    const bool enough = g_sample[0].size() > 60 && g_sample[1].size() > 60;     // the graphics card can answer late: go on a little
    if (g_measureFrame >= 0 && ++g_measureFrame >= kTurn * kTurns * (enough ? 1 : 4)) {
        g_measureFrame = -1; g_sum = 0; g_count = 0; g_skip = 8;
        if (enough) {
            g_st.withMs = Median(g_sample[0]); g_st.withoutMs = Median(g_sample[1]); g_st.costMs = g_st.withMs - g_st.withoutMs; g_st.costKnown = true;
            LOG_INFO("Terrain GPU time in \"%s\": %.3f ms with relief, %.3f ms without, cost %+.3f ms.", g_st.worldName.c_str(), g_st.withMs, g_st.withoutMs, g_st.costMs);
        } else LOG_WARN("Not enough images measured: is terrain visible?");
    }
    g_st.measuring = g_measureFrame >= 0;
}

const Status& Get() { return g_st; }
}
