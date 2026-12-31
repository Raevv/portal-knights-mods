// Checks the "Mods" tab of the loader without the game: a made-up settings screen, with calls
// at the same places as in the real one, and small plugins (test_plugin.cpp).
#include <windows.h>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#pragma section(".fake", read, execute)
__declspec(allocate(".fake")) extern const uint8_t g_code[0x8000] = {1};

struct Text { const char* begin; const char* end; uint32_t crc, unused; };

int g_failures = 0;
void Check(bool ok, const char* what) {
    printf("%s %s\n", ok ? "OK   " : "FAIL ", what);
    if (!ok) ++g_failures;
}

// --- Fake game -----------------------------------------------------------------

uint8_t *g_code8, *g_settings, *g_tab, *g_page0, *g_navigate;
uint8_t* Slot(int n) { return g_code8 + 0x6000 + n * 0x40; }
enum { kText, kTabButton, kHeader, kSlider, kToggle, kChoice, kDirection, kSend, kLabel, kFinish, kStub };

struct Tab { std::string title; bool selected; };
struct Row { std::string kind, label; float value, low, high; std::vector<std::string> options; };
std::vector<Tab> g_tabs;
std::vector<Row> g_rows;
int g_sounds = 0, g_page = -1, g_pageScroll = 0;
std::string g_clickTab, g_touch, g_pick;   // actions of the player
float g_slideTo = 0;
std::string g_openList;                    // list opened by the player
bool g_listShown = false;
int g_press = 6;                           // 0 next, 1 previous

std::string Str(const Text* t) { return std::string(t->begin, t->end); }

Text* FakeText(void*, Text* out, uint32_t id) {
    static char names[8][16];
    static int n = 0;
    char* s = names[n++ % 8];
    snprintf(s, 16, "#%08X", id);
    *out = {s, s + strlen(s), 0, 0};
    return out;
}
bool FakeTabButton(void*, const Text* t, bool selected, float, bool, bool) {
    g_tabs.push_back({Str(t), selected});
    return Str(t) == g_clickTab;
}
void FakeTab(void* ui, int* state, uint32_t title, int index) {
    const bool open = *state == index;
    Text t;
    ((Text * (*)(void*, Text*, uint32_t)) Slot(kText))(ui, &t, title);
    if (((bool (*)(void*, const Text*, bool, float, bool, bool))Slot(kTabButton))(ui, &t, open, 0, false, false)) *state = index;
}
void FakeHeader(void* ui, uint32_t title, float) {
    Text t;
    ((Text * (*)(void*, Text*, uint32_t)) Slot(kText))(ui, &t, title);
    g_rows.push_back({"header", Str(&t)});
}
bool FakeSlider(void*, float* v, const Text* label, float low, float high, float) {
    const float before = *v;
    g_rows.push_back({"slider", Str(label), before, low, high});
    float share = (before - low) / (high - low);
    if (!g_touch.empty() && Str(label).rfind(g_touch, 0) == 0) share = (g_slideTo - low) / (high - low);
    *v = share * (high - low) + low;  // with the rounding errors of the game
    return *v != before;
}
bool FakeToggle(void*, bool* v, const Text* label, bool) {
    g_rows.push_back({"toggle", Str(label), *v ? 1.0f : 0.0f});
    if (Str(label) != g_touch) return false;
    *v = !*v;
    return true;
}
// Same calculation as the game: scrolls the page until the open list fits.
void FakeOpenList(int* state, size_t count) {
    float* f = (float*)state;
    const float top = 400 + f[1], height = count * 70.0f, end = top + 24 + height;
    *(char*)&state[7] = 1;
    f[8] = 24 + height - 1;
    g_listShown = false;
    if (end > f[6]) f[1] -= end - f[6] < 50 ? end - f[6] : 50;
    else if (top < f[5]) f[1] += f[5] - top;
    else g_listShown = true;
}
bool FakeChoice(void*, size_t* index, const Text* label, const Text* options, size_t count, int* state) {
    if (Str(label) == g_openList) FakeOpenList(state, count);
    Row r{"choice", Str(label), (float)*index};
    for (size_t i = 0; i < count; ++i) r.options.push_back(Str(&options[i]));
    g_rows.push_back(r);
    if (Str(label) != g_touch) return false;
    for (size_t i = 0; i < count; ++i)
        if (r.options[i] == g_pick) *index = i;
    return true;
}
int FakeDirection(int*, int, void*, uint32_t, uint64_t) { return g_press; }
uint8_t FakePage0(void*, int* state) { g_page = 0; g_pageScroll = state[1]; return 1; }

struct World { char bytes[0x71E0 * 4]; } g_world;
struct Player { char bytes[0x100]; } g_player;
void FakePlay(void*, uint32_t, uint32_t id) { if (id == 0x67EAC31A) ++g_sounds; }
void* g_soundTable[0x20];
void* g_sound = g_soundTable;
char g_ui[0x1100];
int g_state[0x740 / 4];

void SetWorld(bool in) {
    *(uint32_t*)(g_ui + 0xFC0) = 1;
    *(void**)(g_ui + 0xFB8) = &g_world;
    *(void**)(g_world.bytes + 0x71E0 + 0x1D0) = &g_player;
    g_player.bytes[0x70] = in;
}

uint64_t FakeSettings(void* ui, int* state) {
    ((char*)state)[0x24] = 1;
    const int before = state[0];
    const int count = g_player.bytes[0x70] ? 4 : 3;
    const uint32_t titles[] = {0x717BBC2F, 0xE40D43CF, 0xDAB41E62, 0xB12EB86D};
    for (int i = 0; i < count; ++i) ((void (*)(void*, int*, uint32_t, int))g_tab)(ui, state, titles[i], i);
    const int open = state[0];
    if (g_press != 6) {
        int out;
        const int r = ((int (*)(int*, int, void*, uint32_t, uint64_t))g_navigate)(&out, 2, nullptr, 0, 0);
        if (r == 0 && open + 1 < count) state[0] = open + 1;
        if (r == 1 && open > 0) state[0] = open - 1;
    }
    if (before != state[0]) ++g_sounds;
    ((float*)state)[5] = 100;
    ((float*)state)[6] = 700;
    *(char*)&state[7] = 0;
    state[8] = 0;
    g_page = state[0];
    g_pageScroll = state[1 + state[0]];
    if (state[0] == 0) {
        g_page = -1;  // FakePage0 sets it
        ((uint8_t(*)(void*, int*))g_page0)(ui, state);
    }
    return 0;
}

// Key bindings screen: only its row, and the capture of a key by the input system.
uint32_t g_options[0x5A0 / 4];     // of the game: they must never change
struct Capture { alignas(8) char bytes[0x600]; } g_capture;
bool g_optionsWritten = false;
int g_clickColumn = 0;
std::string g_keysLabel;           // row that waits for a key
char* Data() { return g_world.bytes + 0x71E0; }
template <class T> T& In(char* p, size_t at) { return *(T*)(p + at); }

Text* FakeLabel(Text* out, void*, int action, char) {
    static char s[32];
    snprintf(s, 32, "action %d", action);
    *out = {s, s + strlen(s), 0, 0};
    return out;
}
void FakeRow(void* ui, int action, int* view, char* clicked) {
    Text t;
    ((Text * (*)(Text*, void*, int, char)) Slot(kLabel))(&t, ui, action, 0);
    const uint32_t* o = In<uint32_t*>(Data(), 0x428);
    Row r{"keys", Str(&t)};
    for (int c = 0; c < 2; ++c) r.options.push_back(std::to_string(o[(c * 0x168 + action * 8) / 4]));
    r.value = view[0] == 0 && *(char*)&view[1] == Data()[0x430] ? (float)view[2] : -1;  // 8: this row waits
    g_rows.push_back(r);
    if (g_touch != r.label) return;
    clicked[0] = 1;
    memcpy(clicked + 4, &action, 4);
    memcpy(clicked + 8, &g_clickColumn, 4);
}
void Done(uint32_t player, int canceled, void* context) {
    if (player == 1 && canceled == 1 && context == &g_capture) Data()[0x430] = 0;
}
void FakeSend(void*, uint32_t what, uint32_t action, uint32_t column) {
    if (what != 0x83CC5B84) return;
    char* c = g_capture.bytes;
    memset(c, 0, 0x600);
    In<int>(c, 0x20) = 1;
    In<void*>(c, 0x5C8) = (void*)&Done;
    In<void*>(c, 0x5D0) = c;
    c[0x5D8] = 1;
    In<int>(c, 0x5DC) = (uint8_t)column;
    In<int>(c, 0x5E0) = (uint8_t)action;
}
void FakeFinish(char* c) {
    if (In<int>(c, 0x5E4) != 2) return;
    g_optionsWritten = true;
    Done(1, 1, c);
}
uint64_t FakeEvent(char* c, const char* event, void*) {
    const int key = In<int>(const_cast<char*>(event), 0x18);
    if (key == 0x4E) { c[0x5D8] = 0; Done(1, 1, c); return 1; }          // Escape
    if (key == 0x4A) { g_optionsWritten = true; Done(1, 1, c); return 1; }  // Backspace
    In<int>(c, 0x5E8) = key;
    In<int>(c, 0x5E4) = event[8] == 2 ? 1 : 2;
    if (event[8] == 3) ((void (*)(char*))Slot(kFinish))(c);
    return 1;
}
uint8_t* g_event;
void Key(int id) {
    if (!g_capture.bytes[0x5D8]) return;
    for (char type : {2, 3}) {
        if (!g_capture.bytes[0x5D8]) return;
        char event[0x20] = {};
        event[8] = type;
        memcpy(event + 0x18, &id, 4);
        ((uint64_t(*)(char*, const char*, void*))g_event)(g_capture.bytes, event, nullptr);
    }
}

void Jump(uint8_t* at, void* to) {
    const uint8_t jmp[] = {0xFF, 0x25, 0, 0, 0, 0};
    memcpy(at, jmp, 6);
    memcpy(at + 6, &to, 8);
}
void Call(uint8_t* at, const uint8_t* to) {
    const int32_t d = (int32_t)(to - (at + 5));
    *at = 0xE8;
    memcpy(at + 1, &d, 4);
}
void Build() {
    g_code8 = const_cast<uint8_t*>(g_code);
    DWORD old;
    VirtualProtect(g_code8, sizeof(g_code), PAGE_EXECUTE_READWRITE, &old);
    memset(g_code8, 0xCC, sizeof(g_code));
    g_settings = g_code8 + 0x1000;
    g_tab = g_code8 + 0x3000;
    g_page0 = g_code8 + 0x4000;
    void* fakes[] = {(void*)&FakeText, (void*)&FakeTabButton, (void*)&FakeHeader, (void*)&FakeSlider,
                     (void*)&FakeToggle, (void*)&FakeChoice, (void*)&FakeDirection, (void*)&FakeSend, (void*)&FakeLabel, (void*)&FakeFinish};
    for (int i = 0; i < 10; ++i) Jump(Slot(i), fakes[i]);

    // push rbp; push rdi; lea rbp,[rsp-x]; pop rdi; pop rbp; then the real work
    const uint8_t start[] = {0x40, 0x55, 0x57, 0x48, 0x8D, 0xAC, 0x24, 0xE8, 0xFC, 0xFF, 0xFF, 0x5F, 0x5D};
    memcpy(g_settings, start, sizeof(start));
    Jump(g_settings + sizeof(start), (void*)&FakeSettings);
    uint8_t* tabs = g_settings + 0x76E;
    const uint8_t a[] = {0x4C, 0x63, 0x27, 0x45, 0x33, 0xC9, 0x41, 0xB8, 0x2F, 0xBC, 0x7B, 0x71, 0x48, 0x8B, 0xD7, 0x48, 0x8B, 0xCB};
    const uint8_t b[] = {0x41, 0xB9, 1, 0, 0, 0, 0x41, 0xB8, 0xCF, 0x43, 0x0D, 0xE4};
    memcpy(tabs, a, sizeof(a));
    Call(tabs + 0x12, g_tab);
    memcpy(tabs + 0x17, b, sizeof(b));
    g_navigate = tabs + 0x25E - 4;
    const uint8_t enter[] = {0x48, 0x83, 0xEC, 0x28}, leave[] = {0x48, 0x83, 0xC4, 0x28, 0xC3};
    memcpy(g_navigate, enter, 4);
    Call(tabs + 0x25E, Slot(kDirection));
    memcpy(tabs + 0x263, leave, 5);
    Call(tabs + 0x8C8, g_page0);

    Jump(g_tab, (void*)&FakeTab);
    Call(g_tab + 0x32, Slot(kText));
    Call(g_tab + 0x63, Slot(kTabButton));
    Jump(g_page0, (void*)&FakePage0);
    Call(g_page0 + 0x1BB, Slot(kHeader));
    Call(g_page0 + 0x395, Slot(kSlider));
    Call(g_page0 + 0x3C0, Slot(kToggle));
    Call(g_page0 + 0x42F, Slot(kChoice));

    // The key bindings screen, called from the settings.
    uint8_t *bindings = g_code8 + 0x5000, *row = g_code8 + 0x7000;
    g_event = g_code8 + 0x7400;
    Call(g_settings + 0x109F, bindings);
    Call(bindings + 0x1800, row);
    Call(bindings + 0x1D40, Slot(kSend));
    Jump(row, (void*)&FakeRow);
    Call(row + 0x197, Slot(kLabel));
    // The game's first instructions, then the opposite, then the real work.
    const uint8_t event1[] = {0x40, 0x56, 0x57, 0xB8, 0x28, 0, 0, 0}, event2[] = {0x48, 0x2B, 0xE0, 0x48, 0x8B, 0xF2, 0x48, 0x8B, 0xF9, 0x8B, 0x12, 0x49, 0x8B, 0xC8,
                  0x48, 0x89, 0xF2, 0x48, 0x89, 0xF9, 0x48, 0x83, 0xC4, 0x28, 0x5F, 0x5E};
    memcpy(g_event, event1, sizeof(event1));
    Call(g_event + 8, Slot(kStub));
    *Slot(kStub) = 0xC3;
    memcpy(g_event + 13, event2, sizeof(event2));
    Jump(g_event + 13 + sizeof(event2), (void*)&FakeEvent);
    Call(g_event + 0xEB, Slot(kFinish));
    for (uint32_t& o : g_options) o = 1234;
    *(void**)(g_world.bytes + 0x71E0 + 0x428) = g_options;
    FlushInstructionCache(GetCurrentProcess(), g_code8, sizeof(g_code));

    g_soundTable[0x98 / 8] = (void*)&FakePlay;
    *(void**)(g_ui + 0xFB0) = &g_sound;
}

// --- Helpers ---------------------------------------------------------------------

void Frame() {
    g_tabs.clear();
    g_rows.clear();
    g_sounds = 0;
    ((uint64_t(*)(void*, int*))g_settings)(g_ui, g_state);
}
// One frame with an action, then one frame to see the result.
void ClickTab(const char* title) { g_clickTab = title; Frame(); g_clickTab = ""; }
void Press(int direction) { g_press = direction; Frame(); g_press = 6; }
void Touch(const char* label, float to = 0, const char* pick = "") {
    g_touch = label; g_slideTo = to; g_pick = pick;
    Frame();
    g_touch = "";
    Frame();
}
const Row* Find(const std::string& start) {
    for (const Row& r : g_rows)
        if (r.kind != "header" && r.label.rfind(start, 0) == 0) return &r;
    return nullptr;
}
std::string Selected() {
    std::string s;
    for (const Tab& t : g_tabs) if (t.selected) s += t.title;
    return s;
}
std::string Read(const char* path) {
    std::ifstream f(path, std::ios::binary);
    std::stringstream s;
    s << f.rdbuf();
    return s.str();
}
void Write(const char* path, const std::string& text) { std::ofstream(path, std::ios::binary) << text; }
std::string Value(const char* file, const char* section, const char* key) {
    char path[MAX_PATH], v[128];
    GetFullPathNameA(file, MAX_PATH, path, nullptr);
    GetPrivateProfileStringA(section, key, "", v, 128, path);
    return v;
}

// Loads the real loader and waits for its thread.
HMODULE StartLoader(const char* loaderSettings) {
    Write("mods\\config\\ModLoader.ini", loaderSettings);
    HMODULE dll = LoadLibraryA(".\\dinput8.dll");
    for (int i = 0; dll && i < 100; ++i) {
        const std::string log = Read("mods\\logs\\pk_mod_loader.log");
        if (log.find("[Mods tab] Ready") != std::string::npos) return dll;
        if (log.find("[Mods tab] No tab") != std::string::npos) break;
        Sleep(100);
    }
    printf("FAIL  the loader does not start its Mods tab (is the game running?)\n");
    exit(1);
}

int main(int argc, char**) {
    setvbuf(stdout, nullptr, _IONBF, 0);
    CreateDirectoryA("mods", nullptr);
    CreateDirectoryA("mods\\config", nullptr);
    CreateDirectoryA("mods\\logs", nullptr);
    CopyFileA("config\\pk_stash.ini", "mods\\config\\pk_stash.ini", FALSE);
    CopyFileA("config\\pk-graphics.ini", "mods\\config\\pk-graphics.ini", FALSE);
    const char *stash = "mods\\config\\pk_stash.ini", *graphics = "mods\\config\\pk-graphics.ini";
    const std::string stashBefore = Read(stash), graphicsBefore = Read(graphics);

    Build();
    SetWorld(true);
    if (argc > 1) {  // no plugin at all
        HMODULE dll = StartLoader("[Logging.Console]\r\nEnabled=true\r\nSettingsVersion=2\r\n");
        Check(Read("mods\\logs\\pk_mod_loader.log").find("Console Display: Enabled") != std::string::npos, "console: shown if the player asks for it");
        Frame();
        Check(g_tabs.size() == 5 && g_tabs[4].title == "Mods", "loader alone: the Mods tab is there");
        ClickTab("Mods");
        Check(g_rows.size() == 1 && g_rows[0].label == "No installed mod has settings", "loader alone: the page says that it is empty");
        ClickTab("#717BBC2F");
        Check(g_page == 0, "loader alone: back to the game's page");
        FreeLibrary(dll);
        Frame();
        Check(g_tabs.size() == 4, "loader alone: clean stop");
        return g_failures != 0;
    }
    // File of an older version, in a program without a console, like the game.
    FreeConsole();
    HMODULE dll = StartLoader("[Logging.Console]\r\n; Comment\r\nEnabled=true\r\nTitle=My title\r\n");
    Check(GetConsoleWindow() == nullptr, "console: no window, even with the file of an older version");
    const std::string loaderFile = Read("mods\\config\\ModLoader.ini");
    Check(loaderFile.find("Enabled=false") != std::string::npos && loaderFile.find("Title=My title") != std::string::npos, "console: the old file is updated, the rest is kept");
    Sleep(300);
    const std::string log = Read("mods\\logs\\pk_mod_loader.log");
    Check(log.find("PK_Menu.dll skipped") != std::string::npos, "the old PK_Menu.dll is not loaded");
    Check(log.find("Unusual Mod: its list of settings cannot be read") != std::string::npos, "a file outside mods\\config is refused");
    g_state[1] = 1111; g_state[3] = 3333;
    Frame();
    Check(g_tabs.size() == 5 && g_tabs[4].title == "Mods" && !g_tabs[4].selected, "in a world: Mods is the 5th tab, on the right");
    Check(Selected() == "#717BBC2F" && g_page == 0 && g_pageScroll == 1111, "the game's first tab still works");
    SetWorld(false);
    Frame();
    Check(g_tabs.size() == 4 && g_tabs[3].title == "Mods", "main menu: Mods is the 4th tab");
    SetWorld(true);

    ClickTab("Mods");
    Check(g_sounds == 1 && g_page == -1 && !g_rows.empty(), "click on Mods from the first tab: our page and one sound");
    Frame();
    Check(Selected() == "Mods" && g_state[0] == 0 && g_state[1] == 0 && g_sounds == 0, "only Mods looks open, with its own scroll position");
    Check(g_rows[0].label == "Mod" && g_rows[0].options == std::vector<std::string>{"PK Graphics", "Better Movement", "PK Stash", "Unusual Mod"}, "each installed mod has its own entry");
    Check(g_rows[1].kind == "header" && g_rows[1].label == "PK Graphics", "the page starts with the name of the mod");
    g_state[1] = 2222;
    ClickTab("#717BBC2F");
    Check(g_page == 0 && g_pageScroll == 1111 && g_sounds == 1, "back to the first tab: its scroll position is restored");
    ClickTab("#DAB41E62");
    Check(g_page == 2 && g_pageScroll == 3333 && g_sounds == 1, "the game's third tab");
    ClickTab("Mods");
    Check(g_page == -1 && g_state[1] == 2222 && g_sounds == 1, "Mods from the third tab: scroll position kept");
    ClickTab("#E40D43CF");
    Check(g_page == 1 && g_state[1] == 1111 && g_sounds == 1, "from Mods to the second tab");

    ClickTab("#B12EB86D");
    Press(0);
    Check(g_page == -1 && g_sounds == 1, "gamepad: next after the last tab opens Mods");
    Press(0);
    Check(g_page == -1 && g_sounds == 0, "gamepad: nothing after Mods");
    Press(1);
    Check(g_page == 3 && g_sounds == 1, "gamepad: previous goes back to the last tab");
    Press(1);
    Check(g_page == 2, "gamepad: the game's own tabs still work");

    ClickTab("Mods");
    for (int i = 0; i < 50; ++i) Frame();
    Sleep(400);
    Check(Read(stash) == stashBefore && Read(graphics) == graphicsBefore, "looking at the settings changes no file");

    const Row* r = Find("Strength");
    Check(r && r->label == "Strength  <style=LowPrioText>1.00</style>" && r->value == 1.0f, "God rays: strength read from the file");
    const size_t rows = g_rows.size();
    printf("      %d rows for PK Graphics\n", (int)rows);
    Touch("Strength", 2.513f);  // every slider with this name
    Sleep(300);
    Check(Value(graphics, "GodRays", "Intensity") == "2.50", "slider: rounded value written");
    Frame();
    r = Find("Strength");
    Check(r && r->value > 2.512f && r->value < 2.514f, "slider: the handle stays where the player left it");
    Touch("Quality", 0, "High");
    Sleep(300);
    Check(Value(graphics, "General", "Preset") == "High", "choice written");
    Check(!Find("Blur samples"), "custom quality hidden");
    Touch("Quality", 0, "Custom");
    Check(Find("Blur samples") != nullptr, "custom quality shown");
    Touch("Color of the sky");
    Check(Find("Shadows: red") && Find("Shadows: red")->value == 110, "color sliders shown");
    Touch("Shadows: blue", 12);
    Sleep(300);
    Check(Value(graphics, "ColoredShadows", "Color") == "110,95,12", "color written");
    Check(Value(graphics, "Fog", "Color") == "184,178,199", "other color untouched");
    Touch("Enabled");  // turns every effect off
    Sleep(300);
    Check(Value(graphics, "GodRays", "Enabled") == "0" && Value(graphics, "Fog", "Enabled") == "0" && Value(graphics, "General", "Enabled") == "1", "effects turned off");
    Check(!Find("Strength") && Find("Enabled"), "settings of an effect that is off are hidden");
    Check(Read(graphics).find("; Sun rays in the air, cut by trees and walls") != std::string::npos, "comments of the file kept");

    Touch("Mod", 0, "PK Stash");
    r = Find("Position X");
    Check(r && r->value == 0.9f && r->low == 0 && r->high == 1, "stash button: position X");
    Touch("Position X", 0.1234f);
    Touch("Position Y", 0.75f);
    Touch("Chest detection", 57.4f);
    Touch("Also stash the hotbar");
    Touch("Key", 0, "F10");
    Sleep(300);
    Check(Value(stash, "Stash", "ButtonX") == "0.125" && Value(stash, "Stash", "ButtonY") == "0.750", "stash button moved");
    Check(Value(stash, "Stash", "Distance") == "57" && Value(stash, "Stash", "Hotbar") == "1" && Value(stash, "Stash", "Key") == "F10", "radius, hotbar and key written");
    Touch("Show the button");
    Check(!Find("Position X"), "position hidden without a button");
    Sleep(300);

    g_openList = "Key";
    for (int i = 0; i < 60; ++i) Frame();
    const int scroll = g_state[1];
    bool still = g_listShown;
    for (int i = 0; i < 20; ++i) { Frame(); still = still && g_listShown && g_state[1] == scroll; }
    Check(still, "a list of 12 keys opens without scrolling forever");
    Check(((float*)g_state)[6] == 700 && ((float*)g_state)[8] == 373, "room for 5 lines under the page");
    g_openList = "";

    // Keys chosen like in the game's own screen.
    const char* movement = "mods\\config\\better_movement.ini";
    Touch("Mod", 0, "Better Movement");
    r = Find("Sprint (hold)");
    const std::string none = "2147483647";
    Check(r && r->kind == "keys" && r->options == std::vector<std::string>{"123", none} && r->value == 0x2D, "key row: R from the default settings");
    const char* dodge = "Extra dodge key (optional)";
    r = Find(dodge);
    Check(r && r->options[0] == none, "key row: no key by default");
    g_clickColumn = 0;
    Touch(dodge);
    Key(0x3E);
    Frame();
    Sleep(300);
    Check(Find(dodge) && Find(dodge)->options[0] == "62" && Value(movement, "Movement", "DodgeKey") == "LeftShift", "key row: Left Shift");
    Touch("Sprint (hold)");
    r = Find("Press a key");
    Check(r && r->value == 8 && Find(dodge)->value == 0x2D, "click: this row waits for a key, the other one does not");
    Frame();
    Check(Find("Press a key") != nullptr, "still waiting");
    Key(0x81);
    Frame();
    Sleep(300);
    Check(Find("Sprint (hold)") && Find("Sprint (hold)")->options[0] == "129" && Value(movement, "Movement", "SprintKey") == "X", "new key shown and written");
    g_clickColumn = 1;
    Touch("Sprint (hold)");
    Key(0x36);
    Frame();
    Sleep(300);
    Check(Value(movement, "Movement", "SprintKey") == "X,MouseButton4", "second key: a mouse button");
    g_clickColumn = 0;
    Touch("Sprint (hold)");
    Key(0x4E);
    Frame();
    Touch("Sprint (hold)");
    Key(0x40000018);  // mouse wheel
    Frame();
    Sleep(300);
    Check(Value(movement, "Movement", "SprintKey") == "X,MouseButton4" && Find("Sprint (hold)"), "Escape and the wheel change nothing");
    Touch("Sprint (hold)");
    Key(0x3E);
    Frame();
    Sleep(300);
    Check(Value(movement, "Movement", "SprintKey") == "LeftShift,MouseButton4" && Value(movement, "Movement", "DodgeKey") == "None", "a key is used only once in a mod");
    Touch("Sprint (hold)");
    Key(0x4A);
    Frame();
    Sleep(300);
    Check(Value(movement, "Movement", "SprintKey") == "None,MouseButton4" && Find("Sprint (hold)")->options[0] == none, "Backspace removes the key");
    bool same = !g_optionsWritten && In<uint32_t*>(Data(), 0x428) == g_options;
    for (uint32_t o : g_options) same = same && o == 1234;
    Check(same, "the options of the game never change");
    FakeSend(nullptr, 0x83CC5B84, 3, 0);  // the game's own screen
    Key(0x81);
    Check(g_optionsWritten, "the game's own key bindings still work");
    Touch("Mod", 0, "PK Stash");

    // The player, or the mod itself, edits the file.
    Write(stash, "[Stash]\r\nEnabled=0\r\nKey=G\r\nDistance=450\r\nButton=1\r\n");
    Sleep(900);
    Frame();
    Check(Find("Enabled") && Find("Enabled")->value == 0, "change made in the file seen here");
    r = Find("Key");
    Check(r && r->options.size() == 13 && r->options.back() == "G" && r->value == 12, "a key typed by hand is kept");
    Sleep(300);
    Check(Value(stash, "Stash", "Distance") == "450" && Find("Chest detection")->label.find("450") != std::string::npos, "a value outside the slider is not changed");

    memset(g_state, 0, sizeof(g_state));  // screen closed, then opened again
    Frame();
    Check(g_page == 0 && Selected() == "#717BBC2F", "a new screen starts on the first tab");

    ClickTab("Mods");
    Touch("Mod", 0, "Unusual Mod");
    Check(g_rows.size() == 3 && Find("Good") && Find("Good")->value == 3, "wrong settings are ignored, the others are shown");
    Touch("Good", 4);
    Check(Find("Only if good is 4") != nullptr, "section with a dot in its name");
    Sleep(300);
    Check(Value("mods\\config\\unusual.ini", "A.B", "Good") == "4", "the file is created when the mod has none");
    Touch("Mod", 0, "PK Stash");
    Touch("Position Y", 0.25f);
    FreeLibrary(dll);
    Check(Value(stash, "Stash", "ButtonY") == "0.250", "last change written when the loader stops");
    g_state[0] = 1;
    Frame();
    Check(g_tabs.size() == 4 && g_page == 1, "loader stopped: the game's screen is back");
    return g_failures != 0;
}
