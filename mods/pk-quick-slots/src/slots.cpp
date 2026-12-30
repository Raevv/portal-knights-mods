#include "slots.h"

#include <windows.h>
#include <atomic>
#include <mutex>

#include "inventory.h"
#include "logger.h"

namespace slots {
namespace {

constexpr ULONGLONG kEmptyFor = 500;    // sorting and co-op delays: an item can disappear for a moment
constexpr ULONGLONG kUseCheck = 1500;

std::mutex g_lock;  // protects what follows
Slot g_slots[kSlots];
bool g_changed = false;
struct Pending { uint32_t hash = 0; int before = 0; ULONGLONG since = 0; } g_pending[kSlots];

std::atomic<bool> g_autoRefill{true};
ULONGLONG g_emptySince[kSlots] = {};  // our thread only

bool Sheet(uint16_t id, inventory::ItemSheet& out) { return inventory::ReadSheet(id & 0x7FFF, out) && out.hash != 0; }

void Save() {
    uint32_t hashes[kSlots];
    {
        std::lock_guard<std::mutex> lock(g_lock);
        if (!g_changed) return;
        g_changed = false;
        for (int i = 0; i < kSlots; ++i) hashes[i] = g_slots[i].hash;
    }
    settings::WriteItems(hashes);
}

}  // namespace

bool ReadStacks(std::vector<items::Stack>& out, uint16_t& entity, int& hotbarStart) {
    inventory::Inventory inv;
    if (!inventory::ReadNow(inv)) return false;
    out.clear();
    entity = inv.entity_;
    hotbarStart = inv.zones[0];
    for (int i = 0; i < inv.zones[0] + inv.zones[1] && i < inv.count_; ++i) {
        const inventory::InvSlot s = inv.slots_[i];
        inventory::ItemSheet sheet;
        if (inventory::IsEmpty(s) || inventory::IsUnique(s)) continue;
        if (!Sheet(s.id, sheet)) return false;  // never count on half of an inventory
        out.push_back({i, sheet.hash, s.value_, i >= inv.zones[0]});
    }
    return true;
}

void Start() {
    uint32_t hashes[kSlots];
    settings::ReadItems(hashes);
    std::lock_guard<std::mutex> lock(g_lock);
    for (int i = 0; i < kSlots; ++i) g_slots[i].hash = hashes[i];
}

void Adjust(bool autoRefill) { g_autoRefill = autoRefill; }

void Follow() {
    Save();
    inventory::Inventory inv;
    if (!inventory::ReadNow(inv)) {  // menu, loading: nothing is known
        for (ULONGLONG& t : g_emptySince) t = 0;
        return;
    }
    // One read of the inventory for the counts and for the sheets of the items.
    std::vector<items::Stack> stacks;
    std::vector<inventory::ItemSheet> sheets;
    for (int i = 0; i < inv.zones[0] + inv.zones[1] && i < inv.count_; ++i) {
        const inventory::InvSlot s = inv.slots_[i];
        inventory::ItemSheet sheet;
        if (inventory::IsEmpty(s) || inventory::IsUnique(s)) continue;
        if (!Sheet(s.id, sheet)) return;
        stacks.push_back({i, sheet.hash, s.value_, i >= inv.zones[0]});
        sheets.push_back(sheet);
    }
    const ULONGLONG now = GetTickCount64();
    {
        std::lock_guard<std::mutex> lock(g_lock);
        for (int i = 0; i < kSlots; ++i) {
            Slot& slot = g_slots[i];
            Pending& p = g_pending[i];
            slot.count = slot.hash ? items::Total(stacks, slot.hash) : 0;
            if (p.hash) {
                const int left = items::Total(stacks, p.hash);
                if (left < p.before) {
                    LOG_INFO("Slot %d: used, %d left.", i + 1, left);
                    p.hash = 0;
                } else if (now - p.since > kUseCheck) {
                    LOG_INFO("Slot %d: the game did not use the item (cooldown, or no effect right now).", i + 1);
                    p.hash = 0;
                }
            }
            if (!slot.hash || slot.count > 0) g_emptySince[i] = 0;
            else if (!g_emptySince[i]) g_emptySince[i] = now;
            else if (now - g_emptySince[i] >= kEmptyFor && g_autoRefill) {
                if (const uint32_t next = items::Replacement(stacks, slot.hash)) {
                    slot = Slot();
                    slot.hash = next;
                    slot.count = items::Total(stacks, next);
                    g_emptySince[i] = 0;
                    g_changed = true;
                    LOG_INFO("Slot %d: ran out, refilled with item %08X (%d).", i + 1, next, slot.count);
                }
            }
            for (size_t k = 0; k < stacks.size(); ++k)
                if (stacks[k].hash == slot.hash) {
                    slot.use = items::UseOf(slot.hash, sheets[k].category, sheets[k].flags);
                    slot.cooldownType = sheets[k].cooldownType;
                }
        }
    }
    Save();
}

Slot Get(int slot) {
    std::lock_guard<std::mutex> lock(g_lock);
    return g_slots[slot];
}

void Choose(int slot, uint32_t hash) {
    std::lock_guard<std::mutex> lock(g_lock);
    if (g_slots[slot].hash == hash) return;
    if (hash)
        for (Slot& s : g_slots) if (s.hash == hash) s = Slot();  // moved from the other slot
    g_slots[slot] = Slot();
    g_slots[slot].hash = hash;
    g_changed = true;
    if (hash) LOG_INFO("Slot %d: item %08X.", slot + 1, hash);
    else LOG_INFO("Slot %d: emptied.", slot + 1);
}

void Used(int slot, uint32_t hash, int place, int before) {
    std::lock_guard<std::mutex> lock(g_lock);
    g_pending[slot] = {hash, before, GetTickCount64()};
    LOG_INFO("Slot %d: asked the game to use item %08X, place %d.", slot + 1, hash, place);
}

}  // namespace slots
