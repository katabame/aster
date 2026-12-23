#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace aster {

class Connection;
class Dictionary;
class KanjiReadings;
class UserDictionary;

// What finding a reading uses; each may be null.
struct ReadingData {
    const Dictionary *dictionary = nullptr;
    const Connection *connection = nullptr;
    const KanjiReadings *readings = nullptr;
    const UserDictionary *user = nullptr;
    // Names that the dictionary does not have (names.tsv). Some are titles that look
    // like the end of a sentence (好きだった): not for telling words apart.
    const Dictionary *names = nullptr;
};

// How `text` (kanji and kana) is read, in hiragana, to convert it again: the
// words of the dictionary that make up the text at the lowest cost. The
// dictionary is sorted by reading, so this reads all of it (some tens of
// milliseconds). nullopt if part of the text cannot be read.
std::optional<std::u32string> findReading(std::u32string_view text, const ReadingData &data);

// A word of a text: text[begin, end) reads `reading`.
struct ReadWord {
    size_t begin = 0;
    size_t end = 0;
    std::u32string reading; // (empty: a kanji that nothing reads)
    int lid = -1; // parts of speech, as in Connection (-1: not known)
    int rid = -1;
    bool known = false; // a word of a dictionary (not a character alone)
    // By how much (in costs) it is less likely that this is read in another way:
    // 0 if nothing is known of it.
    int otherwise = 0;
};

// The same as words, all of the text in order.
std::optional<std::vector<ReadWord>> findWords(std::u32string_view text, const ReadingData &data);

} // namespace aster
