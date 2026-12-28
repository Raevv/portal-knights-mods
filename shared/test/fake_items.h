// Made-up items for the tests. Nothing here comes from the game's files: only
// the category hashes match the real ones, so that the groups can be checked.
#pragma once
#include <cstdint>
#include <vector>

struct Item {
    uint32_t hash;
    uint16_t number, maxStack;
    uint32_t category, subcategory, catalogue, recipe;
};

constexpr int kItemCount = 3166;
constexpr uint32_t kNoCategory = 0x7FA71ABA;
constexpr uint32_t kWeaponCategory = 0x6933A7E6, kToolCategory = 0x20F33ED1, kBlockCategory = 0x831B9722;
constexpr uint32_t kIngredientCategory = 0x6BAF7870, kPotionCategory = 0x4475F095;

inline const Item* FindItemByNumber(uint16_t number) {
    static const std::vector<Item> items = [] {
        const uint32_t categories[] = {kWeaponCategory, 0xBF27FEFC, kBlockCategory, kIngredientCategory, kPotionCategory,
                                       0x665DDAB3, 0xE4529B85, kNoCategory, 0x369E1477, 0xB4484B36, 0xC11AFC41};
        const uint16_t stacks[] = {1, 10, 50, 200, 400};
        std::vector<Item> v;
        for (uint32_t i = 0; i < (uint32_t)kItemCount; ++i)
            v.push_back({(i + 1) * 2654435761u, (uint16_t)i, stacks[i % 5], categories[i % 11], i % 7, i % 3, 0});
        auto set = [&](int i, uint16_t maxStack, uint32_t category) { v[i].maxStack = maxStack; v[i].category = category; };
        set(9, 1, kWeaponCategory);
        set(50, 99, 0x12345678);  // unknown category
        set(199, 200, kIngredientCategory);
        set(316, 50, 0x665DDAB3);
        set(579, 400, kBlockCategory);
        set(922, 50, kPotionCategory);
        set(1001, 200, kIngredientCategory);
        set(1002, 50, kIngredientCategory);
        set(1704, 16, kToolCategory);
        set(2052, 400, kBlockCategory);
        return v;
    }();
    return number < items.size() ? &items[number] : nullptr;
}
