#pragma once

#include "ownnotation.h"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace aster {

// How a number before what it counts is written (setting NumberStyle): 3人, 20分前, or
// 三人, 二十分前.
enum class NumberStyle { Keep, Arabic, Kanji };
NumberStyle parseNumberStyle(std::string_view value);

// A number in a text, with what it counts.
struct CountedNumber {
    uint64_t value = 0;
    size_t digits = 0; // characters of the number,
    size_t length = 0; // and with the counter
    bool arabic = false;
};

// The one that begins at `at`.
std::optional<CountedNumber> countedNumberAt(std::u32string_view text, size_t at);

// Whether `reading` (hiragana) is how that is read: さんにん for 三人, but not ひとり for 一人.
// `whole`: nothing else is in it. (Else it has it somewhere: 令和八年.)
bool isReadAs(std::u32string_view reading, std::u32string_view counted, const CountedNumber &number,
              bool whole = true);

// Takes away the candidates that are another number than `reading` is (8時間 for しちじかん),
// if there is one that is this number.
void dropOtherNumbers(std::vector<std::string> &candidates, std::u32string_view reading);

// It in the other style; the same text where it is not written so (一度, 一番).
std::u32string inStyle(std::u32string_view counted, const CountedNumber &number, NumberStyle style);

// All of those in a text, where its words say that they are numbers. `words` with their
// readings, as OwnNotation takes them; they are those of the new text then. `changed`:
// how many more were changed. `written`: a number in digits is changed, too, if the
// readings only have it as it is (3にん; what was typed so stays else).
std::u32string inNumberStyle(std::u32string_view text, OwnNotation::Words &words,
                             NumberStyle style, size_t *changed = nullptr,
                             bool written = false);

} // namespace aster
