// How the settings screen of the game works (version 1.7.2). It is drawn again at each frame:
//
//   Settings(ui, state)            state[0] = open tab, state[1 + tab] = its scroll position
//                                  state[5], [6] = top and bottom of the page on screen (floats)
//     Tab(ui, state, title, n)     once per tab. The 4th tab only exists inside a world
//     Direction(...)               shoulder buttons of a gamepad: next or previous tab
//     Page0(ui, state)             content of the tab, one function per tab
//
// Our tab borrows page 0: when "Mods" is open, the game believes that its first tab is open,
// and we draw our own page instead. So state[0] never holds a value the game does not know.
#include "tab.h"

#include <windows.h>
#include <intrin.h>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

#include "MinHook.h"
#include "catalog.h"
#include "hooks.h"
#include "keys.h"
#include "logger.h"
#include "signature.h"

namespace tab {
namespace {

// Text of the game's interface: UTF-8, with its CRC32.
struct Text {
    const char* begin;
    const char* end;
    uint32_t crc;
    uint32_t unused;
};
static_assert(sizeof(Text) == 24, "layout of the game");

using SettingsFn  = uint64_t (*)(void* ui, int* state);
using TabFn       = void (*)(void* ui, int* state, uint32_t title, int index);
using DirectionFn = int (*)(int* out, int kind, void* event, uint32_t flags, uint64_t stick);
using PageFn      = uint8_t (*)(void* ui, int* state);
using TextFn      = Text* (*)(void* ui, Text* out, uint32_t id);
using TabButtonFn = bool (*)(void* ui, const Text* title, bool selected, float width, bool, bool);
using SliderFn    = bool (*)(void* ui, float* value, const Text* label, float low, float high, float gamepadStep);
using ToggleFn    = bool (*)(void* ui, bool* value, const Text* label, bool inverted);
using ChoiceFn    = bool (*)(void* ui, size_t* index, const Text* label, const Text* options, size_t count, int* state);
using HeaderFn    = void (*)(void* ui, uint32_t title, float lineWidth);

SettingsFn  g_settings = nullptr;   // originals of the hooked functions
TabFn       g_tab = nullptr;
DirectionFn g_direction = nullptr;
PageFn      g_page0 = nullptr;
TextFn      g_text = nullptr;
TabButtonFn g_tabButton = nullptr;  // only called
SliderFn    g_slider = nullptr;
ToggleFn    g_toggle = nullptr;
ChoiceFn    g_choice = nullptr;
HeaderFn    g_header = nullptr;
const void* g_directionReturn = nullptr;  // the call that changes tabs

constexpr uint32_t kOurTitle = 0x504B4D44;  // text id that the game does not use
constexpr uint32_t kTabSound = 0x67EAC31A;
constexpr int kNoDirection = 6, kNext = 0, kPrevious = 1;
constexpr float kLineWidth = 400.0f;  // same as the game's own headers

void* g_ui = nullptr;        // during Settings()
int*  g_state = nullptr;     // during Settings()
int*  g_owner = nullptr;     // screen where "Mods" is open
int   g_ourScroll = 0, g_gameScroll = 0;  // floats, only copied
bool  g_broken = false;
size_t g_selected = 0;       // mod shown
const Text* g_titleText = nullptr;        // during g_header()

// --- Texts -------------------------------------------------------------------

uint32_t Crc32(const char* p, const char* end) {
    uint32_t c = 0xFFFFFFFF;
    for (; p != end; ++p) {
        c ^= (uint8_t)*p;
        for (int i = 0; i < 8; ++i) c = (c >> 1) ^ (c & 1 ? 0xEDB88320u : 0);
    }
    return ~c;
}
// The characters must stay in place until the end of the frame.
Text MakeText(const char* s) {
    const char* end = s + strlen(s);
    return {s, end, Crc32(s, end), 0};
}

Text* OnText(void* ui, Text* out, uint32_t id) {
    if (id == kOurTitle && g_titleText) {
        *out = *g_titleText;
        return out;
    }
    return g_text(ui, out, id);
}

// --- Page --------------------------------------------------------------------

void Header(void* ui, const char* title) {
    const Text t = MakeText(title);
    g_titleText = &t;
    g_header(ui, kOurTitle, kLineWidth);
    g_titleText = nullptr;
}

void NumberSlider(void* ui, catalog::Item& item, int part, const char* label) {
    // The game's slider has no number: we add it to the label.
    std::string shown = std::string(label) + "  <style=LowPrioText>" + catalog::Rounded(item, item.raw[part]) + "</style>";
    if (item.shown[part] != shown) item.shown[part] = std::move(shown);
    const Text t = MakeText(item.shown[part].c_str());
    // A value of the file may be outside the slider: it stays as it is until the player moves it.
    const float before = std::fmin(item.high, std::fmax(item.low, item.raw[part]));
    float after = before;
    g_slider(ui, &after, &t, item.low, item.high, std::fmax(item.step, (item.high - item.low) * 0.01f));
    // The game's calculation loses a few decimals, even when nobody touches the slider.
    if (std::fabs(after - before) > (item.high - item.low) * 1e-5f) catalog::SetNumber(item, part, after);
}

// When a list opens, the game scrolls the page until the whole list fits on the screen. It counts
// every option, but only shows 5 at a time: with 12 keys, the page scrolled up and down forever.
// The bottom of the page is moved down by the options that are not shown.
void DropDown(void* ui, int* state, size_t* index, const Text* label, const std::vector<Text>& options) {
    constexpr size_t kShown = 5;
    constexpr float kRowHeight = 70.0f;
    float& bottom = reinterpret_cast<float&>(state[6]);
    float& padding = reinterpret_cast<float&>(state[8]);  // empty space under the page, for the open list
    char& listOpen = reinterpret_cast<char&>(state[7]);
    const float hidden = options.size() > kShown ? (options.size() - kShown) * kRowHeight : 0.0f;
    const float realBottom = bottom;
    const char openBefore = listOpen;
    bottom += hidden;
    listOpen = 0;
    g_choice(ui, index, label, options.data(), options.size(), state);
    bottom = realBottom;
    if (listOpen) padding -= hidden;
    else listOpen = openBefore;
}

void ChoiceRow(void* ui, int* state, catalog::Item& item) {
    std::vector<Text> options;
    size_t index = item.options.size();
    for (size_t i = 0; i < item.options.size(); ++i) {
        options.push_back(MakeText(item.options[i].c_str()));
        if (item.options[i] == item.value) index = i;
    }
    // Value typed by hand in the file, such as another key: kept as one more option.
    if (index == item.options.size() && item.custom != item.value) item.custom = item.value;
    if (!item.custom.empty()) options.push_back(MakeText(item.custom.c_str()));
    const size_t before = index;
    const Text label = MakeText(item.label.c_str());
    DropDown(ui, state, &index, &label, options);
    if (index != before && index < options.size())
        catalog::Set(item, index < item.options.size() ? item.options[index] : item.custom);
}

void DrawPage(void* ui, int* state) {
    std::vector<catalog::Mod>& mods = catalog::Mods();
    if (mods.empty()) return Header(ui, "No installed mod has settings");
    std::vector<Text> names;
    for (const catalog::Mod& m : mods) names.push_back(MakeText(m.name.c_str()));
    const Text label = MakeText("Mod");
    size_t index = g_selected;
    DropDown(ui, state, &index, &label, names);
    if (index < mods.size()) g_selected = index;
    catalog::Mod& mod = mods[g_selected];
    keys::BeginPage(ui, mod);

    Header(ui, mod.name.c_str());
    for (catalog::Item& item : mod.items) {
        if (!catalog::Visible(mod, item)) continue;
        switch (item.type) {
        case PK_SETTING_HEADER: Header(ui, item.label.c_str()); break;
        case PK_SETTING_TOGGLE: {
            bool on = item.value == "1";
            const Text t = MakeText(item.label.c_str());
            if (g_toggle(ui, &on, &t, false)) catalog::Set(item, on ? "1" : "0");
            break;
        }
        case PK_SETTING_SLIDER: NumberSlider(ui, item, 0, item.label.c_str()); break;
        case PK_SETTING_CHOICE: ChoiceRow(ui, state, item); break;
        case PK_SETTING_KEYS:
            if (!keys::Row(ui, item)) {
                item.shown[0] = item.label + ": " + item.value;
                Header(ui, item.shown[0].c_str());
            }
            break;
        case PK_SETTING_COLOR:
            NumberSlider(ui, item, 0, (item.label + ": red").c_str());
            NumberSlider(ui, item, 1, (item.label + ": green").c_str());
            NumberSlider(ui, item, 2, (item.label + ": blue").c_str());
            break;
        }
    }
}

int Filter(DWORD code) { return code == EXCEPTION_STACK_OVERFLOW ? EXCEPTION_CONTINUE_SEARCH : EXCEPTION_EXECUTE_HANDLER; }

bool DrawGuarded(void* ui, int* state) {
    __try {
        DrawPage(ui, state);
        return true;
    } __except (Filter(GetExceptionCode())) {
        return false;
    }
}

// --- Tab ---------------------------------------------------------------------

template <class T> T& At(void* p, size_t offset) { return *(T*)((char*)p + offset); }

// Same test as the game: is there a 4th tab?
bool InWorld(void* ui) {
    const uint32_t player = At<uint32_t>(ui, 0xFC0);
    if (!player) return false;
    char* p = At<char*>(ui, 0xFB8) + (player & 3) * 0x71E0;
    if (void* a = At<void*>(p, 0x1D0)) return At<char>(a, 0x70) != 0;
    if (void* b = At<void*>(p, 0x2C8)) return At<char>(b, 0x620D) != 0;
    return false;
}
int LastTab(void* ui) { return InWorld(ui) ? 3 : 2; }

// The game plays the sound itself when state[0] changes.
void PlayTabSound(void* ui) {
    void* sound = At<void*>(ui, 0xFB0);
    using PlayFn = void (*)(void*, uint32_t, uint32_t);
    At<PlayFn>(*(void**)sound, 0x98)(sound, At<uint32_t>(ui, 0xFC0), kTabSound);
}

void Open(void* ui, int* state) {
    if (state[0] == 0) PlayTabSound(ui);
    g_gameScroll = state[1];
    state[0] = 0;
    state[1] = g_ourScroll;
    g_owner = state;
}
void Close(void* ui, int* state, int next) {
    if (next == 0) PlayTabSound(ui);
    g_ourScroll = state[1];
    state[0] = next;
    state[1] = g_gameScroll;
    g_owner = nullptr;
}

bool Usable() { return !g_broken; }

uint64_t OnSettings(void* ui, int* state) {
    hooks::Passing passing;
    // New screen (its options are not loaded yet): it starts on the game's first tab.
    if (g_owner == state && !At<char>(state, 0x24)) g_owner = nullptr;
    g_ui = ui;
    g_state = state;
    const uint64_t r = g_settings(ui, state);
    g_state = nullptr;
    return r;
}

void OnTab(void* ui, int* state, uint32_t title, int index) {
    hooks::Passing passing;
    if (state != g_state) return g_tab(ui, state, title, index);
    if (g_owner == state && !Usable()) Close(ui, state, 0);
    if (!Usable()) return g_tab(ui, state, title, index);

    const bool ours = g_owner == state;
    int open = ours ? -1 : state[0];  // -1: none of the game's tabs looks open
    const int before = open;
    g_tab(ui, &open, title, index);
    if (open != before) {
        if (ours) Close(ui, state, open);
        else state[0] = open;
    }
    if (index != LastTab(ui)) return;
    const Text t = MakeText("Mods");
    if (g_tabButton(ui, &t, g_owner == state, 0.0f, false, false) && g_owner != state) Open(ui, state);
}

int OnDirection(int* out, int kind, void* event, uint32_t flags, uint64_t stick) {
    hooks::Passing passing;
    const int r = g_direction(out, kind, event, flags, stick);
    if (_ReturnAddress() != g_directionReturn || !g_state || !Usable()) return r;
    const int last = LastTab(g_ui);
    if (g_owner == g_state) {
        if (r == kPrevious) Close(g_ui, g_state, last);
        return r == kPrevious || r == kNext ? kNoDirection : r;
    }
    if (r == kNext && g_state[0] == last) {
        Open(g_ui, g_state);
        return kNoDirection;
    }
    return r;
}

uint8_t OnPage0(void* ui, int* state) {
    hooks::Passing passing;
    if (g_owner != state || state != g_state) return g_page0(ui, state);
    std::lock_guard<std::mutex> lock(catalog::Lock());
    if (!DrawGuarded(ui, state)) {
        g_broken = true;
        g_titleText = nullptr;
        LOG_ERROR("[Mods tab] Error while drawing: the Mods tab is off until the next launch.");
    }
    return 0;  // no option of the game has changed
}

// --- Installation --------------------------------------------------------------

// Follows the CALL at this address. nullptr if it is not one.
template <class F> bool Follow(const uint8_t* call, F& function, const char* name) {
    if (*call != 0xE8) {
        LOG_ERROR("[Mods tab] \"%s\" is not where it should be (different game version?).", name);
        return false;
    }
    int32_t distance;
    memcpy(&distance, call + 1, 4);
    function = (F)(call + 5 + distance);
    return true;
}

template <class F> bool Hook(F target, F hook, F& original, const char* name) {
    MH_STATUS st = MH_CreateHook((void*)target, (void*)hook, (void**)&original);
    if (st == MH_OK) st = MH_EnableHook((void*)target);
    if (st != MH_OK) LOG_ERROR("[Mods tab] Cannot hook \"%s\": %s.", name, MH_StatusToString(st));
    return st == MH_OK;
}

}  // namespace

bool Install() {
    // Inside Settings(), where it draws its first two tabs. Everything else is found from there.
    const uint8_t* tabs = FindSignature("settings tabs",
        "4C 63 27 45 33 C9 41 B8 2F BC 7B 71 48 8B D7 48 8B CB E8 ?? ?? ?? ?? "
        "41 B9 01 00 00 00 41 B8 CF 43 0D E4");
    if (!tabs) return false;
    const auto settings = (SettingsFn)(tabs - 0x76E);
    static const uint8_t kStart[] = {0x40, 0x55, 0x57, 0x48, 0x8D, 0xAC, 0x24};
    if (memcmp((const void*)settings, kStart, sizeof(kStart)) != 0) {
        LOG_ERROR("[Mods tab] Start of the settings screen not recognized (different game version?).");
        return false;
    }
    TabFn tab;
    DirectionFn direction;
    PageFn page0;
    TextFn text;
    if (!Follow(tabs + 0x12, tab, "tab") || !Follow(tabs + 0x25E, direction, "direction") || !Follow(tabs + 0x8C8, page0, "page"))
        return false;
    g_directionReturn = tabs + 0x25E + 5;
    const auto* t = (const uint8_t*)tab;
    const auto* p = (const uint8_t*)page0;
    if (!Follow(t + 0x32, text, "text") || !Follow(t + 0x63, g_tabButton, "tab button") ||
        !Follow(p + 0x1BB, g_header, "header") || !Follow(p + 0x395, g_slider, "slider") ||
        !Follow(p + 0x3C0, g_toggle, "toggle") || !Follow(p + 0x42F, g_choice, "choice"))
        return false;

    MH_STATUS st = MH_Initialize();
    if (st != MH_OK && st != MH_ERROR_ALREADY_INITIALIZED) {
        LOG_ERROR("[Mods tab] MinHook: %s.", MH_StatusToString(st));
        return false;
    }
    // Tab last: without it, nothing changes on screen.
    if (!(Hook(text, &OnText, g_text, "text") && Hook(page0, &OnPage0, g_page0, "page") &&
           Hook(direction, &OnDirection, g_direction, "direction") && Hook(settings, &OnSettings, g_settings, "settings") &&
           Hook(tab, &OnTab, g_tab, "tab"))) return false;
    const uint8_t* bindings;
    if (Follow((const uint8_t*)settings + 0x109F, bindings, "key bindings")) keys::Install(bindings);
    return true;
}

void Remove() { hooks::Remove(); }

}  // namespace tab
