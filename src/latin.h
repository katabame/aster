#pragma once

#include <string_view>

namespace aster {

// Rough checks of whether a word in Latin letters can be how the user's
// kana reads (Linux for りなっくす, HTML for えいちてぃーえむえる). The model
// copies words from the context (Linux for へんこう); these keep such words
// out of the conversions.

// Whether a word that starts with `letter` can start with the kana `first`:
// the sound of the letter or its name (H is えいち). Anything that is not a
// letter can start with anything.
bool latinCanStartWith(char32_t letter, char32_t first);

// Whether the word `word` can read `kana` (hiragana or katakana). Both are
// reduced to their consonants, with the sounds Japanese does not tell apart
// taken as one (l and r, b, p and v, ...), and must nearly agree; a word in
// capitals may also be read letter by letter. Symbols and digits in the word
// are ignored; a word without letters reads anything.
bool latinReads(std::u32string_view word, std::u32string_view kana);

} // namespace aster
