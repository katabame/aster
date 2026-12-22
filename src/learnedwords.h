#pragma once

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace aster {

class KanjiReadings;
struct SegmentData;

// The words in what the user chose, for the other sentences they are in: 齋藤
// from 齋藤さんに, for さいとうさんにれんらくする.
class LearnedWords {
public:
    struct Choice {
        std::string reading;
        std::string text;
        bool operator==(const Choice &) const = default;
    };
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

    // Takes the words from what was chosen, the latest first: of the latest ones
    // those of whole sentences, too.
    void assign(const std::vector<Choice> &chosen, const SegmentData &data,
                const KanjiReadings *readings);
    void clear();
    size_t size() const { return words_.size(); }
    // The word for this reading (hiragana). nullptr: none was learned, or
    // several (橋 and 箸): then the sentence tells better which one is meant.
    const Word *find(std::u32string_view reading) const;

    // `text`, a conversion of `reading`, with the words learned: with each of
    // them, and with all.
    std::vector<Variant> variantsOf(std::u32string_view text, std::u32string_view reading,
                                    const SegmentData &data) const;

private:
    struct Learned {
        Word word;
        bool recent = false;
        bool several = false;
    };
    std::unordered_map<std::u32string, Learned> words_;
    size_t longest_ = 0; // reading, in characters
    // What was found in the choices: they change one at a time.
    struct Taken {
        std::optional<Word> word;
        std::optional<std::vector<Word>> parts; // of a sentence, if it was taken apart
    };
    std::unordered_map<std::string, Taken> taken_;
};

} // namespace aster
