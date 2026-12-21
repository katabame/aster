#pragma once

#include <string>

namespace aster {

// ひらがな → カタカナ (other characters are kept).
std::u32string hiraganaToKatakana(std::u32string_view s);
// カタカナ → ひらがな (other characters are kept).
std::u32string katakanaToHiragana(std::u32string_view s);
// 全角カタカナ → 半角カタカナ, ASCII-compatible full-width → half-width.
std::u32string toHalfWidth(std::u32string_view s);
// ASCII → 全角英数.
std::u32string toFullWidthAscii(std::u32string_view s);
// 全角英数・記号 and the ideographic space → ASCII (kana are kept).
std::u32string toHalfWidthAscii(std::u32string_view s);
// 半角カタカナ → 全角カタカナ, with ﾞ and ﾟ joined to the kana before them.
std::u32string toFullWidthKana(std::u32string_view s);

// Normalizes reading text for the zenz model: katakana, space → U+3000.
std::u32string normalizeForZenz(std::u32string_view s);

// Pictographic emoji and emoji modifiers. Conversion results from the model
// never contain these, unless they are in the reading (from a shortcode): emoji
// come from the dedicated emoji lookup instead.
bool isEmoji(char32_t c);

// Checks whether `output` (a conversion result, or a prefix of one when
// `complete` is false) can be aligned with `reading`. Kana and punctuation in
// the output must match the reading exactly (hiragana and katakana are
// equivalent), and so must emoji and symbols that are in the reading; every
// other run of characters (kanji, Latin, digits, ...) must stand for a
// non-empty part of the reading of plausible length.
bool alignsWithReading(std::u32string_view output, std::u32string_view reading, bool complete);

} // namespace aster
