#include "kana.h"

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

// Characters that must appear in the output exactly as in the reading.
bool isLiteral(char32_t c) { return isKana(c) || isPunctuation(c) || c == U' '; }

// Half-width ASCII except space: English words typed by the user.
bool isAscii(char32_t c) { return c > 0x20 && c < 0x7F; }

// Kanji (and 々): each reads at least one kana.
bool isIdeograph(char32_t c) {
    return (c >= 0x4E00 && c <= 0x9FFF) || (c >= 0x3400 && c <= 0x4DBF) ||
           (c >= 0xF900 && c <= 0xFAFF) || (c >= 0x20000 && c <= 0x3FFFF) || c == U'々';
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
    size_t i = 0;
    while (i < output.size()) {
        std::fill(next.begin(), next.end(), 0);
        const char32_t c = output[i];
        if (isLiteral(c)) {
            const char32_t fc = foldKana(c);
            for (size_t p = 0; p < n; ++p) {
                if (positions[p] && foldKana(reading[p]) == fc) {
                    next[p + 1] = 1;
                }
            }
            ++i;
        } else {
            // A run of ASCII or of other characters (kanji, symbols, ...).
            const bool ascii = isAscii(c);
            size_t j = i;
            while (j < output.size() && !isLiteral(output[j]) && isAscii(output[j]) == ascii) {
                ++j;
            }
            const size_t runLength = j - i;
            const std::u32string_view run = output.substr(i, runLength);
            // A single kanji may read up to 5 kana (e.g. 志 こころざし); longer runs
            // average at most 3 kana per character.
            const size_t maxConsume = runLength == 1 ? 5 : 3 * runLength;
            // Every kanji reads at least one kana: a run of the same kanji
            // repeated (返還与与与与 for へんかん) does not fit. Digits and
            // symbols may read less (2000 is にせん).
            const size_t minConsume = std::max<size_t>(
                1, static_cast<size_t>(std::count_if(run.begin(), run.end(), isIdeograph)));
            const bool open = !complete && j == output.size();
            for (size_t p = 0; p < n; ++p) {
                if (!positions[p]) {
                    continue;
                }
                // English typed by the user is kept verbatim.
                if (ascii) {
                    const size_t len = std::min(runLength, n - p);
                    if (reading.substr(p, len) == run.substr(0, len) &&
                        (len == runLength || open)) {
                        next[p + len] = 1;
                    }
                }
                // Otherwise the run stands for some kana (e.g. 橋 for はし, or
                // ICE for あいす). It never swallows punctuation or ASCII the
                // user typed.
                for (size_t k = 1; k <= maxConsume && p + k <= n; ++k) {
                    const char32_t r = reading[p + k - 1];
                    if (isPunctuation(r) || isAscii(r) || r == U' ') {
                        break;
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
