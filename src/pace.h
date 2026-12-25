#pragma once

#include <cstdint>

namespace aster {

// How something was typed: only these numbers, and nothing of the text.
struct Pace {
    uint64_t characters = 0;   // that were committed
    uint64_t milliseconds = 0; // from key to key, but for the pauses
    uint64_t keys = 0;         // pressed for them,
    uint64_t erased = 0;       // and how many of those were a BackSpace

    Pace &operator+=(const Pace &more) {
        characters += more.characters;
        milliseconds += more.milliseconds;
        keys += more.keys;
        erased += more.erased;
        return *this;
    }
    bool operator==(const Pace &) const = default;
};

} // namespace aster
