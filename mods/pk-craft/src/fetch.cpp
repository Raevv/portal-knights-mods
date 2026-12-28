#include "fetch.h"

#include <algorithm>
#include <cstring>
#include <map>

#include "inventory.h"
#include "logger.h"
#include "recipes.h"
#include "transfer.h"

namespace fetch {
namespace {

constexpr DWORD kCalm = 300;    // nothing may move during this time (sorting moves one item every 0.1 s)
constexpr DWORD kPatience = 3000;  // and we wait at most this long for that calm
constexpr DWORD kCraft = 1500;  // the ingredients must have left the backpack by then
constexpr DWORD kSending = 500;    // without a frame from the game by then, we cancel
constexpr DWORD kTimeout = 3000;   // waiting for a transfer (seen in game: 94 ms)

bool g_blocked = false;           // until the next launch

bool Guest() { bool host; return !inventory::IsHost(host) || !host; }
// Alone: nobody else can touch the chests, the checks are strict.
bool AloneInGame() { return transfer::Players() == 1 && !Guest() && !chests::SplitScreen(); }

struct Picture {
    inventory::Inventory inventory;
    std::map<uint16_t, std::vector<inventory::InvSlot>> chests;
    std::vector<inventory::InvSlot> stations;  // crafts in progress and finished items
    chests::State state_;
};

// Backpack, hotbar, equipment...: everything except the crafting slots, which
// change on their own.
int PlayerSlots(const inventory::Inventory& inv) {
    int n = 0;
    for (int z = 0; z < 6; ++z) n += inv.zones[z];
    return std::min(n, inv.count_);
}

// Backpack + watched chests. The rest of the island lives its life: a distant storage that
// changes, disappears or cannot be read is none of our business.
// false if the backpack or ONE watched chest can no longer be read.
using Choice = std::function<bool(const chests::State&, const chests::Storage&)>;
bool Take(Picture& p, const Choice& choose) {
    if (!chests::ReadNow(p.state_) || !inventory::ReadNow(p.inventory) || p.inventory.entity_ != p.state_.self_) return false;
    p.chests.clear();
    p.stations.assign(p.inventory.slots_ + PlayerSlots(p.inventory), p.inventory.slots_ + p.inventory.count_);
    for (const chests::Storage& s : p.state_.storages)
        if (s.kind == chests::Kind::Station) p.stations.insert(p.stations.end(), s.slots_.begin(), s.slots_.end());
        else if (choose(p.state_, s)) p.chests[s.entity_] = s.slots_;
    return true;
}
// Same chests as in "model", even if the player has moved away since.
bool TakeAgain(Picture& p, const Picture& model) {
    return Take(p, [&](const chests::State&, const chests::Storage& s) {
               const auto it = model.chests.find(s.entity_);
               return it != model.chests.end() && s.known && s.slots_.size() == it->second.size();
           }) && p.chests.size() == model.chests.size();
}

bool SameOne(inventory::InvSlot a, inventory::InvSlot b) {
    return inventory::IsEmpty(a) ? inventory::IsEmpty(b) : a.id == b.id && a.value_ == b.value_;
}
bool SameSlot(const Picture& a, const Picture& b) {
    if (a.inventory.count_ != b.inventory.count_ || a.inventory.entity_ != b.inventory.entity_ || a.chests.size() != b.chests.size()) return false;
    for (int i = 0; i < PlayerSlots(a.inventory); ++i)
        if (!SameOne(a.inventory.slots_[i], b.inventory.slots_[i])) return false;
    for (const auto& c : a.chests) {
        const auto it = b.chests.find(c.first);
        if (it == b.chests.end() || it->second.size() != c.second.size() ||
            !std::equal(c.second.begin(), c.second.end(), it->second.begin(), SameOne))
            return false;
    }
    return true;
}

// Total of each item, backpack + chests. A unique item keeps its number.
using Totals = std::map<uint32_t, int>;
Totals CountItems(const Picture& p, bool withStations = false) {
    Totals t;
    auto addItem = [&](inventory::InvSlot c) {
        if (!inventory::IsEmpty(c)) t[((uint32_t)c.id << 16) | (inventory::IsUnique(c) ? c.value_ : 0)] += inventory::QuantityOf(c);
    };
    for (int i = 0; i < PlayerSlots(p.inventory); ++i) addItem(p.inventory.slots_[i]);
    if (withStations) std::for_each(p.stations.begin(), p.stations.end(), addItem);
    for (const auto& c : p.chests) std::for_each(c.second.begin(), c.second.end(), addItem);
    return t;
}
void WriteMismatches(const Totals& before, const Totals& after) {
    Totals all = before;
    all.insert(after.begin(), after.end());
    for (const auto& e : all) {
        const auto x = before.find(e.first), y = after.find(e.first);
        const int n = x == before.end() ? 0 : x->second, m = y == after.end() ? 0 : y->second;
        const uint16_t number_ = (uint16_t)(e.first >> 16) & 0x7FFF;
        if (n != m) LOG_ERROR("    total item #%u: %d before, %d after  <-- MISMATCH", number_, n, m);
    }
}

bool WaitFor(const Options& o, DWORD ms) { return WaitForSingleObject(o.stopEvent, ms) == WAIT_TIMEOUT; }

std::string NameFor(uint16_t number) { return inventory::ItemName(number); }

// A transfer requested from the game. The surplus never comes back: the room is computed.
struct Step { uint16_t entity_; int sourceSlot, targetSlot, quantity; uint16_t item; };

void Apply(Picture& p, const Step& e) {
    inventory::InvSlot& s = p.chests[e.entity_][e.sourceSlot];
    inventory::InvSlot& c = p.inventory.slots_[e.targetSlot];
    c = {s.id, (uint16_t)((inventory::IsEmpty(c) ? 0 : c.value_) + e.quantity)};
    if ((s.value_ -= (uint16_t)e.quantity) == 0) s.id = inventory::kEmpty;
}

// Picks the backpack slots: stacks to complete first, then empty slots. Never
// the hotbar. false if the backpack has no room for EVERYTHING.
bool PlaceIn(const Picture& startState, const std::vector<recipes::Need>& needs, std::vector<Step>& steps) {
    Picture p = startState;
    for (const recipes::Need& b : needs)
        for (const recipes::TakenStack& take : b.takes) {
            inventory::ItemSheet f;
            if (!inventory::ReadSheet(b.item, f) || !f.maxStack) return false;
            for (int rest = take.quantity; rest > 0;) {
                int target_ = -1;
                for (int i = 0; i < p.inventory.zones[0] && target_ < 0; ++i) {
                    const inventory::InvSlot c = p.inventory.slots_[i];
                    if (!inventory::IsEmpty(c) && c.id == b.item && c.value_ < f.maxStack) target_ = i;
                }
                for (int i = 0; i < p.inventory.zones[0] && target_ < 0; ++i)
                    if (inventory::IsEmpty(p.inventory.slots_[i])) target_ = i;
                if (target_ < 0) return false;
                const inventory::InvSlot c = p.inventory.slots_[target_];
                const Step e = {take.entity_, take.sourceSlot, target_,
                                 std::min(rest, f.maxStack - (inventory::IsEmpty(c) ? 0 : (int)c.value_)), b.item};
                Apply(p, e);
                steps.push_back(e);
                rest -= e.quantity;
            }
        }
    return true;
}

enum class Finish { Arrives, Refuses, Silent, Change, Unreadable, Mismatch };

struct Worker {
    const Options& o;
    std::string title;                      // "CRAFT" or "FETCH"
    std::map<uint16_t, std::string> names;   // chests
    Picture planned, seen;                        // expected state; last read
    Totals totals, stationTotals;
    std::vector<Step> done;
    std::string doneText, reason_;
};

std::string Route(const Worker& t, const Step& e, bool undo) {
    const std::string chest = t.names.at(e.entity_) + " slot " + std::to_string(e.sourceSlot + 1),
                      invSlot = "backpack slot " + std::to_string(e.targetSlot + 1);
    return std::to_string(e.quantity) + " " + NameFor(e.item) + ", " + (undo ? invSlot : chest) + " -> " +
           (undo ? chest : invSlot);
}

// Waits for the request to leave. false: refused, t.reason says why.
bool Session(Worker& t) {
    const char* reason_ = nullptr;
    transfer::Continuation next_ = transfer::Continuation::Waiting;
    for (DWORD ms = 0; ms < kSending && next_ == transfer::Continuation::Waiting; ms += 10) {
        WaitFor(t.o, 10);
        next_ = transfer::ResultText(reason_);
    }
    if (next_ == transfer::Continuation::Waiting && transfer::Cancel()) {
        t.reason_ = "the game no longer draws anything";
        return false;
    }
    if (transfer::ResultText(reason_) == transfer::Continuation::Sent) return true;
    t.reason_ = reason_ ? reason_ : "refused without a reason";
    return false;
}

// A single transfer, then wait for the exact expected state and check the totals.
Finish DoTransfer(Worker& t, const Step& e, bool undo) {
    Picture& p = t.planned;
    const uint16_t self_ = p.inventory.entity_;
    inventory::InvSlot& chest = p.chests.at(e.entity_).at(e.sourceSlot);
    inventory::InvSlot& mine = p.inventory.slots_[e.targetSlot];
    if (undo) {
        // The backpack stack must still hold what we put there, and the chest slot be free for it.
        if (inventory::IsEmpty(mine) || mine.id != e.item || mine.value_ < e.quantity || (!inventory::IsEmpty(chest) && chest.id != e.item)) {
            t.reason_ = "the slots have changed";
            return Finish::Refuses;
        }
        transfer::AskFor({self_, self_, (uint16_t)e.targetSlot, e.entity_, (uint16_t)e.sourceSlot, (uint16_t)e.quantity, mine, chest});
    } else {
        transfer::AskFor({self_, e.entity_, (uint16_t)e.sourceSlot, self_, (uint16_t)e.targetSlot, (uint16_t)e.quantity, chest, mine});
    }
    if (!Session(t)) return Finish::Refuses;

    Picture after = p;
    if (undo) {
        inventory::InvSlot& c = after.chests[e.entity_][e.sourceSlot];
        inventory::InvSlot& s = after.inventory.slots_[e.targetSlot];
        c = {e.item, (uint16_t)((inventory::IsEmpty(c) ? 0 : c.value_) + e.quantity)};
        if ((s.value_ -= (uint16_t)e.quantity) == 0) s.id = inventory::kEmpty;
    } else {
        Apply(after, e);
    }
    const ULONGLONG sending = GetTickCount64();
    bool readOk = false, arrived = false;
    while (!arrived && GetTickCount64() - sending < kTimeout && WaitFor(t.o, 15)) {
        readOk = TakeAgain(t.seen, p);
        arrived = readOk && SameSlot(t.seen, after);
    }
    const std::string route = Route(t, e, undo);
    if (!readOk) {
        LOG_ERROR("%s: backpack or chests NOT READABLE after %s", t.title.c_str(), route.c_str());
        return Finish::Unreadable;
    }
    const Totals total = CountItems(t.seen);
    if (total != t.totals) {
        // Someone just connected: they may have touched the chests.
        if (!AloneInGame()) {
            t.reason_ = "another player just arrived";
            return Finish::Change;
        }
        // Picking up a finished item moves it from the station to the backpack: nothing is created or lost.
        if (CountItems(t.seen, true) == t.stationTotals) {
            t.reason_ = "a finished item was just picked up";
            return Finish::Change;
        }
        LOG_ERROR("%s: ITEM TOTALS DO NOT MATCH after %s", t.title.c_str(), route.c_str());
        WriteMismatches(t.totals, total);
        t.reason_ = route;
        return Finish::Mismatch;
    }
    if (arrived) {
        LOG_INFO("  %s: done in %llu ms, totals unchanged.", route.c_str(), (unsigned long long)(GetTickCount64() - sending));
        p = after;
        return Finish::Arrives;
    }
    LOG_WARN("%s: unexpected result, totals unchanged, after %s", t.title.c_str(), route.c_str());
    if (SameSlot(t.seen, p)) {
        t.reason_ = "the game did not do the transfer";
        return Finish::Silent;
    }
    t.reason_ = "the backpack or a chest changed during the transfer";
    return Finish::Change;
}

ResultText Refusal(const std::string& title, const std::string& reason_) {
    LOG_WARN("%s: nothing moved (%s).", title.c_str(), reason_.c_str());
    return {false, false, "NOTHING MOVED: " + reason_ + ".\r\n"};
}
ResultText Outage(const Worker& t) {
    g_blocked = true;
    return {false, true, "ITEM TOTALS DO NOT MATCH: mod disabled (Enabled=0).\r\nLast transfer: " + t.reason_ +
                         ".\r\nClose the game, keep your save backup and report it.\r\n"};
}

// Puts each item back into its original slot, in reverse order.
ResultText PutBack(Worker& t, const std::string& cause) {
    LOG_WARN("%s: %s. Returning %d transfer(s).", t.title.c_str(), cause.c_str(), (int)t.done.size());
    std::string remaining;
    while (!t.done.empty()) {
        const Step e = t.done.back();
        t.done.pop_back();
        const Finish end_ = DoTransfer(t, e, true);
        if (end_ == Finish::Mismatch) return Outage(t);
        if (end_ == Finish::Arrives) continue;
        remaining += "  " + std::to_string(e.quantity) + " " + NameFor(e.item) + " (" + t.reason_ + ")\r\n";
        if (end_ != Finish::Refuses) g_blocked = true;
        if (end_ == Finish::Unreadable) break;
        if (end_ == Finish::Change) { t.planned = t.seen; t.totals = CountItems(t.seen); t.stationTotals = CountItems(t.seen, true); }
    }
    if (!remaining.empty()) {
        LOG_ERROR("%s: not everything could be put back into the chests.", t.title.c_str());
        return {false, false, "CANCELED: " + cause + ".\r\nThese items stayed in your backpack:\r\n" + remaining};
    }
    LOG_INFO("%s: canceled, everything is back in the chests.", t.title.c_str());
    return {false, false, "CANCELED: " + cause + ". Everything is back in the chests.\r\n"};
}

int InTheBackpack(const Picture& p, uint16_t item) {
    int n = 0;
    for (int i = 0; i < recipes::CountedSlots(p.inventory); ++i)
        if (!inventory::IsEmpty(p.inventory.slots_[i]) && inventory::ItemNumber(p.inventory.slots_[i]) == item) n += inventory::QuantityOf(p.inventory.slots_[i]);
    return n;
}

ResultText Launch(const Options& o, const recipes::Recipe& recipe, const transfer::Craft* craft) {
    const std::string title = craft ? "CRAFT" : "FETCH";
    if (g_blocked) return Refusal(title, "a transfer went wrong, restart the game to try again");

    // Wait until nothing moves anymore.
    static Picture startState, nextSlot;  // a single thread
    bool calm = false;
    const ULONGLONG start = GetTickCount64();
    auto choose = [&](const chests::State& e, const chests::Storage& s) { return s.entity_ != e.isOpen && o.usable(e, s); };
    if (!Take(startState, choose)) return Refusal(title, "backpack or chests not readable, try again");
    while (!calm && GetTickCount64() - start < kPatience) {
        if (!WaitFor(o, kCalm)) return Refusal(title, "the game is closing");
        if (!Take(nextSlot, choose)) return Refusal(title, "backpack or chests not readable, try again");
        calm = SameSlot(startState, nextSlot);
        startState = nextSlot;
    }
    if (!calm) return Refusal(title, "the backpack or a chest keeps changing, try again");

    // The chests, from nearest to farthest.
    std::vector<const chests::Storage*> sort_plan;
    for (const chests::Storage& s : startState.state_.storages)
        if (startState.chests.count(s.entity_)) sort_plan.push_back(&s);
    std::sort(sort_plan.begin(), sort_plan.end(), [&](const chests::Storage* a, const chests::Storage* b) {
        const float da = chests::Distance(startState.state_, *a), db = chests::Distance(startState.state_, *b);
        return da != db ? da < db : a->entity_ < b->entity_;
    });
    static Picture empty_;
    Worker t = {o, title, {}, startState, empty_, CountItems(startState), CountItems(startState, true), {}, "", ""};
    std::vector<recipes::Source> sources;
    for (const chests::Storage* s : sort_plan) {
        sources.push_back({s->entity_, &s->slots_});
        t.names[s->entity_] = o.name_(*s);
    }

    std::vector<recipes::Need> needs;
    uint16_t made;
    if (!recipes::Compute(recipe, startState.inventory, sources, chests::NumberFromHash, needs) ||
        !chests::NumberFromHash(recipe.item, made))
        return Refusal(title, "an ingredient is unknown");
    std::string absent;
    size_t takes = 0;
    for (const recipes::Need& b : needs) {
        takes += b.takes.size();
        if (b.missing) absent += (absent.empty() ? "" : ", ") + std::to_string(b.missing) + " " + NameFor(b.item);
    }
    const std::string recipeName = NameFor(made);
    // Nothing useless in the backpack: everything, or nothing.
    if (!absent.empty()) return Refusal(title, "for " + recipeName + ", still missing even with the chests: " + absent);
    if (!takes && !craft) return Refusal(title, "everything is already in the backpack for " + recipeName);
    std::vector<Step> steps;
    if (!PlaceIn(startState, needs, steps)) return Refusal(title, "BACKPACK FULL, not enough room for the ingredients of " + recipeName);

    LOG_INFO("%s: for %s, %d transfer(s).", title.c_str(), recipeName.c_str(), (int)steps.size());
    for (const Step& e : steps) {
        const Finish end_ = DoTransfer(t, e, false);
        if (end_ == Finish::Arrives) {
            t.done.push_back(e);
            t.doneText += "  " + Route(t, e, false) + "\r\n";
            continue;
        }
        if (end_ == Finish::Mismatch) return Outage(t);
        if (end_ == Finish::Unreadable) {
            g_blocked = true;
            return {false, false, "UNKNOWN RESULT: backpack or chests not readable. Check your backpack and chests.\r\n" + t.doneText};
        }
        if (end_ == Finish::Refuses && t.done.empty()) return Refusal(title, t.reason_);
        if (end_ == Finish::Change) {
            // Start again from what we see: the returned slots are checked again one by one.
            t.planned = t.seen;
            t.totals = CountItems(t.seen);
            t.stationTotals = CountItems(t.seen, true);
        }
        ResultText r = PutBack(t, t.reason_);
        if (end_ == Finish::Silent) g_blocked = true;
        return r;
    }
    if (!craft) {
        LOG_INFO("%s: SUCCESS, %d transfer(s) for %s.", title.c_str(), (int)steps.size(), recipeName.c_str());
        return {true, false, "SUCCESS: everything is in the backpack for " + recipeName + ".\r\n" + t.doneText +
                             "Backpack + chest totals unchanged after each transfer.\r\n"};
    }

    // Everything is there and checked: the game crafts as usual.
    transfer::CraftNow(*craft);
    if (!Session(t)) return PutBack(t, "the craft could not be requested, " + t.reason_);
    const ULONGLONG sending = GetTickCount64();
    while (GetTickCount64() - sending < kCraft && WaitFor(o, 15)) {
        if (!TakeAgain(t.seen, t.planned)) continue;
        bool gone = true;
        for (const recipes::Need& b : needs)
            if (b.used) gone = gone && InTheBackpack(t.seen, b.item) <= InTheBackpack(t.planned, b.item) - b.used;
        if (!gone) continue;
        LOG_INFO("%s: SUCCESS, %s started after %d transfer(s), %llu ms in all.", title.c_str(), recipeName.c_str(), (int)steps.size(),
                 (unsigned long long)(GetTickCount64() - start));
        return {true, false, "SUCCESS: crafting of " + recipeName + " started.\r\n" + t.doneText};
    }
    if (!TakeAgain(t.seen, t.planned)) {
        g_blocked = true;
        return {false, false, "UNKNOWN RESULT: backpack or chests not readable after the craft.\r\n" + t.doneText};
    }
    if (!SameSlot(t.seen, t.planned)) {
        // Something moved: do not undo anything blindly.
        LOG_WARN("%s: the backpack changed, but not as expected. Nothing is put back.", title.c_str());
        return {false, false, "UNCERTAIN CRAFT for " + recipeName + ": the backpack changed, nothing was put back.\r\n" + t.doneText};
    }
    return PutBack(t, "the game refused the crafting of " + recipeName);
}

// --- Multiplayer ----------------------------------------------------------
//
// Another player can touch the same chests at any time, and in their world the
// answers arrive with network delay. Three differences with playing alone:
//
// 1. We always take the WHOLE STACK, then return the surplus. Asking for "8" from a
//    stack that only has 5 left loses those 5: the server (FUN_1401fc840) removes
//    them, sees that it is not 8, and gives up without putting them back. A whole
//    stack does not have this problem.
// 2. Not everything is planned in advance: we read and compute again after each take.
// 3. We check our backpack as closely as possible, and the chest slot we just touched.
//    What others do elsewhere in the chests is not a mismatch.

struct Taken { uint16_t entity_; int chestSlot, backpackSlot, quantity; uint16_t item; };

struct Shared {
    const Options& o;
    std::string title;
    std::map<uint16_t, std::string> names;
    DWORD timeout;
    Picture seen;
    std::vector<Taken> taken;
    std::string doneText, reason_;
    bool mismatch = false;
};

bool SeeText(Picture& p) {
    return Take(p, [](const chests::State&, const chests::Storage& s) { return s.kind == chests::Kind::Chest && s.known; });
}
Totals MyBackpack(const Picture& p) {
    Totals t;
    for (int i = 0; i < PlayerSlots(p.inventory); ++i) {
        const inventory::InvSlot c = p.inventory.slots_[i];
        if (!inventory::IsEmpty(c)) t[((uint32_t)c.id << 16) | (inventory::IsUnique(c) ? c.value_ : 0)] += inventory::QuantityOf(c);
    }
    return t;
}
// What "after" lacks compared to "before" (gaining is normal: items get picked up).
bool NothingLost(const Totals& before, const Totals& after, uint16_t item, int variation) {
    for (const auto& e : before) {
        const auto it = after.find(e.first);
        const int expected = e.second + ((e.first >> 16) == item ? variation : 0);
        if ((it == after.end() ? 0 : it->second) < expected) return false;
    }
    return true;
}
inventory::InvSlot ChestSlot(const Picture& p, uint16_t entity_, int number_) {
    const auto it = p.chests.find(entity_);
    return it == p.chests.end() || number_ >= (int)it->second.size() ? inventory::InvSlot{0, 0xFFFF} : it->second[number_];
}
bool Unreadable(inventory::InvSlot c) { return c.id == 0 && c.value_ == 0xFFFF; }

bool Session(Shared& t) {
    Worker w = {t.o, t.title, {}, {}, {}, {}, {}, {}, "", ""};
    const bool ok = Session(w);
    t.reason_ = w.reason_;
    return ok;
}
std::string Where(const Shared& t, uint16_t entity_, int number_) {
    const auto it = t.names.find(entity_);
    return (it == t.names.end() ? "chest" : it->second) + " slot " + std::to_string(number_ + 1);
}

// Takes a whole stack. Returns the quantity received, 0 if nothing came.
int TakeStack(Shared& t, uint16_t entity_, int number_, int backpackSlot) {
    const Picture before = t.seen;
    const inventory::InvSlot stack = ChestSlot(before, entity_, number_), mine = before.inventory.slots_[backpackSlot];
    const uint16_t self_ = before.inventory.entity_;
    transfer::AskFor({self_, entity_, (uint16_t)number_, self_, (uint16_t)backpackSlot, transfer::kWholeStack, stack, mine});
    if (!Session(t)) return 0;
    const ULONGLONG sending = GetTickCount64();
    int received = 0;
    ULONGLONG part = 0;  // since when the stack is gone from the chest without being with us
    while (!received && GetTickCount64() - sending < t.timeout && WaitFor(t.o, 15)) {
        if (!SeeText(t.seen)) continue;
        const inventory::InvSlot c = t.seen.inventory.slots_[backpackSlot];
        if (!inventory::IsEmpty(c) && c.id == stack.id) received = c.value_ - (inventory::IsEmpty(mine) ? 0 : mine.value_);
        // No need to wait for the full delay if someone took it. If it still arrived
        // later, the next round would count it in the backpack.
        const inventory::InvSlot d = ChestSlot(t.seen, entity_, number_);
        if (Unreadable(d) || SameOne(d, stack)) part = 0;
        else if (!part) part = GetTickCount64();
        else if (GetTickCount64() - part > t.timeout / 4) break;
    }
    if (received <= 0) {
        t.reason_ = "the stack did not arrive (another player may have taken it)";
        LOG_WARN("%s: %s.", t.title.c_str(), t.reason_.c_str());
        return 0;
    }
    // The chest slot must have changed: otherwise the item exists twice.
    bool change = false;
    while (!change && GetTickCount64() - sending < t.timeout + 3000 && WaitFor(t.o, 15)) {
        const inventory::InvSlot c = ChestSlot(t.seen, entity_, number_);
        change = !Unreadable(c) && !SameOne(c, stack);
        if (!change) SeeText(t.seen);
    }
    if (!change || !NothingLost(MyBackpack(before), MyBackpack(t.seen), stack.id, received)) {
        t.mismatch = true;
        t.reason_ = NameFor(stack.id) + ", " + Where(t, entity_, number_);
        return received;
    }
    LOG_INFO("  %d %s, %s -> backpack slot %d: %llu ms.", received, NameFor(stack.id).c_str(), Where(t, entity_, number_).c_str(), backpackSlot + 1,
             (unsigned long long)(GetTickCount64() - sending));
    return received;
}

// Returns "quantity" items to the slot they came from. false: they stay in the backpack.
bool GiveBack(Shared& t, const Taken& p, int quantity) {
    if (!SeeText(t.seen)) { t.reason_ = "backpack or chests not readable"; return false; }
    const Picture before = t.seen;
    const inventory::InvSlot mine = before.inventory.slots_[p.backpackSlot], chest = ChestSlot(before, p.entity_, p.chestSlot);
    inventory::ItemSheet f;
    if (inventory::IsEmpty(mine) || mine.id != p.item || mine.value_ < quantity) { t.reason_ = "the backpack slot changed"; return false; }
    if (Unreadable(chest) || !inventory::ReadSheet(p.item, f) ||
        (!inventory::IsEmpty(chest) && (chest.id != p.item || chest.value_ + quantity > f.maxStack))) {
        t.reason_ = "another player used the chest slot";
        return false;
    }
    const uint16_t self_ = before.inventory.entity_;
    // The whole stack when possible: no risk if it changes in the meantime.
    const uint16_t request = mine.value_ == quantity ? transfer::kWholeStack : (uint16_t)quantity;
    transfer::AskFor({self_, self_, (uint16_t)p.backpackSlot, p.entity_, (uint16_t)p.chestSlot, request, mine, chest});
    if (!Session(t)) return false;
    const ULONGLONG sending = GetTickCount64();
    bool hasLeft = false, received = false;
    while ((!hasLeft || !received) && GetTickCount64() - sending < t.timeout + 3000 && WaitFor(t.o, 15)) {
        if (!SeeText(t.seen)) continue;
        const inventory::InvSlot c = t.seen.inventory.slots_[p.backpackSlot], d = ChestSlot(t.seen, p.entity_, p.chestSlot);
        hasLeft = hasLeft || (inventory::IsEmpty(c) ? 0 : c.value_) <= mine.value_ - quantity;
        received = received || (!Unreadable(d) && !SameOne(d, chest));
    }
    if (!hasLeft && !received) { t.reason_ = "the game did not do the return"; return false; }
    if (!hasLeft || !received || !NothingLost(MyBackpack(before), MyBackpack(t.seen), p.item, -quantity)) {
        t.mismatch = true;
        t.reason_ = NameFor(p.item) + ", return to " + Where(t, p.entity_, p.chestSlot);
        return false;
    }
    LOG_INFO("  %d %s, backpack slot %d -> %s.", quantity, NameFor(p.item).c_str(), p.backpackSlot + 1, Where(t, p.entity_, p.chestSlot).c_str());
    return true;
}

ResultText MultiplayerOutage(const Shared& t) {
    g_blocked = true;
    LOG_ERROR("%s: MISMATCH (%s).", t.title.c_str(), t.reason_.c_str());
    return {false, true, "ITEM TOTALS DO NOT MATCH: mod disabled (Enabled=0).\r\nLast transfer: " + t.reason_ +
                         ".\r\nKeep your save backup and check this chest.\r\n"};
}

ResultText CancelMultiplayer(Shared& t, const std::string& cause) {
    if (t.taken.empty()) return Refusal(t.title, cause);
    LOG_WARN("%s: %s. Returning %d stack(s).", t.title.c_str(), cause.c_str(), (int)t.taken.size());
    std::string remaining;
    for (; !t.taken.empty(); t.taken.pop_back()) {
        const Taken p = t.taken.back();
        if (GiveBack(t, p, p.quantity)) continue;
        if (t.mismatch) return MultiplayerOutage(t);
        remaining += "  " + std::to_string(p.quantity) + " " + NameFor(p.item) + " (" + t.reason_ + ")\r\n";
    }
    return {false, false, "CANCELED: " + cause + ".\r\n" + (remaining.empty() ? "Everything is back in the chests.\r\n"
                                                                          : "These items stayed in your backpack:\r\n" + remaining)};
}

// Backpack slot for a whole stack: an empty one first (easy to return), otherwise a stack
// that can take all of it. -1 if none.
int SlotFor(const inventory::Inventory& inv, inventory::InvSlot stack, int maxStack) {
    for (int i = 0; i < inv.zones[0]; ++i)
        if (inventory::IsEmpty(inv.slots_[i])) return i;
    for (int i = 0; i < inv.zones[0]; ++i)
        if (inv.slots_[i].id == stack.id && inv.slots_[i].value_ + stack.value_ <= maxStack) return i;
    return -1;
}

ResultText LaunchMultiplayer(const Options& o, const recipes::Recipe& recipe, const transfer::Craft* craft) {
    const std::string title = craft ? "CRAFT" : "FETCH";
    if (g_blocked) return Refusal(title, "a transfer went wrong, restart the game to try again");
    const bool guest = Guest();
    Shared t = {o, title, {}, guest ? 8000u : 3000u, {}, {}, "", ""};
    uint16_t made;
    if (!chests::NumberFromHash(recipe.item, made)) return Refusal(title, "unknown item");
    const std::string recipeName = NameFor(made);
    const ULONGLONG start = GetTickCount64();

    // Our backpack must be calm (a sort may be in progress). The chests may move.
    static Picture other;  // a single thread
    auto sameBackpack = [](const Picture& a, const Picture& b) {
        for (int i = 0; i < PlayerSlots(a.inventory); ++i)
            if (!SameOne(a.inventory.slots_[i], b.inventory.slots_[i])) return false;
        return a.inventory.entity_ == b.inventory.entity_ && a.inventory.count_ == b.inventory.count_;
    };
    if (!SeeText(t.seen)) return Refusal(title, "backpack not readable, try again");
    for (bool calm = false; !calm;) {
        if (GetTickCount64() - start > kPatience) return Refusal(title, "the backpack keeps changing, try again");
        if (!WaitFor(o, kCalm)) return Refusal(title, "the game is closing");
        if (!SeeText(other)) return Refusal(title, "backpack not readable, try again");
        calm = sameBackpack(t.seen, other);
        t.seen = other;
    }

    std::vector<recipes::Need> needs;
    int missed = 0;
    for (int turn = 0;; ++turn) {
        if (turn > 0 && !SeeText(t.seen)) return CancelMultiplayer(t, "backpack or chests not readable");
        std::vector<const chests::Storage*> sort_plan;
        for (const chests::Storage& s : t.seen.state_.storages)
            if (s.entity_ != t.seen.state_.isOpen && o.usable(t.seen.state_, s)) sort_plan.push_back(&s);
        std::sort(sort_plan.begin(), sort_plan.end(), [&](const chests::Storage* a, const chests::Storage* b) {
            const float da = chests::Distance(t.seen.state_, *a), db = chests::Distance(t.seen.state_, *b);
            return da != db ? da < db : a->entity_ < b->entity_;
        });
        std::vector<recipes::Source> sources;
        for (const chests::Storage* s : sort_plan) {
            sources.push_back({s->entity_, &s->slots_});
            t.names[s->entity_] = o.name_(*s);
        }
        if (!recipes::Compute(recipe, t.seen.inventory, sources, chests::NumberFromHash, needs))
            return CancelMultiplayer(t, "an ingredient is unknown");
        std::string absent;
        std::vector<std::pair<uint16_t, recipes::TakenStack>> takes;
        for (const recipes::Need& b : needs) {
            for (const recipes::TakenStack& p : b.takes) takes.push_back({b.item, p});
            if (b.missing) absent += (absent.empty() ? "" : ", ") + std::to_string(b.missing) + " " + NameFor(b.item);
        }
        if (!absent.empty())
            return CancelMultiplayer(t, "for " + recipeName + ", still missing even with the chests: " + absent);
        if (takes.empty()) {
            if (turn == 0 && !craft) return Refusal(title, "everything is already in the backpack for " + recipeName);
            break;
        }
        // Room for ALL the remaining stacks, otherwise we do not start.
        inventory::Inventory attempt = t.seen.inventory;
        int first_ = -1;
        for (const auto& p : takes) {
            const inventory::InvSlot stack = ChestSlot(t.seen, p.second.entity_, p.second.sourceSlot);
            inventory::ItemSheet f;
            const int c = Unreadable(stack) || !inventory::ReadSheet(p.first, f) ? -1 : SlotFor(attempt, stack, f.maxStack);
            if (c < 0) return CancelMultiplayer(t, "BACKPACK FULL, not enough room for the ingredients of " + recipeName);
            if (first_ < 0) first_ = c;
            attempt.slots_[c] = {stack.id, (uint16_t)((inventory::IsEmpty(attempt.slots_[c]) ? 0 : attempt.slots_[c].value_) + p.second.quantity)};
        }
        if (turn == 0) LOG_INFO("%s multiplayer%s: for %s, %d stack(s).", title.c_str(), guest ? " (guest)" : "", recipeName.c_str(), (int)takes.size());
        const recipes::TakenStack wantedOne = takes[0].second;
        const int received = TakeStack(t, wantedOne.entity_, wantedOne.sourceSlot, first_);
        if (t.mismatch) return MultiplayerOutage(t);
        if (received <= 0) {
            // Someone got there before us: read again and start over, without insisting.
            if (++missed >= 3 || turn > 40) return CancelMultiplayer(t, t.reason_);
            continue;
        }
        Taken p = {wantedOne.entity_, wantedOne.sourceSlot, first_, std::min(received, wantedOne.quantity), takes[0].first};
        if (received > p.quantity && !GiveBack(t, p, received - p.quantity)) {
            if (t.mismatch) return MultiplayerOutage(t);
            LOG_WARN("%s: surplus kept in the backpack (%s).", title.c_str(), t.reason_.c_str());
            t.doneText += "  surplus left in your backpack: " + std::to_string(received - p.quantity) + " " + NameFor(p.item) + " (" + t.reason_ + ")\r\n";
        }
        t.taken.push_back(p);
        t.doneText += "  " + std::to_string(p.quantity) + " " + NameFor(p.item) + ", " + Where(t, p.entity_, p.chestSlot) + "\r\n";
    }
    if (!craft) {
        LOG_INFO("%s: SUCCESS for %s, %llu ms.", title.c_str(), recipeName.c_str(), (unsigned long long)(GetTickCount64() - start));
        return {true, false, "SUCCESS: everything is in the backpack for " + recipeName + ".\r\n" + t.doneText};
    }

    const Picture before = t.seen;
    transfer::CraftNow(*craft);
    if (!Session(t)) return CancelMultiplayer(t, "the craft could not be requested, " + t.reason_);
    const ULONGLONG sending = GetTickCount64();
    while (GetTickCount64() - sending < t.timeout && WaitFor(o, 15)) {
        if (!SeeText(t.seen)) continue;
        bool gone = true;
        for (const recipes::Need& b : needs)
            if (b.used) gone = gone && InTheBackpack(t.seen, b.item) <= InTheBackpack(before, b.item) - b.used;
        if (!gone) continue;
        LOG_INFO("%s: SUCCESS, %s started, %llu ms in all.", title.c_str(), recipeName.c_str(), (unsigned long long)(GetTickCount64() - start));
        return {true, false, "SUCCESS: crafting of " + recipeName + " started.\r\n" + t.doneText};
    }
    return CancelMultiplayer(t, "the game refused the crafting of " + recipeName);
}

}  // namespace

ResultText Recover(const Options& o, const recipes::Recipe& r) {
    return AloneInGame() ? Launch(o, r, nullptr) : LaunchMultiplayer(o, r, nullptr);
}
ResultText CraftNow(const Options& o, const transfer::Craft& f) {
    return AloneInGame() ? Launch(o, f.recipe, &f) : LaunchMultiplayer(o, f.recipe, &f);
}

}  // namespace fetch
