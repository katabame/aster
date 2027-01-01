#pragma once

#include "learnedwords.h"
#include "textwords.h"

#include <cstddef>
#include <functional>
#include <string>
#include <vector>

namespace aster {

class Zenz;
struct ConversionData;

struct TextWords {
    std::vector<TextWord> words; // those that mend most first
    size_t clauses = 0;          // of the texts
    bool stopped = false;        // (then nothing was found)
};

// Looks in texts that the user wrote for the words to learn (齋藤, where 斎藤
// comes out): it finds the readings of the texts, converts them, and compares.
// Only words that are always written in one way there, whose reading is sure,
// and which come out right in those texts once they are learned.
// `chosen`: what was learned already. `progress` is told how much is done (up to
// 1); false stops it. Without the model (`zenz` null) the lattice converts, as
// it does for typing.
TextWords findTextWords(const std::vector<std::u32string> &texts, Zenz *zenz,
                        const ConversionData &data, const LearnedWords::Choices &chosen,
                        const std::function<bool(double)> &progress = {});

// The same for the settings window, as a TextWordsReport of the texts in these documents, and in
// those of these folders that were not looked at yet (`seen`), the newest first and as many as
// are done in some minutes. `write` is given one line after the other; false: nobody reads them
// any more, so it stops. Returns whether it came to the end.
bool reportTextWords(const std::vector<std::string> &files, const SeenDocuments &seen, Zenz *zenz,
                     const ConversionData &data, const LearnedWords::Choices &chosen,
                     const std::function<bool(const std::string &line)> &write);

} // namespace aster
