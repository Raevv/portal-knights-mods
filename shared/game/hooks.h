// Placing and removing hooks, shared by the whole mod.
//
// Never hook a function already taken by PK Sort: the 2nd mod
// loaded would no longer recognize its signature.
#pragma once
#include <atomic>

namespace hooks {

// Returns the address of the hooked function, nullptr on failure (noted in the log).
void* Hook(const char* name_, const char* pattern, void* hookFn, void** original);
void Remove();  // waits for the end of the hooks in progress

// Create at the start of each hook.
extern std::atomic<int> g_inProgress;
struct Passing {
    Passing() { ++g_inProgress; }
    ~Passing() { --g_inProgress; }
};

}  // namespace hooks
