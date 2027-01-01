#pragma once

#include "segments.h"

#include <string>
#include <string_view>
#include <vector>

namespace aster {

// Whether one has all the kanji of the other: 結び付く and 結びつく are the same
// word, written in two ways.
bool sameWord(std::u32string_view a, std::u32string_view b);

// `text`, a conversion of `reading`, with the words that `other`, another
// conversion of it, has in other kanji as they are there (以外と簡単, 意外と簡単:
// 意外と簡単). Only words of the dictionary that both write in kanji: what is in
// kana in one of them is a way of writing, not a mistake. `kept`: 1 for each kana
// whose word is to stay. Empty: there is none.
std::string withHomophonesOf(std::u32string_view text, std::u32string_view other,
                             std::u32string_view reading, const SegmentData &data,
                             std::u32string_view kept = {});

// A word of a text that another conversion of it has in other kanji.
struct Homophone {
    size_t begin = 0;  // in the text
    size_t length = 0;
    std::u32string instead;
    std::string reason = {}; // why, if it is no homophone (see grammar.h)
    float likelier = 0.0f;   // by how much, to the model (natural logarithm), if it is one
    bool operator==(const Homophone &) const = default;
};

// Those of `text`, each to be put in its place on its own. Stricter than the
// above, as the text may be anyone's: only common words for common words.
std::vector<Homophone> homophonesOf(std::u32string_view text, std::u32string_view other,
                                    std::u32string_view reading, const SegmentData &data);

} // namespace aster
