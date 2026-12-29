// Keys and mouse buttons that the player can choose with pk::Binding (see PKSettings.h).
//
// The loader writes their names to the file of the mod: "R", or "R,MouseButton4" with a second key,
// or "None". Names are the ones of the game: the place of the key on a US keyboard, whatever the
// layout. So "Q" is the key to the right of Tab, which shows A on a French keyboard.
#pragma once
#include <windows.h>
#include <string>
#include <vector>

namespace pk {

struct KeyName {
    int gameId;            // number used by the game
    const char* name;
    unsigned char vk;      // Windows key code, or 0:
    unsigned char scan;    // place of the key, for those that change with the layout
};

// Not here: Backspace (removes a key) and Escape (cancels), as in the game's own screen.
inline constexpr KeyName kKeys[] = {
    {0x33, "MouseLeft", VK_LBUTTON, 0}, {0x34, "MouseMiddle", VK_MBUTTON, 0}, {0x35, "MouseRight", VK_RBUTTON, 0},
    {0x36, "MouseButton4", VK_XBUTTON1, 0}, {0x37, "MouseButton5", VK_XBUTTON2, 0},
    {0x3A, "CapsLock", VK_CAPITAL, 0}, {0x3E, "LeftShift", VK_LSHIFT, 0}, {0x3F, "LeftCtrl", VK_LCONTROL, 0},
    {0x40, "LeftAlt", VK_LMENU, 0}, {0x42, "RightShift", VK_RSHIFT, 0}, {0x43, "RightCtrl", VK_RCONTROL, 0},
    {0x44, "RightAlt", VK_RMENU, 0}, {0x4B, "Tab", VK_TAB, 0}, {0x4C, "Enter", VK_RETURN, 0}, {0x4F, "Space", VK_SPACE, 0},
    {0x50, "PageUp", VK_PRIOR, 0}, {0x51, "PageDown", VK_NEXT, 0}, {0x52, "End", VK_END, 0}, {0x53, "Home", VK_HOME, 0},
    {0x54, "ArrowLeft", VK_LEFT, 0}, {0x55, "ArrowUp", VK_UP, 0}, {0x56, "ArrowRight", VK_RIGHT, 0}, {0x57, "ArrowDown", VK_DOWN, 0},
    {0x5E, "Insert", VK_INSERT, 0}, {0x5F, "Delete", VK_DELETE, 0},
    {0x61, "1", 0, 0x02}, {0x62, "2", 0, 0x03}, {0x63, "3", 0, 0x04}, {0x64, "4", 0, 0x05}, {0x65, "5", 0, 0x06},
    {0x66, "6", 0, 0x07}, {0x67, "7", 0, 0x08}, {0x68, "8", 0, 0x09}, {0x69, "9", 0, 0x0A}, {0x60, "0", 0, 0x0B},
    {0x6A, "A", 0, 0x1E}, {0x6B, "B", 0, 0x30}, {0x6C, "C", 0, 0x2E}, {0x6D, "D", 0, 0x20}, {0x6E, "E", 0, 0x12},
    {0x6F, "F", 0, 0x21}, {0x70, "G", 0, 0x22}, {0x71, "H", 0, 0x23}, {0x72, "I", 0, 0x17}, {0x73, "J", 0, 0x24},
    {0x74, "K", 0, 0x25}, {0x75, "L", 0, 0x26}, {0x76, "M", 0, 0x32}, {0x77, "N", 0, 0x31}, {0x78, "O", 0, 0x18},
    {0x79, "P", 0, 0x19}, {0x7A, "Q", 0, 0x10}, {0x7B, "R", 0, 0x13}, {0x7C, "S", 0, 0x1F}, {0x7D, "T", 0, 0x14},
    {0x7E, "U", 0, 0x16}, {0x7F, "V", 0, 0x2F}, {0x80, "W", 0, 0x11}, {0x81, "X", 0, 0x2D}, {0x82, "Y", 0, 0x15},
    {0x83, "Z", 0, 0x2C},
    {0x84, "Numpad0", VK_NUMPAD0, 0}, {0x85, "Numpad1", VK_NUMPAD1, 0}, {0x86, "Numpad2", VK_NUMPAD2, 0},
    {0x87, "Numpad3", VK_NUMPAD3, 0}, {0x88, "Numpad4", VK_NUMPAD4, 0}, {0x89, "Numpad5", VK_NUMPAD5, 0},
    {0x8A, "Numpad6", VK_NUMPAD6, 0}, {0x8B, "Numpad7", VK_NUMPAD7, 0}, {0x8C, "Numpad8", VK_NUMPAD8, 0},
    {0x8D, "Numpad9", VK_NUMPAD9, 0}, {0x5C, "NumpadDecimal", VK_DECIMAL, 0}, {0x8E, "NumpadMultiply", VK_MULTIPLY, 0},
    {0x59, "NumpadMinus", VK_SUBTRACT, 0}, {0x5A, "NumpadPlus", VK_ADD, 0},
    {0x92, "F1", VK_F1, 0}, {0x93, "F2", VK_F2, 0}, {0x94, "F3", VK_F3, 0}, {0x95, "F4", VK_F4, 0}, {0x96, "F5", VK_F5, 0},
    {0x97, "F6", VK_F6, 0}, {0x98, "F7", VK_F7, 0}, {0x99, "F8", VK_F8, 0}, {0x9A, "F9", VK_F9, 0}, {0x9B, "F10", VK_F10, 0},
    {0x9C, "F11", VK_F11, 0}, {0x9D, "F12", VK_F12, 0},
    {0xAC, "Minus", 0, 0x0C}, {0xAD, "Equals", 0, 0x0D}, {0xAE, "OpenBracket", 0, 0x1A}, {0xAF, "CloseBracket", 0, 0x1B},
    {0xB0, "Semicolon", 0, 0x27}, {0xB1, "Quote", 0, 0x28}, {0xB2, "Backtick", 0, 0x29}, {0xB3, "Backslash", 0, 0x2B},
    {0xB4, "Comma", 0, 0x33}, {0xB5, "Period", 0, 0x34}, {0xB6, "Slash", 0, 0x35},
};

inline const KeyName* FindKey(int gameId) {
    for (const KeyName& k : kKeys) if (k.gameId == gameId) return &k;
    return nullptr;
}
inline const KeyName* FindKey(const std::string& name) {
    for (const KeyName& k : kKeys) if (_stricmp(k.name, name.c_str()) == 0) return &k;
    return nullptr;
}

// "R,MouseButton4": the first and the second key. nullptr where there is none.
struct Keys { const KeyName* key[2] = {}; };

inline Keys ReadKeys(const std::string& text) {
    Keys r;
    const size_t comma = text.find(',');
    const std::string part[2] = {text.substr(0, comma), comma == std::string::npos ? "" : text.substr(comma + 1)};
    for (int i = 0; i < 2; ++i) {
        const size_t a = part[i].find_first_not_of(" \t"), b = part[i].find_last_not_of(" \t");
        if (a != std::string::npos) r.key[i] = FindKey(part[i].substr(a, b - a + 1));
    }
    return r;
}
inline std::string WriteKeys(const Keys& k) {
    std::string s = k.key[0] ? k.key[0]->name : "None";
    if (k.key[1]) s += std::string(",") + k.key[1]->name;
    return s;
}

// Is one of the two keys held down? Does not look at which window is in front.
inline bool IsDown(const Keys& keys) {
    for (const KeyName* k : keys.key) {
        const UINT vk = !k ? 0 : k->vk ? k->vk : MapVirtualKeyW(k->scan, MAPVK_VSC_TO_VK);
        if (vk && (GetAsyncKeyState((int)vk) & 0x8000)) return true;
    }
    return false;
}

}  // namespace pk
