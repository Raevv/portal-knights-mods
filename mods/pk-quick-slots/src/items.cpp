#include "items.h"

#include <algorithm>
#include <iterator>

namespace items {
namespace {

constexpr uint32_t kConsumable = 0x4475F095;                     // category
constexpr uint32_t kIsAttack = 4, kInstantUse = 16;              // ItemConfigFlags
constexpr uint32_t kRocket = 0xF70CC596;                         // the only scroll without kIsAttack
constexpr uint32_t kHeld[] = {0xDB9127A7, 0x09CFEF15, 0xC989F67B};  // teleportation, experience, rift stability

// From the weakest to the strongest. Identifiers of the game, 0 = end.
constexpr uint32_t kFamilies[][5] = {
    {0x49943DEF, 0x1FD23524, 0x54FB6A88, 0x4F4C0F13, 0},  // health: minor, regular, strong, mighty
    {0x35705CD4, 0x7B044CD2, 0x452D5C85, 0xDD15AA68, 0},  // mana: minor, regular, strong, mighty
    {0x59505F07, 0x0E9889F9, 0},                          // swiftness I, II
    {0x5E57C765, 0xA3F631B5, 0x50703998, 0},              // wisp in a bottle I, II, III
};

}  // namespace

Use UseOf(uint32_t hash, uint32_t category, uint32_t flags) {
    if (category != kConsumable) return Use::None;
    if (std::find(std::begin(kHeld), std::end(kHeld), hash) != std::end(kHeld)) return Use::Held;
    // Without kIsAttack: title deeds of islands and the like, too easy to use by mistake.
    if ((flags & kInstantUse) && ((flags & kIsAttack) || hash == kRocket)) return Use::Direct;
    return Use::None;
}

int Total(const std::vector<Stack>& stacks, uint32_t hash) {
    int n = 0;
    for (const Stack& s : stacks) n += s.hash == hash ? s.count : 0;
    return n;
}

int StackToUse(const std::vector<Stack>& stacks, uint32_t hash, Use use) {
    const Stack* best = nullptr;
    for (const Stack& s : stacks) {
        if (s.hash != hash || s.count <= 0) continue;
        const bool favorite = s.hotbar == (use == Use::Held), bestFavorite = best && best->hotbar == (use == Use::Held);
        if (!best || (favorite != bestFavorite ? favorite : s.count < best->count)) best = &s;
    }
    return best ? best->slot : -1;
}

uint32_t Replacement(const std::vector<Stack>& stacks, uint32_t hash) {
    for (const auto& family : kFamilies) {
        const int size = (int)(std::find(std::begin(family), std::end(family), 0u) - std::begin(family));
        const int at = (int)(std::find(family, family + size, hash) - family);
        if (at == size) continue;
        for (int i = at + 1; i < size; ++i) if (Total(stacks, family[i]) > 0) return family[i];
        for (int i = at - 1; i >= 0; --i) if (Total(stacks, family[i]) > 0) return family[i];
    }
    return 0;
}

}  // namespace items
