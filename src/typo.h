#pragma once

#include "typedkeys.h"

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
// out, one too many, or two in the wrong order (arigatuo for arigatou). In
// chords, whose keys have no order: two chords in the wrong one, a chord that
// was released too early (yo, k for kyo), or two that were pressed as one.

struct TypoFix {
    enum class Kind { Swap, Neighbor, Extra, Missing, Split, Joined };
    std::u32string reading;
    Kind kind = Kind::Swap;
};

// Calls `each` with the romaji as it would be with one slip taken back, which
// was at one of the keys [first, last).
void forEachSlip(const TypedKeys &typed, size_t first, size_t last,
                 const std::function<void(const std::string &keys, TypoFix::Kind kind)> &each);

// The readings `typed` gives with one slip taken back: kana only, each once,
// and not the reading of `typed` itself.
std::vector<TypoFix> typoFixes(const TypedKeys &typed);

struct TypoCorrection {
    std::u32string reading;
    TypoFix::Kind kind = TypoFix::Kind::Swap;
    int cost = 0;      // the lattice's, of the corrected reading
    int typedCost = 0; // of the reading as typed
};

// The readings most likely meant of keys of any length (but a whole page), up to `most` of them,
// the likeliest first: those that cost at least `least` less than what was typed. Only what is
// around the slip is looked at anew, so that it takes a few milliseconds. While more is being
// typed (typed.complete) the end is left alone: it is no word yet.
std::vector<TypoCorrection> likelyFixes(const TypedKeys &typed, const LatticeConverter &lattice,
                                        const UserDictionary *user, size_t most, int least,
                                        const std::function<bool()> &cancelled = {});

// The reading most likely meant, whatever the difference (for tuning).
std::optional<TypoCorrection> bestTypoFix(const TypedKeys &typed, const LatticeConverter &lattice,
                                          const UserDictionary *user = nullptr,
                                          const std::function<bool()> &cancelled = {});

// How likely it is that readings are typed (natural logarithms; empty: that is not known), all of
// each (`whole`) or as the beginning of more.
using TypedScores =
    std::function<std::vector<float>(const std::vector<std::string> &readings, bool whole)>;

// The reading meant, if `typed` is clearly a slip: it makes much better words
// than what was typed, which is no word itself, and is much likelier to `scores`.
std::optional<std::u32string> correctTypo(const TypedKeys &typed, const Dictionary &dictionary,
                                          const LatticeConverter &lattice,
                                          const UserDictionary *user = nullptr,
                                          const std::function<bool()> &cancelled = {},
                                          const TypedScores &scores = {});

} // namespace aster
