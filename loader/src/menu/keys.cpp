// How the game changes a key (version 1.7.2):
//
//   Row(ui, action, view, clicked)     draws the name of an action and its two keys
//     Label(out, ui, action, ...)      its name
//   Send(ui, kStart, action, column)   tells the input system to wait for a key
//   OnEvent(capture, event, devices)   input system: receives each key while waiting
//     Finish(capture)                  writes the key into the options of the game
//
// Our rows borrow an action that the game never shows. The row reads the keys from a copy of the
// options where we put ours, and Finish() gives us the key instead of writing it. So the options of
// the game never change.
#include "keys.h"

#include <windows.h>
#include <atomic>
#include <cstring>

#include "MinHook.h"
#include "PKKeys.h"
#include "hooks.h"
#include "logger.h"
#include "signature.h"

namespace keys {
namespace {

struct Text { const char* begin; const char* end; uint32_t crc, unused; };
struct Clicked { char yes; char pad[3]; int action; int column; };

using RowFn    = void (*)(void* ui, int action, int* view, Clicked* clicked);
using LabelFn  = Text* (*)(Text* out, void* ui, int action, char both);
using SendFn   = void (*)(void* ui, uint32_t what, uint32_t action, uint32_t column);
using EventFn  = uint64_t (*)(char* capture, const char* event, void* devices);
using FinishFn = void (*)(char* capture);

RowFn    g_row = nullptr;     // only called
SendFn   g_send = nullptr;
LabelFn  g_label = nullptr;   // originals of the hooked functions
EventFn  g_event = nullptr;
FinishFn g_finish = nullptr;
bool     g_ready = false;

constexpr int kAction = 8;             // "RotatePropCounterClockwise": not in the game's list
constexpr int kNoAction = 0x2D;        // number of actions
constexpr uint32_t kStart = 0x83CC5B84;
constexpr uint32_t kNoKey = 0x7FFFFFFF;
constexpr int kBackspace = 0x4A, kKeyDown = 2;
constexpr int kNothing = -1, kRemove = 0;

std::atomic<int> g_answer{kNothing};   // from the input system: a key, kRemove or kNothing (canceled)
catalog::Item* g_waiting = nullptr;    // drawing thread
int g_column = 0;
const Text* g_labelText = nullptr;     // during g_row()

template <class T> T& At(void* p, size_t offset) { return *(T*)((char*)p + offset); }

char* PlayerData(void* ui) {
    const uint32_t player = At<uint32_t>(ui, 0xFC0);
    char* all = At<char*>(ui, 0xFB8);
    return player && all ? all + (player & 3) * 0x71E0 : nullptr;
}

uint32_t Crc32(const char* p, const char* end) {
    uint32_t c = 0xFFFFFFFF;
    for (; p != end; ++p) {
        c ^= (uint8_t)*p;
        for (int i = 0; i < 8; ++i) c = (c >> 1) ^ (c & 1 ? 0xEDB88320u : 0);
    }
    return ~c;
}

Text* OnLabel(Text* out, void* ui, int action, char both) {
    if (action != kAction || !g_labelText) return g_label(out, ui, action, both);
    *out = *g_labelText;
    return out;
}

// Stops waiting, exactly like the game when the player presses Escape: nothing is written.
void Cancel(char* capture) {
    using DoneFn = void (*)(uint32_t player, int canceled, void* context);
    At<char>(capture, 0x5D8) = 0;
    At<DoneFn>(capture, 0x5C8)(At<uint32_t>(capture, 0x20), 1, At<void*>(capture, 0x5D0));
}
bool Ours(char* capture) { return At<int>(capture, 0x5E0) == kAction; }

uint64_t OnEvent(char* capture, const char* event, void* devices) {
    hooks::Passing passing;
    if (Ours(capture) && event[8] == kKeyDown && *(const int*)(event + 0x18) == kBackspace) {
        g_answer = kRemove;
        Cancel(capture);
        return 1;
    }
    return g_event(capture, event, devices);
}

void OnFinish(char* capture) {
    hooks::Passing passing;
    if (!Ours(capture)) return g_finish(capture);
    // Same test as the game: the key, and Shift, Ctrl or Alt if held with it, are released.
    if (At<int>(capture, 0x5E4) != 2 || (At<uint32_t>(capture, 0x5EC) & ~2u) != 0) return;
    g_answer = At<int>(capture, 0x5E8);
    Cancel(capture);
}

// The options of the game must come back, even after an error in the game's code.
void DrawRow(void* ui, void** options, void* ours, int* view, Clicked* clicked) {
    void* const before = *options;
    __try {
        *options = ours;
        g_row(ui, kAction, view, clicked);
    } __finally {
        *options = before;
        g_labelText = nullptr;
    }
}

template <class F> bool Follow(const uint8_t* call, F& function) {
    if (*call != 0xE8) return false;
    int32_t distance;
    memcpy(&distance, call + 1, 4);
    function = (F)(call + 5 + distance);
    return true;
}
template <class F> bool Hook(F target, F hook, F& original) {
    return MH_CreateHook((void*)target, (void*)hook, (void**)&original) == MH_OK && MH_EnableHook((void*)target) == MH_OK;
}

}  // namespace

bool Install(const uint8_t* screen) {
    const uint8_t* event = FindSignature("key capture",
        "40 56 57 B8 28 00 00 00 E8 ?? ?? ?? ?? 48 2B E0 48 8B F2 48 8B F9 8B 12 49 8B C8");
    LabelFn label;
    FinishFn finish;
    g_ready = event && Follow(screen + 0x1800, g_row) && Follow(screen + 0x1D40, g_send) &&
              Follow((const uint8_t*)g_row + 0x197, label) && Follow(event + 0xEB, finish) &&
              Hook(label, &OnLabel, g_label) && Hook(finish, &OnFinish, g_finish) && Hook((EventFn)event, &OnEvent, g_event);
    if (!g_ready) LOG_WARN("[Mods tab] Key bindings not recognized: change the keys of the mods in their files.");
    return g_ready;
}

void BeginPage(void* ui, catalog::Mod& mod) {
    char* data = g_ready ? PlayerData(ui) : nullptr;
    if (!data || !g_waiting || data[0x430]) return;  // still waiting for a key
    const int answer = g_answer.exchange(kNothing);
    catalog::Item* item = g_waiting;
    g_waiting = nullptr;
    const pk::KeyName* key = pk::FindKey(answer);
    if (answer != kRemove && !key) return;  // canceled, or a key that a mod cannot use
    // One use per key inside a mod, like in the game.
    if (key)
        for (catalog::Item& other : mod.items) {
            if (other.type != PK_SETTING_KEYS) continue;
            pk::Keys k = pk::ReadKeys(other.value);
            if (k.key[0] != key && k.key[1] != key) continue;
            for (auto& one : k.key) if (one == key) one = nullptr;
            catalog::Set(other, pk::WriteKeys(k));
        }
    pk::Keys k = pk::ReadKeys(item->value);
    k.key[g_column] = key;
    catalog::Set(*item, pk::WriteKeys(k));
}

bool Row(void* ui, catalog::Item& item) {
    char* data = g_ready ? PlayerData(ui) : nullptr;
    if (!data || !At<void*>(data, 0x428)) return false;

    // Layout of the options: 4 lists (two for the keyboard, two for the gamepad) of 45 x {key, modifier}.
    static uint32_t options[0x5A0 / 4];
    for (size_t i = 0; i < 0x5A0 / 4; i += 2) { options[i] = kNoKey; options[i + 1] = 0x7F; }
    const pk::Keys k = pk::ReadKeys(item.value);
    for (int c = 0; c < 2; ++c)
        if (k.key[c]) options[(c * 0x168 + kAction * 8) / 4] = k.key[c]->gameId;

    const bool busy = data[0x430] != 0, here = busy && g_waiting == &item;
    int view[16] = {};  // view[0] = 0: keyboard
    view[1] = busy;
    view[2] = here ? kAction : kNoAction;
    view[3] = here ? g_column : -1;
    memcpy(&view[4], data + 0x434, 16);  // what is pressed right now
    const char* label = here ? "Press a key. Backspace: none, Esc: cancel" : item.label.c_str();
    const char* end = label + strlen(label);
    const Text text = {label, end, Crc32(label, end), 0};
    g_labelText = &text;
    Clicked clicked = {};
    DrawRow(ui, &At<void*>(data, 0x428), options, view, &clicked);

    if (clicked.yes && !busy) {
        g_waiting = &item;
        g_column = clicked.column == 1;
        g_answer = kNothing;
        // Same steps as the game's own screen.
        g_send(ui, kStart, kAction, g_column);
        At<int>(data, 0x448) = kAction;
        At<int>(data, 0x444) = g_column;
        data[0x430] = 1;
    }
    return true;
}

}  // namespace keys
