#include "furigana.h"

#include "kana.h"
#include "utf8.h"

#include <algorithm>
#include <cstdlib>
#include <map>
#include <utility>

namespace aster {

namespace {

bool isKanji(char32_t c) {
    return (c >= 0x3400 && c <= 0x9FFF) || (c >= 0xF900 && c <= 0xFAFF) ||
           (c >= 0x20000 && c <= 0x3FFFF) || c == U'々' || c == U'〆' || c == U'〇' ||
           c == U'ヶ' || c == U'ヵ'; // 一ヶ月
}

bool isAlnum(char32_t c) {
    return (c >= U'0' && c <= U'9') || (c >= U'a' && c <= U'z') || (c >= U'A' && c <= U'Z') ||
           (c >= U'０' && c <= U'９') || (c >= U'ａ' && c <= U'ｚ') || (c >= U'Ａ' && c <= U'Ｚ');
}

struct Run {
    std::u32string text;
    bool kanji = false; // has kanji: has a reading
    bool free = false;  // reads as anything (kanji, letters and digits)
};

std::vector<Run> runsOf(std::u32string_view text) {
    std::vector<Run> runs;
    for (const char32_t c : text) {
        const bool kanji = isKanji(c), free = kanji || isAlnum(c);
        if (runs.empty() || runs.back().free != free) {
            runs.push_back({{}, false, free});
        }
        runs.back().text += c;
        runs.back().kanji = runs.back().kanji || kanji;
    }
    return runs;
}

} // namespace

bool hasKanji(std::u32string_view text) { return std::any_of(text.begin(), text.end(), isKanji); }

FuriganaStyle parseFuriganaStyle(std::string_view value) {
    return value == "html"     ? FuriganaStyle::Html
           : value == "aozora" ? FuriganaStyle::Aozora
                               : FuriganaStyle::Paren;
}

std::vector<FuriganaPart> splitFurigana(std::u32string_view text, std::u32string_view reading) {
    const std::vector<Run> runs = runsOf(text);
    if (std::none_of(runs.begin(), runs.end(), [](const Run &run) { return run.kanji; })) {
        return {{std::u32string(text), {}}};
    }
    const std::u32string kana = katakanaToHiragana(reading);
    // Where each run ends in the reading, so that the kanji get about two
    // kana each (there may be several ways: ははのひ, 母の日).
    struct Best {
        int cost = -1; // not possible
        size_t end = 0;
    };
    std::map<std::pair<size_t, size_t>, Best> known;
    auto solve = [&](auto &self, size_t run, size_t at) -> Best {
        if (run == runs.size()) {
            return {at == kana.size() ? 0 : -1, at};
        }
        if (const auto it = known.find({run, at}); it != known.end()) {
            return it->second;
        }
        Best best;
        const Run &now = runs[run];
        if (!now.free) {
            const std::u32string same = katakanaToHiragana(now.text);
            if (kana.compare(at, same.size(), same) == 0) {
                best = {self(self, run + 1, at + same.size()).cost, at + same.size()};
            }
        } else {
            for (size_t end = at + 1; end <= kana.size(); ++end) {
                const int rest = self(self, run + 1, end).cost;
                const int off = static_cast<int>(end - at) - 2 * static_cast<int>(now.text.size());
                if (rest >= 0 && (best.cost < 0 || rest + off * off < best.cost)) {
                    best = {rest + off * off, end};
                }
            }
        }
        return known[{run, at}] = best;
    };
    if (solve(solve, 0, 0).cost < 0) {
        return {{std::u32string(text), std::u32string(reading)}};
    }
    std::vector<FuriganaPart> out;
    size_t at = 0;
    for (size_t i = 0; i < runs.size(); ++i) {
        const size_t end = solve(solve, i, at).end;
        out.push_back({runs[i].text, runs[i].kanji ? kana.substr(at, end - at) : U""});
        at = end;
    }
    return out;
}

std::string writePlain(const std::string &text, FuriganaStyle style) {
    if (style != FuriganaStyle::Html) {
        return text;
    }
    std::string out;
    for (const char c : text) {
        switch (c) {
        case '&': out += "&amp;"; break;
        case '<': out += "&lt;"; break;
        case '>': out += "&gt;"; break;
        default: out += c;
        }
    }
    return out;
}

std::string writeFurigana(const std::string &text, const std::string &reading,
                          FuriganaStyle style) {
    switch (style) {
    case FuriganaStyle::Html:
        return "<ruby>" + writePlain(text, style) + "<rt>" + writePlain(reading, style) +
               "</rt></ruby>";
    case FuriganaStyle::Aozora: return "｜" + text + "《" + reading + "》";
    case FuriganaStyle::Paren: break;
    }
    return text + "（" + reading + "）";
}

} // namespace aster
