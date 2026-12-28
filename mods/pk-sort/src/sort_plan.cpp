#include "sort_plan.h"

#include <algorithm>
#include <cstring>
#include <iterator>
#include <map>
#include <numeric>

namespace sort_plan {
namespace {

struct Category { uint32_t hash; int group; };
enum { kWeapons, kTools, kArmor, kSpells, kPotions, kIngredients, kCrops, kBlocks, kStations, kFurniture,
       kBooks, kQuests, kCompanions, kAppearance, kOther, kGroups };
const char* const kGroupNames[kGroups] = {"Weapons", "Tools", "Armor", "Spells", "Potions", "Ingredients", "Crops",
                                          "Blocks", "Stations", "Furniture", "Books", "Quests", "Companions",
                                          "Appearance", "Other"};

// The game gives each item a category, a subcategory and a catalogue section, all
// stored as hashes. Inside a group, items follow the order of this list.
const Category kCategories[] = {
    {0x6933A7E6, kWeapons}, {0xC1BE53E4, kWeapons}, {0x6396F57C, kWeapons},
    {0x20F33ED1, kTools},
    // General armor, then the armor sets of each class.
    {0xBF27FEFC, kArmor}, {0x083A7743, kArmor}, {0x985DFFF9, kArmor}, {0x1FE90ECC, kArmor}, {0xC77C25C3, kArmor},
    {0xAB1DEEE8, kArmor}, {0x331D3B40, kArmor}, {0xDCEABBCB, kArmor}, {0x0E1FAF89, kArmor}, {0x30515933, kArmor},
    {0x7E1280ED, kArmor},
    {0x5E3DE477, kSpells}, {0xD27657EE, kSpells}, {0x1FE12DCE, kSpells},
    {0x4475F095, kPotions},  // potions, food and other consumables
    {0x6BAF7870, kIngredients},
    {0x831B9722, kBlocks}, {0xCEF3B29C, kBlocks},
    {0xB4484B36, kStations},
    {0x665DDAB3, kFurniture}, {0x07AD30C0, kFurniture},
    {0xC11AFC41, kBooks}, {0x377D737D, kBooks},
    {0x4317F817, kQuests}, {0xCACED8EB, kQuests}, {0xFF4FE35D, kQuests},
    {0xE4529B85, kCompanions}, {0x3AE9FA03, kCompanions},
    {0x369E1477, kAppearance}};
// Many items have no category, but a catalogue section.
constexpr uint32_t kNoCategory = 0x7FA71ABA;
const Category kSections[] = {
    {0xAB030D72, kCrops},  // seeds and plants
    {0x20F33ED1, kPotions},
    {0x1A6B0F5D, kFurniture}, {0x0BB6ED37, kFurniture}, {0x665DDAB3, kFurniture}};
constexpr int kCategoryCount = (int)std::size(kCategories), kSectionCount = (int)std::size(kSections);
constexpr int kRecipeRank = kCategoryCount + kSectionCount, kUnknownRank = kRecipeRank + 1;

int CategoryRank(const ItemInfo& item) {
    for (int i = 0; i < kCategoryCount; ++i)
        if (kCategories[i].hash == item.category) return i;
    if (item.category != kNoCategory) return kUnknownRank;
    if (item.recipe) return kRecipeRank;
    for (int i = 0; i < kSectionCount; ++i)
        if (kSections[i].hash == item.catalogue) return kCategoryCount + i;
    return kUnknownRank;
}

bool SameSlot(inventory::InvSlot a, inventory::InvSlot b) { return a.id == b.id && (a.id == inventory::kEmpty || a.value_ == b.value_); }

}  // namespace

const char* const kDefaultOrder =
    "Weapons, Tools, Armor, Spells, Potions, Ingredients, Crops, Blocks, Stations, Furniture, Books, Quests, "
    "Companions, Appearance, Other";

int GroupOf(const ItemInfo& item) {
    const int r = CategoryRank(item);
    if (r < kCategoryCount) return kCategories[r].group;
    if (r < kRecipeRank) return kSections[r - kCategoryCount].group;
    return r == kRecipeRank ? kBooks : kOther;
}
const char* GroupName(int group_) { return kGroupNames[group_]; }

Order ReadOrder(const char* text_) {
    Order o;
    o.rank.assign(kGroups, -1);
    int rank = 0;
    std::string word;
    for (const char* p = text_;; ++p) {
        if (*p && *p != ',') { word += *p; continue; }
        const size_t a = word.find_first_not_of(" \t"), b = word.find_last_not_of(" \t");
        word = a == std::string::npos ? "" : word.substr(a, b - a + 1);
        if (!word.empty()) {
            int g = 0;
            while (g < kGroups && _stricmp(kGroupNames[g], word.c_str()) != 0) ++g;
            if (g == kGroups) o.unknownNames += (o.unknownNames.empty() ? "" : ", ") + word;
            else if (o.rank[g] < 0) o.rank[g] = rank++;
        }
        word.clear();
        if (!*p) break;
    }
    for (int& r : o.rank)  // missing groups: at the end, in the normal order
        if (r < 0) r = rank++;
    return o;
}

Plan Compute(const inventory::InvSlot* slots_, int count_, const Order& order_, Lookup lookup) {
    Plan plan;
    std::vector<inventory::InvSlot> state_(slots_, slots_ + count_);
    std::map<uint16_t, ItemInfo> infos;
    auto refuse = [&](int i, const char* reason_) {
        plan.refusal = "slot " + std::to_string(i + 1) + ": " + reason_;
        return plan;
    };
    for (int i = 0; i < count_; ++i) {
        const inventory::InvSlot c = state_[i];
        if (c.id == inventory::kEmpty) { state_[i].value_ = 0; continue; }
        ItemInfo& f = infos[inventory::ItemNumber(c)];
        if (f.maxStack == 0 && (!lookup(inventory::ItemNumber(c), f) || f.maxStack == 0)) return refuse(i, "sheet not readable");
        if (inventory::IsUnique(c)) continue;
        if (c.value_ == 0) return refuse(i, "zero quantity");
        // A swap would lose the excess.
        if (c.value_ > f.maxStack) return refuse(i, "stack larger than the game's limit");
    }

    // 1. Merge: the last incomplete stack completes the first one.
    for (int target_ = 0; target_ < count_; ++target_) {
        if (state_[target_].id == inventory::kEmpty || inventory::IsUnique(state_[target_])) continue;
        const uint16_t max = infos[state_[target_].id].maxStack;
        for (int source = count_ - 1; source > target_ && state_[target_].value_ < max; --source) {
            if (state_[source].id != state_[target_].id || state_[source].value_ >= max) continue;
            const uint16_t n = std::min<uint16_t>(state_[source].value_, max - state_[target_].value_);
            state_[target_].value_ += n;
            state_[source].value_ -= n;
            if (state_[source].value_ == 0) state_[source].id = inventory::kEmpty;
            plan.moves.push_back({source, target_, false});
        }
    }
    plan.merges = (int)plan.moves.size();

    // 2. Final order: group, category, item number, then the largest stacks.
    plan.result = state_;
    std::stable_sort(plan.result.begin(), plan.result.end(), [&](inventory::InvSlot a, inventory::InvSlot b) {
        const bool va = a.id == inventory::kEmpty, vb = b.id == inventory::kEmpty;
        if (va || vb) return !va && vb;
        const uint16_t na = inventory::ItemNumber(a), nb = inventory::ItemNumber(b);
        const ItemInfo &x = infos.at(na), &y = infos.at(nb);
        const int gx = order_.rank[GroupOf(x)], gy = order_.rank[GroupOf(y)];
        if (gx != gy) return gx < gy;
        const int cx = CategoryRank(x), cy = CategoryRank(y);
        if (cx != cy) return cx < cy;
        if (x.subcategory != y.subcategory) return x.subcategory < y.subcategory;
        if (x.catalogue != y.catalogue) return x.catalogue < y.catalogue;
        if (na != nb) return na < nb;
        if (a.id != b.id) return a.id < b.id;
        // Identical unique items: their current order is kept.
        return !inventory::IsUnique(a) && a.value_ > b.value_;
    });

    // 3. Moves: the slots are filled one by one, from first to last.
    for (int i = 0; i < count_; ++i) {
        const inventory::InvSlot wanted = plan.result[i];
        if (SameSlot(state_[i], wanted)) continue;
        int j = -1;
        for (int k = i + 1; k < count_; ++k) {
            if (!SameSlot(state_[k], wanted) || SameSlot(plan.result[k], state_[k])) continue;
            if (j < 0) j = k;
            if (SameSlot(plan.result[k], state_[i])) { j = k; break; }  // settles two slots at once
        }
        if (j < 0) { plan.refusal = "internal calculation error"; return plan; }
        // Same item: stacking the full stack onto the incomplete one swaps them.
        const bool swap_ = state_[i].id != inventory::kEmpty && (state_[i].id != state_[j].id || inventory::IsUnique(state_[i]));
        std::swap(state_[i], state_[j]);
        plan.moves.push_back({j, i, swap_});
    }
    return plan;
}

}  // namespace sort_plan
