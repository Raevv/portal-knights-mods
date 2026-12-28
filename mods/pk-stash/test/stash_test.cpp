// PK Stash without the game. Four parts, run at the same time:
//   normal, coop, failures: fake inventory and fake server
//   button: DirectX 11 window, with the other mods
#include <functional>

#include "fake_world.h"

#include <d3d11.h>

__declspec(allocate(".pkfake")) extern const unsigned char g_fakeScreen[] = {
    0x40, 0x55, 0x57, 0x48, 0x8D, 0xAC, 0x24, 0xB8, 0xFE, 0xFF, 0xFF, 0xB8, 0x48, 0x02, 0, 0, 0xE8, 30, 0, 0, 0, 0x48,
    0x2B, 0xE0, 0x48, 0x8B, 0x05, 0, 0, 0, 0, 0x48, 0x33, 0xC4, 0x48, 0x89, 0x85, 0x80, 0, 0, 0, 0x44, 0x8B, 0x81, 0xC0,
    0x0F, 0, 0, 0x48, 0x8B, 0xF9,
    0x48, 0x83, 0xC4, 0x08, 0x5F, 0x5D, 0xC3};

static uint16_t kWood, kCopper, kSand, kDirt = 2052;
static Mem g_uiPlayers(4 * 0x50 / 8);
static Slot g_they[57];
enum Mode { Ok, Loses, Silent, Double };
static Mode g_mode = Ok;
static int g_failAt = 1, g_sent = 0, g_overwritten = 0, g_countdown = 0, g_timeout = 4, g_wrong = 0;
static bool g_open = true;
static uint16_t g_t[6];
static std::function<void()> g_beforeServer;
static volatile LONG* g_press = nullptr;
static int64_t g_timer = 50000000000;

static void Request(void* ui, uint32_t player, const uint16_t* t) {
    ++g_sent;
    if (g_countdown) ++g_overwritten;
    // Always from the backpack (or the hotbar) to a chest, and always the whole stack.
    if (ui != g_uiGame.data() || player != 9 || t[0] != 5 || t[1] >= 40 || (t[2] != 7 && t[2] != 8) || t[5] != 0xFFFF || (t[4] & 0xFF)) ++g_wrong;
    memcpy(g_t, t, 12);
    g_countdown = g_mode == Silent ? 0 : g_timeout;
}
static Slot* InvSlots(uint16_t e) { return e == 5 ? g_self : e == 7 ? g_c1 : e == 8 ? g_c2 : g_c3; }
// Same rules as FUN_1401fc840 for a whole stack: the surplus goes back to the source.
static void RunServer() {
    if (!g_countdown || --g_countdown) return;
    if (g_beforeServer) { auto f = g_beforeServer; g_beforeServer = nullptr; f(); }
    const Mode mode = g_sent == g_failAt ? g_mode : Ok;
    Slot &s = InvSlots(g_t[0])[g_t[1]], &c = InvSlots(g_t[2])[g_t[3]];
    Slot route = s;
    const Slot copy = s;
    s = {0xFFFF, 0};
    if (mode != Loses) PutInto(route, c);
    if (mode != Loses && !Empty(route)) s = route;
    if (mode == Double) s = copy;
}
static void Image_() {
    g_timer += 16000000;
    Put(g_ctx, 0x1060, g_timer);
    if (g_open) ((uint64_t (*)(void*, void*))(void*)g_fakeScreen)(g_ctx.data(), nullptr);
    RunServer();
}
static void RunImages(int n) { while (n-- > 0) { Image_(); Sleep(3); } }

static const char* kLogR = "mods\\logs\\pk_stash.log";
static const char* kRes = "mods\\logs\\pk_stash_result.txt";
static const char* kIni = ".\\mods\\config\\pk_stash.ini";
static std::string Res() { return FileText(kRes); }
static bool Says2(const std::string& q) { return Res().find(q) != std::string::npos; }
static bool Enabled() { return GetPrivateProfileIntA("Stash", "Enabled", 9, kIni) == 1; }
static void WaitFor_() { for (ULONGLONG t = GetTickCount64(); GetTickCount64() - t < 20000 && Res().empty();) RunImages(1); }
static void PressKey() {
    DeleteFileA(kRes);
    RunImages(40);  // time for the opening animation
    *g_press = 1; RunImages(3); *g_press = 0;
}
static void StashAll() { PressKey(); WaitFor_(); }
static void Clear() {
    for (Slot& s : g_self) s = {0xFFFF, 0};
    for (Slot* t : {g_c1, g_c2, g_c3}) for (int i = 0; i < 8; ++i) t[i] = {0xFFFF, 0};
    g_sent = g_overwritten = 0;
    g_mode = Ok;
    g_failAt = 1;
}
static int Total(uint16_t id) {
    int n = 0;
    for (Slot& s : g_self) if (s.id == id) n += s.n;
    for (Slot& s : g_they) if (s.id == id) n += s.n;
    for (Slot* t : {g_c1, g_c2, g_c3}) for (int i = 0; i < 8; ++i) if (t[i].id == id) n += t[i].n;
    return n;
}
static HMODULE g_mod = nullptr;
static size_t g_recipeStart = 0;
static void Restart() {
    if (g_mod) { ((void (*)())GetProcAddress(g_mod, "PK_ModShutdown"))(); FreeLibrary(g_mod); }
    g_countdown = 0;
    g_recipeStart = FileText(kLogR).size();
    g_mod = LoadLibraryA("PK_Stash.dll");
    g_press = (volatile LONG*)GetProcAddress(g_mod, "PK_StashTestKey");
    if (!((bool (*)())GetProcAddress(g_mod, "PK_ModInit"))()) { ++g_failCount; printf("FAILED to start\n"); }
}
static void Verification(const char* name_, bool ok) {
    ok = ok && !g_overwritten && !g_wrong;
    printf("%s %s\n", ok ? "OK   " : "FAIL ", name_);
    if (!ok && ++g_failCount == 1)
        printf("--- sent %d, overwritten %d, wrong %d\n%s\n%s\n", g_sent, g_overwritten, g_wrong, Res().c_str(), FileText(kLogR).substr(g_recipeStart).c_str());
}
static void Adjust(const char* keyName, const char* v) { WritePrivateProfileStringA("Stash", keyName, v, kIni); RunImages(60); Sleep(600); }

static void Normal() {
    Clear();
    Restart();
    g_self[0] = {kWood, 5};
    g_self[3] = {kCopper, 3};
    g_self[4] = {kDirt, 7};                       // in no nearby chest
    g_self[6] = {(uint16_t)(kWood | 0x8000), 77};  // unique item
    g_self[31] = {kWood, 9};                       // hotbar
    g_c1[2] = {kWood, 10};
    g_c2[0] = {kCopper, 2};
    g_c3[0] = {kDirt, 1};                        // too far
    StashAll();
    Verification("each item goes to the chest that already holds it", Says2("DONE") && g_c1[2].n == 15 && g_c2[0].n == 5 && Empty(g_self[0]) && Empty(g_self[3]) && g_sent == 2);
    Verification("left: item without a nearby chest, unique item, hotbar", g_self[4].n == 7 && g_self[6].n == 77 && g_self[31].n == 9 && g_c3[0].n == 1);
    g_sent = 0;
    StashAll();
    // Plain characters only, so that every editor shows the files correctly.
    const std::string texts = FileText(kIni) + FileText(kLogR).substr(g_recipeStart) + Res();
    bool plain = !texts.empty();
    for (unsigned char ch : texts) plain = plain && ch < 128;
    Verification("settings, log and result use plain characters", plain);
    Verification("second press: nothing to stash", Says2("no nearby chest") && g_sent == 0);

    const int stack = FindItemByNumber(kWood)->maxStack;
    Clear();
    g_self[0] = {kWood, 5};
    g_c1[2] = {kWood, (uint16_t)(stack - 2)};
    StashAll();
    Verification("chest stack full: the rest goes to another slot", Says2("DONE") && g_c1[2].n == stack && g_c1[0].id == kWood && g_c1[0].n == 3 && Empty(g_self[0]));

    Clear();
    for (int i = 0; i < 8; ++i) g_c1[i] = {kDirt, (uint16_t)400};
    g_c1[5] = {kWood, (uint16_t)(stack - 1)};
    g_c2[7] = {kWood, 1};
    g_self[2] = {kWood, 50};
    StashAll();
    Verification("chest full: the next one that has this item", Says2("DONE") && g_c1[5].n == stack && g_c2[7].n == 50 && Empty(g_self[2]));

    Clear();
    for (Slot* t : {g_c1, g_c2}) for (int i = 0; i < 8; ++i) t[i] = {kDirt, (uint16_t)400};
    g_c1[5] = {kWood, (uint16_t)(stack - 1)};
    g_self[2] = {kWood, 50};
    StashAll();
    Verification("everything is full: the rest stays in the backpack", Says2("DONE") && Says2("Chests full for") && g_c1[5].n == stack && g_self[2].n == 49);
    StashAll();
    Verification("full from the start: reported and nothing moves", Says2("are full") && g_self[2].n == 49);

    Clear();
    int expected = 0;
    g_c1[0] = {kWood, 1}; g_c2[0] = {kCopper, 1}; g_c1[1] = {kSand, 1};
    for (int i = 0; i < 30; ++i) { g_self[i] = {i % 3 == 0 ? kWood : i % 3 == 1 ? kCopper : kSand, (uint16_t)(1 + i % 4)}; expected += 1 + i % 4; }
    const int b = Total(kWood), c = Total(kCopper), s = Total(kSand);
    StashAll();
    int rest = 0;
    for (int i = 0; i < 30; ++i) rest += !Empty(g_self[i]);
    Verification("backpack full with 30 stacks: all stashed, exact totals", Says2("DONE") && rest == 0 && Total(kWood) == b && Total(kCopper) == c && Total(kSand) == s);

    Clear();
    g_self[0] = {kWood, 5}; g_self[1] = {kCopper, 3}; g_self[31] = {kWood, 9};
    g_c1[2] = {kWood, 10}; g_c2[0] = {kCopper, 2};
    WritePrivateProfileStringA("Stash", "Hotbar", "1", kIni);
    Adjust("Keep", ("12, " + std::to_string(kCopper)).c_str());
    StashAll();
    Verification("settings: item to keep, hotbar stashed", Says2("DONE") && g_self[1].n == 3 && g_c1[2].n == 24 && Empty(g_self[31]));
    Adjust("Ignore", "AAAA0001");
    g_self[0] = {kWood, 5};
    g_sent = 0;
    StashAll();
    Verification("chest to ignore", Says2("no nearby chest") && g_sent == 0);
    Adjust("Ignore", ""); Adjust("Keep", "");

    // Inventory closed midway.
    Clear();
    for (int i = 0; i < 10; ++i) g_self[i] = {kWood, 2};
    g_c1[2] = {kWood, 1};
    PressKey();
    for (int i = 0; i < 2000 && g_sent < 3; ++i) RunImages(1);
    g_open = false;
    for (ULONGLONG t = GetTickCount64(); GetTickCount64() - t < 5000 && Res().empty();) { Image_(); Sleep(3); }
    Verification("inventory closed: clean stop, nothing lost", Says2("STOPPED (inventory closed)") && Total(kWood) == 21 && g_sent == 3);
    g_open = true;
    StashAll();
    Verification("another press finishes", Says2("DONE") && g_c1[2].n == 21);
    Clear();
    for (int i = 0; i < 20; ++i) g_self[i] = {kWood, 1};
    g_c1[2] = {kWood, 1};
    PressKey();
    for (int i = 0; i < 2000 && g_sent < 3; ++i) RunImages(1);
    *g_press = 1; RunImages(3); *g_press = 0;
    WaitFor_();
    Verification("second press while stashing: stops", Says2("STOPPED (stopped by you)") && Total(kWood) == 21 && g_sent < 8);
}

static void Coop() {
    Put<uint8_t>(g_uiPlayers, 2 * 0x50 + 0x47, 1);
    Put<int32_t>(g_session, 0x6C, 1);  // in the other player's world
    g_timeout = 40;
    for (Slot& s : g_they) s = {0xFFFF, 0};
    g_they[0] = {kWood, 1};  // their backpack, very close, contains wood: never a target
    Inventory(4, 12, g_they, {30, 10, 1, 7, 7, 2});
    Entity(12, 0xEEEE0006, 101, 50, 100);
    Put<uint16_t>(g_playerCount, 0x40 + 8, 12);
    Put<uint8_t>(g_playerCount, 0x40 + 10, 1);
    Clear();
    Restart();
    g_self[0] = {kWood, 5};
    StashAll();
    Verification("the other player's backpack is not a chest", Says2("no nearby chest") && g_sent == 0 && g_they[0].n == 1);
    g_self[1] = {kCopper, 3};
    g_c1[2] = {kWood, 10}; g_c2[0] = {kCopper, 2};
    StashAll();
    Verification("in another player's world, with a delay", Says2("DONE") && g_c1[2].n == 15 && g_c2[0].n == 5);

    const int stack = FindItemByNumber(kWood)->maxStack;
    Clear();
    g_self[0] = {kWood, 5};
    g_c1[2] = {kWood, (uint16_t)stack};
    int t = Total(kWood);
    g_beforeServer = [] { g_c1[0] = {kDirt, 1}; };  // they use the target slot
    StashAll();
    Verification("they take the target slot: another one is found", Says2("DONE") && g_c1[0].id == kDirt && g_c1[1].n == 5 && Total(kWood) == t && Enabled());

    Clear();
    g_self[0] = {kWood, 50};
    g_c1[2] = {kWood, (uint16_t)(stack - 60)};
    t = Total(kWood) + 40;
    g_beforeServer = [stack] { g_c1[2].n = (uint16_t)(stack - 20); };  // they fill the same stack
    StashAll();
    Verification("they fill the same stack: the surplus goes elsewhere", Says2("DONE") && g_c1[2].n == stack && g_c1[0].n == 30 && Total(kWood) == t && Enabled());

    Clear();
    g_self[0] = {kWood, 5};
    g_c1[2] = {kWood, 10};
    g_beforeServer = [] { g_they[5] = g_c1[2]; g_c1[2] = {0xFFFF, 0}; };  // they empty the stack
    t = Total(kWood);
    StashAll();
    Verification("they empty the stack at the same time: nothing lost", Says2("DONE") && Total(kWood) == t && Enabled());
}

static void Failures() {
    Clear();
    Restart();
    // Far from here, a chest changes and disappears: not a mismatch.
    for (int i = 0; i < 6; ++i) g_self[i] = {kWood, 2};
    g_c1[2] = {kWood, 1};
    g_c3[0] = {kWood, 30};
    PressKey();
    for (int i = 0; i < 2000 && g_sent < 2; ++i) RunImages(1);
    g_c3[0].n = 4;
    for (int i = 0; i < 2000 && g_sent < 4; ++i) RunImages(1);
    Inventory(3, 0xFFFF, g_c3, {8});
    WaitFor_();
    Verification("a distant chest changes and disappears: no mismatch", Says2("DONE") && g_c1[2].n == 13 && Enabled());
    Inventory(3, 9, g_c3, {8});

    Clear();
    for (int i = 0; i < 6; ++i) g_self[i] = {kWood, 2};
    g_c1[2] = {kWood, 1};
    g_mode = Silent;
    g_failAt = 0;
    StashAll();
    Verification("silent game: stop, nothing lost", Says2("did not move the item") && Total(kWood) == 13 && g_sent == 2 && Enabled());

    Put<uint32_t>(g_hud, 0, 1);
    g_mode = Ok;
    g_sent = 0;
    DeleteFileA(kRes);
    RunImages(40); *g_press = 1; RunImages(3); *g_press = 0; RunImages(100);
    Verification("creative mode: key ignored", Res().empty() && g_sent == 0);
    Put<uint32_t>(g_hud, 0, 0);

    g_mode = Double;
    g_failAt = 2;
    StashAll();
    Verification("duplicated item: mismatch, mod disabled", Says2("DO NOT MATCH") && g_sent == 2 && !Enabled());
    Restart();
    g_sent = 0;
    StashAll();
    Verification("still disabled after a restart", Says2("Enabled=0") && g_sent == 0);
    WritePrivateProfileStringA("Stash", "Enabled", "1", kIni);
    Clear();
    for (int i = 0; i < 6; ++i) g_self[i] = {kWood, 2};
    g_c1[2] = {kWood, 1};
    Restart();
    g_mode = Loses;
    g_failAt = 3;
    StashAll();
    Verification("lost item: mismatch, immediate stop", Says2("DO NOT MATCH") && g_sent == 3 && !Enabled());
}

// --- Button, in a real window ---------------------------------------------
struct FakeMouse { LONG active, x, y, lower, width_, height_; };
static volatile FakeMouse* g_mouse = nullptr;
static ID3D11Device* g_dev = nullptr;
static ID3D11DeviceContext* g_dx = nullptr;
static IDXGISwapChain* g_sc = nullptr;

static void RunFrames(int n) {
    while (n-- > 0) {
        Image_();
        ID3D11Texture2D* bb = nullptr;
        ID3D11RenderTargetView* rtv = nullptr;
        g_sc->GetBuffer(0, __uuidof(ID3D11Texture2D), (void**)&bb);
        g_dev->CreateRenderTargetView(bb, nullptr, &rtv);
        const float c[4] = {0.25f, 0.45f, 0.65f, 1};
        g_dx->ClearRenderTargetView(rtv, c);
        g_sc->Present(0, 0);
        rtv->Release(); bb->Release();
        MSG m;
        while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&m);
        Sleep(3);
    }
}
static int Pixels(const char* file_ = nullptr) {  // different from the background, outside the compass
    ID3D11Texture2D *bb = nullptr, *st = nullptr;
    g_sc->GetBuffer(0, __uuidof(ID3D11Texture2D), (void**)&bb);
    D3D11_TEXTURE2D_DESC d;
    bb->GetDesc(&d);
    d.Usage = D3D11_USAGE_STAGING; d.BindFlags = 0; d.CPUAccessFlags = D3D11_CPU_ACCESS_READ; d.MiscFlags = 0;
    g_dev->CreateTexture2D(&d, nullptr, &st);
    g_dx->CopyResource(st, bb);
    D3D11_MAPPED_SUBRESOURCE m;
    g_dx->Map(st, 0, D3D11_MAP_READ, 0, &m);
    std::vector<unsigned char> px((size_t)d.Width * d.Height * 4);
    int n = 0;
    for (UINT y = 0; y < d.Height; ++y)
        for (UINT x = 0; x < d.Width; ++x) {
            const unsigned char* s = (unsigned char*)m.pData + (size_t)y * m.RowPitch + (size_t)x * 4;
            unsigned char* q = &px[((size_t)y * d.Width + x) * 4];
            q[0] = s[2]; q[1] = s[1]; q[2] = s[0]; q[3] = 255;
            n += y > d.Height / 5 && abs(s[0] - 64) + abs(s[1] - 115) + abs(s[2] - 166) > 30;
        }
    g_dx->Unmap(st, 0);
    if (file_) {
        BITMAPINFOHEADER ih = {sizeof(ih), (LONG)d.Width, -(LONG)d.Height, 1, 32, BI_RGB};
        BITMAPFILEHEADER fileHeader = {0x4D42, (DWORD)(sizeof(fileHeader) + sizeof(ih) + px.size()), 0, 0, sizeof(fileHeader) + sizeof(ih)};
        std::ofstream f(file_, std::ios::binary);
        f.write((char*)&fileHeader, sizeof(fileHeader)); f.write((char*)&ih, sizeof(ih)); f.write((char*)px.data(), px.size());
    }
    st->Release(); bb->Release();
    return n;
}
static void Mouse(int x, int y, bool lower) { g_mouse->x = x; g_mouse->y = y; g_mouse->lower = lower; RunFrames(3); }
static uint64_t NotEnough(void*, void*) { return 0; }

static void ButtonBox() {
    WNDCLASSW wc = {};
    wc.lpfnWndProc = DefWindowProcW;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"PkStashTest";
    RegisterClassW(&wc);
    HWND w = CreateWindowExW(WS_EX_NOACTIVATE, wc.lpszClassName, L"Stash button test", WS_POPUP, 40, 40, 1280, 720, nullptr, nullptr, wc.hInstance, nullptr);
    ShowWindow(w, SW_SHOWNOACTIVATE);
    DXGI_SWAP_CHAIN_DESC d = {};
    d.BufferCount = 1;
    d.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    d.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    d.OutputWindow = w;
    d.SampleDesc.Count = 1;
    d.Windowed = TRUE;
    if (FAILED(D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, nullptr, 0, D3D11_SDK_VERSION, &d, &g_sc, &g_dev, nullptr, &g_dx))) {
        printf("FAILED DirectX 11\n"); ++g_failCount; return;
    }
    Connect(g_fakeIngredients, (const void*)&NotEnough);
    // The other mods, in the loader's order (alphabetical): PK_Stash comes last.
    std::vector<HMODULE> others;
    auto loadAgain = [&](const char* name_) {
        if (HMODULE m = LoadLibraryA(name_)) { if (!((bool (*)())GetProcAddress(m, "PK_ModInit"))()) ++g_failCount; others.push_back(m); }
        else printf("(%s missing)\n", name_);
    };
    const size_t dc = FileText(kLog).size(), ds = FileText("mods\\logs\\pk_sort.log").size();
    loadAgain("PK_Craft.dll");
    loadAgain("PK_Compass.dll");
    Clear();
    Restart();
    loadAgain("PK_Sort.dll");
    Sleep(300);
    const std::string lc = FileText(kLog).substr(dc), ls = FileText("mods\\logs\\pk_sort.log").substr(ds), lr = FileText(kLogR).substr(g_recipeStart);
    bool healthy = true;
    for (const std::string* l : {&lc, &ls, &lr}) healthy = healthy && l->find("ERROR") == std::string::npos && l->find("incomplete") == std::string::npos;
    Verification("the four mods together, none disturbs the others", healthy && others.size() == 3);
    if (!healthy) printf("%s\n%s\n%s\n", lc.c_str(), ls.c_str(), lr.c_str());

    g_mouse = (volatile FakeMouse*)GetProcAddress(g_mod, "PK_StashTestMouse");
    g_mouse->width_ = 1280; g_mouse->height_ = 720; g_mouse->x = 100; g_mouse->y = 600;
    g_mouse->active = 1;
    g_open = false;
    RunFrames(60);
    Verification("inventory closed: no button", Pixels() == 0);
    g_open = true;
    RunFrames(5);
    Verification("opening: hidden during the animation", Pixels() == 0);
    RunFrames(40);
    Verification("inventory open: button visible", Pixels("stash_visible.bmp") > 2500);
    int absent = 0;
    for (int i = 0; i < 40; ++i) { RunFrames(1); absent += Pixels() == 0; }
    Verification("no flickering", absent == 0);
    g_self[0] = {kWood, 5};
    g_c1[2] = {kWood, 10};
    const int x = 1152, y = 302;
    Mouse(300, 400, true); Mouse(x, y, true); Mouse(x, y, false);
    RunFrames(60);
    Verification("item dropped on the button: nothing", g_sent == 0);
    DeleteFileA(kRes);
    Mouse(x, y, true); Mouse(x, y, false);
    for (int i = 0; i < 1500 && Res().empty(); ++i) RunFrames(1);
    RunFrames(5);
    const int withMessage = Pixels("stash_message.bmp");
    Verification("click: the item is stashed, message shown", Says2("DONE") && g_c1[2].n == 15 && withMessage > 4000);
    Put<uint32_t>(g_data, 0x71E0 + 0x1DC, 0x1B);
    RunFrames(1);
    Verification("closing announced: hidden at once", Pixels() == 0);
    Put<uint32_t>(g_data, 0x71E0 + 0x1DC, 0);
    RunFrames(40);
    WritePrivateProfileStringA("Stash", "Button", "0", kIni);
    RunFrames(5); Sleep(700); RunFrames(10);
    Verification("Button=0: hidden", Pixels() == 0);
    // The loader stops the mods in reverse order.
    ((void (*)())GetProcAddress(others.back(), "PK_ModShutdown"))();
    ((void (*)())GetProcAddress(g_mod, "PK_ModShutdown"))();
    g_mod = nullptr;
    for (size_t i = others.size() - 1; i-- > 0;) ((void (*)())GetProcAddress(others[i], "PK_ModShutdown"))();
    RunFrames(5);
    Verification("mods stopped without a crash", true);
}

int main(int argc, char** argv) {
    CreateWorld();
    DeleteFileA("mods\\config\\pk_stash.ini");
    kWood = 199;
    kCopper = 1001;
    kSand = 579;
    Inventory(4, 0xFFFF, nullptr, {8});
    Put(g_ctx, 0xFB0, Ptr(g_uiGame.data()));
    g_uiGame[0] = Ptr(g_uiTable.data());
    g_uiTable[7] = Ptr(g_fakeEvent);
    g_uiTable[8] = Ptr(g_fakeRequest);
    Put(g_data, 0x71E0 + 0x1D0, Ptr(g_hud.data()));
    Put(g_data, 0x71E0 + 0x1B8, Ptr(g_uiPlayers.data()));
    Put<uint64_t>(g_data, 0x71E0 + 0x1C0, 4);
    Put<uint8_t>(g_uiPlayers, 0x47, 1);
    Connect(g_fakeRequest, (const void*)&Request);
    const std::string part = argc > 1 ? argv[1] : "normal";
    if (part == "normal") Normal();
    else if (part == "coop") Coop();
    else if (part == "failures") Failures();
    else ButtonBox();
    if (g_mod) ((void (*)())GetProcAddress(g_mod, "PK_ModShutdown"))();
    printf(g_failCount ? "%d FAILURE(S)\n" : "Stash, part done: all good.\n", g_failCount);
    return g_failCount != 0;
}
