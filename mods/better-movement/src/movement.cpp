// How the game reads the player's keys (version 1.7.2). For each local player, at each frame:
//
//   Controller(...)                  30 parameters, only passed on
//     c = Find(list, player)         the player's ClientControllerComponent
//     Release(c)                     only while a menu, the chat... takes the keys: forgets them all
//     c+0x289 + action               one byte per action, 1 = pressed: 2 jump, 3 dodge, 4 jump and dodge (Space)
//     if "jump and dodge" is pressed: dodge if locked on an enemy, jump otherwise   <- kLock below
//     p19                            the keys in use: 3 lists of 25 x {key, modifier, 4 x {when, action}}, 0x744
//                                    bytes per list, 0x7FFFFFFF = end. A key without a modifier is not seen
//                                    while Shift, Ctrl or Alt is held, so not during a sprint with one of them
//     c+0x20                         PlayerInput, sent to the host: +8 and +0xC = direction, +0x20 = buttons
//
// The host, and the prediction of the client, both walk "length of the direction" x speed. The game
// never sends a length above 1. A longer one is a sprint, and the host does not need this mod.
//
// Then, for each local player:
//
//   Targets(client)                client+0x1470 = the player
//     c+0x88, +0x8C, +0x90         is there a target, which one, 2 = locked. Not locked: the nearest enemy to
//                                  the middle of the view, the one with the arrow
//     c+0x2C3                      asked by the lock key: c+0x2CC = the enemy exactly under the cursor, or -1
//     c+0x2C5                      asked by the lock key: lock c+0x2CC
//
// With the mouse held by the game, both are asked at once. With a free cursor, the first when the button goes
// down and the second when it goes up.
#include "movement.h"

#include <windows.h>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <string>

#include "MinHook.h"
#include "hooks.h"
#include "logger.h"
#include "signature.h"

namespace movement {
namespace {

#define PARAMS(X) X(1), X(2), X(3), X(4), X(5), X(6), X(7), X(8), X(9), X(10), X(11), X(12), X(13), X(14), X(15), \
                  X(16), X(17), X(18), X(19), X(20), X(21), X(22), X(23), X(24), X(25), X(26), X(27), X(28), X(29), X(30)
#define DECLARE(n) uint64_t p##n
#define PASS(n) p##n

using ControllerFn = void (*)(PARAMS(DECLARE));
using FindFn       = char* (*)(void* list, uint16_t player);
using ReleaseFn    = void (*)(char* controller);
using TargetsFn    = void (*)(char* client);

ControllerFn g_controller = nullptr;  // originals
ReleaseFn    g_release = nullptr;
TargetsFn    g_targets = nullptr;
FindFn       g_find = nullptr;        // only called
uint8_t*     g_lock = nullptr;        // the byte that decides between jump and dodge

constexpr uint8_t kLockGame = 0x75, kLockJump = 0xEB;  // jne: "if not locked", jmp: "as if not locked"
constexpr size_t kDodge = 0x289 + 3;
constexpr size_t kDirection = 0x20 + 8;
constexpr size_t kPlayer = 8;                           // uint16
constexpr size_t kToggleLock = 0x289 + 17, kBeginLock = 0x289 + 18;  // the lock key, mouse held or free cursor
constexpr size_t kHasTarget = 0x88, kTarget = 0x8C, kTargetMode = 0x90;
constexpr size_t kAskPick = 0x2C3, kAskLock = 0x2C5, kAskUnlock = 0x2CA, kPicked = 0x2CC;
constexpr size_t kClientPlayer = 0x1470;
constexpr uint16_t kNobody = 0xFFFF;
constexpr int kLocked = 2;
constexpr DWORD kDodgePress = 60;  // ms: a very short press lasts at least this long, so the simulation sees it

std::mutex g_mutex;
settings::Settings g_settings;     // under g_mutex

// Only used by the thread of the game that reads the keys.
bool  g_released = false;
bool  g_dodgeHeld = false;
DWORD g_dodgeStart = 0;
bool  g_dodging = false;

// Players who have just pressed the lock key, until the game looks for their target.
struct Lock { char* controller; uint16_t player; };
std::mutex g_locksMutex;
Lock g_locks[4] = {};  // under g_locksMutex

template <class T> T Get(const char* at) { T v; memcpy(&v, at, sizeof(v)); return v; }
template <class T> void Set(char* at, T v) { memcpy(at, &v, sizeof(v)); }

void RememberLock(char* controller, bool pressed) {
    const uint16_t player = Get<uint16_t>(controller + kPlayer);
    std::lock_guard<std::mutex> lock(g_locksMutex);
    for (Lock& l : g_locks)
        if (l.controller && l.player == player) l.controller = nullptr;
    if (!pressed) return;
    for (Lock& l : g_locks)
        if (!l.controller) { l = {controller, player}; return; }
}
char* TakeLock(uint16_t player) {
    std::lock_guard<std::mutex> lock(g_locksMutex);
    for (Lock& l : g_locks)
        if (l.controller && l.player == player) {
            char* c = l.controller;
            l.controller = nullptr;
            return c;
        }
    return nullptr;
}

void OnTargets(char* client) {
    hooks::Passing passing;
    char* c = TakeLock(Get<uint16_t>(client + kClientPlayer));
    g_targets(client);
    // Nothing exactly under the cursor: take the enemy with the arrow. The game locks it as usual.
    if (!c || !c[kHasTarget] || Get<int>(c + kTargetMode) == kLocked || Get<uint16_t>(c + kPicked) != kNobody) return;
    const uint16_t marked = Get<uint16_t>(c + kTarget);
    if (marked == kNobody) return;
    if (c[kAskLock]) {
        Set<int>(c + kTargetMode, kLocked);
        c[kAskUnlock] = 0;
    } else {
        Set<uint16_t>(c + kPicked, marked);  // locked when the button goes up
    }
}

bool GameInFront() {
    DWORD process = 0;
    GetWindowThreadProcessId(GetForegroundWindow(), &process);
    return process == GetCurrentProcessId();
}

// The dodge keys chosen in the settings of the game, except those that also sprint.
struct GameKeys {
    const pk::KeyName* key[8] = {};
    int seen[8][2] = {};  // every dodge binding, as the game writes it: {key, modifier}. Only for the log
};
GameKeys GameDodge(const char* lists, const settings::Settings& s) {
    struct Binding { int key, modifier; struct { int when, action; } use[4]; };
    static_assert(sizeof(Binding) == 0x28);
    constexpr int kEnd = 0x7FFFFFFF, kDodgeAction = 3;
    GameKeys keys;
    size_t n = 0, seen = 0;
    for (int list = 0; list < 3; ++list)
        for (int i = 0; i < 25; ++i) {
            Binding b;
            memcpy(&b, lists + list * 0x744 + i * sizeof(b), sizeof(b));
            if (b.key == kEnd) break;
            bool dodge = false;
            for (const auto& u : b.use) {
                if (!u.when) break;
                dodge = dodge || u.action == kDodgeAction;
            }
            if (dodge && seen < 8) { keys.seen[seen][0] = b.key; keys.seen[seen++][1] = b.modifier; }
            const int modifier = b.modifier & 0xFF;
            if (!dodge || (modifier != 0x7F && (modifier & 0x3F))) continue;  // with Ctrl...: only for the game
            const pk::KeyName* k = pk::FindKey(b.key);  // not found: gamepad
            if (k && k != s.sprint.key[0] && k != s.sprint.key[1] && n < 8) keys.key[n++] = k;
        }
    return keys;
}
bool IsDown(const GameKeys& keys) {
    for (const pk::KeyName* k : keys.key)
        if (k && pk::IsDown(pk::Keys{{k, nullptr}})) return true;
    return false;
}

void LogKeys(const GameKeys& keys) {
    static GameKeys last;
    static bool first = true;
    if (!first && memcmp(&last, &keys, sizeof(keys)) == 0) return;
    first = false;
    last = keys;
    std::string names;
    for (const pk::KeyName* k : keys.key)
        if (k) names += std::string(names.empty() ? "" : ", ") + k->name;
    std::string seen;
    char text[32];
    for (const auto& b : keys.seen)
        if (b[0]) { snprintf(text, sizeof(text), " %X/%X", b[0], b[1]); seen += text; }
    LOG_INFO("Dodge keys of the game, usable while sprinting: %s (key/modifier:%s).", names.empty() ? "none" : names.c_str(), seen.empty() ? " none" : seen.c_str());
}

// The dodge keys, without those that also sprint: such a key only sprints.
pk::Keys OnlyDodge(const settings::Settings& s) {
    pk::Keys keys = s.dodge;
    for (auto& k : keys.key)
        if (k == s.sprint.key[0] || k == s.sprint.key[1]) k = nullptr;
    return keys;
}

void OnRelease(char* controller) {
    hooks::Passing passing;
    g_released = true;
    g_release(controller);
}

void OnController(PARAMS(DECLARE)) {
    hooks::Passing passing;
    settings::Settings s;
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        s = g_settings;
    }
    uint64_t list[6];
    memcpy(list, (const void*)p1, sizeof(list));
    char* c = s.enabled ? g_find(list, (uint16_t)p11) : nullptr;
    if (!c) return g_controller(PARAMS(PASS));

    const bool front = GameInFront();
    const bool sprint = front && pk::IsDown(s.sprint);
    // While sprinting, the dodge keys of the game are read here too, until they are released.
    bool dodge = front && pk::IsDown(OnlyDodge(s));
    const GameKeys gameKeys = GameDodge((const char*)p19, s);
    LogKeys(gameKeys);
    if (front && (sprint || g_dodgeHeld)) dodge = dodge || IsDown(gameKeys);
    if (dodge && !g_dodgeHeld) { g_dodgeStart = GetTickCount(); g_dodging = true; }
    g_dodgeHeld = dodge;
    // Held: stays pressed, and the game dodges again and again, as with its own key.
    if (!dodge && GetTickCount() - g_dodgeStart > kDodgePress) g_dodging = false;

    // The game's own dodge key may be the sprint key (Shift): then it only sprints. The other dodge
    // keys still dodge: the game only takes the angle of the direction for a dodge, so a sprint does not make it longer.
    if (sprint) c[kDodge] = 0;
    // Same as a press on the game's own key: the game still decides if a dodge is possible.
    const bool ours = g_dodging;
    const char gameKey = c[kDodge];
    if (ours) c[kDodge] = 1;

    const bool lockKey = s.lockMarked && (c[kToggleLock] || c[kBeginLock]);  // the game clears them
    g_released = false;
    g_controller(PARAMS(PASS));
    RememberLock(c, lockKey && c[kAskPick]);
    if (ours) {
        // Cleared by the game: dodge refused, or a menu or the chat is open. Wait for a new press.
        if (c[kDodge]) c[kDodge] = gameKey;
        else g_dodging = false;
    }
    if (g_released) { g_dodging = false; return; }
    if (sprint) {
        float direction[2];
        memcpy(direction, c + kDirection, sizeof(direction));
        direction[0] *= s.speed;
        direction[1] *= s.speed;
        memcpy(c + kDirection, direction, sizeof(direction));
    }
}

// One byte, so the game never sees half of a change.
void SetLock(uint8_t value) {
    if (!g_lock || *g_lock == value) return;
    DWORD old;
    if (!VirtualProtect(g_lock, 1, PAGE_EXECUTE_READWRITE, &old)) {
        LOG_ERROR("Cannot change the jump key while locked (error %lu).", GetLastError());
        return;
    }
    *(volatile uint8_t*)g_lock = value;
    VirtualProtect(g_lock, 1, old, &old);
    FlushInstructionCache(GetCurrentProcess(), g_lock, 1);
}

template <class F> bool Follow(const uint8_t* call, F& function, const char* name) {
    if (*call != 0xE8) {
        LOG_ERROR("\"%s\" is not where it should be (different game version?).", name);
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
    if (st != MH_OK) LOG_ERROR("Cannot hook \"%s\": %s.", name, MH_StatusToString(st));
    return st == MH_OK;
}

// The rest of the mod works without it.
void InstallTargets() {
    uint8_t* start = FindSignature("find targets",
        "40 55 56 41 56 48 8D AC 24 00 F5 FF FF B8 00 0C 00 00 E8 ?? ?? ?? ?? 48 2B E0 48 8B 05 ?? ?? ?? ?? "
        "48 33 C4 48 89 85 40 0A 00 00 44 0F B7 89 70 14 00 00");
    if (!start) return;
    static const uint8_t kAsked[] = {0x80, 0xBF, 0xC3, 0x02, 0x00, 0x00, 0x01};  // is c+0x2C3 1?
    if (memcmp(start + 0x10E2, kAsked, sizeof(kAsked)) != 0) {
        LOG_ERROR("Search for targets not recognized (different game version?): only aimed enemies can be locked.");
        return;
    }
    Hook((TargetsFn)start, &OnTargets, g_targets, "find targets");
}

}  // namespace

bool Install() {
    // Inside Controller(): "is jump and dodge pressed? is the player locked on an enemy?"
    uint8_t* test = FindSignature("jump or dodge",
        "80 BF 8D 02 00 00 00 44 0F 28 9C 24 ?? ?? ?? ?? 0F 28 B4 24 ?? ?? ?? ?? 74 2E "
        "80 BF 88 00 00 00 01 ?? 0D 44 39 BF 90 00 00 00 75 04 B0 01 EB 02 32 C0");
    if (!test) return false;
    uint8_t* start = test - 0x16B9;
    static const uint8_t kStart[] = {0x40, 0x55, 0x53, 0x56, 0x57, 0x41, 0x54, 0x41, 0x55, 0x41, 0x56, 0x48, 0x8D, 0x6C, 0x24, 0x90};
    if (memcmp(start, kStart, sizeof(kStart)) != 0 || test[0x21] != kLockGame) {
        LOG_ERROR("Start of the player's controls not recognized (different game version?).");
        return false;
    }
    ReleaseFn release;
    if (!Follow(start + 0xBD, g_find, "find player") || !Follow(start + 0x1A0, release, "release keys")) return false;
    const MH_STATUS st = MH_Initialize();
    if (st != MH_OK && st != MH_ERROR_ALREADY_INITIALIZED) {
        LOG_ERROR("MinHook: %s.", MH_StatusToString(st));
        return false;
    }
    if (!Hook(release, &OnRelease, g_release, "release keys") || !Hook((ControllerFn)start, &OnController, g_controller, "controls")) return false;
    g_lock = test + 0x21;
    InstallTargets();
    return true;
}

void Adjust(const settings::Settings& now) {
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        g_settings = now;
    }
    SetLock(now.enabled && now.jumpWhenLocked ? kLockJump : kLockGame);
}

void Remove() {
    SetLock(kLockGame);
    hooks::Remove();
}

}  // namespace movement
