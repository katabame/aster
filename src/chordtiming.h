#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace aster {

// What the times between keys say of keys that are pressed together, in milliseconds (setting
// ChordTiming): the same for all, or as chordfit.h finds them for one's own fingers.
struct ChordTiming {
    // Of romaji.
    uint32_t together = 25; // which of two keys was first tells nothing
    uint32_t apart = 50;    // the second is of the next chord,
    uint32_t farApart = 90; // even if they make a syllable
    uint32_t overlap = 60;  // and the first is released so soon after it
    // Of a layout of kana: two keys that go down within this time are meant together, whatever
    // goes up first; else only if the first one is held until the second is up, or for as long
    // as this with it.
    uint32_t pair = 50;
    uint32_t held = 60;
    bool operator==(const ChordTiming &) const = default;

    // Six numbers, in this order ("": those above). nullopt: it is no such thing.
    static std::optional<ChordTiming> parse(std::string_view text);
    std::string text() const; // ("" for those above)
};

} // namespace aster
