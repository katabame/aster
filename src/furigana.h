#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace aster {

// How readings are written with the kanji.
enum class FuriganaStyle {
    Paren,  // 学校（がっこう）に行（い）く
    Html,   // <ruby>学校<rt>がっこう</rt></ruby>
    Aozora, // ｜学校《がっこう》 (青空文庫)
};
constexpr int kFuriganaStyles = 3;

// "paren", "html" or "aozora"; anything else is "paren".
FuriganaStyle parseFuriganaStyle(std::string_view value);

// A part of a text; `reading` is empty for what needs none (kana, signs).
struct FuriganaPart {
    std::u32string text;
    std::u32string reading;
    bool operator==(const FuriganaPart &) const = default;
};

// Which kanji of `text` read what: the kana in it have to be in `reading`
// (食べる, たべる: 食 reads た). Where that cannot be, the whole has the reading.
std::vector<FuriganaPart> splitFurigana(std::u32string_view text, std::u32string_view reading);

// Whether there is any kanji to have a reading.
bool hasKanji(std::u32string_view text);

std::string writeFurigana(const std::string &text, const std::string &reading,
                          FuriganaStyle style);
// What is written as it is (in HTML, < is &lt;).
std::string writePlain(const std::string &text, FuriganaStyle style);

} // namespace aster
