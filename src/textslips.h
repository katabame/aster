#pragma once

#include "homophones.h"
#include "reading.h"
#include "typo.h"

#include <functional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace aster {

// A character of a typed reading: how likely it is after the ones before it, and which kana are
// the likeliest there (natural logarithms).
struct TypedPlace {
    float logProb = 0.0f;
    std::vector<std::pair<char32_t, float>> others;
};
// Of all the characters of a reading, and of its end. Empty: that is not known.
using TypedPlaces = std::function<std::vector<TypedPlace>(const std::string &reading)>;

// What went wrong in the kana of a sentence that someone wrote, which reads as `words`: one that
// was left out (ありがとうござます), one too many (しましたた), a letter that never became kana
// (しまsた), another one (わ for は). `places` and `scores` come from a model that knows which
// kana follow which. `all`: what is not sure, too (for tuning).
struct TextSlip {
    Homophone word;
    float likelier = 0.0f; // the sentence is so much likelier with the other kana (logarithm)
    int cheaper = 0;       // and its words cost so much less
    float less = 0.0f;     // such a slip happens so much less often than others (logarithm)
};
std::vector<TextSlip> textSlips(std::u32string_view sentence, const std::vector<ReadWord> &words,
                                const ReadingData &data, const TypedPlaces &places,
                                const TypedScores &scores, bool all = false);

} // namespace aster
