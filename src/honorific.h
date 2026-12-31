// Says a text out of respect (敬語): the verbs at the ends of its sentences, of what somebody
// respected does (尊敬語, ご覧になる) or of what one does oneself (謙譲語, 拝見する), and some
// words. The tense, the negative and です・ます stay as they are. Only what is in the tables
// (honorificdata.h) is changed.
#pragma once

#include "reading.h"

#include <string>
#include <string_view>
#include <vector>

namespace aster {

struct Honorific {
    enum class Kind { Respectful, Humble, Formal }; // 尊敬語, 謙譲語, 丁寧語
    std::u32string text; // all of it
    Kind kind = Kind::Respectful;
    bool operator==(const Honorific &) const = default;
};

// All there are, those of respect first. With several sentences there is one of each kind.
std::vector<Honorific> honorifics(std::u32string_view text, const ReadingData &data);

// Of a word (or a set phrase) that is all of the text. That needs no dictionary.
std::vector<Honorific> honorificsOfWord(std::u32string_view word);

// What a kind is called, for the user.
const char *kindName(Honorific::Kind kind);

} // namespace aster
