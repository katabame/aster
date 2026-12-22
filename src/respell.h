#pragma once

#include <cstddef>
#include <string>
#include <string_view>

namespace aster {

class Notation;
struct ReadingData;
struct SessionConfig;

// Writes a text that is there already as the settings say (KeyAction::Respell).
struct Respelled {
    std::u32string text;
    size_t changed = 0; // places
};

// The marks, digits and letters, with the settings Punctuation, Symbols,
// HalfWidthSymbols, WaveDash, AlnumWidth and SpaceAroundAlnum. What these leave
// as it is typed stays as it is written. The text may be anything, so what looks
// like code or an address does too: only beside Japanese does a symbol get wider.
Respelled respellMarks(std::u32string_view text, const SessionConfig &config);

// The words, with the setting Notation (下さい, ください). Those of the user's
// dictionary stay.
Respelled respellWords(std::u32string_view text, const Notation &notation, const ReadingData &data);

} // namespace aster
