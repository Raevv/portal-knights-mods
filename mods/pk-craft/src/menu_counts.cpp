// Two hooks, which only change what the menu shows:
//   FUN_1404c7ed0(context, recipe): enough ingredients? (0 = grayed out recipe)
//   FUN_1405cbc90(context, details, number): quantities shown, details + 40
// The server always checks the real backpack again when crafting.
#include "menu_counts.h"

#include <windows.h>
#include <algorithm>

#include "chests.h"
#include "hooks.h"
#include "recipes.h"

namespace menu_counts {
namespace {

using IngredientsFn = uint64_t (*)(void* context, void* recipe);
using DetailsFn = void (*)(void* context, void* details, uint32_t number_);
IngredientsFn g_ingredients = nullptr;
DetailsFn g_details = nullptr;

SRWLOCK g_lock = SRWLOCK_INIT;
Stock g_stock;
std::atomic<bool> g_emptySlot{true};

template <class T> bool ReadNow(uintptr_t addr, T& out) {
    SIZE_T readOk = 0;
    return addr >= 0x10000 &&
           ReadProcessMemory(GetCurrentProcess(), (const void*)addr, &out, sizeof(T), &readOk) && readOk == sizeof(T);
}

int InChests(uint32_t hash) {
    AcquireSRWLockShared(&g_lock);
    const auto it = g_stock.find(hash);
    const int n = it == g_stock.end() ? 0 : it->second;
    ReleaseSRWLockShared(&g_lock);
    return n;
}

// Array of quantities kept by the game: [D + 288], count [D + 290], stride [D + 298].
bool InBackpack(uintptr_t context, uint32_t hash, int& n) {
    uintptr_t data_, array;
    uint64_t count_, step;
    uint32_t player;
    uint16_t number_, value_ = 0;
    if (!ReadNow(context + 0xFC0, player) || !ReadNow(context + 0xFB8, data_)) return false;
    const uintptr_t d = data_ + (player & 3) * 0x71E0;
    if (!ReadNow(d + 0x288, array) || !array || !ReadNow(d + 0x290, count_) || !ReadNow(d + 0x298, step) || step > 0x1000 ||
        !chests::NumberFromHash(hash, number_))
        return false;
    if (number_ < count_ && !ReadNow(array + number_ * step, value_)) return false;
    n = value_;
    return true;
}

bool ForUs(void* context) {
    uint32_t player;
    return !g_emptySlot && ReadNow((uintptr_t)context + 0xFC0, player) && chests::RightPlayer(player);
}

uint64_t OnIngredients(void* context, void* recipe) {
    hooks::Passing round;
    const uint64_t r = g_ingredients(context, recipe);
    if ((r & 0xFF) || !ForUs(context)) return r;
    recipes::Recipe x;
    // A station upgrade takes another path: we let the game handle it.
    if (!recipes::ReadRecipe((uintptr_t)recipe, x) || x.upgrade || x.count_ == 0) return r;
    for (int i = 0; i < x.count_; ++i) {
        const recipes::Ingredient& g = x.ingredients[i];
        int inventory;
        if (!InBackpack((uintptr_t)context, g.hash, inventory) || inventory + InChests(g.hash) < g.quantity) return r;
    }
    return (r & ~0xFFull) | 1;
}

void OnDetails(void* context, void* details, uint32_t number_) {
    hooks::Passing round;
    g_details(context, details, number_);
    recipes::Recipe x;
    if (!ForUs(context) || (number_ & 0xFFFF) == 0xFFFF ||
        !recipes::ReadRecipe(recipes::AddressOf((uintptr_t)context, (uint16_t)number_), x) || x.upgrade)
        return;
    // The game just wrote these quantities to show them: we add the chests.
    uint16_t* displayed = (uint16_t*)((char*)details + 0x40);
    for (int i = 0, k = 0; i < x.count_ && k < 6; ++i)
        if (x.ingredients[i].used) {
            displayed[k] = (uint16_t)std::min(0xFFFF, displayed[k] + InChests(x.ingredients[i].hash));
            ++k;
        }
}

}  // namespace

bool Install() {
    return hooks::Hook("enough ingredients",
               "48 89 5C 24 10 48 89 6C 24 18 48 89 74 24 20 57 B8 20 00 00 00 E8 ?? ?? ?? ?? 48 2B E0 8B 81 C0 0F 00 00 "
               "48 8B F2 48 8B E9 85 C0 0F 84 ?? ?? ?? ?? 83 E0 03 4C 69 C0 E0 71 00 00",
               (void*)&OnIngredients, (void**)&g_ingredients) &&
           hooks::Hook("recipe details",
               "40 56 57 41 55 41 56 B8 48 00 00 00 E8 ?? ?? ?? ?? 48 2B E0 4C 8B F2 41 0F B7 F8 48 8B F1 44 8D 40 08 "
               "49 8B CE 33 D2",
               (void*)&OnDetails, (void**)&g_details);
}

void Publish(Stock stock) {
    AcquireSRWLockExclusive(&g_lock);
    g_stock.swap(stock);
    g_emptySlot = g_stock.empty();
    ReleaseSRWLockExclusive(&g_lock);
}

bool EnoughInBackpack(void* context, uintptr_t recipe) {
    return g_ingredients && (g_ingredients(context, (void*)recipe) & 0xFF);
}

}  // namespace menu_counts
