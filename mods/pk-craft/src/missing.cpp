#include <algorithm>

#include "recipes.h"

namespace recipes {

int CountedSlots(const inventory::Inventory& inv) {
    return std::min(inv.count_, inv.zones[0] + inv.zones[1] + inv.zones[2]);
}

bool Compute(const Recipe& r, const inventory::Inventory& inv, const std::vector<Source>& sources,
              const std::function<bool(uint32_t, uint16_t&)>& numberOf, std::vector<Need>& out) {
    out.clear();
    // The same item listed twice is used twice; if it only has to be
    // present, it can be part of what will be used.
    for (bool used : {true, false})
        for (int i = 0; i < r.count_; ++i) {
            const Ingredient& g = r.ingredients[i];
            if (g.used != used || g.quantity == 0) continue;
            uint16_t number_;
            if (!numberOf(g.hash, number_)) return false;
            auto it = std::find_if(out.begin(), out.end(), [&](const Need& b) { return b.item == number_; });
            if (it == out.end()) it = out.insert(out.end(), Need());
            it->item = number_;
            it->required = used ? it->required + g.quantity : std::max<int>(it->required, g.quantity);
            if (used) it->used += g.quantity;
        }
    for (Need& b : out) {
        auto isItem = [&](inventory::InvSlot c) { return !inventory::IsEmpty(c) && inventory::ItemNumber(c) == b.item; };
        for (int i = 0; i < CountedSlots(inv); ++i)
            if (isItem(inv.slots_[i])) b.inBackpack += inventory::QuantityOf(inv.slots_[i]);
        b.missing = std::max(0, b.required - b.inBackpack);
        for (const Source& s : sources)
            for (size_t i = 0; i < s.slots_->size() && b.missing > 0; ++i) {
                const inventory::InvSlot c = (*s.slots_)[i];
                if (!isItem(c)) continue;
                // A unique item has its own data (upgrades...): never taken automatically.
                if (inventory::IsUnique(c)) { ++b.uniques; continue; }
                const int n = std::min(b.missing, inventory::QuantityOf(c));
                b.takes.push_back({s.entity_, (int)i, n});
                b.missing -= n;
            }
    }
    return true;
}

}  // namespace recipes
