// Checks the parts of PK Relief that need neither the game nor a graphics card: its lists, its shader, the calculation of the heights
// on a made-up block, and the file where they are kept.
#include <windows.h>
#include <d3dcompiler.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <set>

#include "../src/blocks.h"
#include "../src/patcher.h"

int g_failures = 0;
void Check(bool ok, const char* what) { printf("%s %s\n", ok ? "OK   " : "FAIL ", what); if (!ok) ++g_failures; }
std::string Text(const std::wstring& path) { std::ifstream f(path, std::ios::binary); return {std::istreambuf_iterator<char>(f), {}}; }

// A made-up block, 96 x 96: round hills whose top is 6 pixels above the ground, stored like the normal maps of the game (BC3).
constexpr int N = 96;
double Hill(int x, int y) { const double p = 2 * 3.14159265358979 / 48; return 3 * std::sin(p * x) * std::sin(p * y); }
std::vector<uint8_t> NormalMap() {
    std::vector<uint8_t> out((size_t)N * N);
    for (int by = 0; by < N / 4; ++by) for (int bx = 0; bx < N / 4; ++bx) {
        double a[16], g[16]; uint8_t* b = &out[((size_t)by * (N / 4) + bx) * 16];
        for (int k = 0; k < 16; ++k) {
            const int x = bx * 4 + k % 4, y = by * 4 + k / 4; const double dx = (Hill(x + 1, y) - Hill(x - 1, y)) / 2, dy = (Hill(x, y + 1) - Hill(x, y - 1)) / 2, n = std::sqrt(1 + dx * dx + dy * dy);
            a[k] = (-dx / n + 1) * 127.5; g[k] = (dy / n + 1) * 127.5;
        }
        b[0] = (uint8_t)std::ceil(*std::max_element(a, a + 16)); b[1] = (uint8_t)std::floor(*std::min_element(a, a + 16)); if (b[0] == b[1]) ++b[0];
        const int hi = std::min(63, (int)std::ceil(*std::max_element(g, g + 16) * 63 / 255)), lo = (int)(*std::min_element(g, g + 16) * 63 / 255), c0 = hi << 5, c1 = lo << 5;
        b[8] = (uint8_t)c0; b[9] = (uint8_t)(c0 >> 8); b[10] = (uint8_t)c1; b[11] = (uint8_t)(c1 >> 8);
        uint64_t bits = 0; uint32_t which = 0;
        for (int k = 0; k < 16; ++k) {
            const int s = std::clamp((int)std::lround((b[0] - a[k]) * 7 / (b[0] - b[1])), 0, 7); bits |= (uint64_t)(s == 0 ? 0 : s == 7 ? 1 : s + 1) << (3 * k);
            const double t = hi == lo ? 0 : (hi - g[k] * 63 / 255) / (hi - lo); const int q = std::clamp((int)std::lround(t * 3), 0, 3); which |= (uint32_t)(q == 0 ? 0 : q == 3 ? 1 : q + 1) << (2 * k);
        }
        for (int i = 0; i < 6; ++i) b[2 + i] = (uint8_t)(bits >> (8 * i));
        for (int i = 0; i < 4; ++i) b[12 + i] = (uint8_t)(which >> (8 * i));
    }
    return out;
}

int main() {
    // The lists that come with the mod.
    BlockList list; std::string why;
    Check(list.Load(Text(RELIEF_SRC L"data/blocks.txt"), Text(RELIEF_SRC L"data/worlds.txt"), why), "lists read");
    size_t relief = 0, places = 0; std::set<uint64_t> keys; for (const Block& b : list.blocks) relief += b.recipe.kind != "none" && b.usual > 0 && b.usual <= 0.5f;
    for (const World& w : list.worlds) { places += w.places.size(); keys.insert(w.key); Check(w.normalKey && w.specularKey && w.places.size() > 50, w.name.c_str()); }
    Check(list.blocks.size() == 123 && relief == 117, "123 textures, 117 with relief"); Check(list.worlds.size() == 26 && keys.size() == 26 && places > 1500, "26 different worlds");
    BlockList bad; Check(!bad.Load("nothing here", "", why) && !why.empty(), "damaged lists refused");

    // The shader, and what is inserted in the game's own.
    const std::string hlsl = Text(RELIEF_SRC L"shaders/relief.hlsl"); ID3DBlob *code = nullptr, *errors = nullptr;
    Check(SUCCEEDED(D3DCompile(hlsl.data(), hlsl.size(), "relief.hlsl", nullptr, nullptr, "main", "ps_4_0", D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &code, &errors)), "shader compiled");
    if (errors) printf("%s\n", (const char*)errors->GetBufferPointer());
    if (code) {
        const uint8_t* p = (const uint8_t*)code->GetBufferPointer(); const patcher::Bytes ours(p, p + code->GetBufferSize()); patcher::Bytes out; uint32_t sum[4];
        patcher::Checksum(ours.data(), ours.size(), sum); Check(!memcmp(sum, ours.data() + 4, 16), "checksum of a shader");
        Check(!patcher::Insert(patcher::Bytes(400, 7), ours, out, why) && !why.empty(), "not a shader: refused");
    }

    // The heights of the made-up block.
    std::atomic<bool> stop{false}; TilePixels tile; tile.size = N; tile.normal = NormalMap(); Recipe r; Check(r.Read("surface,pull=0,grain=0.05,boost=1,sink=0"), "recipe read"); r.depth = 0.1;
    const auto h = Sculpt(r, 96, tile, stop); double worst = 0; for (size_t i = 0; i < h.size(); ++i) worst = std::max(worst, std::fabs(h[i] / 255.0 - (Hill((int)(i % N), (int)(i / N)) + 3) / 6));
    printf("made-up block: at most %.1f %% away\n", worst * 100); Check(h.size() == (size_t)N * N && worst < 0.08, "the hills are found again");
    stop = true; Check(Sculpt(r, 96, tile, stop).empty(), "stops when asked"); stop = false;
    tile.normal.pop_back(); Check(Sculpt(r, 96, tile, stop).empty(), "missing pixels: nothing made"); Check(!r.Read("surface,unknown=1") && !r.Read("unknown"), "unknown recipes refused");

    // The file where they are kept.
    const std::wstring file = L"heights.bin"; DeleteFileW(file.c_str()); HeightStore store; std::vector<uint8_t> back; const Block &a = list.blocks[0], &b = list.blocks[1]; std::vector<uint8_t> flat((size_t)N * N, 9);
    store.Load(file); Check(store.Count() == 0, "no file: nothing kept"); store.Put(a, N, h); store.Put(b, N, flat); Check(store.Save(file), "file written");
    HeightStore again; again.Load(file); Check(again.Count() == 2 && again.Read(a, N, back) && back == h && again.Read(b, N, back) && back == flat, "file read again");
    Block changed = a; ++changed.version; Check(!again.Has(changed, N) && !again.Has(a, N * 2), "another recipe or size: made again");
    std::string all = Text(file); all[60] ^= 1; { std::ofstream f(file, std::ios::binary); f << all; } again.Load(file); Check(again.Count() == 1, "only the damaged part is lost");
    { std::ofstream f(file, std::ios::binary); f << "something else"; } again.Load(file); Check(again.Count() == 0, "not our file: ignored");
    printf("%d failure(s)\n", g_failures); return g_failures != 0;
}
