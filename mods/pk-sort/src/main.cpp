// PK Sort: writes the contents of the backpack to a log, watches the
// moves made with the mouse, writes the planned order, and
// sorts with a key (execution.cpp) or
// a button (button.cpp) when the backpack is open.
//
// A separate thread looks at the backpack twice per second. It never
// writes to the game's data. The hooks
// (watcher.cpp) note the parameters, then call the original function.
//
//   mods\logs\pk_sort_contents.txt: the backpack as it is now (rewritten)
//   mods\logs\pk_sort_plan.txt: the planned order (rewritten)
//   mods\config\pk_sort.ini: the order of the categories and the key
//   mods\config\pk_sort_button.png: the button image (optional)
//   mods\logs\pk_sort.log: the history of the changes
#include <windows.h>
#include <objbase.h>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <string>

#include "PKMod.h"
#include "button.h"
#include "watcher.h"
#include "execution.h"
#include "logger.h"
#include "settings.h"
#include "inventory.h"
#include "sort_plan.h"

namespace {

constexpr DWORD kPause = 500;  // milliseconds between two reads

HANDLE g_stop = nullptr, g_thread = nullptr;
std::wstring g_contentPath, g_sortPath, g_imagePath;
settings::Settings g_settings;

void Add(std::string& s, const char* format, ...) {
    char line[512];
    va_list args;
    va_start(args, format);
    vsnprintf(line, sizeof(line), format, args);
    va_end(args);
    s += line;
}

std::string Describe(inventory::InvSlot c) {
    if (inventory::IsEmpty(c)) return "empty";
    std::string s;
    inventory::ItemSheet f;
    if (!inventory::ReadSheet(inventory::ItemNumber(c), f)) {
        Add(s, "%d x item #%u (sheet not readable)", inventory::QuantityOf(c), inventory::ItemNumber(c));
        return s;
    }
    Add(s, "%d / %u  item #%u  [%s]", inventory::QuantityOf(c), f.maxStack, inventory::ItemNumber(c),
        sort_plan::GroupName(sort_plan::GroupOf(f)));
    if (inventory::IsUnique(c)) Add(s, ", unique item n%u", c.value_);
    if (!inventory::IsUnique(c) && c.value_ > f.maxStack) s += "  WARNING: above the maximum stack";
    return s;
}

std::string Report(const inventory::Inventory& inv) {
    std::string s;
    int index = 0;
    for (int z = 0; z < inventory::kZones; ++z) {
        if (inv.zones[z] == 0) continue;
        int used = 0;
        for (int i = 0; i < inv.zones[z]; ++i) used += !inventory::IsEmpty(inv.slots_[index + i]);
        Add(s, "\r\n== %s: %d slot(s), %d used ==\r\n", inventory::kZoneName[z], inv.zones[z], used);
        for (int i = 0; i < inv.zones[z]; ++i, ++index)
            Add(s, "slot %2d: %s\r\n", i + 1, Describe(inv.slots_[index]).c_str());
    }
    return s;
}

std::string Short(inventory::InvSlot c) {
    if (inventory::IsEmpty(c)) return "empty";
    return std::to_string(inventory::QuantityOf(c)) + " x " + inventory::ItemName(inventory::ItemNumber(c));
}

std::string SortReport(const inventory::Inventory& inv) {
    const sort_plan::Order& order = g_settings.order_;
    const int count = inv.zones[0];  // the backpack only
    const sort_plan::Plan plan = sort_plan::Compute(inv.slots_, count, order, inventory::ReadSheet);
    std::string s = "PLANNED ORDER: this file is a calculation, it moves nothing.\r\n";
    if (!order.unknownNames.empty()) Add(s, "Setting \"Order\": unknown group(s), ignored: %s\r\n", order.unknownNames.c_str());
    if (!plan.refusal.empty()) {
        Add(s, "\r\nSORT REFUSED. Backpack, %s\r\n", plan.refusal.c_str());
        return s;
    }
    s += "\r\n== Backpack after sorting ==\r\n";
    int group = -1, used = 0;
    for (int i = 0; i < count; ++i) {
        const inventory::InvSlot c = plan.result[i];
        if (inventory::IsEmpty(c)) continue;
        sort_plan::ItemInfo f;
        inventory::ReadSheet(inventory::ItemNumber(c), f);
        const int g = sort_plan::GroupOf(f);
        if (g != group) Add(s, "-- %s --\r\n", sort_plan::GroupName(g));
        group = g;
        ++used;
        Add(s, "slot %2d: %s\r\n", i + 1, Short(c).c_str());
    }
    Add(s, "%d empty slot(s) at the end.\r\n", count - used);

    Add(s, "\r\n== Planned moves: %d, including %d to merge stacks ==\r\n", (int)plan.moves.size(),
        plan.merges);
    std::vector<inventory::InvSlot> now(inv.slots_, inv.slots_ + count);
    for (size_t i = 0; i < plan.moves.size(); ++i) {
        const sort_plan::Move& m = plan.moves[i];
        Add(s, "%2d. slot %d -> slot %d, %s\r\n", (int)i + 1, m.source + 1, m.target_ + 1,
            m.swap_ ? "swap" : (int)i < plan.merges ? "merge" : "move");
    }
    s += "\r\n== Current backpack ==\r\n";
    for (int i = 0; i < count; ++i)
        if (!inventory::IsEmpty(now[i])) Add(s, "slot %2d: %s\r\n", i + 1, Short(now[i]).c_str());
    return s;
}

void WriteFileText(const std::wstring& path, const std::string& report) {
    SYSTEMTIME t;
    GetLocalTime(&t);
    std::string s = "\xEF\xBB\xBF";  // so that Notepad reads special characters correctly
    Add(s, "Contents at %02u:%02u:%02u\r\n", t.wHour, t.wMinute, t.wSecond);
    s += report;
    HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS,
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

// "Backpack, slot 3" from the slot number in the whole inventory.
std::string Place(const inventory::Inventory& inv, int index) {
    std::string s;
    for (int z = 0; z < inventory::kZones; ++z) {
        if (index < inv.zones[z]) {
            Add(s, "%s, slot %d", inventory::kZoneName[z], index + 1);
            break;
        }
        index -= inv.zones[z];
    }
    return s;
}

void LoadSettings() {
    g_settings = settings::ReadNow();
    execution::Adjust(g_settings);
    button::Adjust(g_settings);
    if (!g_settings.key) LOG_WARN("Setting Key=%s not recognized: F1 to F12, A to Z or 0 to 9.", g_settings.keyText.c_str());
    LOG_INFO("Settings: key %s, sorting %s.", g_settings.keyText.c_str(), g_settings.enabled ? "enabled" : "DISABLED (Enabled=0)");
}

bool Same(const inventory::Inventory& a, const inventory::Inventory& b) {
    return a.count_ == b.count_ && memcmp(a.zones, b.zones, sizeof(a.zones)) == 0 &&
           memcmp(a.slots_, b.slots_, a.count_ * sizeof(inventory::InvSlot)) == 0;
}

DWORD WINAPI Watch(void*) {
    static inventory::Inventory previous, now, logged;
    bool havePrevious = false, haveLogged = false;
    std::string error;
    FILETIME configTime = settings::FileDate();
    bool newConfig = false;
    const bool com = SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED));  // to read the image
    button::FollowImage(g_imagePath);
    while (WaitForSingleObject(g_stop, kPause) == WAIT_TIMEOUT) {
        button::FollowImage(g_imagePath);
        watcher::WriteEvents();
        execution::Monitor();
        const FILETIME date = settings::FileDate();
        if (CompareFileTime(&date, &configTime) != 0) {
            configTime = date;
            newConfig = true;
            LoadSettings();
        }
        if (!inventory::ReadNow(now)) {
            if (haveLogged) LOG_INFO("No backpack (menu or loading).");
            havePrevious = haveLogged = false;
            if (error != inventory::LastError()) {  // one line per step, not one per read
                error = inventory::LastError();
                LOG_INFO("Reading the backpack: %s.", error.c_str());
            }
            continue;
        }
        error.clear();
        // The game may be changing the backpack during the read: we only
        // write what was read twice in a row with the same result.
        const bool stable = havePrevious && Same(previous, now);
        previous = now;
        havePrevious = true;
        if (!stable) continue;
        if (haveLogged && Same(logged, now)) {
            if (newConfig) WriteFileText(g_sortPath, SortReport(now));
            newConfig = false;
            continue;
        }

        const std::string report = Report(now);
        if (!haveLogged || logged.count_ != now.count_ || memcmp(logged.zones, now.zones, sizeof(now.zones))) {
            LOG_INFO("Backpack found: %d slots in all.", now.count_);
            // Line by line: the log cuts messages that are too long.
            for (size_t at = 0; at < report.size();) {
                const size_t end = report.find("\r\n", at);
                if (end > at) LOG_INFO("%s", report.substr(at, end - at).c_str());
                at = end + 2;
            }
        } else {
            for (int i = 0; i < now.count_; ++i)
                if (memcmp(&logged.slots_[i], &now.slots_[i], sizeof(inventory::InvSlot)) != 0)
                    LOG_INFO("%s: %s  ->  %s", Place(now, i).c_str(), Describe(logged.slots_[i]).c_str(),
                             Describe(now.slots_[i]).c_str());
        }
        WriteFileText(g_contentPath, "Reading: quantity / maximum stack  item  [group]\r\n" + report);
        WriteFileText(g_sortPath, SortReport(now));
        newConfig = false;
        logged = now;
        haveLogged = true;
    }
    if (com) CoUninitialize();
    return 0;
}

}  // namespace

PK_MOD_EXPORT void PK_GetModInfo(PKModInfo* info) {
    if (!info) return;
    info->name        = "PK Sort";
    info->version     = "0.9.0";
    info->author      = "Raevv";
    info->description = "Sorts your backpack by category with a key or a button.";
}

PK_MOD_EXPORT bool PK_ModInit() {
    Logger::Initialize(false, "pk_sort.log");
    LOG_INFO("PK Sort 0.9.0: starting.");
    if (!inventory::Init()) return false;

    wchar_t path[MAX_PATH] = {0};
    GetModuleFileNameW(nullptr, path, MAX_PATH);
    std::wstring game = path;
    game = game.substr(0, game.find_last_of(L"\\/"));
    CreateDirectoryW((game + L"\\mods\\config").c_str(), nullptr);
    g_contentPath = game + L"\\mods\\logs\\pk_sort_contents.txt";
    g_sortPath = game + L"\\mods\\logs\\pk_sort_plan.txt";
    g_imagePath = game + L"\\mods\\config\\pk_sort_button.png";
    settings::Prepare(game + L"\\mods\\config\\pk_sort.ini");
    LoadSettings();

    if (!watcher::Install() || !execution::Install(inventory::ReadSheet))
        LOG_WARN("Setup incomplete: sorting is not possible. Reading the backpack continues.");
    else if (!button::Install())
        LOG_WARN("No button. The key still works.");
    g_stop = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (g_stop) g_thread = CreateThread(nullptr, 0, &Watch, nullptr, 0, nullptr);
    if (!g_thread) {
        LOG_ERROR("Could not start (error %lu).", GetLastError());
        return false;
    }
    LOG_INFO("Waiting for a world.");
    return true;
}

PK_MOD_EXPORT void PK_ModShutdown() {
    button::Remove();
    watcher::Remove();
    if (g_thread) {
        SetEvent(g_stop);
        WaitForSingleObject(g_thread, 2000);
        CloseHandle(g_thread);
        g_thread = nullptr;
    }
    LOG_INFO("Stopped.");
    Logger::Shutdown();
}
