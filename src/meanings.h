#pragma once

#include "dictionary.h"

#include <string>
#include <string_view>

namespace aster {

// Meanings in Japanese (meanings.tsv: "word<TAB>meaning<TAB>sense number",
// sorted like the word dictionary; English words in lower case).
class Meanings {
public:
    bool load(const std::string &path) { return dictionary_.load(path); }
    bool loaded() const { return dictionary_.loaded(); }

    // The meaning of `text` in one line (at most `maxChars` characters), or
    // empty if it is not a known word.
    std::string describe(std::string_view text, size_t maxChars = 60) const;

private:
    Dictionary dictionary_;
};

} // namespace aster
