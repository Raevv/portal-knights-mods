// Watches FUN_140578d80, which draws the list of recipes on every frame while
// the crafting menu is open. The game draws it first, then we
// copy the selected recipe. Nothing is changed.
//
//   context + FB8 = data, + FC0 = player; D = data + (player & 3) * 71E0
//   [D + 240] = recipe registry: [[registry]] = array, [registry] + 8 = count
//   menu + 1B8 = tab, + A1C0 = number of listed recipes, + A2B0 + tab * 2 = selected recipe
//   menu + A430 = details, + 4C right station
//   recipe: + 0 item, + 4 quantity made, + E upgrade, + 38 hash, + 18 used ingredients, + 20 their
//     count, + 28 items that must be present, + 30 their count
#include "recipes.h"

#include <windows.h>

#include "chests.h"
#include "menu_counts.h"
#include "hooks.h"

namespace recipes {
namespace {

using MenuFn = void (*)(void* context, void* menu, char force);
MenuFn g_menu = nullptr;

SRWLOCK g_lock = SRWLOCK_INIT;
Recipe g_last;
ULONGLONG g_when = 0;  // last frame with a selected recipe

template <class T> bool Read(uintptr_t address, T& out) {
    SIZE_T got = 0;
    return address >= 0x10000 &&
           ReadProcessMemory(GetCurrentProcess(), (const void*)address, &out, sizeof(T), &got) && got == sizeof(T);
}
bool ReadPointer(uintptr_t address, uintptr_t& out) {
    return Read(address, out) && out >= 0x10000 && (out & 7) == 0;
}

bool AppendText(Recipe& r, uintptr_t recipe, uintptr_t list_, uintptr_t count_, bool used) {
    uint32_t n;
    uintptr_t p;
    if (!Read(recipe + count_, n)) return false;
    if (n == 0) return true;
    if (r.count_ + n > kMaxIngredients || !Read(recipe + list_, p)) return false;
    for (uint32_t i = 0; i < n; ++i) {
        struct { uint32_t hash; uint16_t quantity, unknown; } stack;
        if (!Read(p + i * 8, stack)) return false;
        r.ingredients[r.count_++] = {stack.hash, stack.quantity, used};
    }
    return true;
}

bool CopyInto(void* context, uintptr_t menu, Recipe& r) {
    int32_t tab;
    uint64_t listed;
    uint16_t number_;
    uint8_t station;
    uint32_t player;
    if (!Read((uintptr_t)context + 0xFC0, player) || !chests::RightPlayer(player)) return false;
    if (!Read(menu + 0x1B8, tab) || tab < 0 || tab >= 0x1B || !Read(menu + 0xA1C0, listed) || !listed ||
        !Read(menu + 0xA2B0 + tab * 2, number_) || number_ == 0xFFFF)
        return false;
    const uintptr_t recipe = AddressOf((uintptr_t)context, number_);
    if (!ReadRecipe(recipe, r) || !Read(menu + 0xA430 + 0x4C, station)) return false;
    r.number_ = number_;
    r.station = station != 0;
    r.enoughInBackpack = menu_counts::EnoughInBackpack(context, recipe);
    return true;
}

void OnMenu(void* context, void* menu, char force) {
    hooks::Passing round;
    // Before AND after: the click on "Craft" is sent during the call, and the selected
    // recipe can change during the call too.
    Recipe r;
    auto addNote = [&] {
        r = Recipe();
        if (!CopyInto(context, (uintptr_t)menu, r)) return;
        AcquireSRWLockExclusive(&g_lock);
        g_last = r;
        g_when = GetTickCount64();
        ReleaseSRWLockExclusive(&g_lock);
    };
    addNote();
    g_menu(context, menu, force);
    addNote();
}

}  // namespace

uintptr_t AddressOf(uintptr_t context, uint16_t number_) {
    uint32_t player, count_;
    uintptr_t data_, access, registry_, array, box, recipe;
    return Read(context + 0xFC0, player) && ReadPointer(context + 0xFB8, data_) &&
                   ReadPointer(data_ + (player & 3) * 0x71E0 + 0x240, access) && ReadPointer(access, registry_) &&
                   ReadPointer(registry_, array) && Read(registry_ + 8, count_) && number_ < count_ &&
                   ReadPointer(array + number_ * 8, box) && ReadPointer(box, recipe)
               ? recipe : 0;
}

bool ReadRecipe(uintptr_t addr, Recipe& r) {
    uint8_t upgrade;
    r.count_ = 0;
    if (!addr || !Read(addr, r.item) || !Read(addr + 4, r.made) || !Read(addr + 0xE, upgrade) ||
        !Read(addr + 0x38, r.hash))
        return false;
    r.upgrade = upgrade != 0;
    return AppendText(r, addr, 0x18, 0x20, true) && AppendText(r, addr, 0x28, 0x30, false);
}

bool Install() {
    return hooks::Hook("crafting menu",
        "40 55 48 8D AC 24 10 FC FF FF B8 F0 04 00 00 E8 ?? ?? ?? ?? 48 2B E0 48 8B 81 00 03 00 00 0F 57 C0 "
        "48 89 9C 24 10 05 00 00 48 8B DA 48 89 B4 24 E8 04 00 00",
        (void*)&OnMenu, (void**)&g_menu) != nullptr;
}

bool Selection(Recipe& out) {
    AcquireSRWLockShared(&g_lock);
    out = g_last;
    const bool recent = g_when != 0 && GetTickCount64() - g_when < 400;
    ReleaseSRWLockShared(&g_lock);
    return recent;
}

}  // namespace recipes
