// Tests the compass without the game: opens a DirectX 11 window, loads PK_Compass.dll,
// and checks the display, resizing and the DirectX state.
// Exit code: 0 = everything is fine.
#include <windows.h>
#include <d3d11.h>
#include <dxgi1_2.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <share.h>
#include <vector>

// --- Fake game: same signature bytes and same pointers as the real one ----

#pragma section(".pkfake", execute, read)
__declspec(allocate(".pkfake")) extern const unsigned char g_fakeCode[] = {
    0x48, 0x8D, 0x1D, 0, 0, 0, 0, 0x48, 0x8B, 0xCB, 0xE8, 0, 0, 0, 0, 0x48, 0x8D, 0x05, 0, 0, 0, 0,
    0x48, 0x8D, 0x0D, 0, 0, 0, 0, 0x48, 0x89, 0x05, 0, 0, 0, 0, 0xE8, 0, 0, 0, 0, 0x48, 0x8D, 0x0D,
    0, 0, 0, 0, 0xE8, 0, 0, 0, 0, 0x48, 0x8D, 0x0D, 0, 0, 0, 0, 0xE8, 0, 0, 0, 0, 0x8B, 0x15, 0, 0,
    0, 0, 0x48, 0x8D, 0x0D, 0, 0, 0, 0, 0x33, 0xC0, 0x89, 0x15};
static uint64_t g_block[8];
static std::vector<uint64_t> g_manager(0xD0 / 8), g_states(9), g_state(0x200 / 8), g_client(0x62B30 / 8);

static void SetupEntities();
static void SetupFakeGame() {
    DWORD old;
    VirtualProtect((void*)g_fakeCode, sizeof(g_fakeCode), PAGE_EXECUTE_READWRITE, &old);
    const int32_t rel = (int32_t)((uintptr_t)g_block - ((uintptr_t)g_fakeCode + 7));
    memcpy((void*)(g_fakeCode + 3), &rel, 4);
    VirtualProtect((void*)g_fakeCode, sizeof(g_fakeCode), old, &old);
    g_block[2] = (uint64_t)g_manager.data();
    g_manager[0x30 / 8] = (uint64_t)g_states.data();  // separate array, as in the game
    g_states[8] = (uint64_t)g_state.data();
    g_state[0x10 / 8] = 8;
    g_client[0x59C20 / 8] = (uint64_t)g_block;  // "vtable" inside the module
    SetupEntities();
}
static void EnterWorld(bool in) { g_state[0x90 / 8] = in ? (uint64_t)g_client.data() : 0; }

// Same formula as the game (checked on three real views).
static void SetGameAngles(double h, double v) {
    const float m[3][4] = {
        {(float)-cos(h), 0, (float)-sin(h), 0},
        {(float)(sin(h) * sin(v)), (float)cos(v), (float)(-cos(h) * sin(v)), 0},
        {(float)(sin(h) * cos(v)), (float)-sin(v), (float)(-cos(h) * cos(v)), 0}};
    memcpy((char*)g_client.data() + 0x59C50, m, sizeof(m));
}
// Wanted heading in degrees (0 = north) -> game angle.
static void SetHeading(double deg, double v = 0.5) { SetGameAngles((180.0 - deg) * 3.14159265358979 / 180.0, v); }

// --- Fake entities: same layout as in the game ----------------------------

template <class T> static void Put(std::vector<uint64_t>& v, size_t offset, T value) {
    memcpy((char*)v.data() + offset, &value, sizeof(value));
}
struct FakePool {  // pool of one component type, in linked blocks
    uint32_t stride; int perChunk;
    std::vector<std::vector<uint64_t>> data, heads;
    int used = 0;
    FakePool(uint32_t s, int n) : stride(s), perChunk(n) { heads.reserve(16); data.reserve(16); }
    char* Add(uint16_t entity, bool active = true) {
        if (used == (int)heads.size() * perChunk) {
            data.emplace_back((size_t)stride * perChunk / 8 + 1);
            for (int i = 0; i < perChunk; ++i) Put<uint16_t>(data.back(), (size_t)i * stride + 8, 0xFFFF);
            heads.emplace_back(4);
            heads.back()[2] = (uint64_t)data.back().data();
            Put<uint16_t>(heads.back(), 0x1C, (uint16_t)perChunk);
            if (heads.size() > 1) heads[heads.size() - 2][0] = (uint64_t)heads.back().data();
        }
        char* c = (char*)data.back().data() + (size_t)(used++ % perChunk) * stride;
        memcpy(c + 8, &entity, 2);
        c[10] = active ? 0x0F : 0x0E;
        return c;
    }
    uint64_t First() { return heads.empty() ? 0 : (uint64_t)heads[0].data(); }
};
static FakePool g_players(0x1420, 1), g_npcs(0x298, 3);
static std::vector<uint64_t> g_registry(2), g_types(74 * 0x80 / 8), g_pools(74), g_markers(128 * 8);
static uint32_t g_markerCount = 0;

static void AddPlayer(uint16_t entity, float x, float y, float z, bool active = true) {
    const float pos[3] = {x, y, z};
    memcpy(g_players.Add(entity, active) + 0x20, pos, sizeof(pos));
    g_pools[8] = g_players.First();
}
static void MovePlayer(int index, float x, float y, float z) {
    const float pos[3] = {x, y, z};
    memcpy((char*)g_players.data[index].data() + 0x20, pos, sizeof(pos));
}
static void AddMarker(uint16_t entity, uint32_t type, float x, float y, float z) {
    const size_t o = g_markerCount++ * 0x40;
    const float pos[3] = {x, y, z};
    Put(g_markers, o, entity); Put(g_markers, o + 4, type);
    memcpy((char*)g_markers.data() + o + 0x20, pos, sizeof(pos));
    Put(g_client, 0x58400, g_markerCount);
}
static void AddNpc(uint16_t entity) { g_npcs.Add(entity); g_pools[55] = g_npcs.First(); }
static void ClearMarkers() { g_markerCount = 0; Put(g_client, 0x58400, 0u); }

static void SetupEntities() {
    g_registry[0] = (uint64_t)g_types.data(); g_registry[1] = 74;
    Put(g_types, 8 * 0x80, g_players.stride);  Put(g_types, 8 * 0x80 + 0x58, 0x68C0A374u);
    Put(g_types, 55 * 0x80, g_npcs.stride);    Put(g_types, 55 * 0x80 + 0x58, 0x65B975CBu);
    Put(g_client, 0x4CD68, (uint64_t)g_registry.data());
    Put(g_client, 0x4CDF0, (uint64_t)g_pools.data());
    Put(g_client, 0x583F8, (uint64_t)g_markers.data());
    Put(g_client, 0x1470, (uint16_t)0);
}

// --- Fake interface: images, quests and options --------------------------

static std::vector<uint64_t> g_app(0x400 / 8), g_context(0x3400 / 8), g_screen(0x10000 / 8), g_imageTable(0x600 / 8),
    g_options(8), g_quests(2 * 0x6D0 / 8), g_questInfo(0x100 / 8), g_goals(4);
static std::vector<uint64_t> g_entries[3], g_objects[3];
static ID3D11Texture2D* g_textures[3];
static ID3D11ShaderResourceView* g_views[3];
constexpr size_t kUi = 0xE60;

// 0 = NPC: white disc. 1 = merchant: cyan square, colors multiplied by the opacity. 2 = glow: soft white disc.
static void SetupInterface(ID3D11Device* dev) {
    const size_t slots[3] = {0x558, 0x580, 0x10};
    for (int n = 0; n < 3; ++n) {
        const int size = n == 2 ? 256 : 64;
        std::vector<unsigned char> px((size_t)size * size * 4);
        for (int y = 0; y < size; ++y)
            for (int x = 0; x < size; ++x) {
                unsigned char* p = &px[((size_t)y * size + x) * 4];
                const double r = hypot(x + 0.5 - size / 2, y + 0.5 - size / 2) / (size / 2);
                double a = n == 0 ? (r < 0.6) : n == 1 ? (fabs(x - 31.5) < 24 && fabs(y - 31.5) < 24 ? 1.0 : 0.0) : fmax(0, 1 - r * r * r);
                p[0] = n == 1 ? 0 : 255; p[1] = p[2] = (unsigned char)(n == 1 ? 255 * a : 255); p[3] = (unsigned char)(255 * a);
            }
        D3D11_TEXTURE2D_DESC d = {};
        d.Width = d.Height = size; d.MipLevels = d.ArraySize = 1; d.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        d.SampleDesc.Count = 1; d.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        const D3D11_SUBRESOURCE_DATA data = {px.data(), (UINT)size * 4, 0};
        dev->CreateTexture2D(&d, &data, &g_textures[n]);
        dev->CreateShaderResourceView(g_textures[n], nullptr, &g_views[n]);
        g_objects[n].assign(9, 0); g_entries[n].assign(6, 0);
        Put(g_objects[n], 0x10, size); Put(g_objects[n], 0x14, size);
        g_objects[n][6] = (uint64_t)g_textures[n]; g_objects[n][7] = (uint64_t)g_views[n];
        g_entries[n][0] = (uint64_t)g_objects[n].data();
        g_imageTable[slots[n] / 8] = (uint64_t)g_entries[n].data();
    }
    g_block[3] = (uint64_t)g_app.data();
    g_app[0x3C8 / 8] = (uint64_t)g_context.data();
    g_context[0x3360 / 8] = (uint64_t)g_screen.data();
    g_screen[0xF470 / 8] = (uint64_t)g_imageTable.data();
    g_screen[(kUi + 0x1D0) / 8] = (uint64_t)g_client.data() + 0x537C0;
    g_screen[(kUi + 0x420) / 8] = (uint64_t)g_options.data();
    Put(g_options, 0x24, 1.0f);
    g_screen[(kUi + 0x510) / 8] = (uint64_t)g_quests.data();
    g_screen[(kUi + 0x518) / 8] = 2;
    // The first quest is another one. The second one, 0xABCD, wants 2 objects.
    static uint64_t other[0x20] = {0x1111};
    g_quests[0x628 / 8] = (uint64_t)other;
    Put(g_quests, 0x6D0 + 0x628, (uint64_t)g_questInfo.data());
    Put(g_quests, 0x6D0 + 0x6C0, (uint64_t)1);
    g_questInfo[0] = 0xABCD;
    g_questInfo[3] = (uint64_t)g_goals.data();
    Put(g_goals, 4, (uint16_t)2);
}
static void RemoveInterface() {
    g_block[3] = 0;
    for (auto*& v : g_views) { v->Release(); v = nullptr; }
    for (auto*& t : g_textures) { t->Release(); t = nullptr; }
}

static int g_fail = 0;
static void Check(bool ok, const char* what) {
    printf("[%s] %s\n", ok ? " OK " : "FAIL ", what);
    if (!ok) ++g_fail;
}

struct Gfx {
    ID3D11Device* dev = nullptr;
    ID3D11DeviceContext* ctx = nullptr;
    IDXGISwapChain* sc = nullptr;
    bool Create(HWND w, DXGI_SWAP_EFFECT effect, UINT count) {
        DXGI_SWAP_CHAIN_DESC d = {};
        d.BufferCount = count;
        d.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        d.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
        d.OutputWindow = w;
        d.SampleDesc.Count = 1;
        d.Windowed = TRUE;
        d.SwapEffect = effect;
        return SUCCEEDED(D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, nullptr, 0,
                                                       D3D11_SDK_VERSION, &d, &sc, &dev, nullptr, &ctx));
    }
    void Destroy() {
        ctx->ClearState(); ctx->Flush();
        sc->Release(); ctx->Release(); dev->Release();
    }
    // Draws a plain background, presents it, and checks that the render target is intact.
    bool Frame(bool checkState) {
        ID3D11Texture2D* bb = nullptr;
        ID3D11RenderTargetView* rtv = nullptr;
        sc->GetBuffer(0, __uuidof(ID3D11Texture2D), (void**)&bb);
        dev->CreateRenderTargetView(bb, nullptr, &rtv);
        const float c[4] = {0.25f, 0.45f, 0.65f, 1};
        ctx->ClearRenderTargetView(rtv, c);

        ID3D11Texture2D* off = nullptr;
        ID3D11RenderTargetView *offRtv = nullptr, *after = nullptr;
        if (checkState) {
            D3D11_TEXTURE2D_DESC td = {};
            td.Width = td.Height = 32; td.MipLevels = td.ArraySize = 1;
            td.Format = DXGI_FORMAT_R8G8B8A8_UNORM; td.SampleDesc.Count = 1;
            td.BindFlags = D3D11_BIND_RENDER_TARGET;
            dev->CreateTexture2D(&td, nullptr, &off);
            dev->CreateRenderTargetView(off, nullptr, &offRtv);
            ctx->OMSetRenderTargets(1, &offRtv, nullptr);
        }
        const HRESULT hr = sc->Present(0, 0);
        bool ok = SUCCEEDED(hr);
        if (checkState) {
            ctx->OMGetRenderTargets(1, &after, nullptr);
            ok = ok && after == offRtv;
            if (after) after->Release();
            ctx->OMSetRenderTargets(0, nullptr, nullptr);
            offRtv->Release(); off->Release();
        }
        rtv->Release(); bb->Release();
        MSG m;
        while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&m);
        return ok;
    }
    void Pixels(std::vector<unsigned char>& out, UINT& w, UINT& h) {
        ID3D11Texture2D *bb = nullptr, *st = nullptr;
        sc->GetBuffer(0, __uuidof(ID3D11Texture2D), (void**)&bb);
        D3D11_TEXTURE2D_DESC td; bb->GetDesc(&td);
        w = td.Width; h = td.Height;
        td.Usage = D3D11_USAGE_STAGING; td.BindFlags = 0; td.CPUAccessFlags = D3D11_CPU_ACCESS_READ; td.MiscFlags = 0;
        dev->CreateTexture2D(&td, nullptr, &st);
        ctx->CopyResource(st, bb);
        D3D11_MAPPED_SUBRESOURCE m;
        ctx->Map(st, 0, D3D11_MAP_READ, 0, &m);
        out.resize((size_t)w * h * 4);
        for (UINT y = 0; y < h; ++y) memcpy(&out[(size_t)y * w * 4], (char*)m.pData + (size_t)y * m.RowPitch, w * 4);
        ctx->Unmap(st, 0); st->Release(); bb->Release();
    }
    // Measures the compass (N is red) and saves the image as BMP if file is given.
    struct Shot { int changed = 0, red = 0; double redX = -1; UINT w = 0, h = 0; };
    Shot Capture(const char* file) {
        Shot r;
        ID3D11Texture2D *bb = nullptr, *st = nullptr;
        sc->GetBuffer(0, __uuidof(ID3D11Texture2D), (void**)&bb);
        D3D11_TEXTURE2D_DESC td; bb->GetDesc(&td);
        const UINT w = r.w = td.Width, h = r.h = td.Height;
        td.Usage = D3D11_USAGE_STAGING; td.BindFlags = 0; td.CPUAccessFlags = D3D11_CPU_ACCESS_READ; td.MiscFlags = 0;
        dev->CreateTexture2D(&td, nullptr, &st);
        ctx->CopyResource(st, bb);
        D3D11_MAPPED_SUBRESOURCE m;
        ctx->Map(st, 0, D3D11_MAP_READ, 0, &m);
        std::vector<unsigned char> px(w * h * 4);
        double sx = 0;
        for (UINT y = 0; y < h; ++y)
            for (UINT x = 0; x < w; ++x) {
                const unsigned char* s = (unsigned char*)m.pData + y * m.RowPitch + x * 4;
                unsigned char* d = &px[(y * w + x) * 4];
                d[0] = s[2]; d[1] = s[1]; d[2] = s[0]; d[3] = 255;
                if (abs(s[0] - 64) + abs(s[1] - 115) + abs(s[2] - 166) > 12) ++r.changed;
                // Average weighted by the strength of the red: accurate to a fraction of a pixel.
                const int red = s[0] - s[1] - 60;
                if (red > 0) { r.red += red; sx += (double)x * red; }
            }
        if (r.red) r.redX = (sx / r.red + 0.5) / w;
        ctx->Unmap(st, 0); st->Release(); bb->Release();
        BITMAPINFOHEADER ih = {sizeof(ih), (LONG)w, -(LONG)h, 1, 32, BI_RGB};
        BITMAPFILEHEADER fileHeader = {0x4D42, (DWORD)(sizeof(fileHeader) + sizeof(ih) + px.size()), 0, 0, sizeof(fileHeader) + sizeof(ih)};
        FILE* f = nullptr;
        if (file && !fopen_s(&f, file, "wb")) {
            fwrite(&fileHeader, sizeof(fileHeader), 1, f); fwrite(&ih, sizeof(ih), 1, f); fwrite(px.data(), px.size(), 1, f);
            fclose(f);
        }
        return r;
    }
};

static bool LogContains(const char* text) {
    static char buf[1 << 20];
    FILE* f = _fsopen("mods\\logs\\pk_compass.log", "rb", _SH_DENYNO);
    if (!f) return false;
    const size_t n = fread(buf, 1, sizeof(buf) - 1, f);
    fclose(f);
    buf[n] = 0;
    return strstr(buf, text) != nullptr;
}

static void Frames(Gfx& g, int n) { for (int i = 0; i < n; ++i) { g.Frame(false); Sleep(5); } }

// Icons: white = NPC, blue = player, gold = merchant. They cover the
// letters: so the image is compared with the same one without icons.
static void Frames(Gfx& g, int n);
static void PixelsWithoutIcons(Gfx& g, std::vector<unsigned char>& px, UINT& w, UINT& h) {
    const uint64_t players = g_pools[8], npcs = g_pools[55];
    g_pools[8] = g_pools[55] = 0;
    Frames(g, 60);
    g.Pixels(px, w, h);
    g_pools[8] = players; g_pools[55] = npcs;
    Frames(g, 60);
}
struct Blob { double weight = 0, x = -1; int peak = 0; int height = 0; };
static Blob MeasureIcon(Gfx& g, char color, double fromX = 0, double toX = 1, const char* file = nullptr) {
    Blob b;
    std::vector<unsigned char> px, ref;
    UINT w, h;
    g.Pixels(px, w, h);
    PixelsWithoutIcons(g, ref, w, h);
    if (file) g.Capture(file);
    const int y0 = (int)(h * 0.015), y1 = (int)(h * 0.015 + 46.0 * h / 1080);
    double sx = 0;
    int top = 9999, bottom = -1;
    for (int y = y0; y < y1; ++y)
        for (int x = (int)(fromX * w); x < (int)(toX * w); ++x) {
            const unsigned char* s = &px[((size_t)y * w + x) * 4];
            const unsigned char* o = &ref[((size_t)y * w + x) * 4];
            if (abs(s[0] - o[0]) + abs(s[1] - o[1]) + abs(s[2] - o[2]) < 24) continue;
            int v = 0;
            if (color == 'w') v = s[0] - o[0] - 8;                                 // lightened
            if (color == 'b') v = s[0] < 120 && s[2] > 175 ? s[2] - 170 : 0;       // bright blue
            if (color == 'y') v = s[0] > 150 && s[2] < 140 ? s[0] - s[2] : 0;      // gold
            if (v <= 0) continue;
            b.weight += v; sx += (double)x * v;
            if (s[0] > b.peak) b.peak = s[0];
            if (y < top) top = y;
            if (y > bottom) bottom = y;
        }
    if (b.weight > 0) { b.x = (sx / b.weight + 0.5) / w; b.height = bottom - top + 1; }
    return b;
}
static double ExpectedX(double bearing, double heading) {
    return 0.5 + remainder(bearing - heading, 360.0) / 180.0 * 0.36;
}
static double BearingTo(const float (&from)[3], double x, double z) {
    return atan2(x - from[0], z - from[2]) * 57.29577951308232;
}

static void TestIcons(Gfx& g) {
    const float me[3] = {84.0603f, 66.0f, 118.5719f};
    AddPlayer(0, me[0], me[1], me[2]);
    char msg[160];

    // Real list noted in game on 2026-12-27: 5 NPCs, 17 icons.
    // Only one has an icon above its head: the game draws nothing for types 6 (option off) and 10.
    AddMarker(0x168, 6, 98.5f, 66.1f, 120.5f); AddMarker(0x168, 10, 98.5f, 66.1f, 120.5f);
    AddMarker(0xA5, 6, 79.5f, 55.1f, 149.5f);
    for (int i = 0; i < 6; ++i) AddMarker(0xA5, 10, 79.5f, 55.1f, 149.5f);
    AddMarker(0xD1, 2, 91.5f, 55.1f, 144.5f);
    AddMarker(0xCF, 6, 79.5f, 54.8f, 138.0f);   // tutorial marker, not an NPC
    for (int i = 0; i < 3; ++i) AddMarker(0x33, 10, 114.5f, 54.1f, 87.5f);
    AddMarker(0x121, 10, 133.0f, 30.0f, 121.0f); // quest location, not an NPC
    AddMarker(0x173, 6, 126.5f, 70.1f, 130.5f); AddMarker(0x173, 10, 126.5f, 70.1f, 130.5f);
    for (int e : {0x168, 0xA5, 0xD1, 0x33, 0x173}) AddNpc((uint16_t)e);
    SetHeading(20.8);
    Frames(g, 80);
    MeasureIcon(g, 'w', 0, 1, "test_real_scene.bmp");
    Check(LogContains("On the island: 1 NPC(s), 0 other player(s)."), "real scene: only the NPC with an icon above its head");

    // A single NPC, farther and farther away: smaller and fainter.
    double lastPeak = 999; int lastHeight = 999; bool shrinks = true, fades = true;
    for (double d : {5.0, 25.0, 45.0, 65.0, 100.0}) {
        ClearMarkers();
        AddMarker(0xD1, 2, (float)(me[0] + d * sin(0.5)), 66, (float)(me[2] + d * cos(0.5)));
        SetHeading(0.5 * 57.29577951308232);
        Frames(g, 80);
        const Blob b = MeasureIcon(g, 'w', 0.45, 0.55);
        printf("       %3.0f blocks: height %d px, brightness %d, x=%.4f\n", d, b.height, b.peak, b.x);
        shrinks &= b.height <= lastHeight; fades &= b.peak < lastPeak || d == 5.0;
        lastHeight = b.height; lastPeak = b.peak;
        if (d == 5.0) Check(b.peak > 215 && fabs(b.x - 0.5) < 0.003, "close NPC: clearly visible, centered when looking at it");
    }
    Check(shrinks && lastHeight < 14, "the icon shrinks with distance");
    Check(fades && lastPeak < 140, "the icon gets more transparent with distance");

    // Direction: the icon is in the right place for several headings, even near 360.
    ClearMarkers();
    AddMarker(0xD1, 2, 91.5f, 55.1f, 144.5f);
    const double bearing = BearingTo(me, 91.5, 144.5);
    bool placed = true;
    for (double h : {0.0, 40.0, 350.0, 300.0}) {
        SetHeading(h);
        Frames(g, 60);
        const Blob b = MeasureIcon(g, 'w');
        placed &= fabs(b.x - ExpectedX(bearing, h)) < 0.004;
    }
    Check(placed, "the icon is in the right direction");
    SetHeading(bearing + 180);
    Frames(g, 3);
    Check(MeasureIcon(g, 'w').weight == 0, "an NPC behind us is not shown");

    // Merchant.
    ClearMarkers();
    AddMarker(0xD1, 3, me[0], 66, me[2] + 6);
    SetHeading(0);
    Frames(g, 60);
    Check(MeasureIcon(g, 'y', 0.45, 0.55).weight > 500, "a merchant is gold");

    // Online: another player, to the east. Our own player does not count.
    ClearMarkers();
    AddPlayer(0x2A, me[0] + 12, 66, me[2]);
    AddPlayer(0x2B, me[0] - 12, 66, me[2], false);  // inactive component
    SetHeading(90);
    Frames(g, 60);
    Blob b = MeasureIcon(g, 'b', 0, 1, "test_player.bmp");
    snprintf(msg, sizeof(msg), "other player shown in blue, to the east (x=%.4f)", b.x);
    Check(b.weight > 200 && fabs(b.x - 0.5) < 0.004, msg);
    Check(LogContains("On the island: 0 NPC(s), 1 other player(s)."), "only one other player counted, not us");
    MovePlayer(1, me[0] + 9, 66, me[2] + 9);  // north-east
    Frames(g, 2);
    b = MeasureIcon(g, 'b');
    Check(fabs(b.x - ExpectedX(45, 90)) < 0.004, "the icon follows the player as they move");

    // Inconsistent memory: nothing shown, no crash.
    Put(g_client, 0x58400, 5000u);
    Frames(g, 5);
    Put(g_client, 0x58400, 3u);
    Put(g_client, 0x583F8, (uint64_t)0x123456789000);
    Frames(g, 5);
    Put(g_client, 0x583F8, (uint64_t)g_markers.data());
    const uint64_t first = g_pools[8];
    g_players.heads[1][0] = first;                    // looping chain
    Frames(g, 5);
    g_pools[8] = 0x123456789000;
    Frames(g, 5);
    g_pools[8] = first;
    g_types[8 * 16 + 0x58 / 8] = 0;                   // type not found
    Frames(g, 40);
    Check(MeasureIcon(g, 'b').weight == 0, "inconsistent data: icons hidden, no crash");
    ClearMarkers();
    Frames(g, 40);
}

// Average color of the 9 pixels at an offset (in pixels of a 1080p screen) from the middle of the bar.
struct Rgb { int r, g, b; };
static Rgb ColorAt(Gfx& g, double dx) {
    std::vector<unsigned char> px; UINT w, h;
    g.Pixels(px, w, h);
    const int cx = (int)(w * 0.5 + dx * h / 1080.0), cy = (int)(h * (0.015 + 23.0 / 1080));
    int s[3] = {};
    for (int y = -1; y <= 1; ++y) for (int x = -1; x <= 1; ++x) for (int c = 0; c < 3; ++c) s[c] += px[((size_t)(cy + y) * w + cx + x) * 4 + c];
    return {s[0] / 9, s[1] / 9, s[2] / 9};
}

// The images of the game, one NPC straight ahead (east: no letter close to the glow).
static void TestGameImages(Gfx& g) {
    const float me[3] = {84.0603f, 66.0f, 118.5719f};
    g_types[8 * 16 + 0x58 / 8] = 0; Put(g_types, 8 * 0x80 + 0x58, 0x68C0A374u);  // undo the previous test
    g_players.heads[1][0] = 0;
    MovePlayer(1, me[0], 66, me[2] - 9);
    SetHeading(67);
    auto show = [&](uint32_t type, uint32_t quest, uint32_t state) {
        ClearMarkers();
        const double a = 67 / 57.29577951308232;
        AddMarker(0xD1, type, (float)(me[0] + 5 * sin(a)), 66, (float)(me[2] + 5 * cos(a)));
        Put(g_markers, 0xC, quest); Put(g_markers, 0x10, state);
        Frames(g, 60);
    };
    char msg[160];
    auto check = [&](bool ok, const char* what, Rgb a, Rgb b) {
        snprintf(msg, sizeof(msg), "%s (center %d,%d,%d, edge %d,%d,%d)", what, a.r, a.g, a.b, b.r, b.g, b.b);
        Check(ok, msg);
    };
    SetupInterface(g.dev);
    show(10, 0, 0);
    const Rgb bg = ColorAt(g, 19);  // the bar without an icon: the glow is measured against it
    auto near_ = [&](Rgb a) { return abs(a.r - bg.r) + abs(a.g - bg.g) + abs(a.b - bg.b) < 12; };
    auto isOrange = [&](Rgb a, int least) { return a.r - bg.r > least && a.r - bg.r > 2 * (a.g - bg.g) && a.b <= bg.b; };
    show(2, 0, 0);
    Rgb c = ColorAt(g, 0), e = ColorAt(g, 19);
    g.Capture("test_image_npc.bmp");
    check(c.r > 215 && c.b > 215 && near_(e), "NPC: image of the game, no glow", c, e);
    show(3, 0, 0);
    c = ColorAt(g, 0); e = ColorAt(g, 14);
    g.Capture("test_image_shop.bmp");
    check(c.r < 60 && c.g > 200 && c.b > 200 && e.g > 200, "merchant: its own image", c, e);
    Check(LogContains("Game icon copied: merchant, 64 x 64, premultiplied.") && LogContains("Game icon copied: NPC, 64 x 64."),
          "both kinds of transparency recognized");
    show(4, 0x9999, 2);
    int low = 999, high = 0;
    bool orange = true;
    for (int i = 0; i < 60; ++i) {
        Frames(g, 4);
        e = ColorAt(g, 23);
        orange &= isOrange(e, 30);
        low = std::min(low, e.r); high = std::max(high, e.r);
    }
    c = ColorAt(g, 0);
    g.Capture("test_image_quest.bmp");
    check(orange && high > low + 8 && c.g > 215, "new quest: white image, orange glow that pulses", c, e);
    show(4, 0xABCD, 4);
    c = ColorAt(g, 0); e = ColorAt(g, 18);
    check(isOrange(e, 30) && e.r < low + 20 && c.g > 215, "quest in progress: goal not reached, faint orange", c, e);
    Put(g_quests, 0x6D0 + 0x648, (uint64_t)2);
    Frames(g, 5);
    c = ColorAt(g, 0); e = ColorAt(g, 18);
    g.Capture("test_image_ready.bmp");
    check(e.g - bg.g > 30 && e.g - bg.g > 2 * (e.r - bg.r) && e.b <= bg.b && c.r > 215, "quest to hand in: green", c, e);
    Put(g_questInfo, 0x80, 3u); Put(g_markers, 0x10, 2u);
    Frames(g, 5);
    e = ColorAt(g, 20);
    check(e.b > e.g + 40 && e.r > e.g + 30, "special quest: purple", c, e);
    Put(g_options, 0x24, 0.0f);
    Frames(g, 5);
    e = ColorAt(g, 20);
    check(near_(e), "no glow when the game option is off", c, e);
    Put(g_options, 0x24, 1.0f);
    // Merchant with a quest: two markers for the same NPC.
    show(4, 0x9999, 2);
    AddMarker(0xD1, 3, me[0] + 5 * sinf(67 / 57.29578f), 66, me[2] + 5 * cosf(67 / 57.29578f));
    Frames(g, 5);
    c = ColorAt(g, 0); e = ColorAt(g, 23);
    check(c.r < 60 && c.g > 200 && isOrange(e, 30), "merchant with a quest: its bag and the glow", c, e);
    show(10, 0, 0);
    Frames(g, 20);
    Check(MeasureIcon(g, 'w').weight == 0, "nothing above the head: nothing on the compass");
    // The other player: the game's figure, in blue.
    ClearMarkers();
    MovePlayer(1, me[0] + 5 * sinf(67 / 57.29578f), 66, me[2] + 5 * cosf(67 / 57.29578f));
    Frames(g, 60);
    c = ColorAt(g, 0); e = ColorAt(g, 19);
    check(c.r < 120 && c.b > 215 && near_(e), "other player: same figure, in blue", c, e);
    MovePlayer(1, me[0], 66, me[2] - 9);
    // An address that is not a texture: drawn figure, the compass stays.
    const uint64_t good = g_objects[0][7];
    g_objects[0][7] = (uint64_t)g_goals.data();
    show(2, 0, 0);
    Check(LogContains("Could not copy the game icon: NPC.") && MeasureIcon(g, 'w', 0.45, 0.55).weight > 500,
          "wrong address: a drawn figure replaces the image");
    g_objects[0][7] = good;
    g_screen[(kUi + 0x1D0) / 8] = 0;  // not the interface we expect
    Frames(g, 5);
    Check(MeasureIcon(g, 'w', 0.45, 0.55).weight > 500, "unknown interface: the icons are still there");
    ClearMarkers();
    RemoveInterface();
    Frames(g, 40);
}

// Expected position of N: 180 degrees visible over 36% of the width.
static void CheckHeading(Gfx& g, double deg, const char* file) {
    SetHeading(deg);
    Frames(g, 2);
    const Gfx::Shot s = g.Capture(file);
    const double expected = 0.5 + remainder(0.0 - deg, 360.0) / 180.0 * 0.36;
    char msg[128];
    sprintf_s(msg, "heading %.1f: N at x=%.4f, expected %.4f", deg, s.redX, expected);
    Check(s.red > 500 && fabs(s.redX - expected) < 0.003, msg);
}

int main() {
    WNDCLASSW wc = {};
    wc.lpfnWndProc = DefWindowProcW;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"CompassTest";
    RegisterClassW(&wc);
    HWND w = CreateWindowExW(WS_EX_NOACTIVATE, L"CompassTest", L"PK Compass test", WS_POPUP, 0, 0, 1280, 720,
                             nullptr, nullptr, wc.hInstance, nullptr);
    ShowWindow(w, SW_SHOWNOACTIVATE);

    Gfx g;
    if (!g.Create(w, DXGI_SWAP_EFFECT_DISCARD, 1)) { printf("DirectX 11 not available\n"); return 2; }
    for (int i = 0; i < 3; ++i) g.Frame(false);

    HMODULE dll = LoadLibraryW(L"PK_Compass.dll");
    Check(dll != nullptr, "PK_Compass.dll loads");
    if (!dll) return 1;
    auto init = (bool (*)())GetProcAddress(dll, "PK_ModInit");
    auto stop = (void (*)())GetProcAddress(dll, "PK_ModShutdown");
    Check(init && stop && GetProcAddress(dll, "PK_GetModInfo"), "the 3 exports are there");
    if (!init || !stop) return 1;
    SetupFakeGame();
    SetHeading(0);
    // Settings file from an older version, with a personal setting.
    CreateDirectoryA("mods", nullptr);
    CreateDirectoryA("mods\\config", nullptr);
    DeleteFileA("mods\\config\\pk_compass.ini");
    DeleteFileA("mods\\logs\\pk_compass.log");
    WritePrivateProfileStringA("Compass", "VisibleAngle", "180", ".\\mods\\config\\pk_compass.ini");
    Check(init(), "PK_ModInit succeeds");

    bool ok = true;
    for (int i = 0; i < 30; ++i) ok &= g.Frame(false);
    Check(ok, "30 frames presented");
    Check(g.Capture("test_menu.bmp").changed == 0, "nothing is shown without a camera (menu)");
    Check(GetPrivateProfileIntA("Icons", "FarDistance", -1, ".\\mods\\config\\pk_compass.ini") == 80 &&
          GetPrivateProfileIntA("Compass", "VisibleAngle", -1, ".\\mods\\config\\pk_compass.ini") == 180,
          "new settings added, old ones kept");

    EnterWorld(true);
    Frames(g, 80);
    CheckHeading(g, 0, "test_north.bmp");
    CheckHeading(g, 45, "test_north_east.bmp");
    CheckHeading(g, 315, "test_north_west.bmp");
    CheckHeading(g, 359.9, nullptr);
    CheckHeading(g, 0.1, nullptr);
    SetHeading(20, 1.45);
    Frames(g, 2);
    Check(fabs(g.Capture(nullptr).redX - (0.5 - 20 / 180.0 * 0.36)) < 0.003, "same heading when looking straight down");
    SetHeading(180);
    Frames(g, 2);
    Check(g.Capture("test_south.bmp").red == 0, "facing south, N is not visible");

    TestIcons(g);
    TestGameImages(g);

    // Continuous turn in steps of 0.25 degrees through 360: the N must
    // move steadily, without a jump.
    double prev = -1, worst = 0;
    for (int i = -40; i <= 40; ++i) {
        SetHeading(360.0 + i * 0.25);
        g.Frame(false);
        const double x = g.Capture(nullptr).redX;
        if (prev >= 0) worst = fmax(worst, fabs((prev - x) * 1280 - 0.25 / 180 * 0.36 * 1280));
        prev = x;
    }
    printf("       largest gap to the ideal movement: %.2f pixel\n", worst);
    Check(worst < 0.6, "smooth turn when going from 360 to 0");

    // Inconsistent memory: hide it instead of showing nonsense.
    memset((char*)g_client.data() + 0x59C50, 0x41, 48);
    Frames(g, 100);
    Check(g.Capture(nullptr).changed == 0, "hidden if the matrix is invalid");
    SetHeading(0);
    g_state[0x90 / 8] = 0x123456789000;
    Frames(g, 30);
    Check(g.Capture(nullptr).changed == 0, "hidden if a pointer is invalid, no crash");
    EnterWorld(true);
    Frames(g, 60);

    WritePrivateProfileStringA("Compass", "PositionX", "0,25", ".\\mods\\config\\pk_compass.ini");
    WritePrivateProfileStringA("Compass", "Size", "1.5", ".\\mods\\config\\pk_compass.ini");
    Sleep(1100);
    Frames(g, 3);
    Check(fabs(g.Capture("test_settings.bmp").redX - 0.25) < 0.003, "settings read again while the game runs");
    WritePrivateProfileStringA("Compass", "PositionX", "0.5", ".\\mods\\config\\pk_compass.ini");
    WritePrivateProfileStringA("Compass", "Size", "1", ".\\mods\\config\\pk_compass.ini");
    Sleep(1100);
    Frames(g, 3);
    Check(g.Frame(true), "the game's render target is restored");

    SetWindowPos(w, nullptr, 0, 0, 1000, 600, SWP_NOACTIVATE | SWP_NOZORDER | SWP_NOMOVE);
    Check(SUCCEEDED(g.sc->ResizeBuffers(0, 1000, 600, DXGI_FORMAT_UNKNOWN, 0)), "ResizeBuffers accepted");
    for (int i = 0; i < 10; ++i) g.Frame(false);
    CheckHeading(g, 10, "test_1000x600.bmp");

    // The game destroys and recreates everything (display mode change): a
    // forgotten reference would make the creation fail in "flip" mode.
    g.Destroy();
    bool cycles = true;
    for (int n = 0; n < 3; ++n) {
        Gfx f;
        if (!f.Create(w, DXGI_SWAP_EFFECT_FLIP_DISCARD, 2)) { cycles = false; break; }
        for (int i = 0; i < 10; ++i) cycles &= f.Frame(false);
        cycles &= SUCCEEDED(f.sc->ResizeBuffers(0, 800 + n * 50, 500, DXGI_FORMAT_UNKNOWN, 0));
        for (int i = 0; i < 10; ++i) cycles &= f.Frame(false);
        IDXGISwapChain1* s1 = nullptr;
        if (SUCCEEDED(f.sc->QueryInterface(__uuidof(IDXGISwapChain1), (void**)&s1))) {
            DXGI_PRESENT_PARAMETERS p = {};
            cycles &= SUCCEEDED(s1->Present1(0, 0, &p));
            s1->Release();
        }
        f.Destroy();
    }
    Check(cycles, "3 device recreations in flip mode");

    // After stopping, frames go through without the compass and without a crash.
    Gfx e;
    Check(e.Create(w, DXGI_SWAP_EFFECT_DISCARD, 1), "device recreated");
    e.Frame(false);
    Check(e.Capture(nullptr).changed > 100, "compass visible before stopping");
    stop();
    for (int i = 0; i < 5; ++i) e.Frame(false);
    Check(e.Capture(nullptr).changed == 0, "nothing left after PK_ModShutdown");
    e.Destroy();
    printf("%s\n", g_fail ? "RESULT: FAILED" : "RESULT: ALL GOOD");
    return g_fail ? 1 : 0;
}
