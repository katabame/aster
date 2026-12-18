#pragma once

#include "segments.h"

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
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
        std::string pos;     // the start of Mozc's name of the part of speech
        bool whole = false;  // the word is the stem, nothing follows
        std::vector<Form> forms;
        std::optional<size_t> preferred;
    };

    bool load(const std::string &path);
    bool assign(std::string_view text);

    // Takes the setting: names of forms, separated by commas or spaces. Those
    // not known are passed over; of two for one word the last counts.
    void prefer(std::string_view setting);
    // The setting with another choice for the word at `group` (none: no form is
    // preferred). Names that are not known go.
    std::string settingWith(size_t group, std::optional<size_t> form) const;
    // Whether there is anything to do.
    bool active() const { return active_; }
    const std::vector<Group> &groups() const { return groups_; }

    // `text`, a conversion of `reading`, written as preferred (the same text
    // when nothing is).
    std::string apply(const std::string &text, std::u32string_view reading,
                      const SegmentData &data) const;
    // Puts the preferred way first among the candidates for `reading`; what
    // was first comes after it.
    void applyTo(std::vector<std::string> &candidates, std::u32string_view reading,
                 const SegmentData &data) const;

private:
    std::vector<Group> groups_;
    bool active_ = false;
};

} // namespace aster
