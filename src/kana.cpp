#include "kana.h"

#include "latin.h"

#include <algorithm>
#include <unordered_map>
#include <vector>

namespace aster {

std::u32string hiraganaToKatakana(std::u32string_view s) {
    std::u32string out(s);
    for (auto &c : out) {
        if ((c >= U'ぁ' && c <= U'ゖ') || c == U'ゝ' || c == U'ゞ') {
            c += 0x60;
        }
    }
    return out;
}

std::u32string katakanaToHiragana(std::u32string_view s) {
    std::u32string out(s);
    for (auto &c : out) {
        if ((c >= U'ァ' && c <= U'ヶ') || c == U'ヽ' || c == U'ヾ') {
            c -= 0x60;
        }
    }
    return out;
}

namespace {

const std::unordered_map<char32_t, std::u32string> &halfWidthKanaTable() {
    static const std::unordered_map<char32_t, std::u32string> table = [] {
        std::unordered_map<char32_t, std::u32string> t;
        const std::u32string full =
            U"アイウエオカキクケコサシスセソタチツテトナニヌネノハヒフヘホマミムメモヤユヨラリルレロワヲン"
            U"ァィゥェォッャュョー";
        const std::u32string half =
            U"ｱｲｳｴｵｶｷｸｹｺｻｼｽｾｿﾀﾁﾂﾃﾄﾅﾆﾇﾈﾉﾊﾋﾌﾍﾎﾏﾐﾑﾒﾓﾔﾕﾖﾗﾘﾙﾚﾛﾜｦﾝ"
            U"ｧｨｩｪｫｯｬｭｮｰ";
        for (size_t i = 0; i < full.size(); ++i) {
            t[full[i]] = std::u32string(1, half[i]);
        }
        const std::u32string dakuSrc = U"ガギグゲゴザジズゼゾダヂヅデドバビブベボ";
        const std::u32string dakuBase = U"ｶｷｸｹｺｻｼｽｾｿﾀﾁﾂﾃﾄﾊﾋﾌﾍﾎ";
        for (size_t i = 0; i < dakuSrc.size(); ++i) {
            t[dakuSrc[i]] = std::u32string{dakuBase[i], U'ﾞ'};
        }
        const std::u32string handakuSrc = U"パピプペポ";
        const std::u32string handakuBase = U"ﾊﾋﾌﾍﾎ";
        for (size_t i = 0; i < handakuSrc.size(); ++i) {
            t[handakuSrc[i]] = std::u32string{handakuBase[i], U'ﾟ'};
        }
        t[U'ヴ'] = U"ｳﾞ";
        t[U'。'] = U"｡";
        t[U'「'] = U"｢";
        t[U'」'] = U"｣";
        t[U'、'] = U"､";
        t[U'・'] = U"･";
        t[U'　'] = U" ";
        return t;
    }();
    return table;
}

} // namespace

std::u32string toHalfWidth(std::u32string_view s) {
    const auto kata = hiraganaToKatakana(s);
    const auto &table = halfWidthKanaTable();
    std::u32string out;
    for (char32_t c : kata) {
        if (auto it = table.find(c); it != table.end()) {
            out += it->second;
        } else if (c >= 0xFF01 && c <= 0xFF5E) {
            out.push_back(c - 0xFEE0);
        } else {
            out.push_back(c);
        }
    }
    return out;
}

std::u32string toFullWidthAscii(std::u32string_view s) {
    std::u32string out(s);
    for (auto &c : out) {
        if (c >= 0x21 && c <= 0x7E) {
            c += 0xFEE0;
        } else if (c == U' ') {
            c = U'　';
        }
    }
    return out;
}

std::u32string toHalfWidthAscii(std::u32string_view s) {
    std::u32string out(s);
    for (auto &c : out) {
        if (c >= 0xFF01 && c <= 0xFF5E) {
            c -= 0xFEE0;
        } else if (c == U'　') {
            c = U' ';
        }
    }
    return out;
}

std::u32string toFullWidthKana(std::u32string_view s) {
    static const std::unordered_map<std::u32string, char32_t> table = [] {
        std::unordered_map<std::u32string, char32_t> t;
        for (const auto &[full, half] : halfWidthKanaTable()) {
            if (full != U'　') { // (a space is not a kana)
                t.emplace(half, full);
            }
        }
        return t;
    }();
    std::u32string out;
    for (size_t i = 0; i < s.size(); ++i) {
        if (i + 1 < s.size() && (s[i + 1] == U'ﾞ' || s[i + 1] == U'ﾟ')) {
            if (auto it = table.find(std::u32string(s.substr(i, 2))); it != table.end()) {
                out += it->second;
                ++i;
                continue;
            }
        }
        const auto it = table.find(std::u32string(1, s[i]));
        out += it != table.end() ? it->second : s[i];
    }
    return out;
}

std::u32string normalizeForZenz(std::u32string_view s) {
    std::u32string out = hiraganaToKatakana(s);
    std::u32string result;
    result.reserve(out.size());
    for (char32_t c : out) {
        if (c == U' ') {
            result.push_back(U'　');
        } else if (c == U'\n') {
            continue;
        } else {
            result.push_back(c);
        }
    }
    return result;
}

namespace {

bool isKana(char32_t c) {
    return (c >= U'ぁ' && c <= U'ゖ') || (c >= U'ァ' && c <= U'ヶ') || c == U'ー' ||
           c == U'ゝ' || c == U'ゞ' || c == U'ヽ' || c == U'ヾ';
}

bool isPunctuation(char32_t c) {
    switch (c) {
    case U'、': case U'。': case U'，': case U'．': case U'！': case U'？':
    case U'「': case U'」': case U'『': case U'』': case U'・': case U'…':
    case U'‥': case U'〜': case U'　':
        return true;
    default:
        return false;
    }
}

char32_t foldKana(char32_t c) {
    if (c >= U'ァ' && c <= U'ヶ') {
        return c - 0x60;
    }
    if (c == U' ') {
        return U'　';
    }
    return c;
}

// Spaces other than the usual two, and control characters: nobody sees that
// the model wrote one (hello\u00A0世界 for helloせかい).
bool isInvisible(char32_t c) {
    return c < 0x20 || (c >= 0x7F && c <= 0xA0) || c == 0xAD || (c >= 0x2000 && c <= 0x200F) ||
           (c >= 0x2028 && c <= 0x202F) || (c >= 0x205F && c <= 0x206F) || c == 0xFEFF;
}

// Characters that must appear in the output exactly as in the reading.
bool isLiteral(char32_t c) {
    return isKana(c) || isPunctuation(c) || c == U' ' || isInvisible(c);
}

// Half-width ASCII except space: English words typed by the user.
bool isAscii(char32_t c) { return c > 0x20 && c < 0x7F; }

// Characters of a reading that are not how something reads but what the user
// put there: emoji (from a shortcode), arrows, full-width brackets, ...
bool isTyped(char32_t c) { return !isLiteral(c) && !isAscii(c); }

// Kanji (and 々): each reads at least one kana.
bool isIdeograph(char32_t c) {
    return (c >= 0x4E00 && c <= 0x9FFF) || (c >= 0x3400 && c <= 0x4DBF) ||
           (c >= 0xF900 && c <= 0xFAFF) || (c >= 0x20000 && c <= 0x3FFFF) || c == U'々';
}

// Digits (half or full width) and the separators inside numbers (2,000 8.2).
bool isNumberChar(char32_t c) {
    return (c >= U'0' && c <= U'9') || (c >= U'０' && c <= U'９') || c == U'.' || c == U',';
}

// Kinds of runs that stand for kana: numbers, other ASCII, everything else.
int runKind(char32_t c) { return isNumberChar(c) ? 0 : isAscii(c) ? 1 : 2; }

// Whether `kana` is how a number reads: a sequence of the words numbers are
// read with (はっ てん に for 8.2). With `open`, the last word may be
// unfinished (the number is still being written).
bool isNumberReading(std::u32string_view kana, bool open) {
    static constexpr std::u32string_view kWords[] = {
        U"いち", U"いっ", U"に", U"さん", U"し", U"よん", U"よ", U"ご", U"ろく",
        U"ろっ", U"なな", U"しち", U"はち", U"はっ", U"きゅう", U"く", U"じゅう",
        U"じゅっ", U"じっ", U"ひゃく", U"びゃく", U"ぴゃく", U"ひゃっ", U"びゃっ", U"ぴゃっ",
        U"せん", U"ぜん", U"まん", U"おく", U"ちょう", U"けい", U"れい", U"ぜろ",
        U"まる", U"てん",
        // The Japanese way: 2つ (ふたつ), 1人 (ひとり), 3日 (みっか),
        // 1日 (ついたち), 20日 (はつか), 20歳 (はたち).
        U"ひと", U"ひとっ", U"ふた", U"ふつ", U"み", U"みっ", U"よっ", U"よう",
        U"いつ", U"む", U"むっ", U"むい", U"なの", U"や", U"やっ", U"ここの",
        U"とお", U"はた", U"はつ", U"つい",
    };
    std::u32string folded(kana);
    for (char32_t &c : folded) {
        c = foldKana(c);
    }
    const size_t n = folded.size();
    std::vector<char> reach(n + 1, 0);
    reach[0] = 1;
    for (size_t p = 0; p < n; ++p) {
        if (!reach[p]) {
            continue;
        }
        const std::u32string_view rest = std::u32string_view(folded).substr(p);
        for (const auto word : kWords) {
            if (rest.substr(0, word.size()) == word) {
                reach[p + word.size()] = 1;
            } else if (open && word.substr(0, rest.size()) == rest) {
                return true; // the start of a word
            }
        }
    }
    return reach[n] != 0;
}

} // namespace

bool isEmoji(char32_t c) {
    return (c >= 0x1F000 && c <= 0x1FFFF) || // pictographs, emoticons, flags, modifiers
           (c >= 0x2700 && c <= 0x27BF) ||   // dingbats (✅ ❤ ...)
           (c >= 0x2B00 && c <= 0x2BFF) ||   // ⭐ ⬆ ...
           c == 0xFE0F || c == 0x200D || c == 0x20E3;
}

bool alignsWithReading(std::u32string_view output, std::u32string_view reading, bool complete) {
    const size_t n = reading.size();
    std::vector<char> positions(n + 1, 0), next(n + 1, 0);
    positions[0] = 1;
    const bool anyTyped = std::any_of(reading.begin(), reading.end(), isTyped);
    auto asTyped = [&](char32_t c) {
        return anyTyped && isTyped(c) && reading.find(c) != std::u32string_view::npos;
    };
    size_t i = 0;
    while (i < output.size()) {
        std::fill(next.begin(), next.end(), 0);
        const char32_t c = output[i];
        if (isLiteral(c) || asTyped(c)) {
            const char32_t fc = foldKana(c);
            for (size_t p = 0; p < n; ++p) {
                if (positions[p] && foldKana(reading[p]) == fc) {
                    next[p + 1] = 1;
                }
            }
            ++i;
        } else {
            // A run of numbers, of other ASCII or of other characters
            // (kanji, symbols, ...).
            const bool ascii = isAscii(c);
            const int kind = runKind(c);
            size_t j = i;
            while (j < output.size() && !isLiteral(output[j]) && runKind(output[j]) == kind &&
                   !asTyped(output[j])) {
                ++j;
            }
            const size_t runLength = j - i;
            const std::u32string_view run = output.substr(i, runLength);
            // A single kanji may read up to 5 kana (e.g. 志 こころざし); longer runs
            // average at most 3 kana per character.
            const size_t maxConsume = runLength == 1 ? 5 : 3 * runLength;
            // Every kanji reads at least one kana: a run of the same kanji
            // repeated (返還与与与与 for へんかん) does not fit. Digits and
            // symbols may read less (2000 is にせん), but a number reads as a
            // number (8.2 is not こう): the model copies numbers from the
            // context (PHP8.2 for へんこう).
            const bool number = kind == 0;
            const size_t minConsume = std::max<size_t>(
                1, static_cast<size_t>(std::count_if(run.begin(), run.end(), isIdeograph)));
            const bool open = !complete && j == output.size();
            // The first letter of a word in Latin letters (-React: R).
            char32_t firstLetter = 0;
            for (char32_t ch : run) {
                if ((ch >= U'a' && ch <= U'z') || (ch >= U'A' && ch <= U'Z')) {
                    firstLetter = ch;
                    break;
                }
            }
            for (size_t p = 0; p < n; ++p) {
                if (!positions[p]) {
                    continue;
                }
                // English typed by the user is kept verbatim.
                if (ascii && reading.substr(p, runLength) == run) {
                    next[p + runLength] = 1;
                }
                // Otherwise the run stands for some kana (e.g. 橋 for はし, or
                // ICE for あいす). It never swallows punctuation, symbols or
                // ASCII the user typed. A word in Latin letters reads roughly
                // as it is spelled (only its start is known while it is being
                // written).
                if (kind == 1 && open && p < n && !latinCanStartWith(firstLetter, reading[p])) {
                    continue;
                }
                for (size_t k = 1; k <= maxConsume && p + k <= n; ++k) {
                    const char32_t r = reading[p + k - 1];
                    if (isPunctuation(r) || isAscii(r) || r == U' ' || isInvisible(r) ||
                        isTyped(r)) {
                        break;
                    }
                    if (number && !isNumberReading(reading.substr(p, k), open)) {
                        continue;
                    }
                    if (kind == 1 && !open && !latinReads(run, reading.substr(p, k))) {
                        continue;
                    }
                    if (k >= minConsume) {
                        next[p + k] = 1;
                    }
                }
            }
            i = j;
        }
        positions.swap(next);
        if (std::none_of(positions.begin(), positions.end(), [](char v) { return v != 0; })) {
            return false;
        }
    }
    return complete ? positions[n] != 0 : true;
}

} // namespace aster
