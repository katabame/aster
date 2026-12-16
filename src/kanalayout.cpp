#include "kanalayout.h"

#include <string_view>

namespace aster {

namespace {

struct KanaKey {
    unsigned code;
    char ch;        // on a JIS keyboard
    char shiftedCh; // 0: none
    char32_t kana;
    char32_t shifted;
};

constexpr KanaKey kKeys[] = {
    {2, '1', '!', U'ぬ', U'ぬ'},    {3, '2', '"', U'ふ', U'ふ'},
    {4, '3', '#', U'あ', U'ぁ'},    {5, '4', '$', U'う', U'ぅ'},
    {6, '5', '%', U'え', U'ぇ'},    {7, '6', '&', U'お', U'ぉ'},
    {8, '7', '\'', U'や', U'ゃ'},   {9, '8', '(', U'ゆ', U'ゅ'},
    {10, '9', ')', U'よ', U'ょ'},   {11, '0', 0, U'わ', U'を'},
    {12, '-', '=', U'ほ', U'ほ'},   {13, '^', '~', U'へ', U'へ'},
    {124, 0, '|', U'ー', U'ー'},
    {16, 'q', 'Q', U'た', U'た'},   {17, 'w', 'W', U'て', U'て'},
    {18, 'e', 'E', U'い', U'ぃ'},   {19, 'r', 'R', U'す', U'す'},
    {20, 't', 'T', U'か', U'か'},   {21, 'y', 'Y', U'ん', U'ん'},
    {22, 'u', 'U', U'な', U'な'},   {23, 'i', 'I', U'に', U'に'},
    {24, 'o', 'O', U'ら', U'ら'},   {25, 'p', 'P', U'せ', U'せ'},
    {26, '@', '`', U'゛', U'゛'},   {27, '[', '{', U'゜', U'「'},
    {30, 'a', 'A', U'ち', U'ち'},   {31, 's', 'S', U'と', U'と'},
    {32, 'd', 'D', U'し', U'し'},   {33, 'f', 'F', U'は', U'は'},
    {34, 'g', 'G', U'き', U'き'},   {35, 'h', 'H', U'く', U'く'},
    {36, 'j', 'J', U'ま', U'ま'},   {37, 'k', 'K', U'の', U'の'},
    {38, 'l', 'L', U'り', U'り'},   {39, ';', '+', U'れ', U'れ'},
    {40, ':', '*', U'け', U'け'},   {43, ']', '}', U'む', U'」'},
    {44, 'z', 'Z', U'つ', U'っ'},   {45, 'x', 'X', U'さ', U'さ'},
    {46, 'c', 'C', U'そ', U'そ'},   {47, 'v', 'V', U'ひ', U'ひ'},
    {48, 'b', 'B', U'こ', U'こ'},   {49, 'n', 'N', U'み', U'み'},
    {50, 'm', 'M', U'も', U'も'},   {51, ',', '<', U'ね', U'、'},
    {52, '.', '>', U'る', U'。'},   {53, '/', '?', U'め', U'・'},
    {89, '\\', '_', U'ろ', U'ろ'},
};

} // namespace

char32_t kanaOfKey(unsigned code, bool shift) {
    for (const auto &key : kKeys) {
        if (key.code == code) {
            return shift ? key.shifted : key.kana;
        }
    }
    return 0;
}

char32_t kanaOfCharacter(char c) {
    if (c == 0) {
        return 0;
    }
    for (const auto &key : kKeys) {
        if (key.ch == c) {
            return key.kana;
        }
        if (key.shiftedCh == c) {
            return key.shifted;
        }
    }
    return 0;
}

char32_t addVoicedMark(char32_t kana, char32_t mark) {
    constexpr std::u32string_view plain = U"かきくけこさしすせそたちつてとはひふへほう";
    constexpr std::u32string_view voiced = U"がぎぐげござじずぜぞだぢづでどばびぶべぼゔ";
    constexpr std::u32string_view half = U"はひふへほ";
    constexpr std::u32string_view halfVoiced = U"ぱぴぷぺぽ";
    if (mark == U'゛') {
        const auto i = plain.find(kana);
        return i == std::u32string_view::npos ? 0 : voiced[i];
    }
    if (mark == U'゜') {
        const auto i = half.find(kana);
        return i == std::u32string_view::npos ? 0 : halfVoiced[i];
    }
    return 0;
}

} // namespace aster
