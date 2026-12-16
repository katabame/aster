#pragma once

#include <optional>
#include <string>
#include <string_view>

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
};

// How `text` (kanji and kana) is read, in hiragana, to convert it again: the
// words of the dictionary that make up the text at the lowest cost. The
// dictionary is sorted by reading, so this reads all of it (some tens of
// milliseconds). nullopt if part of the text cannot be read.
std::optional<std::u32string> findReading(std::u32string_view text, const ReadingData &data);

} // namespace aster
