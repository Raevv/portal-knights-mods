#include "catalog.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "logger.h"

namespace catalog {
namespace {

constexpr DWORD kWriteEvery = 100;  // while a slider moves
constexpr int kReadEvery = 5;       // one time out of 5: look for changes made outside

std::mutex g_lock;
std::wstring g_folder;
HANDLE g_stop = nullptr, g_done = nullptr;
std::vector<Mod> g_mods;

std::wstring Wide(const std::string& s) {
    std::wstring w(MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), w.data(), (int)w.size());
    return w;
}

std::vector<std::string> Split(const std::string& s, char separator) {
    std::vector<std::string> parts;
    for (size_t a = 0, b; a <= s.size(); a = b + 1) {
        b = std::min(s.find(separator, a), s.size());
        if (b > a) parts.push_back(s.substr(a, b - a));
    }
    return parts;
}

// --- What the mods give ----------------------------------------------------------

// A mistake in another mod must not stop the loader.
bool AskGuarded(tPK_GetSettings get, PKSettingsPage* page) {
    __try {
        return get(page);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool Ask(tPK_GetSettings get, Mod& m, std::vector<PKSetting>& settings) {
    PKSettingsPage page = {};
    page.size = sizeof(page);
    if (!AskGuarded(get, &page) || !page.file || !page.settings || !page.count || page.count > 500) return false;
    // Only a name: the loader never writes outside mods\config.
    const std::string file = page.file;
    if (file.find_first_of("\\/:") != std::string::npos || file.size() < 5 || _stricmp(file.c_str() + file.size() - 4, ".ini") != 0) return false;
    // The mod may have been built with an older or newer PKSetting.
    if (page.settingSize < offsetof(PKSetting, options) || page.settingSize > 1024) return false;
    m.file = Wide(file);
    m.name = page.name ? page.name : "";
    for (unsigned n = 0; n < page.count; ++n) {
        PKSetting s = {};
        memcpy(&s, (const char*)page.settings + (size_t)n * page.settingSize, std::min<size_t>(page.settingSize, sizeof(s)));
        settings.push_back(s);
    }
    return true;
}

bool Convert(const PKSetting& s, Item& i) {
    if (!s.label || s.type < PK_SETTING_HEADER || s.type > PK_SETTING_COLOR) return false;
    i.type = s.type;
    i.label = s.label;
    for (const std::string& part : Split(s.onlyIf ? s.onlyIf : "", '&')) {
        const size_t equal = part.find('='), dot = part.rfind('.', equal);
        if (equal == std::string::npos || dot == std::string::npos) return false;
        i.conditions.push_back({Wide(part.substr(0, dot)), Wide(part.substr(dot + 1, equal - dot - 1)), part.substr(equal + 1)});
    }
    if (i.type == PK_SETTING_HEADER) return true;
    if (!s.section || !*s.section || !s.key || !*s.key || !s.defaultValue) return false;
    i.section = Wide(s.section);
    i.key = Wide(s.key);
    i.initial = s.defaultValue;
    if (i.type == PK_SETTING_CHOICE) i.options = Split(s.options ? s.options : "", '|');
    if (i.type == PK_SETTING_CHOICE && i.options.empty()) return false;
    if (i.type == PK_SETTING_SLIDER || i.type == PK_SETTING_COLOR) {
        const bool color = i.type == PK_SETTING_COLOR;
        i.low = color ? 0 : s.minimum;
        i.high = color ? 255 : s.maximum;
        i.step = color ? 1 : s.step;
        if (!(i.high > i.low) || !(i.step > 0) || !std::isfinite(i.high - i.low)) return false;
        i.decimals = i.step >= 1.0f ? 0 : i.step >= 0.1f ? 1 : i.step >= 0.01f ? 2 : 3;
    }
    return true;
}

// --- Values --------------------------------------------------------------------------

std::string Trim(std::string s) {
    const size_t a = s.find_first_not_of(" \t"), b = s.find_last_not_of(" \t");
    return a == std::string::npos ? "" : s.substr(a, b - a + 1);
}

// Fills "value" and "raw" from the text of the file.
void Apply(Item& i, const std::string& fileText) {
    std::string v = fileText.empty() ? i.initial : fileText;
    float raw[3] = {};
    if (i.type == PK_SETTING_SLIDER) {
        std::replace(v.begin(), v.end(), ',', '.');
        char* end = nullptr;
        raw[0] = strtof(v.c_str(), &end);
        if (end == v.c_str() || !std::isfinite(raw[0])) raw[0] = strtof(i.initial.c_str(), nullptr);
    } else if (i.type == PK_SETTING_COLOR) {
        if (sscanf_s(v.c_str(), "%f , %f , %f", &raw[0], &raw[1], &raw[2]) != 3)
            sscanf_s(i.initial.c_str(), "%f,%f,%f", &raw[0], &raw[1], &raw[2]);
    } else if (i.type == PK_SETTING_TOGGLE) {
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
    GetPrivateProfileStringW(i.section.c_str(), i.key.c_str(), L"", wide, 256, path.c_str());
    WideCharToMultiByte(CP_UTF8, 0, wide, -1, text, sizeof(text), nullptr, nullptr);
    return Trim(text);
}

// The files are only touched here, outside the lock: the game never waits for the disk.
void WriteChanges() {
    struct Change { const Mod* mod; const Item* item; std::string value; };
    std::vector<Change> changes;
    {
        std::lock_guard<std::mutex> lock(g_lock);
        for (Mod& m : g_mods)
            for (Item& i : m.items)
                if (i.dirty) {
                    changes.push_back({&m, &i, i.value});
                    i.dirty = false;
                }
    }
    for (const Change& c : changes) {
        const std::wstring path = g_folder + c.mod->file;
        if (!WritePrivateProfileStringW(c.item->section.c_str(), c.item->key.c_str(), Wide(c.value).c_str(), path.c_str()))
            LOG_ERROR("[Mods tab] Cannot write %ls (error %lu).", path.c_str(), GetLastError());
    }
}

void ReadFiles() {
    for (Mod& m : g_mods) {
        const std::wstring path = g_folder + m.file;
        WIN32_FILE_ATTRIBUTE_DATA d = {};
        GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &d);
        if (m.read && CompareFileTime(&d.ftLastWriteTime, &m.date) == 0) continue;
        std::vector<std::string> values;
        for (const Item& i : m.items) values.push_back(i.type == PK_SETTING_HEADER ? "" : ReadValue(path, i));
        m.read = true;
        m.date = d.ftLastWriteTime;
        std::lock_guard<std::mutex> lock(g_lock);
        for (size_t n = 0; n < values.size(); ++n)
            if (!m.items[n].dirty) Apply(m.items[n], values[n]);
    }
}

DWORD WINAPI Loop(void*) {
    for (int turn = 0;; ++turn) {
        WriteChanges();
        if (turn % kReadEvery == 0) ReadFiles();
        if (WaitForSingleObject(g_stop, kWriteEvery) != WAIT_TIMEOUT) break;
    }
    WriteChanges();
    SetEvent(g_done);
    return 0;
}

}  // namespace

std::mutex& Lock() { return g_lock; }

std::vector<Mod>& Mods() { return g_mods; }

bool Add(HMODULE mod, const char* modName) {
    const auto get = (tPK_GetSettings)GetProcAddress(mod, "PK_GetSettings");
    if (!get) return false;
    std::vector<PKSetting> settings;
    Mod m;
    if (!Ask(get, m, settings)) {
        LOG_WARN("[Mods tab] %s: its list of settings cannot be read.", modName);
        return false;
    }
    if (m.name.empty()) m.name = modName;
    for (const PKSetting& s : settings) {
        Item i;
        if (Convert(s, i)) m.items.push_back(std::move(i));
        else LOG_WARN("[Mods tab] %s: setting \"%s\" ignored, it is not valid.", m.name.c_str(), s.label ? s.label : "?");
    }
    g_mods.push_back(std::move(m));
    return true;
}

bool Visible(const Mod& mod, const Item& item) {
    for (const Condition& c : item.conditions)
        for (const Item& i : mod.items)
            if (i.type != PK_SETTING_HEADER && i.section == c.section && i.key == c.key && i.value != c.value) return false;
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
    if (item.type == PK_SETTING_COLOR) text += "," + Rounded(item, item.raw[1]) + "," + Rounded(item, item.raw[2]);
    Set(item, text);
}

void Start(const std::wstring& configFolder) {
    g_folder = configFolder + L"\\";
    for (Mod& m : g_mods)
        for (Item& i : m.items) Apply(i, "");
    if (g_mods.empty()) return;
    g_stop = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    g_done = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    HANDLE thread = g_stop && g_done ? CreateThread(nullptr, 0, &Loop, nullptr, 0, nullptr) : nullptr;
    if (!thread) {
        LOG_ERROR("[Mods tab] Cannot start reading the settings (error %lu).", GetLastError());
        g_stop = nullptr;
        return;
    }
    CloseHandle(thread);
}

// Called from DllMain: waiting for the end of the thread itself would never return.
void Stop() {
    if (!g_stop) return;
    SetEvent(g_stop);
    WaitForSingleObject(g_done, 2000);
    Sleep(20);
    g_stop = nullptr;
}

}  // namespace catalog
