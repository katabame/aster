#pragma once

#include "dictionary.h"

#include <optional>
#include <string>
#include <unordered_set>
#include <string_view>
#include <vector>

namespace aster {

// What is offered besides the conversion (mozc-extras.tsv, from Mozc's data):
// reading corrections, symbols, emoticons, single kanji and kanji variants.
struct Extra {
    enum class Kind { Correction, Symbol, Emoticon, Kanji, Variant };
    Kind kind = Kind::Symbol;
    std::string text;
    std::string comment; // the right reading, a description, a variant's kind
};

class Extras {
public:
    bool load(const std::string &path) {
        symbols_.reset();
        return dictionary_.load(path);
    }
    bool loaded() const { return dictionary_.loaded(); }

    // Entries for a reading (or, for variants, a kanji), best first.
    std::vector<Extra> lookup(std::string_view key) const;

    // Whether a symbol or emoticon reads so. Only those with punctuation that
    // the settings may change (、。！？〜) are known.
    bool isSymbol(const std::string &text) const;

    // Parses one entry's kind and comment ("kind<TAB>comment").
    static bool parse(const Dictionary::Entry &entry, Extra &out);

private:
    Dictionary dictionary_;
    mutable std::optional<std::unordered_set<std::string>> symbols_; // once asked
};

} // namespace aster
