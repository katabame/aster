#pragma once

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace aster {

// The user's own ways to write words (own-notation.tsv, next to the user's dictionary): サーバー
// and not サーバ, お問い合わせ and not お問合せ. Notation has those of common words, by their
// parts of speech; here a text takes the place of another where that is a word.
class OwnNotation {
public:
    struct Pair {
        std::string preferred;
        std::vector<std::string> others; // that it takes the place of
        bool operator==(const Pair &) const = default;
    };
    // Whether the long vowel at the end of words such as サーバー is written.
    enum class LongVowel { Any, Written, Omitted };
    enum class Problem {
        None,
        Empty, // nothing to write, or nothing to take the place of
        Same,  // as the other
        Taken, // another line has it
        Text,  // has a tab or the like, or is too long
    };

    // As the file has it: a line a pair, the preferred text and the others with tabs between.
    // (＊ー and ＊ are the long vowel, one before the other.) Lines that begin with # stay.
    void assign(std::string_view text);
    // nullopt: the file is there, but cannot be read.
    static std::optional<OwnNotation> load(const std::string &path);
    std::string text() const;

    bool empty() const { return pairs_.empty() && longVowel_ == LongVowel::Any; }
    const std::vector<Pair> &pairs() const { return pairs_; }
    LongVowel longVowel() const { return longVowel_; }
    void setLongVowel(LongVowel wanted) { longVowel_ = wanted; }
    // Puts a pair in the place of the one at `index` (nullopt: a new one). `others`: with commas
    // or slashes between.
    Problem set(std::optional<size_t> index, const std::string &preferred, const std::string &others);
    void remove(size_t index);

    // The text as the user writes it. `words`: where its words begin and end, in order, without
    // gaps (none: not known, then the kinds of its characters tell).
    struct Word {
        size_t begin = 0;
        size_t end = 0;
        std::u32string reading = {}; // in hiragana (empty: not known)
    };
    using Words = std::vector<Word>;
    std::u32string apply(std::u32string_view text, const Words &words = {},
                         size_t *changed = nullptr) const;

private:
    std::vector<std::string> comments_;
    std::vector<Pair> pairs_;
    LongVowel longVowel_ = LongVowel::Any;
};

inline constexpr const char *kOwnNotation = "own-notation.tsv";

// What to tell when a pair was not taken.
std::string ownNotationMessage(OwnNotation::Problem problem);
// The others of a pair, as they are shown and typed.
std::string othersOf(const OwnNotation::Pair &pair);

} // namespace aster
