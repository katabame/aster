#pragma once

#include "dictionary.h"

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace aster {

// Finds kanji by what they are made of (kanji-parts.tsv, built by
// scripts/build-kanji-parts.py): さんずいあお → 清.
class KanjiParts {
public:
    struct Found {
        std::string text;
        std::string readings; // セイ、ショウ、シン
        bool operator==(const Found &) const = default;
    };

    bool load(const std::string &path);
    bool loaded() const { return dictionary_.loaded(); }

    // The kanji of which the reading names two parts or more, at least one of
    // them by the name of a radical (さんずい), and the number of strokes if
    // it ends in one (11かく). Best first; empty for any other reading.
    std::vector<Found> lookup(std::u32string_view reading, size_t limit = 12) const;

    // How a kanji is read (empty: not known).
    std::string readingsOf(const std::string &kanji) const;

private:
    struct Kanji {
        char32_t kanji = 0;
        std::u32string parts; // sorted
        int frequency = 0;
        int strokes = 0;
        std::string readings;
    };
    const Kanji *find(char32_t kanji) const;

    Dictionary dictionary_;
    std::vector<Kanji> kanji_; // sorted
};

} // namespace aster
