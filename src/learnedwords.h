#pragma once

#include "segments.h"

#include <cstddef>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace aster {

class KanjiReadings;

// The words in what the user chose, for the other sentences they are in: 齋藤
// from 齋藤さんに, for さいとうさんにれんらくする.
class LearnedWords {
public:
    struct Choice {
        std::string reading;
        std::string text;
        bool operator==(const Choice &) const = default;
    };
    using Choices = std::vector<Choice>; // the latest first
    struct Word {
        std::u32string reading;
        std::u32string text;
        // How much less likely than what the model prefers it may be (the
        // difference of the natural logarithms).
        float allowance = 0.0f;
        bool operator==(const Word &) const = default;
    };
    // A conversion with learned words in place of others.
    struct Variant {
        std::string text;
        float allowance = 0.0f;
    };

    // The word that was chosen, alone or with particles after it. nullopt: it is
    // more than one word, or the reading is not that of the whole word.
    static std::optional<Word> wordIn(const Choice &choice, const SegmentData &data,
                                      const KanjiReadings *readings);

    // Takes the words from what was chosen: of the latest ones those of whole
    // sentences, too, and of what was chosen long ago only names. There may be
    // very many, but only what is not as it was the last time is looked at
    // (nullptr: nothing was chosen).
    void assign(std::shared_ptr<const Choices> chosen, const SegmentData &data,
                const KanjiReadings *readings);
    void clear();
    // How many readings there are words for.
    size_t size() const;
    // The word for this reading (hiragana). nullptr: none was learned, or
    // several (橋 and 箸): then the sentence tells better which one is meant.
    const Word *find(std::u32string_view reading) const;

    // `text`, a conversion of `reading`, with the words learned: with each of
    // them, and with all.
    std::vector<Variant> variantsOf(std::u32string_view text, std::u32string_view reading,
                                    const SegmentData &data) const;

private:
    // The words of some of the choices, by reading, with the number of choices
    // each of them is in.
    struct Counted {
        Word word;
        size_t choices = 0;
    };
    using Counts = std::unordered_map<std::u32string, std::vector<Counted>>;

    void change(Counts &counts, const Choice &choice, bool added);
    void change(Counts &counts, std::span<const Choice> before, std::span<const Choice> now);

    std::shared_ptr<const Choices> chosen_; // that the rest is of
    SegmentData data_;
    const KanjiReadings *readings_ = nullptr;
    // Of the latest choices (made anew each time), which count more,
    struct Recent {
        Word word;
        bool several = false;
    };
    std::unordered_map<std::u32string, Recent> recent_;
    Counts older_;  // of those before them,
    Counts oldest_; // and the names of all the others.
    size_t longest_ = 0; // reading, in characters
    // What was found in the latest choices.
    struct Taken {
        std::optional<Word> word;
        std::vector<Word> parts; // of a sentence
    };
    std::unordered_map<std::string, Taken> taken_;
};

} // namespace aster
