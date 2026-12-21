#pragma once

#include <ctime>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace aster {

// A candidate worked out from the reading instead of looked up.
struct Computed {
    std::string text;
    std::string comment;
};

// Dates and times (きょう → 2026/12/16, いま → 14:05, けいろうのひ → the next one)
// at `now`, local time. A date that is a holiday says so in its comment.
std::vector<Computed> dateCandidates(std::u32string_view reading, const std::tm &now);

// A day told by how far it is or by its week (3にちご, みっかまえ,
// 3えいぎょうびご, らいしゅうのげつようび, らいげつまつ), and a year of the
// western calendar or of an era in the other (2026ねん → 令和8年).
std::vector<Computed> relativeDateCandidates(std::u32string_view reading, const std::tm &now);

// An amount in other units (5km → 3.107mi, 100f → 37.78℃). `text` is what was
// typed or its reading (30つぼ → 99.17㎡).
std::vector<Computed> unitCandidates(std::string_view text);

// A phrase of the user's dictionary with {date}, {time}, {br}, ... filled in.
// nullopt when it has none of these.
std::optional<std::string> expandTemplate(const std::string &text, const std::tm &now);

// The value of a formula ending in "=" (12*3= → 36).
std::vector<Computed> calculatorCandidates(std::u32string_view reading);

// How many "(" are missing at the start of what would be a formula with them
// (1+2)/4= → 1). 0: none, or it is no formula anyway.
size_t missingBrackets(std::u32string_view reading);

// Other ways to write a number (1234 → 1,234, 千二百三十四).
std::vector<Computed> numberCandidates(std::u32string_view reading);

// The seven digits of a postal code typed as 1000001 or 100-0001, or empty.
std::string postalCode(std::u32string_view reading);

// The local time now.
std::tm localTime();

} // namespace aster
