#pragma once

#include "latinnames.h"
#include "numberstyle.h"
#include "ownnotation.h"
#include "segments.h"

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace aster {

// The ways to write a word the user prefers (ください, not 下さい), also in the
// middle of a sentence. The words that can be chosen for are in notation.tsv.
class Notation {
public:
    struct Form {
        std::string name; // as in the setting (できる)
        std::string stem; // what a word written so begins with (でき)
    };
    struct Group {
        std::string reading; // of the stems
        std::string pos;     // the start of Mozc's name of the part of speech (or several: a|b)
        bool whole = false;  // the word is the stem, no ending follows
        std::string ending;  // parts of speech of the words that change if they end with it (私達)
        std::vector<Form> forms;
        std::optional<size_t> preferred;
    };

    // Prefers this form of one group, and nothing else.
    static Notation preferring(Group group, size_t form);
    bool load(const std::string &path);
    bool assign(std::string_view text);

    // Takes the setting: names of forms, separated by commas or spaces. Those
    // not known are passed over; of two for one word the last counts.
    void prefer(std::string_view setting);
    // The setting with another choice for the word at `group` (none: no form is
    // preferred). Names that are not known go.
    std::string settingWith(size_t group, std::optional<size_t> form) const;
    // The user's own pairs, which go on from what these make of a text.
    void setOwn(OwnNotation own) { own_ = std::move(own); }
    const OwnNotation &own() const { return own_; }
    // How numbers before what they count are written, last of all.
    void setNumbers(NumberStyle style) { numbers_ = style; }
    NumberStyle numbers() const { return numbers_; }
    // Which words come first in Latin letters (before all the others, and only in conversions).
    void setLatin(LatinNames latin) { latin_ = std::move(latin); }
    const LatinNames &latin() const { return latin_; }
    // Whether there is anything to do.
    bool active() const {
        return active_ || !own_.empty() || numbers_ != NumberStyle::Keep;
    }
    const std::vector<Group> &groups() const { return groups_; }

    // `text`, a conversion of `reading`, written as preferred (the same text
    // when nothing is).
    std::string apply(const std::string &text, std::u32string_view reading,
                      const SegmentData &data) const;
    // The same for one word (`reading` in hiragana, `lid` and `rid` as in
    // Connection) between `before` and `after`.
    std::string applyToWord(std::string word, const std::string &reading, int lid, int rid,
                            std::u32string_view before, std::u32string_view after,
                            const SegmentData &data) const;
    // Puts the preferred way first among the candidates for `reading`; what
    // was first comes after it.
    void applyTo(std::vector<std::string> &candidates, std::u32string_view reading,
                 const SegmentData &data) const;

private:
    std::vector<Group> groups_;
    bool active_ = false; // one of them is preferred
    OwnNotation own_;
    NumberStyle numbers_ = NumberStyle::Keep;
    LatinNames latin_;
};

} // namespace aster
