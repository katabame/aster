#include "hepburn.h"

#include "kana.h"
#include "utf8.h"

#include <algorithm>
#include <cctype>
#include <iterator>
#include <optional>
#include <unordered_map>

namespace aster {

namespace {

const std::unordered_map<std::u32string_view, std::string_view> &table() {
    static const std::unordered_map<std::u32string_view, std::string_view> map = {
        {U"あ", "a"}, {U"い", "i"}, {U"う", "u"}, {U"え", "e"}, {U"お", "o"},
        {U"か", "ka"}, {U"き", "ki"}, {U"く", "ku"}, {U"け", "ke"}, {U"こ", "ko"},
        {U"さ", "sa"}, {U"し", "shi"}, {U"す", "su"}, {U"せ", "se"}, {U"そ", "so"},
        {U"た", "ta"}, {U"ち", "chi"}, {U"つ", "tsu"}, {U"て", "te"}, {U"と", "to"},
        {U"な", "na"}, {U"に", "ni"}, {U"ぬ", "nu"}, {U"ね", "ne"}, {U"の", "no"},
        {U"は", "ha"}, {U"ひ", "hi"}, {U"ふ", "fu"}, {U"へ", "he"}, {U"ほ", "ho"},
        {U"ま", "ma"}, {U"み", "mi"}, {U"む", "mu"}, {U"め", "me"}, {U"も", "mo"},
        {U"や", "ya"}, {U"ゆ", "yu"}, {U"よ", "yo"},
        {U"ら", "ra"}, {U"り", "ri"}, {U"る", "ru"}, {U"れ", "re"}, {U"ろ", "ro"},
        {U"わ", "wa"}, {U"ゐ", "i"}, {U"ゑ", "e"}, {U"を", "o"},
        {U"が", "ga"}, {U"ぎ", "gi"}, {U"ぐ", "gu"}, {U"げ", "ge"}, {U"ご", "go"},
        {U"ざ", "za"}, {U"じ", "ji"}, {U"ず", "zu"}, {U"ぜ", "ze"}, {U"ぞ", "zo"},
        {U"だ", "da"}, {U"ぢ", "ji"}, {U"づ", "zu"}, {U"で", "de"}, {U"ど", "do"},
        {U"ば", "ba"}, {U"び", "bi"}, {U"ぶ", "bu"}, {U"べ", "be"}, {U"ぼ", "bo"},
        {U"ぱ", "pa"}, {U"ぴ", "pi"}, {U"ぷ", "pu"}, {U"ぺ", "pe"}, {U"ぽ", "po"},
        {U"ゔ", "vu"},
        {U"ぁ", "a"}, {U"ぃ", "i"}, {U"ぅ", "u"}, {U"ぇ", "e"}, {U"ぉ", "o"},
        {U"ゃ", "ya"}, {U"ゅ", "yu"}, {U"ょ", "yo"}, {U"ゎ", "wa"},
        {U"しゃ", "sha"}, {U"しゅ", "shu"}, {U"しょ", "sho"}, {U"しぇ", "she"},
        {U"ちゃ", "cha"}, {U"ちゅ", "chu"}, {U"ちょ", "cho"}, {U"ちぇ", "che"},
        {U"じゃ", "ja"}, {U"じゅ", "ju"}, {U"じょ", "jo"}, {U"じぇ", "je"},
        {U"ぢゃ", "ja"}, {U"ぢゅ", "ju"}, {U"ぢょ", "jo"},
        {U"いぇ", "ye"}, {U"うぃ", "wi"}, {U"うぇ", "we"}, {U"うぉ", "wo"},
        {U"くぁ", "kwa"}, {U"ぐぁ", "gwa"}, {U"くゎ", "kwa"}, {U"ぐゎ", "gwa"},
        {U"くぃ", "kwi"}, {U"くぇ", "kwe"}, {U"くぉ", "kwo"},
        {U"つぁ", "tsa"}, {U"つぃ", "tsi"}, {U"つぇ", "tse"}, {U"つぉ", "tso"},
        {U"てぃ", "ti"}, {U"とぅ", "tu"}, {U"てゅ", "tyu"},
        {U"でぃ", "di"}, {U"どぅ", "du"}, {U"でゅ", "dyu"},
        {U"ふぁ", "fa"}, {U"ふぃ", "fi"}, {U"ふぇ", "fe"}, {U"ふぉ", "fo"}, {U"ふゅ", "fyu"},
        {U"ゔぁ", "va"}, {U"ゔぃ", "vi"}, {U"ゔぇ", "ve"}, {U"ゔぉ", "vo"},
    };
    return map;
}

// A sound: きょ, with whether っ is before it.
struct Sound {
    std::string letters;
    bool doubled = false;
    bool nasal = false;     // ん
    bool lengthens = false; // the vowel before: ー, う after お ...
    char32_t kana = 0;      // the first of it
};

std::optional<std::vector<Sound>> soundsOf(std::u32string_view reading) {
    const std::u32string kana = katakanaToHiragana(reading);
    std::vector<Sound> out;
    bool doubled = false;
    for (size_t i = 0; i < kana.size();) {
        const char32_t c = kana[i];
        if (c == U'っ') {
            if (doubled || i + 1 == kana.size()) {
                return std::nullopt; // あっ
            }
            doubled = true;
            ++i;
            continue;
        }
        Sound sound;
        sound.kana = c;
        size_t length = 1;
        const char previous = out.empty() || out.back().nasal ? '\0' : out.back().letters.back();
        if (c == U'ん') {
            sound.nasal = true;
        } else if (c == U'ー') {
            if (previous == '\0' || out.back().lengthens) {
                return std::nullopt;
            }
            sound.letters = previous;
            sound.lengthens = true;
        } else {
            auto it = table().find(std::u32string_view(kana).substr(i, 2));
            if (i + 2 <= kana.size() && it != table().end()) {
                length = 2;
                sound.letters = it->second;
            } else if (i + 1 < kana.size() && std::u32string_view(U"ゃゅょ").find(kana[i + 1]) !=
                                                  std::u32string_view::npos &&
                       (it = table().find(std::u32string_view(kana).substr(i, 1))) !=
                           table().end() &&
                       it->second.size() == 2 && it->second[1] == 'i') {
                length = 2; // きゃ: k + ya
                sound.letters = std::string(1, it->second[0]) +
                                std::string(table().at(std::u32string_view(kana).substr(i + 1, 1)));
            } else if ((it = table().find(std::u32string_view(kana).substr(i, 1))) !=
                       table().end()) {
                sound.letters = it->second;
            } else {
                return std::nullopt;
            }
            const bool after = !doubled && !out.empty() && !out.back().lengthens;
            sound.lengthens = after && length == 1 &&
                              ((c == U'う' && (previous == 'o' || previous == 'u')) ||
                               (c == U'お' && previous == 'o') || (c == U'あ' && previous == 'a') ||
                               (c == U'え' && previous == 'e'));
        }
        if (doubled && (sound.nasal || sound.lengthens ||
                        std::string_view("aiueo").find(sound.letters[0]) != std::string_view::npos)) {
            return std::nullopt; // あっん
        }
        sound.doubled = doubled;
        doubled = false;
        out.push_back(std::move(sound));
        i += length;
    }
    return out;
}

std::string_view longVowel(char vowel) {
    switch (vowel) {
    case 'a': return "ā";
    case 'u': return "ū";
    case 'e': return "ē";
    case 'o': return "ō";
    default: return "ii"; // (with the signs of the notice, too)
    }
}

std::string write(const std::vector<Sound> &sounds, bool passport) {
    std::string out;
    for (size_t i = 0; i < sounds.size(); ++i) {
        const Sound &sound = sounds[i];
        const char next = i + 1 < sounds.size() && !sounds[i + 1].nasal
                              ? sounds[i + 1].letters[0]
                              : '\0';
        if (sound.nasal) {
            const bool lips = next == 'b' || next == 'm' || next == 'p';
            out += passport && lips ? 'm' : 'n';
            if (!passport && next != '\0' && std::string_view("aiueoy").find(next) != std::string_view::npos) {
                out += '\''; // しんや, not しにゃ
            }
        } else if (sound.lengthens) {
            const char before = out.back();
            if (passport) {
                // (おお and おう are short, but みそのお is MISONOO.)
                if (sound.kana == U'あ' || sound.kana == U'え' ||
                    (sound.kana == U'お' && i + 1 == sounds.size())) {
                    out += sound.letters;
                }
            } else {
                out.pop_back();
                out += longVowel(before);
            }
        } else {
            if (sound.doubled) {
                // (っち: tch in passports, cch in the notice)
                out += passport && sound.letters[0] == 'c' ? 't' : sound.letters[0];
            }
            out += sound.letters;
        }
    }
    return out;
}

} // namespace

std::vector<std::string> hepburn(std::u32string_view reading) {
    const auto sounds = soundsOf(reading);
    if (!sounds || sounds->empty()) {
        return {};
    }
    auto capital = [](std::string text) {
        static const std::pair<std::string_view, std::string_view> signs[] = {
            {"ā", "Ā"}, {"ū", "Ū"}, {"ē", "Ē"}, {"ō", "Ō"}};
        for (const auto &[small, large] : signs) {
            if (text.compare(0, small.size(), small) == 0) {
                return text.replace(0, small.size(), large);
            }
        }
        text[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(text[0])));
        return text;
    };
    const std::string plain = write(*sounds, true);
    std::string capitals = plain;
    std::transform(capitals.begin(), capitals.end(), capitals.begin(),
                   [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
    std::vector<std::string> out;
    for (std::string &text : std::vector<std::string>{
             capital(plain), std::move(capitals), capital(write(*sounds, false))}) {
        if (std::find(out.begin(), out.end(), text) == out.end()) {
            out.push_back(std::move(text));
        }
    }
    return out;
}

} // namespace aster
