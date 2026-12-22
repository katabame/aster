#pragma once

#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace aster {

class Dictionary;
class LatticeConverter;
class UserDictionary;

// One slip of the fingers in romaji: a key next to the one meant, a key left
// out, one too many, or two in the wrong order (arigatuo for arigatou).

struct TypoFix {
    enum class Kind { Swap, Neighbor, Extra, Missing };
    std::u32string reading;
    Kind kind = Kind::Swap;
};

// Calls `each` with the keys as they would be with one slip taken back, which
// was at one of the keys [first, last).
void forEachSlip(std::string_view typed, size_t first, size_t last,
                 const std::function<void(const std::string &keys, TypoFix::Kind kind)> &each);

// The readings `typed` gives with one slip taken back: kana only, each once,
// and not the reading of `typed` itself.
std::vector<TypoFix> typoFixes(std::string_view typed);

struct TypoCorrection {
    std::u32string reading;
    TypoFix::Kind kind = TypoFix::Kind::Swap;
    int cost = 0;      // the lattice's, of the corrected reading
    int typedCost = 0; // of the reading as typed
};

// The reading most likely meant, whatever the difference (for tuning).
std::optional<TypoCorrection> bestTypoFix(std::string_view typed, const LatticeConverter &lattice,
                                          const UserDictionary *user = nullptr,
                                          const std::function<bool()> &cancelled = {});

// The reading meant, if `typed` is clearly a slip: it makes much better words
// than what was typed, which is no word itself.
std::optional<std::u32string> correctTypo(std::string_view typed, const Dictionary &dictionary,
                                          const LatticeConverter &lattice,
                                          const UserDictionary *user = nullptr,
                                          const std::function<bool()> &cancelled = {});

} // namespace aster
