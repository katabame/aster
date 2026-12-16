#include "kanjireadings.h"

#include "dictionary.h"
#include "utf8.h"

#include <algorithm>
#include <charconv>
#include <fstream>
#include <sstream>

namespace aster {

namespace {

bool isIdeograph(char32_t c) {
    return (c >= 0x4E00 && c <= 0x9FFF) || (c >= 0x3400 && c <= 0x4DBF) ||
           (c >= 0xF900 && c <= 0xFAFF) || (c >= 0x20000 && c <= 0x3FFFF);
}

bool isKana(char32_t c) {
    return (c >= U'ぁ' && c <= U'ゖ') || (c >= U'ァ' && c <= U'ヶ') || c == U'ー';
}

char32_t fold(char32_t c) { return c >= U'ァ' && c <= U'ヶ' ? c - 0x60 : c; }

// か → が, は → ば and ぱ (rendaku).
std::vector<char32_t> voiced(char32_t c) {
    // か が き ぎ ... ち ぢ, then つ づ て で と ど.
    if ((c >= U'か' && c <= U'ぢ' && (c - U'か') % 2 == 0) ||
        (c >= U'つ' && c <= U'ど' && (c - U'つ') % 2 == 0)) {
        return {static_cast<char32_t>(c + 1)};
    }
    if (c >= U'は' && c <= U'ぽ' && (c - U'は') % 3 == 0) {
        return {static_cast<char32_t>(c + 1), static_cast<char32_t>(c + 2)};
    }
    return {};
}

// The ways a kanji's reading may appear in a word.
void addForms(const std::u32string &reading, std::vector<std::u32string> &out) {
    auto add = [&out](std::u32string s) {
        if (!s.empty() && std::find(out.begin(), out.end(), s) == out.end()) {
            out.push_back(std::move(s));
        }
    };
    add(reading);
    for (const char32_t v : voiced(reading[0])) {
        add(v + reading.substr(1));
    }
    // 日記 にっき, 学校 がっこう: a final つ, ち, く or き becomes っ.
    if (reading.size() >= 2) {
        const char32_t last = reading.back();
        if (last == U'つ' || last == U'ち' || last == U'く' || last == U'き') {
            std::vector<std::u32string> base(out);
            for (auto s : base) {
                s.back() = U'っ';
                add(s);
            }
        }
    }
}

} // namespace

bool KanjiReadings::load(const std::string &path) {
    std::ifstream in(pathFromUtf8(path), std::ios::binary);
    if (!in) {
        return false;
    }
    std::ostringstream text;
    text << in.rdbuf();
    assign(text.str());
    return !readings_.empty();
}

void KanjiReadings::assign(std::string_view text) {
    readings_.clear();
    common_.clear();
    std::unordered_map<char32_t, std::vector<std::u32string>> plain;
    size_t pos = 0;
    while (pos < text.size()) {
        size_t end = text.find('\n', pos);
        if (end == std::string_view::npos) {
            end = text.size();
        }
        const std::string_view line = text.substr(pos, end - pos);
        pos = end + 1;
        // key<TAB>text<TAB>rank<TAB>kind<TAB>comment
        size_t f[4];
        size_t from = 0;
        bool ok = true;
        for (size_t &tab : f) {
            tab = line.find('\t', from);
            if (tab == std::string_view::npos) {
                ok = false;
                break;
            }
            from = tab + 1;
        }
        if (!ok || line.substr(f[2] + 1, f[3] - f[2] - 1) != "kanji") {
            continue;
        }
        const std::u32string kanji = toU32(line.substr(f[0] + 1, f[1] - f[0] - 1));
        const std::u32string reading = toU32(line.substr(0, f[0]));
        if (kanji.size() == 1 && !reading.empty()) {
            plain[kanji[0]].push_back(reading);
            // The place among the kanji of the reading: the higher, the more
            // it is this kanji's.
            int rank = 0;
            std::from_chars(line.data() + f[1] + 1, line.data() + f[2], rank);
            const auto [it, added] = common_.try_emplace(kanji[0], rank, reading);
            if (!added && rank < it->second.first) {
                it->second = {rank, reading};
            }
        }
    }
    for (auto &[kanji, list] : plain) {
        auto &forms = readings_[kanji];
        for (const auto &reading : list) {
            addForms(reading, forms);
        }
    }
}

std::u32string KanjiReadings::commonReading(char32_t kanji) const {
    const auto it = common_.find(kanji);
    return it == common_.end() ? std::u32string() : it->second.second;
}

bool KanjiReadings::explains(std::u32string_view text, std::u32string_view reading,
                             const Dictionary *dictionary) const {
    // reach[i][p]: text[0, i) reads as reading[0, p).
    const size_t m = text.size(), n = reading.size();
    std::vector<std::vector<char>> reach(m + 1, std::vector<char>(n + 1, 0));
    reach[0][0] = 1;
    constexpr size_t kMaxWordReading = 12;
    for (size_t i = 0; i < m; ++i) {
        const char32_t c = text[i];
        // 々 reads as the kanji before it.
        const char32_t kanji = c == U'々' && i > 0 ? text[i - 1] : c;
        const auto found = readings_.find(kanji);
        for (size_t p = 0; p <= n; ++p) {
            if (!reach[i][p]) {
                continue;
            }
            if (isKana(c)) {
                if (p < n && fold(reading[p]) == fold(c)) {
                    reach[i + 1][p + 1] = 1;
                }
                continue;
            }
            if (!isIdeograph(kanji) || found == readings_.end()) {
                // Nothing to check: any length.
                for (size_t q = p; q <= n; ++q) {
                    reach[i + 1][q] = 1;
                }
                continue;
            }
            for (const auto &form : found->second) {
                if (reading.substr(p, form.size()) == form) {
                    reach[i + 1][p + form.size()] = 1;
                }
            }
            // A word not read kanji by kanji (今日 きょう, 大人 おとな).
            if (dictionary) {
                for (size_t q = p + 1; q <= std::min(n, p + kMaxWordReading); ++q) {
                    for (const auto &entry : dictionary->lookup(toU8(reading.substr(p, q - p)), 64)) {
                        const std::u32string word = toU32(entry.word);
                        if (word.size() >= 2 && text.substr(i, word.size()) == word) {
                            reach[i + word.size()][q] = 1;
                        }
                    }
                }
            }
        }
    }
    return reach[m][n] != 0;
}

} // namespace aster
