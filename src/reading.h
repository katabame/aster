#pragma once

#include <functional>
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

// A way to read all of a text, in order.
struct Way {
    std::vector<ReadWord> words;
    int cost = 0;
};

// Up to `count` ways that read differently, the likeliest first, none of them
// costing more than `within` above that one.
std::vector<Way> findWays(std::u32string_view text, const ReadingData &data, size_t count,
                          int within = 1000000);

// All of it (nullopt if a word has no reading).
std::optional<std::u32string> readingOfWords(const std::vector<ReadWord> &words);

// The words of the likeliest way.
std::optional<std::vector<ReadWord>> findWords(std::u32string_view text, const ReadingData &data);

// The same, but where a place may be read in several ways, `score` says how likely each
// of these readings of all the text is (natural logarithms), as a model knows it: 人前で is
// ひとまえで, for all that the dictionary says of 人前. (Null: findWords.)
std::optional<std::vector<ReadWord>>
chooseWords(std::u32string_view text, const ReadingData &data,
            const std::function<std::vector<float>(const std::vector<std::u32string> &)> &score);

} // namespace aster
