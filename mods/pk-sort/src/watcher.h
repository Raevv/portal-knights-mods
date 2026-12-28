// Watches item moves. Notes the parameters, then lets
// the game do exactly what it was going to do. Changes and starts nothing.
#pragma once
#include <atomic>
#include <cstdint>

namespace watcher {

// Move request, as the game stores it (12 bytes).
struct Transfer {
    uint16_t sourceEntity, sourceSlot, targetEntity, targetSlot;
    uint8_t swap_, unknown;  // 1 = swap, 0 = stack
    uint16_t quantity;         // 0xFFFF = the whole stack
};
static_assert(sizeof(Transfer) == 12, "size of a request");

bool Install();
void Remove();

// Places a hook. Returns the address of the function, or nullptr on failure.
void* Hook(const char* name_, const char* pattern, void* hookFn, void** original);

// Create at the start of each hook: Remove() waits until they are done.
extern std::atomic<int> g_inProgress;
struct Passing {
    Passing() { ++g_inProgress; }
    ~Passing() { --g_inProgress; }
};

// The game's "request" function, and milliseconds since its last call.
void* RequestAddress();
uint64_t SinceLastRequest();
uint64_t RequestCount();  // since launch, from any source

// Writes what was seen to the log. Call outside the game's threads.
void WriteEvents();

}  // namespace watcher
