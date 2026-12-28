#include "hooks.h"

#include <windows.h>

#include "signature.h"
#include "MinHook.h"
#include "logger.h"

namespace hooks {

std::atomic<int> g_inProgress{0};

void* Hook(const char* name_, const char* pattern, void* hookFn, void** original) {
    void* target_ = FindSignature(name_, pattern);
    if (!target_) return nullptr;
    MH_STATUS st = MH_Initialize();
    if (st == MH_ERROR_ALREADY_INITIALIZED) st = MH_OK;
    if (st == MH_OK) st = MH_CreateHook(target_, hookFn, original);
    if (st == MH_OK) st = MH_EnableHook(target_);
    if (st == MH_OK) return target_;
    LOG_ERROR("Cannot hook \"%s\": %s.", name_, MH_StatusToString(st));
    return nullptr;
}

void Remove() {
    MH_DisableHook(MH_ALL_HOOKS);
    for (int i = 0; i < 100 && g_inProgress > 0; ++i) Sleep(5);
    if (g_inProgress == 0) MH_Uninitialize();
}

}  // namespace hooks
