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

// What can be said for each word, the closest first (data/synonyms.tsv: verbs
// and adjectives as in a dictionary, and those of nouns with する and な as
// words of their own).
using SynonymsOf = std::function<std::vector<std::string>(const std::string &word)>;

// What may be said for `text`, a word or one with a particle or the like behind
// it (重要なのは), which stays. `after` is what follows it: 重要 is another
// kind of word before な than before が. Verbs are only found as in a
// dictionary (使う), those with する and adjectives in every form.
std::vector<Rephrasing> rephrase(std::u32string_view text, std::u32string_view after,
                                 const SynonymsOf &synonyms);

} // namespace aster
