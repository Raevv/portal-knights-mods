#include "catalog.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "logger.h"

namespace catalog {
namespace {

constexpr DWORD kWriteEvery = 100;  // while a slider moves
constexpr int kReadEvery = 5;       // one time out of 5: look for changes made outside

std::mutex g_lock;
std::atomic<bool> g_anyLoaded{false};
std::wstring g_folder;
HANDLE g_stop = nullptr, g_thread = nullptr;

using W = const wchar_t*;

Item Header(const char* label) {
    Item i;
    i.label = label;
    return i;
}
Item Make(Kind kind, const char* label, W section, W key, const char* initial) {
    Item i;
    i.kind = kind;
    i.label = label;
    i.section = section;
    i.key = key;
    i.initial = initial;
    return i;
}
Item Toggle(const char* label, W section, W key, const char* initial) { return Make(Kind::Toggle, label, section, key, initial); }
Item Slider(const char* label, W section, W key, const char* initial, float low, float high, float step) {
    Item i = Make(Kind::Slider, label, section, key, initial);
    i.low = low;
    i.high = high;
    i.step = step;
    i.decimals = step >= 1.0f ? 0 : step >= 0.1f ? 1 : step >= 0.01f ? 2 : 3;
    return i;
}
Item Choice(const char* label, W section, W key, const char* initial, std::vector<std::string> options) {
    Item i = Make(Kind::Choice, label, section, key, initial);
    i.options = std::move(options);
    return i;
}
Item KeyChoice(const char* label, W section, const char* initial, W key = L"Key") {
    std::vector<std::string> keys;
    for (int n = 1; n <= 12; ++n) keys.push_back("F" + std::to_string(n));
    return Choice(label, section, key, initial, keys);
}
Item Color(const char* label, W section, const char* initial) {
    Item i = Make(Kind::Color, label, section, L"Color", initial);
    i.high = 255;
    i.step = 1;
    return i;
}
Item If(Item i, W section, W key, const char* value) {
    i.conditions.push_back({section, key, value});
    return i;
}

void AddButton(std::vector<Item>& l, W section, const char* x, const char* y, const char* size) {
    l.push_back(Header("Button"));
    l.push_back(Toggle("Show the button", section, L"Button", "1"));
    l.push_back(If(Slider("Position X (left to right)", section, L"ButtonX", x, 0, 1, 0.005f), section, L"Button", "1"));
    l.push_back(If(Slider("Position Y (top to bottom)", section, L"ButtonY", y, 0, 1, 0.005f), section, L"Button", "1"));
    l.push_back(If(Slider("Size", section, L"ButtonSize", size, 0.5f, 3, 0.05f), section, L"Button", "1"));
}

std::vector<Item> Graphics() {
    std::vector<Item> l;
    auto effect = [&](const char* title, W section, std::vector<Item> items) {
        l.push_back(Header(title));
        l.push_back(Toggle("Enabled", section, L"Enabled", "1"));
        for (Item& i : items) l.push_back(If(std::move(i), section, L"Enabled", "1"));
    };
    W s = L"General";
    l.push_back(Header("PK Graphics"));
    l.push_back(Toggle("All effects", s, L"Enabled", "1"));
    l.push_back(Choice("Quality", s, L"Preset", "Medium", {"Low", "Medium", "High", "Custom"}));
    l.push_back(KeyChoice("Key: effects on / off", s, "F9", L"ToggleKey"));
    s = L"Quality";
    for (Item i : {Slider("Occlusion: slices", s, L"Slices", "2", 1, 8, 1), Slider("Occlusion: steps", s, L"Steps", "5", 2, 16, 1),
                   Slider("Noise removal passes", s, L"DenoisePasses", "3", 0, 3, 1),
                   Slider("Frames in memory", s, L"HistoryFrames", "16", 1, 64, 1),
                   Slider("Blur samples", s, L"BlurSamples", "16", 4, 64, 1),
                   Slider("God ray steps", s, L"GodRaySteps", "20", 4, 64, 1)})
        l.push_back(If(std::move(i), L"General", L"Preset", "Custom"));

    s = L"GodRays";
    effect("God rays", s, {Slider("Strength", s, L"Intensity", "1.0", 0, 5, 0.05f),
        Slider("Air density", s, L"Density", "1.0", 0, 5, 0.05f),
        Slider("Distance (blocks)", s, L"MaxDistance", "80", 5, 300, 1),
        Slider("Focus around the sun", s, L"Focus", "0.7", 0, 0.95f, 0.01f),
        Slider("Sun color", s, L"Saturation", "1.0", 0, 1, 0.01f),
        Slider("Haze in full sun", s, L"Haze", "0.1", 0, 1, 0.01f),
        Slider("Shade needed (lower = more rays)", s, L"Threshold", "0.3", 0, 1, 0.01f)});
    s = L"AmbientOcclusion";
    effect("Ambient occlusion", s, {Slider("Strength", s, L"Intensity", "1.0", 0, 4, 0.05f),
        Slider("Size (blocks)", s, L"Radius", "2.0", 0.1f, 10, 0.1f),
        Slider("Strength in sunlight", s, L"InSunlight", "0.35", 0, 1, 0.01f),
        Slider("Darkest corner (0 = black)", s, L"Darkest", "0.22", 0, 1, 0.01f),
        Slider("Contrast", s, L"Contrast", "2.7", 0.2f, 5, 0.05f),
        Slider("Distance (blocks)", s, L"MaxDistance", "160", 10, 500, 1)});
    s = L"GlobalIllumination";
    effect("Bounced light", s, {Slider("Strength", s, L"Intensity", "4.5", 0, 20, 0.1f),
        Slider("Reach (blocks)", s, L"Radius", "8", 0.5f, 20, 0.5f),
        Slider("Extra bounces", s, L"ExtraBounces", "0.6", 0, 1, 0.01f),
        Slider("Object thickness (blocks)", s, L"Thickness", "0.6", 0.05f, 5, 0.05f)});
    s = L"ColoredShadows";
    effect("Colored shadows", s, {Slider("Strength", s, L"Strength", "0.55", 0, 1, 0.01f),
        Slider("Saturation", s, L"Saturation", "1.5", 0, 3, 0.05f),
        Toggle("Color of the sky", s, L"AutoColor", "1"),
        If(Color("Color", s, "110,95,200"), s, L"AutoColor", "0")});
    s = L"Fog";
    effect("Fog", s, {Slider("Start (blocks)", s, L"Start", "50", 0, 300, 1),
        Slider("Density", s, L"Density", "1.0", 0, 5, 0.05f),
        Slider("Height (blocks, 0 = everywhere)", s, L"Height", "45", 0, 200, 1),
        Slider("Maximum opacity", s, L"MaxOpacity", "0.7", 0, 1, 0.01f),
        Slider("Saturation", s, L"Saturation", "1.6", 0, 4, 0.05f),
        Slider("Less fog in caves", s, L"ReduceInCaves", "1", 0, 1, 0.01f),
        Toggle("Color of the world", s, L"AutoColor", "1"),
        If(Color("Color", s, "184,178,199"), s, L"AutoColor", "0")});
    s = L"DepthOfField";
    effect("Distant blur", s, {Slider("Strength", s, L"MaxBlur", "2.5", 0, 12, 0.1f),
        Slider("Sharp zone", s, L"SharpRange", "0.6", 0, 5, 0.05f),
        Slider("Transition", s, L"Transition", "2.0", 0.05f, 10, 0.05f),
        Slider("Nearest focus (blocks)", s, L"MinFocus", "12", 0.5f, 100, 0.5f),
        Slider("Focus speed", s, L"FocusSpeed", "3", 0.1f, 20, 0.1f),
        Toggle("Pause while fighting or building", s, L"PauseOnAction", "0"),
        If(Slider("Pause (seconds)", s, L"PauseSeconds", "4", 0.5f, 30, 0.5f), s, L"PauseOnAction", "1")});
    return l;
}

std::vector<Item> Compass() {
    W s = L"Compass", i = L"Icons";
    return {Header("PK Compass"), Toggle("Show the compass", s, L"Show", "1"),
        Slider("Size", s, L"Size", "1.0", 0.5f, 3, 0.05f),
        Slider("Width", s, L"Width", "0.36", 0.1f, 1, 0.01f),
        Slider("Position X (left to right)", s, L"PositionX", "0.5", 0, 1, 0.005f),
        Slider("Position Y (top to bottom)", s, L"PositionY", "0.015", 0, 1, 0.005f),
        Slider("Opacity", s, L"Opacity", "0.9", 0, 1, 0.01f),
        Slider("Visible angle (degrees)", s, L"VisibleAngle", "180", 60, 360, 1),
        Slider("Shift north (degrees)", s, L"NorthOffset", "0", -180, 180, 1),
        Header("Icons"), Toggle("Show NPCs", i, L"NPCs", "1"), Toggle("Show other players", i, L"Players", "1"),
        Slider("Icon size", i, L"Size", "1.0", 0.5f, 3, 0.05f),
        Slider("Near distance (blocks)", i, L"NearDistance", "8", 0, 100, 1),
        Slider("Far distance (blocks)", i, L"FarDistance", "80", 1, 500, 1),
        Slider("Size when far away", i, L"FarSize", "0.4", 0.1f, 1, 0.01f),
        Slider("Opacity when far away", i, L"FarOpacity", "0.2", 0, 1, 0.01f)};
}

std::vector<Item> Stash() {
    W s = L"Stash";
    std::vector<Item> l = {Header("PK Stash"), Toggle("Enabled", s, L"Enabled", "1"), KeyChoice("Key", s, "F6"),
        Slider("Chest detection radius (blocks)", s, L"Distance", "30", 1, 200, 1),
        Toggle("Also stash the hotbar", s, L"Hotbar", "0")};
    AddButton(l, s, "0.90", "0.42", "1.0");
    return l;
}

std::vector<Item> Sort() {
    W s = L"Sort";
    std::vector<Item> l = {Header("PK Sort"), Toggle("Enabled", s, L"Enabled", "1"), KeyChoice("Key", s, "F8")};
    AddButton(l, s, "0.90", "0.27", "1.5");
    return l;
}

std::vector<Item> Craft() {
    W s = L"Craft";
    return {Header("PK Craft"), Toggle("Enabled", s, L"Enabled", "1"),
        Toggle("Craft directly from chests", s, L"Automatic", "1"), KeyChoice("Key: only fetch the items", s, "F7"),
        Slider("Chest detection radius (blocks)", s, L"Distance", "30", 1, 200, 1)};
}

std::string Trim(std::string s) {
    const size_t a = s.find_first_not_of(" \t"), b = s.find_last_not_of(" \t");
    return a == std::string::npos ? "" : s.substr(a, b - a + 1);
}

// Fills "value" and "raw" from the text of the file.
void Apply(Item& i, const std::string& fileText) {
    std::string v = fileText.empty() ? i.initial : fileText;
    float raw[3] = {};
    if (i.kind == Kind::Slider) {
        std::replace(v.begin(), v.end(), ',', '.');
        char* end = nullptr;
        raw[0] = strtof(v.c_str(), &end);
        if (end == v.c_str() || !std::isfinite(raw[0])) raw[0] = strtof(i.initial.c_str(), nullptr);
    } else if (i.kind == Kind::Color) {
        if (sscanf_s(v.c_str(), "%f , %f , %f", &raw[0], &raw[1], &raw[2]) != 3)
            sscanf_s(i.initial.c_str(), "%f,%f,%f", &raw[0], &raw[1], &raw[2]);
    } else if (i.kind == Kind::Toggle) {
        v = strtof(v.c_str(), nullptr) > 0.5f ? "1" : "0";
    } else {
        for (const std::string& o : i.options)
            if (_stricmp(o.c_str(), v.c_str()) == 0) v = o;
    }
    if (v == i.value) return;  // our own change coming back: keep the exact slider position
    i.value = v;
    std::copy(raw, raw + 3, i.raw);
}

std::string ReadValue(const std::wstring& path, const Item& i) {
    wchar_t wide[256] = {};
    char text[512] = {};
    GetPrivateProfileStringW(i.section, i.key, L"", wide, 256, path.c_str());
    WideCharToMultiByte(CP_UTF8, 0, wide, -1, text, sizeof(text), nullptr, nullptr);
    return Trim(text);
}

// The files are only touched here, outside the lock: the game never waits for the disk.
void WriteChanges() {
    struct Change { const Mod* mod; const Item* item; std::string value; };
    std::vector<Change> changes;
    {
        std::lock_guard<std::mutex> lock(g_lock);
        for (Mod& m : Mods())
            for (Item& i : m.items)
                if (i.dirty) {
                    changes.push_back({&m, &i, i.value});
                    i.dirty = false;
                }
    }
    for (const Change& c : changes) {
        const std::wstring value(c.value.begin(), c.value.end());  // plain ASCII
        if (!WritePrivateProfileStringW(c.item->section, c.item->key, value.c_str(), (g_folder + c.mod->ini).c_str()))
            LOG_ERROR("Cannot write %ls, %ls (error %lu).", c.mod->ini, c.item->key, GetLastError());
    }
}

void ReadFiles() {
    bool any = false;
    for (Mod& m : Mods()) {
        const bool loaded = GetModuleHandleW(m.dll) != nullptr;
        any |= loaded;
        if (loaded) {
            const std::wstring path = g_folder + m.ini;
            WIN32_FILE_ATTRIBUTE_DATA d = {};
            GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &d);
            if (!m.read || CompareFileTime(&d.ftLastWriteTime, &m.date) != 0) {
                std::vector<std::string> values;
                for (const Item& i : m.items) values.push_back(i.kind == Kind::Header ? "" : ReadValue(path, i));
                m.read = true;
                m.date = d.ftLastWriteTime;
                std::lock_guard<std::mutex> lock(g_lock);
                for (size_t n = 0; n < values.size(); ++n)
                    if (!m.items[n].dirty) Apply(m.items[n], values[n]);
            }
        }
        std::lock_guard<std::mutex> lock(g_lock);
        if (m.loaded != loaded) LOG_INFO("%s: %s.", m.name, loaded ? "found" : "gone");
        m.loaded = loaded;
    }
    g_anyLoaded = any;
}

DWORD WINAPI Loop(void*) {
    for (int turn = 0;; ++turn) {
        WriteChanges();
        if (turn % kReadEvery == 0) ReadFiles();
        if (WaitForSingleObject(g_stop, kWriteEvery) != WAIT_TIMEOUT) break;
    }
    WriteChanges();
    return 0;
}

}  // namespace

std::mutex& Lock() { return g_lock; }

std::vector<Mod>& Mods() {
    static std::vector<Mod> mods = {
        {"PK Graphics", L"pk-graphics.dll", L"pk-graphics.ini", Graphics()},
        {"PK Compass", L"PK_Compass.dll", L"pk_compass.ini", Compass()},
        {"PK Stash", L"PK_Stash.dll", L"pk_stash.ini", Stash()},
        {"PK Sort", L"PK_Sort.dll", L"pk_sort.ini", Sort()},
        {"PK Craft", L"PK_Craft.dll", L"pk_craft.ini", Craft()},
    };
    return mods;
}

bool AnyLoaded() { return g_anyLoaded; }

bool Visible(const Mod& mod, const Item& item) {
    for (const Condition& c : item.conditions)
        for (const Item& i : mod.items)
            if (i.kind != Kind::Header && !wcscmp(i.section, c.section) && !wcscmp(i.key, c.key) && i.value != c.value) return false;
    return true;
}

std::string Rounded(const Item& item, float value) {
    float v = std::round(value / item.step) * item.step;
    if (v == 0) v = 0;  // no "-0"
    char text[32];
    snprintf(text, sizeof(text), "%.*f", item.decimals, v);
    return text;
}

void Set(Item& item, const std::string& value) {
    if (item.value == value) return;
    item.value = value;
    item.dirty = true;
}

void SetNumber(Item& item, int part, float value) {
    item.raw[part] = value;
    std::string text = Rounded(item, item.raw[0]);
    if (item.kind == Kind::Color) text += "," + Rounded(item, item.raw[1]) + "," + Rounded(item, item.raw[2]);
    Set(item, text);
}

void Start(const std::wstring& configFolder) {
    g_folder = configFolder + L"\\";
    for (Mod& m : Mods())
        for (Item& i : m.items) Apply(i, "");
    g_stop = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (g_stop) g_thread = CreateThread(nullptr, 0, &Loop, nullptr, 0, nullptr);
    if (!g_thread) LOG_ERROR("Cannot start reading the settings (error %lu).", GetLastError());
}

void Stop() {
    if (!g_thread) return;
    SetEvent(g_stop);
    WaitForSingleObject(g_thread, 5000);
    CloseHandle(g_thread);
    CloseHandle(g_stop);
    g_thread = g_stop = nullptr;
}

}  // namespace catalog
