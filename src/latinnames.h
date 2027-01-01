#pragma once

#include "segments.h"

#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace aster {

class LearnedWords;

// Which of the words that are said in katakana and mostly written in Latin letters come first as
// such (setting LatinNames): those read letter by letter (えーぴーあい: API), and the names in
// latin-names.tsv, too (でぃすこーど: Discord).
enum class LatinStyle { Keep, Abbreviations, All };
LatinStyle parseLatinStyle(std::string_view value); // none, abbreviations, all

// The letters that a reading in hiragana says one after the other (えーぴーあい: API), two at
// least. Empty: it says something else, too.
std::string lettersRead(std::u32string_view reading);

class LatinNames {
public:
    void setStyle(LatinStyle style) { style_ = style; }
    LatinStyle style() const { return style_; }
    // A name a line: how it is read, and how it is written.
    bool load(const std::string &path);
    void assign(std::string_view text);

    // Puts the first candidate for `reading` with those words in letters before it. What the
    // user has in katakana in the dictionary or chose so stays.
    void applyTo(std::vector<std::string> &candidates, std::u32string_view reading,
                 const SegmentData &data, const LearnedWords *learned = nullptr) const;
    // The same of one text; `others`: what else the reading may be converted to.
    std::string apply(const std::string &text, std::u32string_view reading, const SegmentData &data,
                      const LearnedWords *learned = nullptr,
                      const std::vector<std::string> &others = {}) const;

private:
    LatinStyle style_ = LatinStyle::Keep;
    std::unordered_map<std::string, std::string> names_; // by the reading
};

} // namespace aster
