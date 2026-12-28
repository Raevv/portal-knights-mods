// Checks the sorting calculation on thousands of random backpacks, by replaying the
// moves with the rules of the game's server.
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <map>
#include <random>
#include <vector>

#include "fake_items.h"
#include "sort_plan.h"

using inventory::InvSlot;
static const InvSlot kNothing = {0xFFFF, 0};
static int g_failCount = 0;
static void Check(const char* name_, bool ok) {
    printf("%s %s\n", ok ? "OK   " : "FAIL ", name_);
    if (!ok) ++g_failCount;
}
static bool Lookup(uint16_t number, sort_plan::ItemInfo& f) {
    const Item* o = FindItemByNumber(number);
    if (!o) return false;
    f.maxStack = o->maxStack;
    f.category = o->category;
    f.subcategory = o->subcategory;
    f.catalogue = o->catalogue;
    f.recipe = o->recipe;
    return true;
}
static int Max(uint16_t number_) { sort_plan::ItemInfo f; Lookup(number_, f); return f.maxStack; }

// The game: "Put" fills the target up to the maximum stack and leaves the surplus.
static void PutInto(InvSlot& rest, InvSlot& target_) {
    if (rest.id == 0xFFFF || (target_.id != 0xFFFF && target_.id != rest.id)) return;
    if (rest.id & 0x8000) { if (target_.id == 0xFFFF) { target_ = rest; rest = kNothing; } return; }
    if (target_.id == 0xFFFF) target_ = {rest.id, 0};
    const uint16_t n = (uint16_t)std::min<int>(rest.value_, Max(rest.id) - target_.value_);
    target_.value_ += n;
    rest.value_ -= n;
    if (!rest.value_) rest = kNothing;
}
static void ServerRun(std::vector<InvSlot>& s, const sort_plan::Move& m) {
    InvSlot a = s[m.source];
    s[m.source] = kNothing;
    if (m.swap_) {
        InvSlot b = s[m.target_];
        s[m.target_] = kNothing;
        PutInto(a, s[m.target_]);
        PutInto(b, s[m.source]);  // a surplus would be lost, as in the game
    } else {
        PutInto(a, s[m.target_]);
        PutInto(a, s[m.source]);
    }
}
static std::map<uint32_t, int> Totals(const std::vector<InvSlot>& s) {
    std::map<uint32_t, int> t;
    for (InvSlot c : s) if (!inventory::IsEmpty(c)) t[(uint32_t)c.id << 16 | (inventory::IsUnique(c) ? c.value_ : 0)] += inventory::QuantityOf(c);
    return t;
}
static bool Equal(const std::vector<InvSlot>& a, const std::vector<InvSlot>& b) {
    for (size_t i = 0; i < a.size(); ++i)
        if (a[i].id != b[i].id || (a[i].id != 0xFFFF && a[i].value_ != b[i].value_)) return false;
    return a.size() == b.size();
}

int main() {
    const sort_plan::Order order_ = sort_plan::ReadOrder(sort_plan::kDefaultOrder);
    std::mt19937 rng(12345);
    auto random = [&](int n) { return (int)(rng() % (unsigned)n); };

    int wrong = 0, losses = 0, orderErrors = 0, stacks = 0, replayed = 0, useless = 0, refusal = 0, worst = 0;
    long long total = 0;
    const int kBackpacks = 60000;
    for (int n = 0; n < kBackpacks; ++n) {
        std::vector<InvSlot> s(40, kNothing);
        const int kinds = 1 + random(12), fullness = random(101);
        std::vector<uint16_t> picked;
        for (int i = 0; i < kinds; ++i) picked.push_back((uint16_t)random(3166));
        for (int i = 0; i < 40; ++i) {
            if (random(100) >= fullness) { s[i].value_ = (uint16_t)random(5); continue; }  // leftover of an old number
            const uint16_t id = picked[random(kinds)];
            const int max = Max(id);
            if (max == 1 && random(2)) s[i] = {(uint16_t)(id | 0x8000), (uint16_t)(40000 + i)};
            else s[i] = {id, (uint16_t)(random(3) ? 1 + random(max) : max)};
        }
        const sort_plan::Plan p = sort_plan::Compute(s.data(), 40, order_, Lookup);
        if (!p.refusal.empty()) { ++refusal; continue; }
        std::vector<InvSlot> after = s;
        for (const auto& m : p.moves) {
            if (m.source < 0 || m.source >= 40 || m.target_ < 0 || m.target_ >= 40 || m.source == m.target_) ++wrong;
            const std::vector<InvSlot> before = after;
            ServerRun(after, m);
            if (Totals(before) != Totals(after)) ++losses;  // no loss, even when stopping midway
            if (Equal(before, after)) ++useless;
        }
        if (!Equal(after, p.result)) ++wrong;
        std::map<uint16_t, int> incompletes;
        bool empty_ = false;
        for (int i = 0; i < 40; ++i) {
            if (after[i].id == 0xFFFF) { empty_ = true; continue; }
            if (empty_) ++orderErrors;
            if (!inventory::IsUnique(after[i]) && after[i].value_ < Max(after[i].id) && ++incompletes[after[i].id] > 1) ++stacks;
            if (i && after[i - 1].id != 0xFFFF) {
                sort_plan::ItemInfo a, b;
                Lookup(inventory::ItemNumber(after[i - 1]), a);
                Lookup(inventory::ItemNumber(after[i]), b);
                const int x = order_.rank[sort_plan::GroupOf(a)], y = order_.rank[sort_plan::GroupOf(b)];
                const uint16_t na = inventory::ItemNumber(after[i - 1]), nb = inventory::ItemNumber(after[i]);
                const bool sameKind = a.category == b.category && a.subcategory == b.subcategory && a.catalogue == b.catalogue;
                if (x > y || (sameKind && na > nb)) ++orderErrors;
            }
        }
        if (!sort_plan::Compute(after.data(), 40, order_, Lookup).moves.empty()) ++replayed;
        total += (long long)p.moves.size();
        worst = std::max(worst, (int)p.moves.size());
    }
    printf("%d backpacks, %.1f moves on average, %d at worst\n", kBackpacks, (double)total / kBackpacks, worst);
    Check("no normal backpack is refused", refusal == 0);
    Check("no item lost or created, at every move", losses == 0);
    Check("the announced result is the one obtained", wrong == 0);
    Check("order of the groups and items, empty slots at the end", orderErrors == 0);
    Check("a single incomplete stack per item", stacks == 0);
    Check("no move without effect", useless == 0);
    Check("sorting a sorted backpack does nothing", replayed == 0);

    InvSlot tooMany[2] = {{2052, 5}, {2052, 401}};
    Check("stack too large: refused", sort_plan::Compute(tooMany, 2, order_, Lookup).refusal.find("slot 2") == 0);
    InvSlot unknown[1] = {{5000, 1}};
    Check("sheet not readable: refused", !sort_plan::Compute(unknown, 1, order_, Lookup).refusal.empty());
    InvSlot zeroSlot[1] = {{2052, 0}};
    Check("zero quantity: refused", !sort_plan::Compute(zeroSlot, 1, order_, Lookup).refusal.empty());

    auto group = [](uint32_t category, uint32_t catalogue, uint32_t recipe) {
        sort_plan::ItemInfo f;
        f.category = category;
        f.catalogue = catalogue;
        f.recipe = recipe;
        return std::string(sort_plan::GroupName(sort_plan::GroupOf(f)));
    };
    Check("every known category has a group",
          group(kWeaponCategory, 0, 0) == "Weapons" && group(kToolCategory, 0, 0) == "Tools" && group(kBlockCategory, 0, 0) == "Blocks" &&
              group(kIngredientCategory, 0, 0) == "Ingredients" && group(kPotionCategory, 0, 0) == "Potions");
    Check("items without a category: section, then recipe, then Other",
          group(kNoCategory, 0xAB030D72, 0) == "Crops" && group(kNoCategory, 0x75BB7EF1, 1) == "Books" &&
              group(kNoCategory, 0x75BB7EF1, 0) == "Other" && group(0, 0, 0) == "Other");
    const sort_plan::Order o = sort_plan::ReadOrder(" blocks ,Weapons,Thing,, Blocks");
    auto rankOf = [&](uint32_t category) {
        sort_plan::ItemInfo f;
        f.category = category;
        return o.rank[sort_plan::GroupOf(f)];
    };
    Check("custom order", rankOf(kBlockCategory) == 0 && rankOf(kWeaponCategory) == 1 && rankOf(kToolCategory) == 2 &&
                              o.unknownNames == "Thing");
    printf(g_failCount ? "%d failure(s)\n" : "All sorting calculation tests pass.\n", g_failCount);
    return g_failCount ? 1 : 0;
}
