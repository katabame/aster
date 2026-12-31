#pragma once

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace aster {

class Connection;
class Dictionary;
class LatticeConverter;
class UserDictionary;

// What a conversion is taken apart with; each may be null (without the
// dictionary and its parts of speech nothing is taken apart).
struct SegmentData {
    const Dictionary *dictionary = nullptr;
    const Connection *connection = nullptr;
    const LatticeConverter *lattice = nullptr;
    const UserDictionary *user = nullptr;
    bool operator==(const SegmentData &) const = default;
};

// A word of a conversion: text[textBegin, textEnd) is what reading[begin, end)
// became.
struct AlignedWord {
    size_t begin = 0;
    size_t end = 0;
    size_t textBegin = 0;
    size_t textEnd = 0;
    int lid = -1; // parts of speech, as in Connection
    int rid = -1;
    bool known = false; // a word of a dictionary (not one kana, or guessed)
    bool user = false;  // of the user's
};

// Takes `text`, a conversion of `reading`, apart into words, by the lowest
// costs (as Mozc's). Together they always are the whole text and reading.
// Empty: it cannot be done.
std::vector<AlignedWord> alignWords(std::u32string_view text, std::u32string_view reading,
                                    const SegmentData &data);

// The words that one of the dictionary is made of: it has many of several
// (お待ち下さい, 良い本, 子供の頃), whose first and last have the parts of
// speech that it has at its ends (`lid`, `rid`). Empty: it is one word.
std::vector<AlignedWord> partsOf(std::u32string_view word, std::u32string_view reading, int lid,
                                 int rid, const SegmentData &data);

// A part of a sentence that is converted on its own (文節): a word and what
// depends on it (学校では).
struct TextSegment {
    std::u32string text;
    std::u32string reading;
    bool operator==(const TextSegment &) const = default;
};

// The segments of a conversion, in order. Empty: it cannot be taken apart.
std::vector<TextSegment> findSegments(std::u32string_view text, std::u32string_view reading,
                                      const SegmentData &data);

// The same of a reading, that was converted to `text` or was not yet (empty): how each
// reads. Empty: they cannot be told.
std::vector<std::u32string> splitReading(std::u32string_view reading, std::u32string_view text,
                                         const SegmentData &data);

// Between the reading and the text in a request for them.
constexpr char32_t kSegmentsSeparator = 0xEE01;

} // namespace aster
