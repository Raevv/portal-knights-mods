#include "menu.h"

#include "catalog.h"
#include "logger.h"
#include "tab.h"

namespace menu {
namespace {
bool g_started = false;
}

void Start(const std::vector<LoadedMod>& mods, const std::wstring& configFolder) {
    for (const LoadedMod& m : mods) {
        std::string name = m.info.name ? m.info.name : "";
        if (name.empty()) for (wchar_t c : m.fileName) name += c < 128 ? (char)c : '?';
        if (catalog::Add(m.hModule, name.c_str())) LOG_INFO("[Mods tab] %s added its settings.", name.c_str());
    }
    catalog::Start(configFolder);
    g_started = true;
    if (tab::Install()) LOG_INFO("[Mods tab] Ready: %zu mod(s) in Settings > Mods.", catalog::Mods().size());
    else LOG_WARN("[Mods tab] No tab. The mods work, and their settings are still in mods\\config.");
}

void Stop() {
    if (!g_started) return;
    g_started = false;
    tab::Remove();
    catalog::Stop();
}

}  // namespace menu
