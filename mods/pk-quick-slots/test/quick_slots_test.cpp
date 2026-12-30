// Tests the slots without the game: a fake game in memory, a fake host that uses the items with a
// delay, and a DirectX 11 window. PK_Craft.dll is loaded first: it hooks the function that we call.
#include "fake_game.h"

#include <d3d11.h>
#include <functional>

#include "../src/items.h"

struct FakeMouse { LONG active, x, y, right, width, height; };
static volatile FakeMouse* g_mouse = nullptr;
static volatile LONG* g_keys = nullptr;
static ID3D11Device* g_dev = nullptr;
static ID3D11DeviceContext* g_ctx = nullptr;
static IDXGISwapChain* g_sc = nullptr;

// --- Fake functions: same start as the real ones, then the stack is restored and ours is called.
#define JUMP 0xFF, 0x25, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0
__declspec(allocate(".pkfake")) extern const unsigned char g_fakeHotbar[] = {
    0x40, 0x55, 0x53, 0x56, 0x57, 0x41, 0x55, 0x41, 0x56, 0x48, 0x8D, 0xAC, 0x24, 0xE8, 0xFE, 0xFF, 0xFF, 0xB8, 0x18, 0x02, 0, 0,
    0xE8, 44, 0, 0, 0, 0x48, 0x2B, 0xE0, 0x48, 0x8B, 0x05, 0, 0, 0, 0, 0x48, 0x33, 0xC4, 0x48, 0x89, 0x85, 0xA0, 0, 0, 0,
    0x8B, 0x81, 0xC0, 0x0F, 0, 0, 0x4C, 0x8B, 0xF2, 0x48, 0x8B, 0xB1, 0xB8, 0x0F, 0, 0, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC,
    0x48, 0x83, 0xC4, 0x08, 0x41, 0x5E, 0x41, 0x5D, 0x5F, 0x5E, 0x5B, 0x5D, JUMP};
__declspec(allocate(".pkfake")) extern const unsigned char g_fakeBackpack[0xA0] = {
    0x48, 0x89, 0x5C, 0x24, 0x08, 0x45, 0x33, 0xD2, 0x4C, 0x8B, 0xCA, 0x4C, 0x8B, 0xC1, 0x44, 0x38, 0x52, 0x12, 0x74, 0x7E,
    0x44, 0x38, 0x52, 0x69, 0x75, 0x0B, 0x44, 0x38, 0x52, 0x11, 0x75, 0x05, 0x45, 0x32, 0xDB, 0xEB, 0x03, 0x41, 0xB3, 0x01,
    0x4C, 0x39, 0x91, 0x08, 0x0F, 0, 0};  // the jump is written at 0x92 by Aim
__declspec(allocate(".pkfake")) extern const unsigned char g_fakeIcon[] = {
    0x48, 0x89, 0x5C, 0x24, 0x10, 0x48, 0x89, 0x6C, 0x24, 0x18, 0x48, 0x89, 0x74, 0x24, 0x20, 0x57, 0x41, 0x54, 0x41, 0x55, 0x41,
    0x56, 0x41, 0x57, 0xB8, 0x50, 0, 0, 0, 0xE8, 34, 0, 0, 0, 0x48, 0x2B, 0xE0, 0x48, 0x8B, 0x41, 0x08, 0x4D, 0x8B, 0xF9, 0x45,
    0x8B, 0xE0, 0x8B, 0xFA, 0x4C, 0x8B, 0xE9, 0x48, 0x8B, 0xB0, 0x60, 0x09, 0x01, 0, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC,
    0x48, 0x83, 0xC4, 0x08, 0x41, 0x5F, 0x41, 0x5E, 0x41, 0x5D, 0x41, 0x5C, 0x5F, JUMP};
__declspec(allocate(".pkfake")) extern const unsigned char g_fakeEvent[] = {
    0x40, 0x55, 0x53, 0x56, 0x57, 0x41, 0x56, 0x48, 0x8D, 0xAC, 0x24, 0x60, 0xFF, 0xFF, 0xFF, 0xB8, 0xA0, 0x01, 0, 0, 0xE8, 50, 0, 0, 0,
    0x48, 0x2B, 0xE0, 0x48, 0x8B, 0x05, 0, 0, 0, 0, 0x48, 0x33, 0xC4, 0x48, 0x89, 0x85, 0x90, 0, 0, 0, 0x33, 0xFF, 0x44, 0x89, 0x44, 0x24,
    0x40, 0x49, 0x8B, 0xF1, 0x8B, 0xDA, 0x4C, 0x8B, 0xF1, 0x85, 0xD2, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC,
    0x48, 0x83, 0xC4, 0x08, 0x41, 0x5E, 0x5F, 0x5E, 0x5B, 0x5D, JUMP};

static void Aim(const unsigned char* code, size_t jumpAt, const void* target) {
    DWORD old;
    VirtualProtect((void*)code, jumpAt + 14, PAGE_EXECUTE_READWRITE, &old);
    const unsigned char jump[6] = {0xFF, 0x25};
    memcpy((void*)(code + jumpAt), jump, 6);
    memcpy((void*)(code + jumpAt + 6), &target, 8);
    VirtualProtect((void*)code, jumpAt + 14, old, &old);
    FlushInstructionCache(GetCurrentProcess(), code, jumpAt + 14);
}

// --- Items: the real identifiers, and numbers of our own.
enum { kMinor = 100, kRegular, kMighty, kMana, kFireball, kTeleport, kDeed, kDirt };
static Mem g_full[8];
static void Full(int number, uint32_t hash, uint32_t flags, uint32_t cooldown, uint32_t category = 0x4475F095) {
    Mem& m = g_full[number - kMinor];
    m.assign(0x260 / 8, 0);
    Put<uint32_t>(m, 0, 0x80B1C643);
    Put(m, 4, hash);
    Put<uint16_t>(m, 0xC, 50);
    Put(m, 0x40, flags);
    Put(m, 0x44, category);
    Put(m, 0x1F0, cooldown);
    g_boxes[number] = Ptr(m.data());
}
constexpr uint32_t kHashMinor = 0x49943DEF, kHashRegular = 0x1FD23524, kHashMighty = 0x4F4C0F13;

// --- Fake interface and fake host
static Mem g_hudFull(0x6500 / 8);
static Mem g_cooldowns(8);
static float g_opacity[40] = {1.0f};
static bool g_hostRefuses = false;
static int g_uses = 0, g_equips = 0, g_lastPlace = -1, g_wrongEvents = 0, g_iconCalls = 0, g_thrown = 0;
struct Late { int frames; std::function<void()> what; };
static std::vector<Late> g_late;
static int g_delayFrames = 4;

struct EventData { const void* address; uint64_t size; };
static void FakeEvent(void* ui, uint32_t player, uint32_t type, const EventData* d) {
    if (ui != g_uiGame.data() || player != 8) ++g_wrongEvents;
    if (type == 0xA4AEE110 && d->size == 8) {
        const uint16_t place = *(const uint16_t*)((const char*)d->address + 4);
        if (*(const uint32_t*)d->address != 1) ++g_wrongEvents;
        ++g_uses;
        g_lastPlace = place;
        if (!g_hostRefuses)
            g_late.push_back({g_delayFrames, [place] { if (!Empty(g_bag[place]) && --g_bag[place].n == 0) g_bag[place] = {0xFFFF, 0}; }});
    } else if (type == 0x69D4FB82 && d->size == 12) {
        const auto p = (const uint16_t*)d->address;
        if (p[0] != 823 || *(const uint32_t*)(p + 2) != 0) ++g_wrongEvents;
        const uint16_t place = p[4];
        ++g_equips;
        g_late.push_back({g_delayFrames, [place] { Put<uint16_t>(g_hudFull, 0x39C, place); }});
    } else ++g_wrongEvents;
}

struct FakeTexture { uint64_t pad[2]; uint32_t width, height; uint64_t pad2[3]; void* texture; ID3D11ShaderResourceView* view; };
static_assert(offsetof(FakeTexture, view) == 0x38, "texture of the game");
struct FakePicture { FakeTexture* graphics; uint64_t pad; float uv[4]; };
static std::map<uint64_t, std::pair<FakePicture, FakeTexture>> g_pictures;
static const void* FakeIcon(void*, uint32_t, uint32_t kind, uint64_t item, uint64_t size) {
    ++g_iconCalls;
    if (kind != 4 || (uint32_t)size != (uint32_t)(size >> 32)) { ++g_wrongEvents; return nullptr; }
    auto& p = g_pictures[item << 32 | (uint32_t)size];
    if (p.first.graphics) return &p.first;
    const int n = (int)(uint32_t)size;
    std::vector<uint32_t> px((size_t)n * n);
    const bool blue = item == 0xDB9127A7;
    for (int y = 0; y < n; ++y)
        for (int x = 0; x < n; ++x) {
            const float dx = x - n / 2.0f, dy = y - n / 2.0f, r = sqrtf(dx * dx + dy * dy) / n;
            const int a = std::max(0, std::min(255, (int)((0.36f - r) * n * 128)));  // soft edge, colors multiplied
            px[(size_t)y * n + x] = (uint32_t)a << 24 | (uint32_t)((blue ? 230 : 30) * a / 255) << 16 | (uint32_t)(30 * a / 255) << 8 | (uint32_t)((blue ? 30 : 210) * a / 255);
        }
    D3D11_TEXTURE2D_DESC d = {(UINT)n, (UINT)n, 1, 1, DXGI_FORMAT_R8G8B8A8_UNORM, {1, 0}, D3D11_USAGE_DEFAULT, D3D11_BIND_SHADER_RESOURCE, 0, 0};
    const D3D11_SUBRESOURCE_DATA data = {px.data(), (UINT)n * 4, 0};
    ID3D11Texture2D* t = nullptr;
    g_dev->CreateTexture2D(&d, &data, &t);
    p.second.width = p.second.height = (uint32_t)n;
    p.second.texture = t;
    g_dev->CreateShaderResourceView(t, nullptr, &p.second.view);
    p.first = {&p.second, 0, {0, 0, 1, 1}};
    return &p.first;
}
static uint64_t FakeHotbar(void*, const float*, void*, void*) { return 1; }
static void FakeBackpack(void*, void*) {}

static std::string SlotsLog() {
    std::ifstream f("mods\\logs\\pk_quick_slots.log", std::ios::binary);
    return {std::istreambuf_iterator<char>(f), {}};
}
static void Verify(const char* name, bool ok) {
    printf("%s %s\n", ok ? "OK   " : "FAIL ", name);
    if (!ok) { ++g_failCount; printf("%s\n", SlotsLog().c_str()); }
}

// One frame: the host, the hotbar or the backpack, then Present. "release" = the game sees the mouse
// button go up: like FUN_14053cfa0, it throws what is still held outside its window.
static void Frame(bool backpack, bool release = false) {
    for (size_t i = 0; i < g_late.size();) {
        if (--g_late[i].frames > 0) { ++i; continue; }
        g_late[i].what();
        g_late.erase(g_late.begin() + i);
    }
    for (int i = 0; i < 57; ++i) Put<uint16_t>(g_hudFull, 0x4CD0 + i * 0x18, g_bag[i].id);
    Put<uint32_t>(g_uiData, 0x1D8, backpack ? 0 : 0x1B);
    Put<uint32_t>(g_uiData, 0x1DC, backpack ? 0 : 0x1B);
    if (backpack) ((void (*)(void*, void*))(void*)g_fakeBackpack)(g_context.data(), g_bagUi.data());
    else ((uint64_t (*)(void*, const float*, void*, void*))(void*)g_fakeHotbar)(g_context.data(), g_opacity, nullptr, nullptr);
    if (release) {
        uint16_t held;
        memcpy(&held, (char*)g_bagUi.data() + 0x2C, 2);
        if (held != 0xFFFF) { ++g_thrown; Put<uint16_t>(g_bagUi, 0x2C, 0xFFFF); }
    }
    ID3D11Texture2D* bb = nullptr;
    ID3D11RenderTargetView* rtv = nullptr;
    g_sc->GetBuffer(0, __uuidof(ID3D11Texture2D), (void**)&bb);
    g_dev->CreateRenderTargetView(bb, nullptr, &rtv);
    const float c[4] = {0.25f, 0.45f, 0.35f, 1};
    g_ctx->ClearRenderTargetView(rtv, c);
    g_ctx->OMSetRenderTargets(1, &rtv, nullptr);
    g_sc->Present(0, 0);
    g_ctx->OMSetRenderTargets(0, nullptr, nullptr);
    rtv->Release(); bb->Release();
    MSG msg;
    while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&msg);
    Sleep(5);
}
static void Frames(int n, bool backpack = false) { while (n-- > 0) Frame(backpack); }
static void For(int ms, bool backpack = false) { const ULONGLONG end = GetTickCount64() + ms; while (GetTickCount64() < end) Frame(backpack); }
static void PressKey(int slot) { For(230); *g_keys = 1 << slot; Frames(3); *g_keys = 0; Frames(2); }
static void Drag(int place, int x, int y, int side = 0) {
    For(300, true);
    g_mouse->x = 400; g_mouse->y = 300;
    Put<uint16_t>(g_bagUi, 0x2C, (uint16_t)place);
    Put<int32_t>(g_bagUi, 0x30, side);
    Frames(3, true);
    g_mouse->x = x; g_mouse->y = y;
    Frame(true, true);  // the move and the release arrive in the same frame: the worst case
    Frames(2, true);
    g_mouse->x = 400; g_mouse->y = 300;
}
static std::string Saved(const char* key) {
    char v[40];
    GetPrivateProfileStringA("Items", key, "", v, 40, ".\\mods\\config\\pk_quick_slots_items.ini");
    return v;
}

struct Pixels { int cream = 0, red = 0, blue = 0; };
static Pixels Look(const char* file = nullptr) {
    ID3D11Texture2D *bb = nullptr, *st = nullptr;
    g_sc->GetBuffer(0, __uuidof(ID3D11Texture2D), (void**)&bb);
    D3D11_TEXTURE2D_DESC td;
    bb->GetDesc(&td);
    td.Usage = D3D11_USAGE_STAGING; td.BindFlags = 0; td.CPUAccessFlags = D3D11_CPU_ACCESS_READ; td.MiscFlags = 0;
    g_dev->CreateTexture2D(&td, nullptr, &st);
    g_ctx->CopyResource(st, bb);
    D3D11_MAPPED_SUBRESOURCE m;
    g_ctx->Map(st, 0, D3D11_MAP_READ, 0, &m);
    Pixels r;
    std::vector<unsigned char> px((size_t)td.Width * td.Height * 4);
    for (UINT y = 0; y < td.Height; ++y)
        for (UINT x = 0; x < td.Width; ++x) {
            const unsigned char* s = (unsigned char*)m.pData + (size_t)y * m.RowPitch + (size_t)x * 4;
            unsigned char* d = &px[((size_t)y * td.Width + x) * 4];
            d[0] = s[2]; d[1] = s[1]; d[2] = s[0]; d[3] = 255;
            r.cream += s[0] > 220 && s[1] > 210 && s[2] > 190;
            r.red += s[0] > 180 && s[1] < 60 && s[2] < 60;
            r.blue += s[2] > 180 && s[1] < 60 && s[0] < 60;
        }
    g_ctx->Unmap(st, 0);
    if (file) {
        BITMAPINFOHEADER ih = {sizeof(ih), (LONG)td.Width, -(LONG)td.Height, 1, 32, BI_RGB};
        BITMAPFILEHEADER fh = {0x4D42, (DWORD)(sizeof(fh) + sizeof(ih) + px.size()), 0, 0, sizeof(fh) + sizeof(ih)};
        std::ofstream f(file, std::ios::binary);
        f.write((char*)&fh, sizeof(fh)); f.write((char*)&ih, sizeof(ih)); f.write((char*)px.data(), px.size());
    }
    st->Release(); bb->Release();
    return r;
}

static void Rules() {
    using namespace items;
    Verify("potions are used at once", UseOf(kHashMinor, 0x4475F095, 20) == Use::Direct);
    Verify("teleportation is taken in hand", UseOf(0xDB9127A7, 0x4475F095, 640) == Use::Held);
    Verify("weapons, food and title deeds are refused", UseOf(1, 0x6933A7E6, 20) == Use::None && UseOf(2, 0x4475F095, 0) == Use::None && UseOf(3, 0x4475F095, 16) == Use::None);
    const std::vector<Stack> s = {{0, kHashMighty, 3, false}, {1, kHashMinor, 9, false}, {4, kHashMinor, 2, false}, {31, kHashMinor, 1, true}};
    Verify("smallest stack of the backpack first", StackToUse(s, kHashMinor, Use::Direct) == 4);
    Verify("held items: hotbar first", StackToUse(s, kHashMinor, Use::Held) == 31);
    Verify("regular healing gone: mighty next", Replacement(s, kHashRegular) == kHashMighty);
    Verify("nothing stronger: weaker", Replacement({{1, kHashMinor, 9, false}}, kHashMighty) == kHashMinor);
    Verify("healing is never replaced with mana", Replacement({{1, 0x35705CD4, 9, false}}, kHashMinor) == 0);
}

int main() {
    setvbuf(stdout, nullptr, _IONBF, 0);
    for (const char* d : {"mods", "mods\\config", "mods\\logs"}) CreateDirectoryA(d, nullptr);
    Rules();

    PrepareFakeGame();
    Full(kMinor, kHashMinor, 20, 0xE5A917C2);
    Full(kRegular, kHashRegular, 20, 0xE5A917C2);
    Full(kMighty, kHashMighty, 20, 0xE5A917C2);
    Full(kMana, 0x35705CD4, 20, 0xE5A917C2);
    Full(kFireball, 0x022B8F0D, 20, 0);
    Full(kTeleport, 0xDB9127A7, 640, 0);
    Full(kDeed, 0xAA262F21, 16, 0);
    Full(kDirt, 0x12345678, 0, 0, 0x831B9722);
    Put(g_uiData, 0x1D0, Ptr(g_hudFull.data()));
    Put<uint16_t>(g_uiData, 0x20, 823);
    Put(g_uiData, 0x66F0, Ptr(g_cooldowns.data()));
    Put<uint16_t>(g_hudFull, 0x39C, 32);  // third place of the hotbar in hand
    Aim(g_fakeHotbar, sizeof(g_fakeHotbar) - 14, (void*)&FakeHotbar);
    Aim(g_fakeBackpack, 0x92, (void*)&FakeBackpack);
    Aim(g_fakeIcon, sizeof(g_fakeIcon) - 14, (void*)&FakeIcon);
    Aim(g_fakeEvent, sizeof(g_fakeEvent) - 14, (void*)&FakeEvent);
    g_uiTable[1] = Ptr(g_fakeIcon);
    g_uiTable[7] = Ptr(g_fakeEvent);
    Put(g_state, 0x90, Ptr(g_client.data()));

    WNDCLASSW wc = {};
    wc.lpfnWndProc = DefWindowProcW;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"PkQuickSlotsTest";
    RegisterClassW(&wc);
    HWND w = CreateWindowExW(WS_EX_NOACTIVATE, wc.lpszClassName, L"Quick slots test", WS_POPUP, 40, 40, 1280, 720, nullptr, nullptr, wc.hInstance, nullptr);
    ShowWindow(w, SW_SHOWNOACTIVATE);
    DXGI_SWAP_CHAIN_DESC d = {};
    d.BufferCount = 1;
    d.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    d.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    d.OutputWindow = w;
    d.SampleDesc.Count = 1;
    d.Windowed = TRUE;
    if (FAILED(D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, &d, &g_sc, &g_dev, nullptr, &g_ctx))) {
        printf("FAIL  DirectX 11\n");
        return 1;
    }

    // Places for 1280 x 720: 78 pixels wide, center of the last one at 0.955 / 0.925.
    const int x = 1222, y2 = 666, y1 = 666 - 92;
    g_bag[0] = {kMinor, 3};
    g_bag[2] = {kDirt, 40};
    g_bag[3] = {kMinor, 2};
    g_bag[5] = {kMighty, 3};
    g_bag[6] = {kTeleport, 2};
    g_bag[7] = {kDeed, 1};
    g_bag[32] = {9, 1};

    HMODULE craft = LoadLibraryA("PK_Craft.dll");
    if (craft) ((bool (*)())GetProcAddress(craft, "PK_ModInit"))();
    g_dll = LoadLibraryA("PK_QuickSlots.dll");
    g_keys = (volatile LONG*)GetProcAddress(g_dll, "PK_QuickSlotsTestKeys");
    g_mouse = (volatile FakeMouse*)GetProcAddress(g_dll, "PK_QuickSlotsTestMouse");
    g_mouse->width = 1280; g_mouse->height = 720; g_mouse->x = 400; g_mouse->y = 300;
    g_mouse->active = 1;
    Verify("the mod starts", ((bool (*)())GetProcAddress(g_dll, "PK_ModInit"))());

    Frames(20);
    Pixels p = Look("1_empty.bmp");
    Verify("both empty slots are on screen", p.cream > 7000 && p.red == 0);
    PressKey(0);
    Verify("empty slot: nothing is sent", g_uses == 0 && g_equips == 0);

    Drag(2, x, y1);
    Look("2_refused.bmp");
    Verify("a block is refused, and is not thrown on the ground", g_thrown == 0 && Saved("Slot1").find("12345678") == std::string::npos);
    Drag(7, x, y1);
    Verify("a title deed is refused", g_thrown == 0 && Saved("Slot1").find("AA262F21") == std::string::npos);
    Drag(0, x, y1, 1);
    Verify("an item of a chest is refused, and is not thrown on the ground", g_thrown == 0 && Saved("Slot1").find("49943DEF") == std::string::npos);
    Drag(0, 700, 300);
    Verify("released elsewhere: the game keeps its own behavior", g_thrown == 1);
    g_thrown = 0;
    Drag(0, x, y1);
    Drag(6, x, y2);
    For(300, true);
    Verify("both items are chosen, nothing thrown", g_thrown == 0 && Saved("Slot1") == "49943DEF" && Saved("Slot2") == "DB9127A7");
    Verify("nothing moved in the backpack", g_bag[0].id == kMinor && g_bag[0].n == 3 && g_bag[6].n == 2);
    p = Look("3_backpack.bmp");
    Verify("icons are drawn", p.red > 900 && p.blue > 900);

    // The example of the request: minor potions, then the stronger ones take their place.
    For(300);
    PressKey(0);
    Verify("one press: one use, from the smallest stack", g_uses == 1 && g_lastPlace == 3);
    For(230);
    *g_keys = 1; For(700); *g_keys = 0;
    Verify("key held down: a single use", g_uses == 2);
    For(200);
    for (int i = 0; i < 3; ++i) PressKey(0);
    For(200);
    Verify("five minor potions used", g_uses == 5 && Empty(g_bag[0]) && Empty(g_bag[3]));
    Look("4_ran_out.bmp");
    For(900);
    Verify("the mighty ones take their place", Saved("Slot1") == "4F4C0F13");
    PressKey(0);
    For(100);
    Verify("and are used by the same key", g_uses == 6 && g_lastPlace == 5 && g_bag[5].n == 2);

    // Not while a menu, the chat or a conversation is open.
    auto Elsewhere = [&](uint32_t screen) {
        const int before = g_uses;
        For(300);
        for (int i = 0; i < 6; ++i) {
            Put<uint32_t>(g_uiData, 0x1D8, screen);
            Put<uint32_t>(g_uiData, 0x1DC, screen);
            *g_keys = i > 2;
            ((uint64_t (*)(void*, const float*, void*, void*))(void*)g_fakeHotbar)(g_context.data(), g_opacity, nullptr, nullptr);
        }
        *g_keys = 0;
        return g_uses == before;
    };
    Verify("nothing is used while typing in the chat", Elsewhere(0xF));
    Verify("nor while talking to someone", Elsewhere(0x11));
    Put<uint8_t>(g_hudFull, 0x4DA, 1);
    int uses = g_uses;
    PressKey(0);
    Verify("nor while transformed", g_uses == uses);
    Put<uint8_t>(g_hudFull, 0x4DA, 0);

    // Refused by the host: said in the log, nothing lost.
    g_hostRefuses = true;
    PressKey(0);
    For(1800);
    Verify("refused by the host: potions still there", g_bag[5].n == 2 && SlotsLog().find("did not use the item") != std::string::npos);
    g_hostRefuses = false;

    // Items that disappear for a moment (sorting, co-op delay) do not empty the slot.
    const Slot potions = g_bag[5];
    g_bag[8] = {kMinor, 4};
    g_bag[5] = {0xFFFF, 0};
    For(250);
    g_bag[12] = potions;
    For(700);
    Verify("moved by the sorting: same item", Saved("Slot1") == "4F4C0F13");
    PressKey(0);
    Verify("found again at its new place", g_lastPlace == 12);

    // Cooldown.
    Put<uint32_t>(g_cooldowns, 0, 0xE5A917C2);
    Put(g_cooldowns, 4, 6.0f);
    Put(g_cooldowns, 8, 10.0f);
    Put<uint64_t>(g_uiData, 0x66F8, 1);
    const int bright = Look().cream;
    Frames(5);
    Verify("cooldown is drawn", Look("5_cooldown.bmp").cream < bright - 1000);
    Put<uint64_t>(g_uiData, 0x66F8, 0);

    // Scroll of teleportation.
    uint16_t hand = 0;
    auto Hand = [&] { memcpy(&hand, (char*)g_hudFull.data() + 0x39C, 2); return hand; };
    PressKey(1);
    For(200);
    Verify("teleportation: in hand", g_equips == 1 && Hand() == 6);
    Look("6_in_hand.bmp");
    PressKey(1);
    For(200);
    Verify("second press: the pickaxe is back", g_equips == 2 && Hand() == 32);
    PressKey(1);
    For(200);
    g_bag[6] = {0xFFFF, 0};
    For(400);
    Verify("last scroll used: the pickaxe is back", Hand() == 32);
    PressKey(1);
    For(100);
    Verify("no scroll left: nothing is sent", g_equips == 4);

    // Right-click empties a slot.
    For(300, true);
    g_mouse->x = x; g_mouse->y = y2;
    Frames(3, true);
    Look("7_hover.bmp");
    g_mouse->right = 1; Frames(3, true); g_mouse->right = 0;
    For(300, true);
    Verify("right-click: emptied", Saved("Slot2") == "00000000" && Saved("Slot1") == "4F4C0F13");
    g_mouse->x = 400; g_mouse->y = 300;

    // Settings, read again while playing.
    WritePrivateProfileStringA("QuickSlots", "Layout", "Horizontal", ".\\mods\\config\\pk_quick_slots.ini");
    WritePrivateProfileStringA("QuickSlots", "X", "0", ".\\mods\\config\\pk_quick_slots.ini");
    For(1300);
    p = Look("8_horizontal.bmp");
    Verify("side by side, whole on the screen", p.cream > 5000);
    WritePrivateProfileStringA("QuickSlots", "Enabled", "0", ".\\mods\\config\\pk_quick_slots.ini");
    For(1300);
    uses = g_uses;
    PressKey(0);
    Verify("disabled: hidden, and the key does nothing", Look().cream == 0 && g_uses == uses);
    WritePrivateProfileStringA("QuickSlots", "Enabled", "1", ".\\mods\\config\\pk_quick_slots.ini");
    WritePrivateProfileStringA("QuickSlots", "X", "0.955", ".\\mods\\config\\pk_quick_slots.ini");
    WritePrivateProfileStringA("QuickSlots", "Layout", "Vertical", ".\\mods\\config\\pk_quick_slots.ini");
    SetWindowPos(w, nullptr, 0, 0, 1920, 1080, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    Verify("resizing accepted", SUCCEEDED(g_sc->ResizeBuffers(0, 1920, 1080, DXGI_FORMAT_UNKNOWN, 0)));
    g_mouse->width = 1920; g_mouse->height = 1080;
    For(1300);
    Look("9_1080.bmp");
    Put<int32_t>(g_hudFull, 0, 1);
    Frames(20);
    For(150);
    Verify("creative mode: hidden", Look().cream == 0);
    Put<int32_t>(g_hudFull, 0, 0);

    Verify("only expected requests", g_wrongEvents == 0);
    ((void (*)())GetProcAddress(g_dll, "PK_ModShutdown"))();
    uses = g_uses;
    *g_keys = 1;
    Frames(5);
    Verify("after the stop, the game goes on alone", g_uses == uses && Look().cream == 0);
    if (craft) ((void (*)())GetProcAddress(craft, "PK_ModShutdown"))();
    printf("%d failure(s)\n", g_failCount);
    return g_failCount != 0;
}
