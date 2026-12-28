// Moves the backpack stacks into nearby chests that already hold the same item.
#pragma once
#include <windows.h>
#include <string>

#include "settings.h"

namespace stash {

struct ResultText {
    bool success = false;
    bool disable = false;  // mismatch: the mod must turn itself off
    std::string shortName;        // one line, to show under the button (UTF-8)
    std::string text_;        // the details
};

// Blocks until the end. "stop": the mod is closing. "click": a 2nd click stops everything.
ResultText Launch(const settings::Settings& r, HANDLE stopEvent, HANDLE click);

}  // namespace stash
