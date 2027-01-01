#pragma once

// Kinds of characters, as the session tells them apart.

#include <algorithm>
#include <string_view>

namespace aster {

inline bool isAsciiDigit(char32_t c) { return c >= U'0' && c <= U'9'; }
inline bool isAsciiLetter(char32_t c) {
    return (c >= U'a' && c <= U'z') || (c >= U'A' && c <= U'Z');
}
inline bool isCapital(char c) { return c >= 'A' && c <= 'Z'; }
// What the keys type, without the space.
inline bool isVisibleAscii(char32_t c) { return c > U' ' && c < 0x7F; }
inline bool isAsciiText(std::u32string_view text) { // (with it)
    return std::all_of(text.begin(), text.end(),
                       [](char32_t c) { return c == U' ' || isVisibleAscii(c); });
}
inline bool isWideAlnum(char32_t c) {
    return (c >= U'０' && c <= U'９') || (c >= U'ａ' && c <= U'ｚ') || (c >= U'Ａ' && c <= U'Ｚ');
}
inline bool isAlnum(char32_t c) { return isAsciiDigit(c) || isAsciiLetter(c) || isWideAlnum(c); }
// Kana and kanji (no marks, and no half-width kana).
inline bool isJapaneseLetter(char32_t c) {
    return (c >= U'ぁ' && c <= U'ゖ') || (c >= U'ァ' && c <= U'ヺ') || c == U'ー' || c == U'々' ||
           c == U'〆' || (c >= 0x3400 && c <= 0x9FFF) || (c >= 0xF900 && c <= 0xFAFF) ||
           (c >= 0x20000 && c <= 0x3FFFF);
}
// Those of any writing (roughly: what is no mark, sign or emoji).
inline bool isAnyLetter(char32_t c) {
    return isAsciiLetter(c) || isJapaneseLetter(c) || (c >= 0xC0 && c < 0x2000 && c != 0xD7 && c != 0xF7) ||
           (c >= 0xAC00 && c < 0xD7B0) || (c >= 0xFB00 && c < 0xFE00) || (c >= 0xFE70 && c < 0xFEFF);
}
// Whether a space goes between the two (設定 SpaceAroundAlnum).
inline bool wantSpace(char32_t left, char32_t right) {
    return (isAlnum(left) && isJapaneseLetter(right)) || (isJapaneseLetter(left) && isAlnum(right));
}

// Whether a text is one to be translated into Japanese: it has letters, and none of Japanese.
inline bool becomesJapanese(std::u32string_view text) {
    bool letters = false;
    for (const char32_t c : text) {
        if (isJapaneseLetter(c)) {
            return false;
        }
        letters = letters || isAsciiLetter(c);
    }
    return letters;
}

} // namespace aster
