#pragma once

// Writes the ends of the sentences of a text in the other style: だ・である
// and です・ます (KeyAction::Restyle). Only what is sure is changed: the
// words are found with the dictionary and its parts of speech, and a verb
// is put in another form only if the dictionary has that form.

#include "reading.h"

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace aster {

enum class TextStyle { Plain, Polite }; // だ・である, です・ます

struct Restyled {
    std::u32string text;
    TextStyle style = TextStyle::Polite; // what it is written in now
    size_t changed = 0; // sentences rewritten
    size_t left = 0;    // those of the other style that could not be
    size_t sentences = 0; // that are in one or the other
    struct Place { // what was rewritten, in the text as it was, the last one first
        size_t begin = 0;
        size_t length = 0;
        std::u32string instead;
    };
    std::vector<Place> places;
};

// When both styles are there, the sentences are written in the one most of
// them are in (です・ます when as many); else all in the other. nullopt: no
// sentence ends in either (or the dictionary or its parts of speech are
// missing).
std::optional<Restyled> restyle(std::u32string_view text, const ReadingData &data);

} // namespace aster
