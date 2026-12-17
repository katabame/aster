#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace aster {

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

private:
    std::vector<std::string> words_; // by frequency
    std::vector<uint32_t> sorted_;   // indices into words_, alphabetical
};

} // namespace aster
