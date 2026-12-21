#pragma once

// Words worth registering, found among what is committed one after the other
// (山田, 花子は: 山田花子). 設定 SuggestWords.

#include "segments.h"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace aster {

struct CompoundWord {
    std::u32string reading;
    std::u32string text;
    bool operator==(const CompoundWord &) const = default;
};

// The noun that two pieces of text committed one after the other make, if it is
// in no dictionary: all of the first and the beginning of the second, without
// the particles after it.
std::optional<CompoundWord> compoundOf(std::u32string_view text, std::u32string_view reading,
                                       std::u32string_view nextText,
                                       std::u32string_view nextReading, const SegmentData &data);

// How often such words were written, in a file next to the history (one a line:
// reading, word, times or "-" once it was offered, and when). Also of the
// sentences written in pieces (設定 PredictPhrases).
class WordCounts {
public:
    // A word is offered when it was written this often.
    static constexpr int kOften = 3;

    explicit WordCounts(int often = kOften) : often_(often) {}

    // "": only in memory.
    void setPath(const std::string &path);
    // Counts it. Whether it is to be offered (it never was, and is written often).
    bool count(const std::string &reading, const std::string &text, int64_t time);
    // It was offered: never again.
    void offered(const std::string &reading, const std::string &text, int64_t time);
    // The same for every reading of `text`, if it was counted. False: it was not.
    bool never(const std::string &text, int64_t time);
    void clear();

private:
    struct Item {
        std::string reading, text;
        int times = 0; // 0: offered
        int64_t time = 0;
    };
    Item &item(const std::string &reading, const std::string &text);
    void save();

    int often_;
    std::string path_;
    std::vector<Item> items_;
};

} // namespace aster
