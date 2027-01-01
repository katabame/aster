#pragma once

#include "homophones.h"
#include "reading.h"

#include <string_view>
#include <vector>

namespace aster {

class Notation;

// What is likely wrong in a sentence, apart from its kanji, with what to put in its place and
// why: 食べれる (ら抜き), おっしゃられる (二重敬語), をを (助詞の重なり), 資料を資料を
// (語の繰り返し). In the order they are in.
std::vector<Homophone> grammarOf(std::u32string_view sentence, const ReadingData &data);
// The same, when its words are known already.
std::vector<Homophone> grammarOf(std::u32string_view sentence, const std::vector<ReadWord> &words,
                                 const ReadingData &data);

// What a whole text is not of one mind about: the few sentences in です・ます among those in
// だ・である, or the other way round (文体の混在), and the words written in two ways (下さい and
// ください: 表記の混在; `notation` says which those are).
std::vector<Homophone> mixedOf(std::u32string_view text, const Notation *notation,
                               const ReadingData &data);

} // namespace aster
