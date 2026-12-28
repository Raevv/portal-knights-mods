// PK Craft: craft with the items stored in nearby chests.
// Writes the loaded chests, their distance and their contents, and what the selected recipe lacks.
// A key takes what is missing from the chests (fetch.cpp).
// The menu counts the chests (menu_counts.cpp), and "Craft" fetches
// what is missing before starting the craft (transfer.cpp).
// A separate thread looks at the memory twice per second. Nothing is ever written
// to the slots: the move is requested from the game (transfer.cpp).
//
//   mods\logs\pk_craft_contents.txt: the storages as they are now
//   mods\logs\pk_craft_recipe.txt: the selected recipe and what is missing
//   mods\logs\pk_craft_result.txt: result of the last key press
//   mods\logs\pk_craft.log: discoveries, changes, openings, recipes
//   mods\config\pk_craft.ini: enabled, distance, types to ignore
#include <windows.h>
#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>

#include "inventory.h"
#include "PKMod.h"
#include "chests.h"
#include "menu_counts.h"
#include "hooks.h"
#include "logger.h"
#include "recipes.h"
#include "fetch.h"
#include "settings.h"
#include "transfer.h"

namespace {

using chests::Distance;
using chests::State;
using chests::Kind;
using chests::Storage;

constexpr DWORD kGameVersion = 0x5E6BB744;  // timestamp of portal_knights_x64.exe
constexpr DWORD kPause = 500;            // milliseconds between two reads
constexpr ULONGLONG kFile = 2000;     // shortest delay between two writes of the .txt

HANDLE g_stop = nullptr, g_thread = nullptr;
std::wstring g_contentPath, g_recipePath, g_resultPath;
settings::Settings g_settings;

void Add(std::string& s, const char* format, ...) {
    char line[512];
    va_list args;
    va_start(args, format);
    vsnprintf(line, sizeof(line), format, args);
    va_end(args);
    s += line;
}

std::string TypeOf(const Storage& s) {
    const auto it = g_settings.names.find(s.model);
    if (it != g_settings.names.end()) return it->second;
    return s.kind == Kind::Station ? "Crafting station" : s.kind == Kind::Preview ? "Character preview" :
           s.kind == Kind::Player_ ? "Backpack of a player" : "Unknown type";
}

std::string NameOf(const Storage& s) {
    std::string r = TypeOf(s);
    Add(r, " [model %08X, entity %u]", s.model, s.entity_);
    return r;
}

// "12.3 blocks (5 north, 11 east, 1 higher)". In the game: north = +Z, east = +X.
std::string Where(const State& e, const Storage& s) {
    if (!s.located) return "unknown position";
    std::string r;
    const int x = (int)std::lround(s.pos[0] - e.pos[0]), y = (int)std::lround(s.pos[1] - e.pos[1]),
              z = (int)std::lround(s.pos[2] - e.pos[2]);
    Add(r, "%.1f blocks (%d %s, %d %s", Distance(e, s), std::abs(z), z >= 0 ? "north" : "south", std::abs(x),
        x >= 0 ? "east" : "west");
    if (y) Add(r, ", %d %s", std::abs(y), y > 0 ? "higher" : "lower");
    return r + ")";
}

std::string ItemText(inventory::InvSlot c) {
    if (inventory::IsEmpty(c)) return "empty";
    std::string s;
    inventory::ItemSheet f;
    const bool sheet_ = inventory::ReadSheet(inventory::ItemNumber(c), f);
    Add(s, "%d x %s", inventory::QuantityOf(c), inventory::ItemName(inventory::ItemNumber(c)).c_str());
    if (inventory::IsUnique(c)) Add(s, " (unique item n%u)", c.value_);
    if (!sheet_) s += " (sheet not readable)";
    return s;
}

std::string Contents(const Storage& s) {
    if (!s.known) return "  CONTENTS UNKNOWN to the client\r\n";
    std::string r;
    int fullOnes = 0, zones = 0;
    for (const inventory::InvSlot& c : s.slots_) fullOnes += !inventory::IsEmpty(c);
    for (uint8_t z : s.zones) zones += z != 0;
    Add(r, "  %d slot(s), %d used\r\n", (int)s.slots_.size(), fullOnes);
    int index = 0;
    for (int z = 0; z < inventory::kZones; ++z)
        for (int i = 0; i < s.zones[z]; ++i, ++index)
            if (!inventory::IsEmpty(s.slots_[index]))
                Add(r, "  %s%sslot %2d: %s\r\n", zones > 1 || z ? inventory::kZoneName[z] : "", zones > 1 || z ? ", " : "",
                    i + 1, ItemText(s.slots_[index]).c_str());
    return r;
}

// The log cuts messages that are too long: one line at a time.
void LogText(const std::string& text_) {
    for (size_t at = 0; at < text_.size();) {
        size_t end = text_.find("\r\n", at);
        if (end == std::string::npos) end = text_.size();
        if (end > at) LOG_INFO("%s", text_.substr(at, end - at).c_str());
        at = end + 2;
    }
}

// A storage from which the mod may take items.
bool Usable(const State& e, const Storage& s) {
    return s.kind == Kind::Chest && s.known && s.located && Distance(e, s) <= g_settings.distance &&
           !settings::Ignore(g_settings, TypeOf(s), s.model);
}

std::string ReportText(const State& e) {
    std::vector<const Storage*> sort_plan;
    for (const Storage& s : e.storages) sort_plan.push_back(&s);
    std::sort(sort_plan.begin(), sort_plan.end(), [&](const Storage* a, const Storage* b) {
        const float da = Distance(e, *a), db = Distance(e, *b);
        return da != db ? da < db : a->entity_ < b->entity_;
    });
    std::string nearby, far_;
    int nearbyCount = 0, otherCount = 0;
    for (const Storage* s : sort_plan) {
        const bool ignore = settings::Ignore(g_settings, TypeOf(*s), s->model);
        if (s->located && Distance(e, *s) <= g_settings.distance && !ignore && s->kind != Kind::Station &&
            s->kind != Kind::Preview && s->kind != Kind::Player_) {
            Add(nearby, "\r\n%d. %s\r\n  %s\r\n", ++nearbyCount, NameOf(*s).c_str(), Where(e, *s).c_str());
            nearby += Contents(*s);
        } else {
            ++otherCount;
            int fullOnes = 0;
            for (const inventory::InvSlot& c : s->slots_) fullOnes += !inventory::IsEmpty(c);
            Add(far_, "- %s, %s, %d slot(s), %d used%s%s\r\n", NameOf(*s).c_str(), Where(e, *s).c_str(),
                (int)s->slots_.size(), fullOnes, s->known ? "" : ", CONTENTS UNKNOWN", ignore ? ", IGNORED" : "");
        }
    }
    std::string r;
    Add(r, "== %d storage(s) within %.0f blocks ==\r\n", nearbyCount, g_settings.distance);
    r += nearby;
    Add(r, "\r\n== %d other(s): stations, too far, ignored or without a position ==\r\n", otherCount);
    return r + far_;
}

void WriteTextFile(const std::wstring& path_, const std::string& report) {
    SYSTEMTIME t;
    GetLocalTime(&t);
    std::string s = "\xEF\xBB\xBF";
    Add(s, "Read only, at %02u:%02u:%02u\r\n\r\n", t.wHour, t.wMinute, t.wSecond);
    s += report;
    HANDLE h = CreateFileW(path_.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS,
                           FILE_ATTRIBUTE_NORMAL, nullptr);
    DWORD written = 0;
    const bool ok = h != INVALID_HANDLE_VALUE && WriteFile(h, s.data(), (DWORD)s.size(), &written, nullptr) &&
                    written == s.size();
    if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
    static bool warned = false;
    if (!ok && !warned) {
        warned = true;
        LOG_WARN("A file in mods\\logs could not be written.");
    }
}

bool SameSlot(const Storage& a, const Storage& b) {
    return a.model == b.model && a.known == b.known && a.slots_.size() == b.slots_.size() &&
           (a.slots_.empty() || memcmp(a.slots_.data(), b.slots_.data(), a.slots_.size() * sizeof(inventory::InvSlot)) == 0);
}

// What we know about a storage since it was discovered.
struct Tracking {
    Storage readOk, note;       // last read; last stable contents, written to the log
    bool stable = false;
    ULONGLONG since = 0;    // when "noted" was read
    bool seen = false;
};

void Follow(const State& e, std::map<uint16_t, Tracking>& tracked) {
    const ULONGLONG now = GetTickCount64();
    for (auto& s : tracked) s.second.seen = false;
    for (const Storage& s : e.storages) {
        Tracking& v = tracked[s.entity_];
        if (v.stable && v.note.model != s.model) v = Tracking();  // entity number used again
        v.seen = true;
        // A read can happen during a change: wait for two identical reads.
        const bool same = v.readOk.entity_ == s.entity_ && SameSlot(v.readOk, s);
        v.readOk = s;
        if (!same || (v.stable && SameSlot(v.note, s))) continue;
        if (!v.stable) {
            LOG_INFO("STORAGE %s, %s", NameOf(s).c_str(), Where(e, s).c_str());
            LOG_INFO("  components: %s", chests::Components(s.entity_).c_str());
            LogText(Contents(s));
        } else if (v.note.slots_.size() != s.slots_.size()) {
            LOG_INFO("CHANGE %s: number of slots", NameOf(s).c_str());
            LogText(Contents(s));
        } else {
            LOG_INFO("CHANGE %s", NameOf(s).c_str());
            for (size_t i = 0; i < s.slots_.size(); ++i)
                if (memcmp(&v.note.slots_[i], &s.slots_[i], sizeof(inventory::InvSlot)) != 0)
                    LOG_INFO("  slot %d: %s  ->  %s", (int)i + 1, ItemText(v.note.slots_[i]).c_str(),
                             ItemText(s.slots_[i]).c_str());
        }
        v.note = s;
        v.stable = true;
        v.since = now;
    }
    for (auto it = tracked.begin(); it != tracked.end();) {
        if (it->second.seen) { ++it; continue; }
        if (it->second.stable) LOG_INFO("GONE %s", NameOf(it->second.note).c_str());
        it = tracked.erase(it);
    }
}

// When a chest opens: is what we had read before what the game shows?
void FollowOpening(const State& e, const std::map<uint16_t, Tracking>& tracked) {
    static uint16_t isOpen = 0xFFFF;
    static Tracking before;
    static ULONGLONG start = 0;
    static bool verdict = true;
    const ULONGLONG now = GetTickCount64();
    if (e.isOpen != isOpen) {
        isOpen = e.isOpen;
        verdict = isOpen == 0xFFFF;
        start = now;
        const auto it = tracked.find(isOpen);
        before = it != tracked.end() ? it->second : Tracking();
        if (!verdict && it == tracked.end()) {
            LOG_WARN("OPENED entity %u: not in the list of storages.", isOpen);
            verdict = true;
        }
    }
    if (verdict || now - start < 1000) return;
    verdict = true;
    const auto it = tracked.find(isOpen);
    if (it == tracked.end() || !before.stable || before.since > start) {
        LOG_INFO("OPENED: no earlier read to compare with.");
        return;
    }
    const bool same = before.note.known && SameSlot(before.note, it->second.readOk);
    LOG_INFO("OPENED %s: contents read %llu s before opening, %s", NameOf(it->second.readOk).c_str(),
             (unsigned long long)((start - before.since) / 1000),
             same ? "IDENTICAL to the open chest." : "DIFFERENT from the open chest.");
}

std::string ItemName(uint32_t hash) {
    uint16_t n;
    if (chests::NumberFromHash(hash, n)) return inventory::ItemName(n);
    std::string s;
    Add(s, "unknown item %08X", hash);
    return s;
}
std::string NameByNumber(uint16_t number) { return inventory::ItemName(number); }

std::string RecipeReport(const State& e, const recipes::Recipe& r, const inventory::Inventory& inv) {
    std::vector<const Storage*> sort_plan;
    for (const Storage& s : e.storages) if (Usable(e, s)) sort_plan.push_back(&s);
    std::sort(sort_plan.begin(), sort_plan.end(), [&](const Storage* a, const Storage* b) {
        const float da = Distance(e, *a), db = Distance(e, *b);
        return da != db ? da < db : a->entity_ < b->entity_;
    });
    std::vector<recipes::Source> sources;
    for (const Storage* s : sort_plan) sources.push_back({s->entity_, &s->slots_});

    std::string t;
    Add(t, "RECIPE: %d x %s (recipe n%u)\r\n", r.made, ItemName(r.item).c_str(), r.number_);
    std::vector<recipes::Need> needs;
    if (!recipes::Compute(r, inv, sources, chests::NumberFromHash, needs))
        return t + "  An ingredient is missing from the item table: calculation abandoned.\r\n";
    bool enough = true, complete = true;
    for (const recipes::Need& b : needs) {
        Add(t, "  %s: %d needed, backpack %d", NameByNumber(b.item).c_str(), b.required, b.inBackpack);
        const int missing = std::max(0, b.required - b.inBackpack);
        enough = enough && missing == 0;
        complete = complete && b.missing == 0;
        if (missing) Add(t, ", MISSING %d", missing);
        t += "\r\n";
        for (const recipes::TakenStack& p : b.takes)
            for (const Storage* s : sort_plan)
                if (s->entity_ == p.entity_)
                    Add(t, "    take %d from %s, slot %d, at %.1f blocks\r\n", p.quantity, NameOf(*s).c_str(),
                        p.sourceSlot + 1, Distance(e, *s));
        if (b.uniques) Add(t, "    left in the chests: %d unique item(s), take them yourself\r\n", b.uniques);
        if (b.missing) Add(t, "    not found in nearby chests: %d\r\n", b.missing);
    }
    Add(t, "  Summary: %s\r\n", enough ? "everything is already in the backpack" : complete ? "CAN BE CRAFTED with the nearby chests"
                                                                          : "not enough, even with the chests");
    if (!r.station) t += "  Station missing or too low level.\r\n";
    return t;
}

// True if the two texts differ only by their distances.
bool WithoutDistances(const std::string& a, const std::string& b) {
    auto cleanUp = [](std::string s) {
        for (size_t at = 0; (at = s.find(", a ", at)) != std::string::npos;) s.erase(at, s.find(" blocks", at) - at);
        return s;
    };
    return cleanUp(a) == cleanUp(b);
}

// Writes the recipe when it, the backpack or the useful chests change.
void FollowRecipe(const State& e) {
    static std::string readOk, note;
    static uint16_t latest = 0xFFFF;
    static inventory::Inventory inv;
    recipes::Recipe r;
    if (!recipes::Selection(r) || !inventory::ReadNow(inv)) return;
    // Two identical reads in a row: the backpack and the menu do not change at the same instant.
    const std::string t = RecipeReport(e, r, inv);
    const bool stable = t == readOk;
    readOk = t;
    if (!stable || t == note) return;
    // While walking, only the distances change: the file is enough.
    if (r.number_ != latest || !WithoutDistances(t, note)) LogText(t);
    note = t;
    latest = r.number_;
    WriteTextFile(g_recipePath, t);
}

void LoadSettings() {
    g_settings = settings::ReadNow();
    transfer::Adjust(g_settings.key);
    LOG_INFO("Settings: %s, automatic crafting %s, key %s%s, distance %.0f blocks, %d type(s) ignored.",
             g_settings.enabled ? "enabled" : "DISABLED (Enabled=0)", g_settings.automatic ? "yes" : "no", g_settings.keyText.c_str(),
             g_settings.key ? "" : " (NOT RECOGNIZED: F1 to F12, A to Z or 0 to 9)", g_settings.distance,
             (int)g_settings.ignored.size());
}

// What the usable chests add to the menu. Unique items are not included.
menu_counts::Stock NearbyStock(const State& e) {
    menu_counts::Stock stock;
    std::map<uint16_t, int> total;
    for (const Storage& s : e.storages)
        if (s.entity_ != e.isOpen && Usable(e, s))
            for (const inventory::InvSlot& c : s.slots_)
                if (!inventory::IsEmpty(c) && !inventory::IsUnique(c)) total[inventory::ItemNumber(c)] += c.value_;
    inventory::ItemSheet f;
    for (const auto& t : total)
        if (inventory::ReadSheet(t.first, f)) stock[f.hash] = t.second;
    return stock;
}

// Writes the result. A sound signals a failure (and success, for the key).
void Conclude(const fetch::ResultText& r, bool sound) {
    if (r.disable) {
        g_settings.enabled = false;
        if (!settings::Disable()) LOG_ERROR("Could not write Enabled=0: disabled until the next launch only.");
    }
    if (!r.success) MessageBeep(MB_ICONHAND);
    else if (sound) MessageBeep(MB_ICONASTERISK);
    WriteTextFile(g_resultPath, r.text_);
}

const fetch::ResultText kTurnedOff = {false, false, "NOTHING MOVED: the mod is disabled (Enabled=0 in pk_craft.ini).\r\n"};

void Recover() {
    recipes::Recipe recipe;
    if (!g_settings.enabled) Conclude(kTurnedOff, true);
    else if (recipes::Selection(recipe)) Conclude(fetch::Recover({Usable, NameOf, g_stop}, recipe), true);
}

// The held clicks, in order. After a failure, the next ones are dropped.
void CraftNow() {
    transfer::Craft f;
    for (bool goOn = true; transfer::NextOne(f);) {
        if (!goOn) continue;
        const fetch::ResultText r = g_settings.enabled ? fetch::CraftNow({Usable, NameOf, g_stop}, f) : kTurnedOff;
        Conclude(r, false);
        goOn = r.success && WaitForSingleObject(g_stop, 0) == WAIT_TIMEOUT;
    }
}

DWORD WINAPI Watch(void*) {
    std::map<uint16_t, Tracking> tracked;
    std::string lastReport, state_;
    ULONGLONG lastFile = 0;
    FILETIME configTime = settings::FileDate();
    // One line per change of state, not one per read.
    auto say = [&](const std::string& s) {
        if (s == state_) return;
        state_ = s;
        LOG_INFO("%s", s.c_str());
    };
    const HANDLE signals[] = {g_stop, transfer::Press(), transfer::Click()};
    for (DWORD w; (w = WaitForMultipleObjects(signals[1] && signals[2] ? 3 : 1, signals, FALSE, kPause)) != WAIT_OBJECT_0;) {
        if (w == WAIT_FAILED) break;
        const FILETIME date = settings::FileDate();
        if (CompareFileTime(&date, &configTime) != 0) {
            configTime = date;
            LoadSettings();
        }
        State e;
        std::string stopEvent;
        bool host = false;
        if (w == WAIT_OBJECT_0 + 1) Recover();
        if (w == WAIT_OBJECT_0 + 2) CraftNow();
        if (!g_settings.enabled) stopEvent = "Mod disabled by the setting Enabled=0.";
        else if (!chests::ReadNow(e)) stopEvent = std::string("Waiting: ") + chests::LastError() + ".";
        else if (!inventory::IsHost(host)) stopEvent = "Waiting: role in the session not readable.";
        const bool automatic = stopEvent.empty() && g_settings.automatic;
        transfer::Automatic(automatic);
        menu_counts::Publish(automatic ? NearbyStock(e) : menu_counts::Stock());
        if (!stopEvent.empty()) {
            say(stopEvent);
            if (!tracked.empty() || !lastReport.empty()) WriteTextFile(g_contentPath, stopEvent + "\r\n");
            tracked.clear();
            lastReport.clear();
            continue;
        }
        say(!host ? "In a world, as another player's guest." : chests::SplitScreen() ? "In a world, split screen: the mod serves player 1."
             : transfer::Players() > 1 || e.otherPlayers ? "In a world, multiplayer, as host." : "In a world, playing alone.");
        // Before "Follow": the reference must date from before the opening.
        FollowOpening(e, tracked);
        Follow(e, tracked);
        FollowRecipe(e);
        const ULONGLONG now = GetTickCount64();
        if (now - lastFile < kFile) continue;
        const std::string report_ = ReportText(e);
        if (report_ == lastReport) continue;
        lastReport = report_;
        lastFile = now;
        WriteTextFile(g_contentPath, report_);
    }
    return 0;
}

}  // namespace

PK_MOD_EXPORT void PK_GetModInfo(PKModInfo* info) {
    if (!info) return;
    info->name        = "PK Craft";
    info->version     = "0.8.0";
    info->author      = "Raevv";
    info->description = "Craft with items from your backpack and nearby chests.";
}

PK_MOD_EXPORT bool PK_ModInit() {
    Logger::Initialize(false, "pk_craft.log");
    LOG_INFO("PK Craft 0.8.0: starting.");
    const auto* exe = (const uint8_t*)GetModuleHandleW(nullptr);
    const DWORD version = ((const IMAGE_NT_HEADERS*)(exe + ((const IMAGE_DOS_HEADER*)exe)->e_lfanew))->FileHeader.TimeDateStamp;
    LOG_INFO("Game version: %08lX%s.", version, version == kGameVersion ? " (the one this mod was made for)"
                                                                         : " (DIFFERENT from the one this mod was made for)");
    if (!inventory::Init() || !chests::Init()) return false;

    wchar_t path[MAX_PATH] = {0};
    GetModuleFileNameW(nullptr, path, MAX_PATH);
    std::wstring game = path;
    game = game.substr(0, game.find_last_of(L"\\/"));
    CreateDirectoryW((game + L"\\mods\\config").c_str(), nullptr);
    g_contentPath = game + L"\\mods\\logs\\pk_craft_contents.txt";
    g_recipePath = game + L"\\mods\\logs\\pk_craft_recipe.txt";
    g_resultPath = game + L"\\mods\\logs\\pk_craft_result.txt";
    settings::Prepare(game + L"\\mods\\config\\pk_craft.ini");
    LoadSettings();

    // All or nothing: a menu that counts the chests without being able to use them would be misleading.
    if (!recipes::Install() || !transfer::Install() || !menu_counts::Install()) {
        hooks::Remove();
        LOG_WARN("Setup incomplete: no crafting from chests. Reading continues.");
    }
    g_stop = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (g_stop) g_thread = CreateThread(nullptr, 0, &Watch, nullptr, 0, nullptr);
    if (!g_thread) {
        LOG_ERROR("Could not start (error %lu).", GetLastError());
        return false;
    }
    return true;
}

PK_MOD_EXPORT void PK_ModShutdown() {
    if (g_thread) {
        SetEvent(g_stop);
        WaitForSingleObject(g_thread, 5000);
        CloseHandle(g_thread);
        g_thread = nullptr;
    }
    hooks::Remove();
    LOG_INFO("Stopped.");
    Logger::Shutdown();
}
