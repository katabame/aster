#pragma once

#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace aster {

class Dictionary;

// Readings of single kanji (the "kanji" entries of mozc-extras.tsv), to tell
// whether a conversion can be read as the reading character by character:
// 返還 is へんかん, but 返還可 is not (可 has no kana left to read).
class KanjiReadings {
public:
    bool load(const std::string &path);
    // Loads from memory, in mozc-extras.tsv's format (for tests).
    void assign(std::string_view text);
    bool empty() const { return readings_.empty(); }

    // Whether `text` reads as `reading`: kana as written, each kanji as one
    // of its readings (also voiced, 株式会社 がいしゃ, or with a small っ,
    // 日記 にっき; 々 as the kanji before it), and words that are not read
    // kanji by kanji (今日 きょう) as `dictionary` (may be null) has them.
    // Characters without readings to check (digits, letters, symbols, kanji
    // not in the data) may read as anything.
    bool explains(std::u32string_view text, std::u32string_view reading,
                  const Dictionary *dictionary) const;

    // The reading a kanji has most often, as far as the data tells (empty:
    // not in the data).
    std::u32string commonReading(char32_t kanji) const;

private:
    std::unordered_map<char32_t, std::vector<std::u32string>> readings_;
    std::unordered_map<char32_t, std::pair<int, std::u32string>> common_; // rank, reading
};

} // namespace aster
