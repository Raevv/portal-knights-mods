// One stack at a time, always WHOLE: the game fills the chest slot and puts
// the surplus back into the backpack, in a single operation. Asking for an exact quantity can
// lose items when someone else takes from the chest.
// Everything is read and computed again after each stack: other players can use
// the same chests in the meantime.
#include "stash.h"

#include <algorithm>
#include <map>
#include <set>
#include <vector>

#include "chests.h"
#include "inventory.h"
#include "transfer.h"
#include "logger.h"

namespace stash {
namespace {

constexpr DWORD kCalm = 300, kPatience = 3000, kSending = 500;
constexpr int kFailures = 6;     // in a row, before giving up; a silent game counts triple
constexpr int kMaxRounds = 400;

bool g_blocked = false;  // until the next launch

struct Picture {
    inventory::Inventory inventory;
    chests::State state_;
};
using Totals = std::map<uint32_t, int>;

bool SeeText(Picture& p) { return chests::ReadNow(p.state_) && inventory::ReadNow(p.inventory) && p.inventory.entity_ == p.state_.self_; }

bool SameOne(inventory::InvSlot a, inventory::InvSlot b) {
    return inventory::IsEmpty(a) ? inventory::IsEmpty(b) : a.id == b.id && a.value_ == b.value_;
}
// Backpack, hotbar, equipment... without the crafting slots, which change on their own.
int PlayerSlots(const inventory::Inventory& inv) {
    int n = 0;
    for (int z = 0; z < 6; ++z) n += inv.zones[z];
    return std::min(n, inv.count_);
}
bool SameBackpack(const Picture& a, const Picture& b) {
    if (a.inventory.entity_ != b.inventory.entity_ || a.inventory.count_ != b.inventory.count_) return false;
    for (int i = 0; i < PlayerSlots(a.inventory); ++i)
        if (!SameOne(a.inventory.slots_[i], b.inventory.slots_[i])) return false;
    return true;
}
Totals MyBackpack(const Picture& p) {
    Totals t;
    for (int i = 0; i < PlayerSlots(p.inventory); ++i) {
        const inventory::InvSlot c = p.inventory.slots_[i];
        if (!inventory::IsEmpty(c)) t[((uint32_t)c.id << 16) | (inventory::IsUnique(c) ? c.value_ : 0)] += inventory::QuantityOf(c);
    }
    return t;
}
const chests::Storage* Locate(const Picture& p, uint16_t entity_) {
    for (const chests::Storage& s : p.state_.storages)
        if (s.entity_ == entity_ && s.known) return &s;
    return nullptr;
}

bool SheetOf(uint16_t number, inventory::ItemSheet& f) { return inventory::ReadSheet(number, f) && f.maxStack; }
std::string NameOf(uint16_t number) { return inventory::ItemName(number); }
std::string ChestName(const chests::Storage& s) {
    char t[64];
    snprintf(t, sizeof(t), "chest [model %08X, entity %u]", s.model, s.entity_);
    return t;
}

bool Usable(const settings::Settings& r, const Picture& p, const chests::Storage& s) {
    return s.kind == chests::Kind::Chest && s.known && s.located && chests::Distance(p.state_, s) <= r.distance &&
           !r.IgnoresModel(s.model);
}

struct Choice { int backpackSlot = -1; uint16_t chest = 0; int chestSlot = 0; };

// The next stack to stash, and where. "full": items known to a chest, but without room.
bool Choose(const settings::Settings& r, const Picture& p, const std::set<int>& skipped, Choice& out, std::set<uint16_t>& full) {
    std::vector<const chests::Storage*> sorted;
    for (const chests::Storage& s : p.state_.storages)
        if (Usable(r, p, s)) sorted.push_back(&s);
    std::sort(sorted.begin(), sorted.end(), [&](const chests::Storage* a, const chests::Storage* b) {
        const float da = chests::Distance(p.state_, *a), db = chests::Distance(p.state_, *b);
        return da != db ? da < db : a->entity_ < b->entity_;
    });
    full.clear();
    const int end_ = p.inventory.zones[0] + (r.includeHotbar ? p.inventory.zones[1] : 0);
    for (int i = 0; i < end_; ++i) {
        const inventory::InvSlot c = p.inventory.slots_[i];
        inventory::ItemSheet f;
        if (inventory::IsEmpty(c) || inventory::IsUnique(c) || skipped.count(i) || !SheetOf(c.id, f) || r.Keeps(c.id)) continue;
        bool known = false;
        for (const chests::Storage* s : sorted) {
            int empty_ = -1, stack = -1;
            bool present = false;
            for (int k = 0; k < (int)s->slots_.size(); ++k) {
                const inventory::InvSlot d = s->slots_[k];
                if (inventory::IsEmpty(d)) { if (empty_ < 0) empty_ = k; }
                else if (d.id == c.id) {
                    present = true;
                    if (stack < 0 && d.value_ < f.maxStack) stack = k;
                }
            }
            if (!present) continue;
            known = true;
            if (stack < 0) stack = empty_;
            if (stack < 0) continue;  // chest full: the next one that has this item
            out = {i, s->entity_, stack};
            return true;
        }
        if (known) full.insert(c.id);
    }
    return false;
}

enum class Finish { Stashed, NoneAtAll, Refusal, Closed, Mismatch };

struct Worker {
    HANDLE stopEvent;
    DWORD timeout;
    bool alone;
    Picture seen;
    std::string reason_;
    int quantity = 0;  // part of the backpack at the last transfer
    bool silent = false; // the game did nothing at all
};
bool WaitFor(HANDLE stopEvent, DWORD ms) { return WaitForSingleObject(stopEvent, ms) == WAIT_TIMEOUT; }

// Total of an item in the backpack and the target chest. Not the other chests: they
// can change or disappear, and that is none of our business.
int TotalOf(const Picture& p, uint16_t chest, uint16_t id) {
    int n = 0;
    for (int i = 0; i < PlayerSlots(p.inventory); ++i) if (p.inventory.slots_[i].id == id) n += inventory::QuantityOf(p.inventory.slots_[i]);
    if (const chests::Storage* s = Locate(p, chest))
        for (const inventory::InvSlot& c : s->slots_) if (c.id == id) n += inventory::QuantityOf(c);
    return n;
}

Finish StashAll(Worker& t, const Choice& x) {
    const Picture before = t.seen;
    const chests::Storage* s = Locate(before, x.chest);
    const inventory::InvSlot mine = before.inventory.slots_[x.backpackSlot], theirs = s->slots_[x.chestSlot];
    const int totalBefore = TotalOf(before, x.chest, mine.id);
    t.quantity = 0;
    transfer::AskFor({before.inventory.entity_, (uint16_t)x.backpackSlot, x.chest, (uint16_t)x.chestSlot, mine, theirs});
    const char* reason_ = nullptr;
    transfer::Continuation next_ = transfer::Continuation::Waiting;
    for (DWORD ms = 0; ms < kSending && next_ == transfer::Continuation::Waiting; ms += 10) {
        WaitFor(t.stopEvent, 10);
        next_ = transfer::ResultText(reason_);
    }
    if (next_ == transfer::Continuation::Waiting && transfer::Cancel()) { t.reason_ = "inventory closed"; return Finish::Closed; }
    if (transfer::ResultText(reason_) == transfer::Continuation::Refuses) { t.reason_ = reason_ ? reason_ : "refused"; return Finish::Refusal; }

    // The backpack must lose items, and the chest slot must change.
    const ULONGLONG sentAt = GetTickCount64();
    ULONGLONG taken = 0;  // since when the chest slot changed without our backpack moving
    bool hasLeft = false, received = false, exact = false;
    auto alone = [&] { return t.alone && transfer::Players() == 1; };
    while (!(hasLeft && received && exact) && GetTickCount64() - sentAt < t.timeout && WaitFor(t.stopEvent, 15)) {
        if (!SeeText(t.seen)) continue;
        const inventory::InvSlot c = t.seen.inventory.slots_[x.backpackSlot];
        t.quantity = mine.value_ - (inventory::IsEmpty(c) ? 0 : c.id == mine.id ? c.value_ : mine.value_);
        hasLeft = t.quantity > 0;
        const chests::Storage* d = Locate(t.seen, x.chest);
        const bool change = d && x.chestSlot < (int)d->slots_.size() && !SameOne(d->slots_[x.chestSlot], theirs);
        received = received || (change && hasLeft);
        exact = !alone() || TotalOf(t.seen, x.chest, mine.id) == totalBefore;
        if (!change || hasLeft) taken = 0;
        else if (!taken) taken = GetTickCount64();
        else if (GetTickCount64() - taken > t.timeout / 4) break;  // another player took the slot
    }
    if (!hasLeft && taken && alone()) {  // the chest received, but nothing left the backpack
        t.reason_ = NameOf(mine.id) + " duplicated";
        LOG_ERROR("MISMATCH: %s, backpack slot %d, %s slot %d.", t.reason_.c_str(), x.backpackSlot + 1, ChestName(*s).c_str(), x.chestSlot + 1);
        return Finish::Mismatch;
    }
    if (!hasLeft) {
        t.quantity = 0;
        t.silent = !taken;
        t.reason_ = taken ? "another player used that slot" : "the game did not move the item";
        return Finish::NoneAtAll;
    }
    // No other item may have disappeared from the backpack. Gaining is normal (pick up).
    const Totals a = MyBackpack(before), b = MyBackpack(t.seen);
    bool loss = false;
    for (const auto& e : a) {
        const auto it = b.find(e.first);
        const int expected = e.second - ((e.first >> 16) == mine.id ? t.quantity : 0);
        if ((it == b.end() ? 0 : it->second) < expected) {
            loss = true;
            LOG_ERROR("  %s: %d before, %d after, %d expected", NameOf((uint16_t)(e.first >> 16) & 0x7FFF).c_str(), e.second,
                      it == b.end() ? 0 : it->second, expected);
        }
    }
    // Alone: nobody else touches this chest, the total of the item must be exact.
    const int totalAfter = TotalOf(t.seen, x.chest, mine.id);
    if (loss || !received || !exact) {
        LOG_ERROR("MISMATCH: %s, %d from backpack slot %d to %s slot %d. Total %d before, %d after.", NameOf(mine.id).c_str(), t.quantity,
                  x.backpackSlot + 1, ChestName(*s).c_str(), x.chestSlot + 1, totalBefore, totalAfter);
        t.reason_ = NameOf(mine.id);
        return Finish::Mismatch;
    }
    LOG_INFO("  %d %s: backpack slot %d -> %s slot %d, %llu ms.", t.quantity, NameOf(mine.id).c_str(), x.backpackSlot + 1,
             ChestName(*s).c_str(), x.chestSlot + 1, (unsigned long long)(GetTickCount64() - sentAt));
    return Finish::Stashed;
}

ResultText Refusal(const std::string& shortName, const std::string& detail) {
    LOG_WARN("STASH: nothing moved (%s).", detail.c_str());
    return {false, false, shortName, "NOTHING MOVED: " + detail + ".\r\n"};
}

}  // namespace

ResultText Launch(const settings::Settings& r, HANDLE stopEvent, HANDLE click) {
    if (g_blocked) return Refusal("Restart the game", "a transfer went wrong, restart the game to try again");
    bool host = false;
    if (!inventory::IsHost(host)) return Refusal("Not in a world", "session not readable");
    Worker t = {stopEvent, host ? 3000u : 8000u, host && transfer::Players() == 1 && !chests::SplitScreen(), {}, "", 0, false};

    // The backpack must be calm: a sort or a craft may be in progress.
    static Picture other;  // a single thread
    const ULONGLONG start = GetTickCount64();
    if (!SeeText(t.seen)) return Refusal("Try again", "backpack or chests not readable");
    for (bool calm = false; !calm;) {
        if (GetTickCount64() - start > kPatience) return Refusal("Try again", "the backpack keeps changing");
        if (!WaitFor(stopEvent, kCalm)) return Refusal("", "the game is closing");
        if (!SeeText(other)) return Refusal("Try again", "backpack or chests not readable");
        calm = SameBackpack(t.seen, other);
        t.seen = other;
    }
    WaitForSingleObject(click, 0);  // forget a double click

    LOG_INFO("STASH: start%s.", t.alone ? "" : host ? " (multiplayer, host)" : " (multiplayer, guest)");
    std::map<uint16_t, int> stashed;
    std::set<uint16_t> full;
    std::set<int> skipped;  // backpack slots given up
    std::map<int, int> failures;
    int total = 0, inARow = 0;
    std::string end_;
    for (int turn = 0; turn < kMaxRounds; ++turn) {
        if (WaitForSingleObject(click, 0) == WAIT_OBJECT_0) { end_ = "stopped by you"; break; }
        if (WaitForSingleObject(stopEvent, 0) == WAIT_OBJECT_0) { end_ = "the game is closing"; break; }
        if (turn && !SeeText(t.seen)) { end_ = "backpack or chests not readable"; break; }
        Choice x;
        if (!Choose(r, t.seen, skipped, x, full)) break;
        const uint16_t item = t.seen.inventory.slots_[x.backpackSlot].id;
        t.silent = false;
        const Finish f = StashAll(t, x);
        if (f == Finish::Stashed) {
            stashed[item] += t.quantity;
            total += t.quantity;
            inARow = 0;
            continue;
        }
        if (f == Finish::Mismatch) {
            g_blocked = true;
            return {false, true, "Mismatch: mod disabled",
                    "ITEM TOTALS DO NOT MATCH: mod disabled (Enabled=0).\r\nItem: " + t.reason_ +
                        ".\r\nKeep your save backup and check mods\\logs\\pk_stash.log.\r\n"};
        }
        if (f == Finish::Closed) { end_ = t.reason_; break; }
        LOG_WARN("  %s, backpack slot %d: %s.", NameOf(item).c_str(), x.backpackSlot + 1, t.reason_.c_str());
        if (++failures[x.backpackSlot] >= 2) skipped.insert(x.backpackSlot);
        if ((inARow += t.silent ? 3 : 1) >= kFailures) { end_ = t.reason_; break; }
    }

    std::string detail;
    for (const auto& e : stashed) detail += "  " + std::to_string(e.second) + " " + NameOf(e.first) + "\r\n";
    if (!full.empty() && end_.empty()) {
        detail += "Chests full for:";
        for (uint16_t id : full) detail += " " + NameOf(id) + ",";
        detail.back() = '.';
        detail += "\r\n";
    }
    LOG_INFO("STASH: %d item(s) stashed%s%s, %.1f s.", total, end_.empty() ? "" : ", stopped: ", end_.c_str(),
             (GetTickCount64() - start) / 1000.0);
    if (!total && end_.empty())
        return full.empty() ? Refusal("Nothing to stash", "no nearby chest holds any of your backpack items")
                              : Refusal("Chests are full", "the chests that hold your items are full");
    if (!total) return Refusal("Stopped", end_);
    const std::string n = std::to_string(total) + (total > 1 ? " items stashed" : " item stashed");
    if (!end_.empty()) return {false, false, n + ", stopped", "STOPPED (" + end_ + "). Stashed before that:\r\n" + detail};
    return {true, false, full.empty() ? n : n + ", chests full", "DONE, stashed:\r\n" + detail};
}

}  // namespace stash
