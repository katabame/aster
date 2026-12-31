#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace aster {

// How far a word is from the one typed: 0, letters that are doubled or not (adress); 1, two in
// the wrong order (thier); 2, one too many, too few or another one; nullopt: more.
std::optional<int> mistakeIn(std::string_view typed, std::string_view word);

// English words for completion: a text file of lower-case words, one per
// line, most frequent first (english.txt).
class WordList {
public:
    bool load(const std::string &path);
    // Loads from memory (one word per line, most frequent first).
    void assign(std::string_view text);
    bool empty() const { return words_.empty(); }

    // The most frequent words starting with `prefix` (case-insensitive),
    // longer than it, lower case, most frequent first.
    std::vector<std::string> complete(std::string_view prefix, size_t limit) const;
    // How frequent `word` is (0: the most), case-insensitive; nullopt if it is
    // not in the list.
    std::optional<size_t> rank(std::string_view word) const;

    // The word that one with a mistake in it was meant to be (adress: address): one of the more
    // frequent ones that differs in one letter, in the order of two, or in which letters are
    // doubled. nullopt: there is none, or it is in the list as it is.
    // (Not for several threads at once: what it needs is made when it is asked first.)
    std::optional<std::string> meant(std::string_view word) const;

private:
    void index() const;

    std::vector<std::string> words_; // by frequency
    std::vector<uint32_t> sorted_;   // indices into words_, alphabetical
    // For `meant`: the hashes of the words without one of their letters, and without the doubled
    // ones, with the words they are of.
    mutable std::vector<std::pair<uint32_t, uint32_t>> alike_;
};

} // namespace aster
