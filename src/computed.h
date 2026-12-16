#pragma once

#include <ctime>
#include <string>
#include <string_view>
#include <vector>

namespace aster {

// A candidate worked out from the reading instead of looked up.
struct Computed {
    std::string text;
    std::string comment;
};

// Dates and times (きょう → 2026/12/16, いま → 14:05) at `now`, local time.
std::vector<Computed> dateCandidates(std::u32string_view reading, const std::tm &now);

// The value of a formula ending in "=" (12*3= → 36).
std::vector<Computed> calculatorCandidates(std::u32string_view reading);

// Other ways to write a number (1234 → 1,234, 千二百三十四).
std::vector<Computed> numberCandidates(std::u32string_view reading);

// The seven digits of a postal code typed as 1000001 or 100-0001, or empty.
std::string postalCode(std::u32string_view reading);

// The local time now.
std::tm localTime();

} // namespace aster
