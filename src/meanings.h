#pragma once

#include "dictionary.h"

#include <string>
#include <string_view>
#include <vector>

namespace aster {

// Meanings in Japanese (meanings.tsv: "word<TAB>meaning<TAB>sense number",
// sorted like the word dictionary; English words in lower case).
class Meanings {
public:
    bool load(const std::string &path) { return dictionary_.load(path); }
    // Meanings in the same format preferred for Japanese words
    // (wiktionary-meanings.tsv).
    bool loadJapanese(const std::string &path) { return japanese_.load(path); }
    // Short explanations of words that are easily taken for one another (替える, 変える), in
    // the same format (usage-notes.tsv).
    bool loadNotes(const std::string &path) { return notes_.load(path); }
    bool loaded() const {
        return dictionary_.loaded() || japanese_.loaded() || notes_.loaded();
    }

    // The meaning of `text` in one line (at most `maxChars` characters), or
    // empty if it is not a known word.
    std::string describe(std::string_view text, size_t maxChars = 60) const;
    // Every meaning of it that is known, one by one, at most `limit`.
    std::vector<std::string> senses(std::string_view text, size_t limit) const;
    // The same to tell it from the words next to it: its note, if it has one.
    std::string compare(std::string_view text) const;

private:
    Dictionary dictionary_;
    Dictionary japanese_;
    Dictionary notes_;
};

} // namespace aster
