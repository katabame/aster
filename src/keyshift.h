#pragma once

#include "romaji.h"

#include <memory>
#include <optional>
#include <string>
#include <string_view>

namespace aster {

// Typing with the hands one key off to the side: "kyouha" comes out as
// "lupijs" (one key to the right), romaji that does not make kana.

// The keys one to the left (direction -1: what was meant when the hands sat
// one key too far right) or to the right (+1) of the letter keys of `typed`
// (US or JIS layout). Other characters stay. nullopt when a key would fall
// off its row (left of Q, A, Z: Tab, Caps Lock, Shift type no letter).
std::optional<std::string> shiftKeys(std::string_view typed, int direction);

// A reading made of kana only: no letters or symbols left over from romaji,
// and no small kana first (ぅぴ…).
bool isCleanReading(std::u32string_view reading);

// The reading `typed` was meant to be when it was typed one key off: when
// its own reading is not clean and exactly one direction gives a clean one.
std::optional<std::u32string>
correctKeyShift(std::string_view typed, const std::shared_ptr<const RomajiTable> &table = nullptr);

// A clean reading that Japanese could be typed as: no small kana where none
// goes (てぇ: the, ぽぷぁ: popula), no ゔ, no っ before a vowel or at the end.
// What English words come out as when typed by mistake with kana on.
bool isNaturalReading(std::u32string_view reading);

// The reading of romaji typed key by key (as the composer makes it).
// `table`: the romaji table (null: the standard one). `keepTyped`: the symbols of
// numbers stay as typed (3.14), and so does what follows https:// and the like.
std::u32string readingOf(std::string_view typed, std::shared_ptr<const RomajiTable> table = nullptr,
                         bool keepTyped = false);

} // namespace aster
