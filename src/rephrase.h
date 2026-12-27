// Other words for a selected one, as they fit where it stands.
#pragma once

#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace aster {

// Longer texts are no word.
constexpr size_t kMaxRephrased = 24;

struct Rephrasing {
    std::string text; // what takes the place of the selected text
    std::string word; // the word in it (of 困難だ: 困難)

    bool operator==(const Rephrasing &) const = default;
};

// A word that can be said for another (data/synonyms.tsv).
struct Synonym {
    std::string word;
    // Of a verb for a verb, how the one it stands for and it are conjugated:
    // kVerbTypes, or "-" if only its dictionary form is known.
    std::string verbs;
};

// What can be said for each word, the closest first: verbs and adjectives as in
// a dictionary, and those of nouns with する and な as words of their own.
using SynonymsOf = std::function<std::vector<Synonym>(const std::string &word)>;

// What may be said for `text`, a word or one with what goes with it behind (重要
// なのは, 考えている), which stays. `after` is what follows it: 重要 is another kind
// of word before な than before が, and 考え before た than before を. Verbs and
// adjectives are found, and said, in the form they are in. Those of both verbs
// are there if the text may be either (行った: 行く, 行う).
std::vector<Rephrasing> rephrase(std::u32string_view text, std::u32string_view after,
                                 const SynonymsOf &synonyms);

// The words, as they are in a dictionary, that `text` may be (考えました: 考える, 行った: 行く,
// 行う, 重要な: 重要), of those that are `known`. Itself, if it is one.
std::vector<std::string> dictionaryForms(std::u32string_view text,
                                         const std::function<bool(const std::string &)> &known);

} // namespace aster
