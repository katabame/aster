#include "latin.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace aster {

namespace {

// Consonant classes: the sounds Japanese tells apart.
constexpr uint8_t K = 1 << 0; // k g (q, hard c)
constexpr uint8_t S = 1 << 1; // s z sh j (soft c, th)
constexpr uint8_t T = 1 << 2; // t d ch ts
constexpr uint8_t N = 1 << 3; // n
constexpr uint8_t H = 1 << 4; // h f (ph)
constexpr uint8_t B = 1 << 5; // b p v
constexpr uint8_t M = 1 << 6; // m
constexpr uint8_t R = 1 << 7; // r l

char32_t lowerLetter(char32_t c) {
    return c >= U'A' && c <= U'Z' ? c + (U'a' - U'A') : c;
}

bool isLetter(char32_t c) { return (c >= U'a' && c <= U'z') || (c >= U'A' && c <= U'Z'); }

char32_t toHiragana(char32_t c) { return c >= U'ァ' && c <= U'ヶ' ? c - 0x60 : c; }

// The consonant class of a kana (0: a vowel, a glide, っ or ー).
uint8_t kanaClass(char32_t c) {
    static constexpr std::pair<std::u32string_view, uint8_t> kRows[] = {
        {U"かきくけこがぎぐげご", K}, {U"さしすせそざじずぜぞ", S},
        {U"たちつてとだぢづでど", T}, {U"なにぬねの", N},
        {U"はひふへほ", H},           {U"ばびぶべぼぱぴぷぺぽゔ", B},
        {U"まみむめも", M},           {U"らりるれろ", R},
        {U"ん", N | M}, // ん is m before b and p (コンピューター: computer)
    };
    c = toHiragana(c);
    for (const auto &[kana, cls] : kRows) {
        if (kana.find(c) != std::u32string_view::npos) {
            return cls;
        }
    }
    return 0;
}

struct Sound {
    uint8_t classes;  // the consonant classes it may be written with
    float dropCost;   // cost of leaving it out of the kana (silent r: little)
};

bool isVowel(char32_t c) {
    return c == U'a' || c == U'e' || c == U'i' || c == U'o' || c == U'u' || c == U'y';
}

// The consonants of an English word, by its spelling.
std::vector<Sound> wordSounds(const std::u32string &w) {
    std::vector<Sound> out;
    const size_t n = w.size();
    auto at = [&](size_t i) { return i < n ? w[i] : U'\0'; };
    for (size_t i = 0; i < n; ++i) {
        const char32_t c = w[i];
        const char32_t next = at(i + 1);
        if (isVowel(c) || c == U'w') {
            if (c == U'w' && next == U'h') {
                out.push_back({H, 0.0f}); // white (ほわいと), what (わっと)
                ++i;
            }
            continue;
        }
        if (i > 0 && w[i - 1] == c) {
            continue; // doubled: little (っ), apple
        }
        if (i == 0 && ((c == U'k' && next == U'n') || (c == U'p' && next == U's'))) {
            continue; // knife, psycho
        }
        switch (c) {
        case U'p':
            if (next == U'h') {
                out.push_back({H, 1.0f});
                ++i;
            } else {
                out.push_back({B, 1.0f});
            }
            break;
        case U't':
            if (next == U'h') {
                out.push_back({S | T, 1.0f}); // think (しんく), theme (てーま)
                ++i;
            } else if (next == U'i' && (at(i + 2) == U'o' || at(i + 2) == U'a')) {
                out.push_back({S, 1.0f}); // station (すてーしょん)
            } else if (next == U'c' && at(i + 2) == U'h') {
                // switch (すいっち): the ch says it
            } else {
                out.push_back({T, 1.0f});
            }
            break;
        case U's':
            if (next == U'h') {
                ++i;
            }
            out.push_back({S, 1.0f});
            break;
        case U'c':
            if (next == U'h') {
                // chrome (くろーむ), chat (ちゃっと), chef (しぇふ)
                out.push_back({at(i + 2) == U'r' ? K : static_cast<uint8_t>(T | S | K), 1.0f});
                ++i;
            } else if (next == U'k') {
                out.push_back({K, 1.0f});
                ++i;
            } else if (next == U'e' || next == U'i' || next == U'y') {
                if (i == 0 || w[i - 1] != U'x') { // Excel (えくせる): the x says it
                    out.push_back({S, 1.0f});
                }
            } else {
                out.push_back({K, 1.0f});
            }
            break;
        case U'g':
            if (next == U'h') {
                ++i; // night (ないと)
            } else if (next == U'n' && (i == 0 || i + 2 == n)) {
                // gnome, design (でざいん)
            } else if (next == U'e' || next == U'i' || next == U'y') {
                out.push_back({K | S, 1.0f}); // get, gene
            } else {
                out.push_back({K, 1.0f});
            }
            break;
        case U'd':
            if (next == U'g') {
                out.push_back({S, 1.0f}); // edge (えっじ)
                ++i;
            } else if (next == U'i') {
                out.push_back({T | S, 1.0f}); // studio (すたじお)
            } else {
                out.push_back({T, 1.0f});
            }
            break;
        case U'q':
            out.push_back({K, 1.0f});
            if (next == U'u') {
                ++i;
            }
            break;
        case U'x':
            // Xcode (えっくすこーど), Xerox (ぜろっくす)
            out.push_back({K, i == 0 ? 0.0f : 1.0f});
            out.push_back({S, 1.0f});
            break;
        case U'k': out.push_back({K, 1.0f}); break;
        case U'j':
        case U'z': out.push_back({S, 1.0f}); break;
        case U'f': out.push_back({H, 1.0f}); break;
        case U'h':
            // Silent after a vowel before a consonant (ohm, Utah).
            out.push_back({H, i > 0 && isVowel(w[i - 1]) && !isVowel(next) ? 0.3f : 1.0f});
            break;
        case U'b':
        case U'v': out.push_back({B, 1.0f}); break;
        case U'l': out.push_back({R, 1.0f}); break;
        case U'r':
            // Not sounded after a vowel unless a vowel follows (server: さーばー,
            // software: そふとうぇあ).
            out.push_back({R, i > 0 && isVowel(w[i - 1]) &&
                                      (!isVowel(next) || (next == U'e' && i + 2 == n))
                                  ? 0.2f
                                  : 1.0f});
            break;
        case U'm': out.push_back({M, 1.0f}); break;
        case U'n': out.push_back({N, 1.0f}); break;
        default: break;
        }
    }
    return out;
}

// How far the word's consonants are from the kana's: an edit distance where
// a consonant of the word may be dropped at its cost.
float distance(const std::vector<Sound> &word, const std::vector<uint8_t> &kana) {
    const size_t a = word.size(), b = kana.size();
    std::vector<float> row(b + 1), prev(b + 1);
    for (size_t j = 0; j <= b; ++j) {
        prev[j] = static_cast<float>(j);
    }
    for (size_t i = 1; i <= a; ++i) {
        row[0] = prev[0] + word[i - 1].dropCost;
        for (size_t j = 1; j <= b; ++j) {
            const float match = (word[i - 1].classes & kana[j - 1]) ? 0.0f : 1.0f;
            row[j] = std::min({prev[j - 1] + match, prev[j] + word[i - 1].dropCost, row[j - 1] + 1.0f});
        }
        std::swap(row, prev);
    }
    return prev[b];
}

// Whether the kana spell the word letter by letter (HTML: えいちてぃーえむえる).
bool readsLetterByLetter(const std::u32string &letters, std::u32string_view kana) {
    static constexpr std::array<std::u32string_view, 26 * 3> kNames = {
        U"えー", U"えい", U"",         U"びー", U"",       U"",       // a b
        U"しー", U"",     U"",         U"でぃー", U"でー", U"",       // c d
        U"いー", U"",     U"",         U"えふ", U"",       U"",       // e f
        U"じー", U"",     U"",         U"えいち", U"えっち", U"",     // g h
        U"あい", U"",     U"",         U"じぇー", U"じぇい", U"",     // i j
        U"けー", U"けい", U"",         U"える", U"",       U"",       // k l
        U"えむ", U"",     U"",         U"えぬ", U"",       U"",       // m n
        U"おー", U"",     U"",         U"ぴー", U"",       U"",       // o p
        U"きゅー", U"",   U"",         U"あーる", U"",     U"",       // q r
        U"えす", U"",     U"",         U"てぃー", U"",     U"",       // s t
        U"ゆー", U"",     U"",         U"ぶい", U"ゔぃー", U"",       // u v
        U"だぶりゅー", U"だぶる", U"", U"えっくす", U"",   U"",       // w x
        U"わい", U"",     U"",         U"ぜっと", U"ずぃー", U"ぜー", // y z
    };
    std::u32string hira(kana);
    for (char32_t &c : hira) {
        c = toHiragana(c);
    }
    // Positions in the kana reachable after each letter.
    std::vector<char> reach(hira.size() + 1, 0);
    reach[0] = 1;
    for (char32_t letter : letters) {
        std::vector<char> next(hira.size() + 1, 0);
        const size_t index = static_cast<size_t>(lowerLetter(letter) - U'a') * 3;
        for (size_t p = 0; p <= hira.size(); ++p) {
            if (!reach[p]) {
                continue;
            }
            for (size_t k = 0; k < 3; ++k) {
                const auto name = kNames[index + k];
                if (!name.empty() && std::u32string_view(hira).substr(p, name.size()) == name) {
                    next[p + name.size()] = 1;
                }
            }
        }
        reach.swap(next);
    }
    return reach[hira.size()] != 0;
}

} // namespace

bool latinCanStartWith(char32_t letter, char32_t first) {
    static constexpr std::u32string_view kStarts[26] = {
        U"あいうえお",             // a: apple, AI (えーあい)
        U"ばびぶべぼ",             // b
        U"かきくけこさしすせそち", // c: cloud, center, chat, C (しー)
        U"だぢづでど",             // d
        U"あいうえおゆ",           // e: Excel, eBay (いーべい), Europe
        U"はひふへほえ",           // f: file (ふぁいる), F (えふ)
        U"がぎぐげごじ",           // g: Google, Gmail (じーめーる)
        U"はひふへほえあ",         // h: H (えいち), hour
        U"あいうえお",             // i: iPhone (あいふぉん)
        U"じ",                     // j: Java (じゃば), J (じぇー)
        U"かきくけこな",           // k: K (けー), knife
        U"らりるれろえ",           // l: Linux, L (える)
        U"まみむめもえ",           // m: M (えむ)
        U"なにぬねのえ",           // n: N (えぬ)
        U"あいうえおわ",           // o: Office, one (わん)
        U"ぱぴぷぺぽふさし",       // p: PHP (ぴー), photo, psycho
        U"くきか",                 // q: Q (きゅー)
        U"らりるれろあ",           // r: Ruby, R (あーる)
        U"さしすせそざじずぜぞえ", // s: S (えす)
        U"たちつてとし",           // t: theme, think (しんく)
        U"あうゆ",                 // u: update (あっぷでーと), USB (ゆー)
        U"ばびぶべぼゔ",           // v: V (ぶい)
        U"わうだほ",               // w: Windows (ういんどうず), W (だぶりゅー), white
        U"えざじずぜ",             // x: Xcode (えっくす), Xerox (ぜろっくす)
        U"やゆよいわ",             // y: Y (わい)
        U"ざじずぜぞ",             // z: Z (ぜっと)
    };
    const char32_t lower = lowerLetter(letter);
    if (lower < U'a' || lower > U'z') {
        return true;
    }
    return kStarts[lower - U'a'].find(toHiragana(first)) != std::u32string_view::npos;
}

namespace {

// Whether one part of a word (no change of case inside) reads `kana`.
bool partReads(const std::u32string &part, std::u32string_view kana) {
    const bool capitals = std::all_of(part.begin(), part.end(),
                                      [](char32_t c) { return c >= U'A' && c <= U'Z'; });
    if ((capitals || part.size() == 1) && part.size() <= 8 && readsLetterByLetter(part, kana)) {
        return true;
    }
    std::u32string lower;
    for (char32_t c : part) {
        lower.push_back(lowerLetter(c));
    }
    const auto sounds = wordSounds(lower);
    std::vector<uint8_t> consonants;
    for (char32_t c : kana) {
        if (const uint8_t cls = kanaClass(c)) {
            consonants.push_back(cls);
        }
    }
    // Short words must agree; longer ones may be off by a sound or two
    // (Firefox: ふぁいあふぉっくす, Christmas: くりすます).
    const size_t length = std::max(sounds.size(), consonants.size());
    const float allowed = length < 5 ? 0.45f : length < 10 ? 1.0f : 2.0f;
    return distance(sounds, consonants) <= allowed;
}

// The parts of a word where its case changes: GitHub, ChatGPT, iPhone,
// GPTs; a word in one case is one part.
std::vector<std::u32string> wordParts(const std::u32string &letters) {
    auto upper = [](char32_t c) { return c >= U'A' && c <= U'Z'; };
    std::vector<std::u32string> parts;
    for (size_t i = 0; i < letters.size(); ++i) {
        const char32_t c = letters[i];
        bool start = i == 0;
        if (i > 0 && upper(c)) {
            const bool afterLower = !upper(letters[i - 1]);
            // The last capital of a run that starts a word (GPTs stays, but
            // the P of HTTPServer starts Server).
            const bool beforeLower = i + 2 < letters.size() && upper(letters[i - 1]) &&
                                     !upper(letters[i + 1]) && !upper(letters[i + 2]);
            start = afterLower || beforeLower;
        }
        if (start) {
            parts.emplace_back();
        }
        parts.back().push_back(c);
    }
    return parts;
}

} // namespace

namespace {

bool latinReadsUncached(std::u32string_view word, std::u32string_view kana);

} // namespace

bool latinReads(std::u32string_view word, std::u32string_view kana) {
    // The beam search asks the same questions again and again.
    thread_local std::unordered_map<std::u32string, bool> cache;
    std::u32string key(word);
    key.push_back(U'\0');
    key += kana;
    if (const auto it = cache.find(key); it != cache.end()) {
        return it->second;
    }
    if (cache.size() > 4096) {
        cache.clear();
    }
    const bool result = latinReadsUncached(word, kana);
    cache.emplace(std::move(key), result);
    return result;
}

namespace {

bool latinReadsUncached(std::u32string_view word, std::u32string_view kana) {
    std::u32string letters;
    for (char32_t c : word) {
        if (isLetter(c)) {
            letters.push_back(c);
        }
    }
    if (letters.empty()) {
        return true;
    }
    if (kana.empty() || !latinCanStartWith(letters[0], kana[0])) {
        return false;
    }
    if (partReads(letters, kana)) {
        return true;
    }
    // Part by part: Gmail (G mail: じー めーる), GitHub, ChatGPT.
    std::vector<std::u32string> parts = wordParts(letters);
    if (parts.size() == 1 && letters.size() > 1 && letters[0] >= U'A' && letters[0] <= U'Z') {
        // A capital read by its name before a word (Gmail: じー めーる).
        parts = {letters.substr(0, 1), letters.substr(1)};
    }
    if (parts.size() < 2) {
        return false;
    }
    std::vector<char> reach(kana.size() + 1, 0);
    reach[0] = 1;
    for (const auto &part : parts) {
        std::vector<char> next(kana.size() + 1, 0);
        for (size_t p = 0; p < kana.size(); ++p) {
            if (!reach[p]) {
                continue;
            }
            for (size_t q = p + 1; q <= kana.size(); ++q) {
                if (!next[q] && partReads(part, kana.substr(p, q - p))) {
                    next[q] = 1;
                }
            }
        }
        reach.swap(next);
    }
    return reach[kana.size()] != 0;
}

} // namespace

} // namespace aster
