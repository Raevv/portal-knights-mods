// Checks Better Movement without the game: made-up controls, with calls and tests at the same
// places as in the real ones. Keys are simulated inside this program only.
#include <windows.h>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <set>
#include <sstream>
#include <string>

#include "../../../shared/sdk/PKKeys.h"

#pragma section(".fake", read, execute)
__declspec(allocate(".fake")) extern const uint8_t g_code[0x4000] = {1};

int g_failures = 0;
void Check(bool ok, const char* what) {
    printf("%s %s\n", ok ? "OK   " : "FAIL ", what);
    if (!ok) ++g_failures;
}

// --- Fake keyboard -----------------------------------------------------------------

std::set<int> g_down;
bool g_front = true;
SHORT WINAPI FakeKeyState(int vk) { return g_down.count(vk) ? (SHORT)0x8000 : 0; }
HWND WINAPI FakeForeground() { return g_front ? (HWND)1 : (HWND)2; }
DWORD WINAPI FakeWindowProcess(HWND w, DWORD* process) {
    *process = w == (HWND)1 ? GetCurrentProcessId() : 4;
    return 1;
}
void Jump(uint8_t* at, const void* to) {
    const uint8_t jmp[] = {0xFF, 0x25, 0, 0, 0, 0};
    DWORD old;
    VirtualProtect(at, 14, PAGE_EXECUTE_READWRITE, &old);
    memcpy(at, jmp, 6);
    memcpy(at + 6, &to, 8);
}
void Replace(const char* name, const void* with) {
    HMODULE user32 = GetModuleHandleW(L"user32.dll");
    Jump((uint8_t*)GetProcAddress(user32, name), with);
}

// --- Fake game ---------------------------------------------------------------------

uint8_t* g_start;
int g_bindings[3][0x744 / 4];  // the keys of the game
void GameDodgeKeys(int key, int modifier = 0) {
    for (auto& list : g_bindings) list[0] = list[10] = list[20] = 0x7FFFFFFF;
    const int jump[10] = {0x4F, 0, 1, 4}, dodge[10] = {key, modifier, 1, 3};
    memcpy(g_bindings[0], jump, sizeof(jump));
    memcpy(g_bindings[0] + 10, dodge, sizeof(dodge));
}
struct Controller { alignas(8) char bytes[0xD00]; } g_me, g_other;
char& Pressed(int action) { return g_me.bytes[0x289 + action]; }
enum { kJump = 2, kDodge = 3, kJumpAndDodge = 4 };
uint64_t g_list[6] = {11, 12, 13, 14, 15, 16};
bool g_locked, g_menuOpen, g_canDodge = true;
float g_x, g_y;                 // direction asked by the player
int g_buttons;                  // result: 4 jump, 2 dodge
float g_sentX, g_sentY;
bool g_parametersOk;

char* FakeFind(void* list, uint16_t player) {
    if (memcmp(list, g_list, sizeof(g_list)) != 0) return nullptr;
    memset(list, 0, sizeof(g_list));  // the game may change its copy
    return player == 7 ? g_me.bytes : player == 8 ? g_other.bytes : nullptr;
}
void FakeRelease(char* c) { memset(c + 0x289, 0, 0x2E); }

// The lock key and the targets, as in the game.
template <class T> T& Field(int at) { return *(T*)(g_me.bytes + at); }
enum { kToggle = 0x29A, kBegin = 0x29B, kFinish = 0x29C, kAttack = 0x289 };
bool g_mouseHeld = true;                 // false: free cursor
int g_marked = -1, g_aimed = -1;         // enemy with the arrow, enemy exactly under the cursor
alignas(8) char g_client[0x1500];
bool Locked() { return Field<char>(0x88) && Field<int>(0x90) == 2; }
int LockedOn() { return Locked() ? Field<uint16_t>(0x8C) : -1; }

void FakeLockKeys(char* c) {
    memset(c + 0x2C2, 0, 9);
    const bool attack = c[kAttack] && !Locked();  // an attack locks too, but only an aimed enemy
    if (!g_mouseHeld) {
        c[0x2C3] = c[kBegin] || attack;
        c[0x2C5] = c[kFinish] || attack;
        c[0x2C6] = !attack;
    } else if (!Locked()) c[0x2C3] = c[0x2C5] = c[kToggle] || attack;
    else c[0x2CA] = c[kToggle];
    c[kToggle] = c[kBegin] = c[kFinish] = c[kAttack] = 0;
}
void FakeTargets(char* client) {
    if (*(uint16_t*)(client + 0x1470) != 7) return;
    char* c = g_me.bytes;
    if (!Locked()) {
        c[0x88] = g_marked >= 0;
        Field<uint16_t>(0x8C) = (uint16_t)g_marked;
        Field<int>(0x90) = g_marked >= 0 ? 1 : 0;
    }
    uint16_t& picked = Field<uint16_t>(0x2CC);
    if (c[0x2C3]) picked = (uint16_t)g_aimed;
    if (c[0x2C5] && picked != 0xFFFF) {
        const bool same = c[0x2C6] && *(int*)(client + 0x1474) == 2 && picked == *(uint16_t*)(client + 0x1472);
        if (!same) c[0x2CA] = 0;
        c[0x88] = !same;
        Field<uint16_t>(0x8C) = same ? 0xFFFF : picked;
        Field<int>(0x90) = same ? 0 : 2;
        picked = 0xFFFF;
    }
    *(uint16_t*)(client + 0x1472) = c[0x88] ? Field<uint16_t>(0x8C) : 0xFFFF;
    *(int*)(client + 0x1474) = c[0x88] ? Field<int>(0x90) : 0;
    if (c[0x2CA] && Locked()) { c[0x88] = 0; Field<uint16_t>(0x8C) = 0xFFFF; Field<int>(0x90) = 0; }
}

#define P(n) uint64_t p##n
void FakeController(P(1), P(2), P(3), P(4), P(5), P(6), P(7), P(8), P(9), P(10), P(11), P(12), P(13), P(14), P(15), P(16),
                    P(17), P(18), P(19), P(20), P(21), P(22), P(23), P(24), P(25), P(26), P(27), P(28), P(29), P(30)) {
    g_parametersOk = p2 == 2 && p3 == 3 && p4 == 4 && p5 == 5 && p10 == 10 && p12 == 12 && p29 == 29 && p30 == 0x3FC000001234;
    uint64_t list[6];
    memcpy(list, (void*)p1, sizeof(list));
    auto find = (char* (*)(void*, uint16_t))(g_start + 0x3000);
    auto release = (void (*)(char*))(g_start + 0x3040);
    char* c = find(list, (uint16_t)p11);
    if (!c) return;
    if (g_menuOpen) release(c);
    const bool locked = g_locked && g_start[0x16B9 + 0x21] == 0x75;
    if (c[0x289 + kJumpAndDodge]) c[0x289 + (locked ? kDodge : kJump)] = 1;
    if (!g_canDodge) c[0x289 + kDodge] = 0;
    if (c == g_me.bytes) FakeLockKeys(c);
    g_buttons = (c[0x289 + kJump] ? 4 : 0) | (c[0x289 + kDodge] ? 2 : 0);
    const float direction[2] = {g_menuOpen ? 0 : g_x, g_menuOpen ? 0 : g_y};
    memcpy(c + 0x28, direction, 8);
    c[0x289 + kJump] = c[0x289 + kJumpAndDodge] = 0;  // presses only last one frame
}

void Call(uint8_t* at, const uint8_t* to) {
    const int32_t d = (int32_t)(to - (at + 5));
    *at = 0xE8;
    memcpy(at + 1, &d, 4);
}
void Build() {
    g_start = const_cast<uint8_t*>(g_code) + 0x100;
    DWORD old;
    VirtualProtect(g_start - 0x100, sizeof(g_code), PAGE_EXECUTE_READWRITE, &old);
    memset(g_start - 0x100, 0xCC, sizeof(g_code));
    // The game's first instructions, then the opposite, then the real work.
    const uint8_t start[] = {0x40, 0x55, 0x53, 0x56, 0x57, 0x41, 0x54, 0x41, 0x55, 0x41, 0x56, 0x48, 0x8D, 0x6C, 0x24, 0x90,
                             0x41, 0x5E, 0x41, 0x5D, 0x41, 0x5C, 0x5F, 0x5E, 0x5B, 0x5D};
    memcpy(g_start, start, sizeof(start));
    Jump(g_start + sizeof(start), (void*)&FakeController);
    Call(g_start + 0xBD, g_start + 0x3000);
    Call(g_start + 0x1A0, g_start + 0x3040);
    Jump(g_start + 0x3000, (void*)&FakeFind);
    Jump(g_start + 0x3040, (void*)&FakeRelease);
    const uint8_t test[] = {0x80, 0xBF, 0x8D, 0x02, 0, 0, 0, 0x44, 0x0F, 0x28, 0x9C, 0x24, 0x20, 1, 0, 0, 0x0F, 0x28, 0xB4, 0x24, 0x60, 1, 0, 0,
                            0x74, 0x2E, 0x80, 0xBF, 0x88, 0, 0, 0, 1, 0x75, 0x0D, 0x44, 0x39, 0xBF, 0x90, 0, 0, 0, 0x75, 0x04, 0xB0, 0x01, 0xEB, 0x02, 0x32, 0xC0};
    memcpy(g_start + 0x16B9, test, sizeof(test));
    // Search for targets: the first instructions of the game, then a stub that undoes them.
    const uint8_t targets[] = {0x40, 0x55, 0x56, 0x41, 0x56, 0x48, 0x8D, 0xAC, 0x24, 0x00, 0xF5, 0xFF, 0xFF, 0xB8, 0x00, 0x0C, 0, 0, 0xE8, 0, 0, 0, 0,
                               0x48, 0x2B, 0xE0, 0x48, 0x8B, 0x05, 0, 0, 0, 0, 0x48, 0x33, 0xC4, 0x48, 0x89, 0x85, 0x40, 0x0A, 0, 0,
                               0x44, 0x0F, 0xB7, 0x89, 0x70, 0x14, 0, 0};
    const uint8_t asked[] = {0x80, 0xBF, 0xC3, 0x02, 0, 0, 0x01};
    const uint8_t undo[] = {0x48, 0x83, 0xC4, 0x08, 0x41, 0x5E, 0x5E, 0x5D};
    memcpy(g_start + 0x2000, targets, sizeof(targets));
    Call(g_start + 0x2000 + 18, g_start + 0x3200);
    memcpy(g_start + 0x2000 + 0x10E2, asked, sizeof(asked));
    memcpy(g_start + 0x3200, undo, sizeof(undo));
    Jump(g_start + 0x3200 + sizeof(undo), (void*)&FakeTargets);
    *(uint16_t*)(g_me.bytes + 8) = 7;
    *(uint16_t*)(g_other.bytes + 8) = 8;
    *(uint16_t*)(g_client + 0x1470) = 7;
    Field<uint16_t>(0x2CC) = 0xFFFF;
    FlushInstructionCache(GetCurrentProcess(), g_start, sizeof(g_code) - 0x100);
}

// --- Helpers -------------------------------------------------------------------------

void Frame(uint16_t player = 7) {
    ((void (*)(P(1), P(2), P(3), P(4), P(5), P(6), P(7), P(8), P(9), P(10), P(11), P(12), P(13), P(14), P(15), P(16), P(17), P(18), P(19),
               P(20), P(21), P(22), P(23), P(24), P(25), P(26), P(27), P(28), P(29), P(30)))g_start)(
        (uint64_t)g_list, 2, 3, 4, 5, 6, 7, 8, 9, 10, 0xABCD00000000 | player, 12, 13, 14, 15, 16, 17, 18, (uint64_t)g_bindings, 20, 21, 22, 23, 24, 25, 26, 27, 28,
        29, 0x3FC000001234);
    float sent[2];
    memcpy(sent, g_me.bytes + 0x28, 8);
    g_sentX = sent[0];
    g_sentY = sent[1];
}
// One image of the game, with a lock key or not. Returns the locked enemy, or -1.
int LockFrame(int key = 0) {
    if (key) g_me.bytes[key] = 1;
    Frame();
    ((void (*)(char*))(g_start + 0x2000))(g_client);
    return LockedOn();
}
void Unlock() { g_me.bytes[0x88] = 0; Field<uint16_t>(0x8C) = 0xFFFF; Field<int>(0x90) = 0; LockFrame(); }
bool Near(float a, float b) { return std::fabs(a - b) < 1e-4f; }
int PressSpace() { Pressed(kJumpAndDodge) = 1; Frame(); return g_buttons; }
void Settings(const std::string& text) {
    Sleep(20);
    std::ofstream("mods\\config\\better_movement.ini", std::ios::binary) << "[Movement]\r\n" << text;
    Sleep(900);
}
std::string Read(const char* path) {
    std::ifstream f(path, std::ios::binary);
    std::stringstream s;
    s << f.rdbuf();
    return s.str();
}

int main() {
    setvbuf(stdout, nullptr, _IONBF, 0);
    for (const char* d : {"mods", "mods\\config", "mods\\logs"}) CreateDirectoryA(d, nullptr);

    // Names: no double, and every key exists in Windows.
    std::set<int> ids;
    std::set<std::string> names;
    bool good = true;
    for (const pk::KeyName& k : pk::kKeys)
        good = good && ids.insert(k.gameId).second && names.insert(k.name).second && (k.vk || MapVirtualKeyW(k.scan, MAPVK_VSC_TO_VK));
    Check(good, "every key has its own name and number, and exists on this keyboard");
    Check(pk::WriteKeys(pk::ReadKeys(" r , mousebutton4 ")) == "R,MouseButton4" && pk::WriteKeys(pk::ReadKeys("None")) == "None" &&
          pk::WriteKeys(pk::ReadKeys("None,X")) == "None,X" && pk::WriteKeys(pk::ReadKeys("??")) == "None", "keys read and written");

    LoadLibraryW(L"user32.dll");
    Replace("GetAsyncKeyState", (void*)&FakeKeyState);
    Replace("GetForegroundWindow", (void*)&FakeForeground);
    Replace("GetWindowThreadProcessId", (void*)&FakeWindowProcess);
    Build();
    HMODULE dll = LoadLibraryA("Better_Movement.dll");
    if (!dll || !((bool (*)())GetProcAddress(dll, "PK_ModInit"))()) { printf("FAIL  the mod does not start\n"); return 1; }
    Check(Read("mods\\config\\better_movement.ini") == Read("config\\better_movement.ini"), "the settings file is the one of the repository");
    const int r = (int)MapVirtualKeyW(0x13, MAPVK_VSC_TO_VK);

    GameDodgeKeys(0x3E);  // Left Shift, as in the game
    g_x = 0.6f; g_y = 0.8f;
    Frame();
    Check(g_parametersOk && Near(g_sentX, 0.6f) && Near(g_sentY, 0.8f) && g_buttons == 0, "no key: nothing changes, the 30 parameters are passed on");
    g_down = {r};
    Frame();
    Check(Near(g_sentX, 0.9f) && Near(g_sentY, 1.2f), "sprint: 150 % in the same direction");
    g_x = g_y = 0;
    Frame();
    Check(g_sentX == 0 && g_sentY == 0, "sprint without moving: stays still");
    g_x = 1;
    g_front = false;
    Frame();
    Check(Near(g_sentX, 1), "another window in front: no sprint");
    g_front = true;
    g_menuOpen = true;
    Frame();
    Check(g_sentX == 0, "menu open: no sprint");
    g_menuOpen = false;
    g_down.clear();
    Frame();
    Check(Near(g_sentX, 1), "key released: normal speed");

    // Default settings: no dodge key in the mod, the one of the game does everything.
    g_locked = true;
    g_down = {r, VK_LSHIFT};
    Frame();
    Check(g_buttons == 2 && Near(g_sentX, 1.5f), "default settings, sprinting: the game's dodge key dodges");
    Check(PressSpace() == 6, "default settings, locked: Space jumps, even with the dodge key held");
    g_down.clear();
    Sleep(90);
    Frame();
    g_down = {VK_LSHIFT};
    Frame();
    Check(g_buttons == 0, "default settings, not sprinting: the game alone reads its key");
    g_down.clear();
    Frame();
    Settings("DodgeKey=LeftShift\r\n");

    g_locked = false;
    Check(PressSpace() == 4, "not locked: Space jumps");
    g_locked = true;
    Check(PressSpace() == 4, "locked: Space jumps");
    Frame();
    Check(g_buttons == 0, "one press, one jump");

    g_down = {VK_LSHIFT};
    Frame();
    Check(g_buttons == 2, "locked: Shift dodges");
    Sleep(90);
    Frame();
    Check(g_buttons == 2, "Shift held: keeps dodging");
    Pressed(kDodge) = 1;  // the game sees the same key
    Frame();
    Frame();
    Check(g_buttons == 2 && Pressed(kDodge), "Shift held: the game's own key is not forgotten");
    Pressed(kDodge) = 0;
    g_down.clear();
    Frame();
    Check(g_buttons == 0 && !Pressed(kDodge), "Shift released: no more dodge");
    g_down = {VK_LSHIFT};
    Frame();
    g_down.clear();
    Frame();
    Check(g_buttons == 2, "very short press: lasts long enough to be seen");
    Sleep(90);
    Frame();
    Check(g_buttons == 0, "very short press: then stops");
    g_down = {VK_LSHIFT};
    g_menuOpen = true;
    Frame();
    g_menuOpen = false;
    Frame();
    Check(g_buttons == 0, "Shift in a menu or the chat: no dodge, not even after");
    g_down.clear();
    Frame();
    g_down = {VK_LSHIFT};
    g_canDodge = false;
    Frame();
    Check(g_buttons == 0, "the game still decides if a dodge is possible");
    g_canDodge = true;
    Frame();
    Check(g_buttons == 0, "dodge refused: not asked again until a new press");
    g_down.clear();
    Sleep(90);
    Frame();
    Pressed(kDodge) = 1;  // the game's own dodge key
    Frame();
    Check(g_buttons == 2, "the game's own dodge key still works");
    Pressed(kDodge) = 0;

    g_down = {r};
    Frame();
    g_down = {r, VK_LSHIFT};
    Frame();
    Check(g_buttons == 2 && Near(g_sentX, 1.5f), "sprinting: Shift dodges, and the sprint goes on");
    Sleep(90);
    Frame();
    Check(g_buttons == 2, "sprinting, Shift held: keeps dodging");
    g_down = {r};
    Frame();
    Check(g_buttons == 0 && Near(g_sentX, 1.5f), "sprinting, Shift released: only sprints");
    g_down = {VK_LSHIFT};
    Frame();
    g_down = {r, VK_LSHIFT};
    Sleep(90);
    Frame();
    Check(g_buttons == 2 && Near(g_sentX, 1.5f), "dodging first, then sprinting: both work");
    g_down.clear();
    Frame();

    // Lock key, mouse held by the game.
    g_marked = 40;
    Check(LockFrame() == -1 && LockFrame() == -1, "arrow on an enemy: nothing is locked without the lock key");
    Check(LockFrame(kToggle) == 40 && LockFrame() == 40, "lock key: locks the enemy with the arrow, and keeps it");
    g_marked = 41;
    Check(LockFrame() == 40, "the arrow moves to another enemy: the lock stays");
    Check(LockFrame(kToggle) == -1 && LockFrame() == -1, "lock key again: unlocks");
    g_aimed = 42;
    Check(LockFrame(kToggle) == 42, "aiming exactly at another enemy: locks this one, as in the game");
    Unlock();
    g_aimed = -1;
    Check(LockFrame(kAttack) == -1, "attacking does not lock the enemy with the arrow");
    g_marked = -1;
    Check(LockFrame(kToggle) == -1, "no arrow, nothing aimed: nothing is locked");
    g_marked = 41;
    Check(LockFrame() == -1, "an arrow appears after the key: nothing is locked");
    g_menuOpen = true;
    Check(LockFrame(kToggle) == -1, "menu open: nothing is locked");
    g_menuOpen = false;
    Check(LockFrame() == -1, "menu closed: still nothing");
    // Free cursor.
    g_mouseHeld = false;
    Check(LockFrame(kBegin) == -1, "free cursor, button down: not yet locked");
    g_marked = 43;
    Check(LockFrame() == -1 && LockFrame(kFinish) == 41, "free cursor, button up: locks the enemy that had the arrow");
    g_aimed = 41;
    LockFrame(kBegin);
    Check(LockFrame(kFinish) == -1, "free cursor, click on the locked enemy: unlocks, as in the game");
    g_aimed = -1;
    LockFrame(kBegin);
    LockFrame(kFinish);
    LockFrame(kBegin);
    Check(LockFrame(kFinish) == 43, "free cursor, click beside the locked enemy: the lock stays, as in the game");
    Unlock();
    *(uint16_t*)(g_client + 0x1470) = 8;
    g_mouseHeld = true;
    Check(LockFrame(kToggle) == -1, "the targets of another player: nothing is locked");
    *(uint16_t*)(g_client + 0x1470) = 7;
    LockFrame();
    Unlock();
    Settings("LockMarkedEnemy=0\r\n");
    Check(LockFrame(kToggle) == -1, "setting off: only an aimed enemy is locked");
    g_aimed = 42;
    Check(LockFrame(kToggle) == 42, "setting off: the lock key still works");
    Unlock();
    g_aimed = g_marked = -1;
    LockFrame();

    Settings("SprintKey=LeftShift,MouseButton4\r\nDodgeKey=X\r\nSprintSpeed=200\r\n");
    g_down = {VK_LSHIFT};
    Pressed(kDodge) = 1;  // Shift is also the game's dodge key
    Frame();
    Check(g_buttons == 0 && Near(g_sentX, 2), "sprint on Shift: sprints at 200 %, does not dodge");
    g_down = {VK_LSHIFT, (int)MapVirtualKeyW(0x2D, MAPVK_VSC_TO_VK)};
    Frame();
    Check(g_buttons == 2 && Near(g_sentX, 2), "sprint on Shift: the other dodge key dodges while sprinting");
    g_down.clear();
    Sleep(90);
    Frame();
    g_down = {VK_XBUTTON1};
    Frame();
    Check(Near(g_sentX, 2), "second key: a mouse button");
    g_down = {(int)MapVirtualKeyW(0x2D, MAPVK_VSC_TO_VK)};
    Frame();
    Check(g_buttons == 2 && Near(g_sentX, 1), "another dodge key");
    g_down.clear();
    Sleep(90);
    Frame();

    // No dodge key in the mod: the one of the game.
    const int e = (int)MapVirtualKeyW(0x12, MAPVK_VSC_TO_VK);
    Settings("SprintKey=LeftShift\r\nDodgeKey=None\r\n");
    g_down = {VK_LSHIFT};
    Pressed(kDodge) = 1;
    Frame();
    Check(g_buttons == 0 && Near(g_sentX, 1.5f), "sprint on the game's dodge key: only sprints");
    GameDodgeKeys(0x6E);  // E
    g_down = {VK_LSHIFT, e};
    Frame();
    Check(g_buttons == 2 && Near(g_sentX, 1.5f), "sprinting: the game's own dodge key dodges");
    Sleep(90);
    Frame();
    Check(g_buttons == 2, "sprinting, game's dodge key held: keeps dodging");
    g_down = {e};
    Frame();
    Check(g_buttons == 2 && Near(g_sentX, 1), "sprint released, game's dodge key still held: keeps dodging");
    g_down.clear();
    Frame();
    Check(g_buttons == 0 && !Pressed(kDodge), "game's dodge key released: no more dodge");
    g_down = {e};
    Frame();
    Check(g_buttons == 0, "not sprinting: the game alone reads its key");
    g_down.clear();
    Frame();
    GameDodgeKeys(0x6E, 2);
    g_down = {VK_LSHIFT, e};
    Frame();
    Check(g_buttons == 0, "game's dodge key with Ctrl: not read without Ctrl");
    g_down.clear();
    Frame();
    Settings("SprintKey=MouseButton4\r\nDodgeKey=None\r\n");
    GameDodgeKeys(0x3E, 0x40);
    g_down = {VK_XBUTTON1, VK_LSHIFT};
    Pressed(kDodge) = 1;
    Frame();
    Check(g_buttons == 2 && Near(g_sentX, 1.5f), "sprint on a mouse button: Shift, the game's dodge key, dodges");
    g_down.clear();
    Pressed(kDodge) = 0;
    Sleep(90);
    Frame();
    GameDodgeKeys(0x3E);

    Settings("SprintKey=LeftShift\r\nDodgeKey=LeftShift\r\n");
    g_down = {VK_LSHIFT};
    Frame();
    Check(g_buttons == 0 && Near(g_sentX, 1.5f), "same key for both: only sprints");
    g_down.clear();
    Frame();

    Settings("JumpWhenLocked=0\r\n");
    Check(PressSpace() == 2, "setting off: Space dodges while locked, like in the normal game");
    Pressed(kDodge) = 0;
    g_locked = false;
    Check(PressSpace() == 4, "setting off: Space still jumps when not locked");
    g_locked = true;
    Settings("Enabled=0\r\n");
    g_down = {r, VK_LSHIFT};
    Check(PressSpace() == 2 && Near(g_sentX, 1), "mod disabled: normal game");
    Pressed(kDodge) = 0;
    Settings("SprintSpeed=9999\r\n");
    Frame();
    Check(Near(g_sentX, 3), "speed limited to 300 %");
    Settings("SprintSpeed=abc\r\n");
    Frame();
    Check(Near(g_sentX, 1.5f), "wrong speed in the file: the default one");
    Frame(8);
    Frame(9);
    Check(true, "other players and unknown players: no problem");

    ((void (*)())GetProcAddress(dll, "PK_ModShutdown"))();
    g_marked = 40;
    Check(LockFrame(kToggle) == -1, "mod stopped: only an aimed enemy is locked");
    Frame();
    Check(Near(g_sentX, 1) && PressSpace() == 2 && g_start[0x16B9 + 0x21] == 0x75, "mod stopped: the game is back as it was");
    return g_failures != 0;
}
