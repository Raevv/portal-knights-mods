// Takes from the chests exactly what a recipe is missing, then starts the
// craft if it was requested. One transfer at a time, totals compared
// after each one. If something fails, the items go back to their chest.
#pragma once
#include <windows.h>
#include <functional>
#include <string>

#include "chests.h"
#include "transfer.h"

namespace fetch {

struct Options {
    std::function<bool(const chests::State&, const chests::Storage&)> usable;
    std::function<std::string(const chests::Storage&)> name_;
    HANDLE stopEvent;  // the mod is closing
};

struct ResultText {
    bool success = false;
    bool disable = false;  // totals do not match: the mod must turn itself off
    std::string text_;        // to show to the user
};

// They block until the verdict. Call only from the mod's own thread.
ResultText Recover(const Options& o, const recipes::Recipe& r);
ResultText CraftNow(const Options& o, const transfer::Craft& f);

}  // namespace fetch
