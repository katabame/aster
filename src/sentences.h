// The ends of the sentences of a text, by the words of the dictionary: what restyle.cpp and
// honorific.cpp change.
#pragma once

#include "reading.h"

#include <functional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace aster {

class Connection;

// Of the parts of speech in Mozc's id.def.
struct Pos {
    std::string kind;   // 動詞, 助動詞, ...
    std::string sub;    // 自立, 非自立, ...
    std::string detail; // 副詞可能, 助数詞, ...
    std::string type;   // how it inflects (活用型)
    std::string form;   // the form it is in (活用形)
};
Pos posOf(const Connection &connection, int id);

struct SentenceWord {
    std::u32string text;
    std::u32string reading;
    Pos pos;
    bool known = false;
    size_t begin = 0; // in the whole text
};

// The last words of a sentence that ends with found[last], and `more` before it. `apart`: those
// that are several (時間がかかる, とても嬉しい, 変だ: the dictionary has many) as what they are
// made of.
std::vector<SentenceWord> lastWords(const std::vector<ReadWord> &found, size_t last, size_t more,
                                    std::u32string_view text, bool apart, const ReadingData &data);

// Where the sentences of a text that have something to look at begin and end (proofread.cpp).
std::vector<std::pair<size_t, size_t>> sentencesOf(const std::u32string &text);

// Calls it with the end of each sentence that is out of brackets (what is quoted stays), and
// the word that ends there.
void forEachSentence(std::u32string_view text, const std::vector<ReadWord> &found,
                     const std::function<void(size_t end, size_t last)> &then);

} // namespace aster
