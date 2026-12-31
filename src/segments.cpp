#include "segments.h"

#include "dictionary.h"
#include "kana.h"
#include "lattice.h"
#include "userdictionary.h"
#include "utf8.h"

#include <algorithm>
#include <charconv>
#include <deque>
#include <limits>
#include <map>

namespace aster {

namespace {

// Costs on the scale of Mozc's: of a word of the user's, a character that is
// what was typed, a kana that is, and what can only be guessed (a word no
// dictionary has).
constexpr int kUserCost = 500;
constexpr int kSameCost = 1000;
constexpr int kKanaCost = 10000;
constexpr int kGuessCost = 20000;

constexpr size_t kMaxWordLength = 16;   // of a reading looked up
constexpr size_t kMaxEntries = 1000;    // looked up for one reading
constexpr size_t kMaxLength = 300;      // of a reading taken apart
constexpr size_t kMaxGuessedText = 8;   // characters of a word guessed, and
constexpr size_t kMaxGuessedReading = 16; // of its reading

bool isKana(char32_t c) {
    return (c >= U'ぁ' && c <= U'ゖ') || (c >= U'ァ' && c <= U'ヶ') || c == U'ー' || c == U'ゔ';
}

// The same character, whatever its width or kind of kana.
bool same(char32_t a, char32_t b) {
    if (a == b) {
        return true;
    }
    const std::u32string x(1, a), y(1, b);
    return katakanaToHiragana(x) == katakanaToHiragana(y) ||
           toFullWidthAscii(x) == toFullWidthAscii(y);
}

struct Node {
    AlignedWord word;
    int total = std::numeric_limits<int>::max(); // of the best way through here
    const Node *previous = nullptr;
};

// (`whole`: the word of the dictionary that the text is, to find those in it.)
std::vector<AlignedWord> align(std::u32string_view text, std::u32string_view reading,
                               const SegmentData &data, const AlignedWord *whole) {
    const size_t n = reading.size(), m = text.size();
    if (n == 0 || m == 0 || n > kMaxLength || m > kMaxLength) {
        return {};
    }
    const std::string bytes = toU8(text);
    std::vector<size_t> byteAt(m + 1, 0);
    for (size_t i = 0; i < m; ++i) {
        byteAt[i + 1] = byteAt[i] + toU8(text.substr(i, 1)).size();
    }
    const std::u32string hiragana = katakanaToHiragana(reading);
    const int noun = data.connection->posId("名詞,一般,*,*,*,*,*");
    const int symbol = data.connection->posId("記号,一般,*,*,*,*,*");

    // The words that may begin at a place of the reading (any text).
    struct Word {
        std::string text;
        size_t length = 0; // of the reading
        int lid = -1, rid = -1, cost = 0;
        bool user = false;
    };
    std::vector<std::vector<Word>> words(n);
    std::vector<bool> looked(n, false);
    auto wordsAt = [&](size_t i) -> const std::vector<Word> & {
        if (looked[i]) {
            return words[i];
        }
        looked[i] = true;
        for (size_t length = 1; i + length <= n; ++length) {
            const bool inDictionary = length <= kMaxWordLength && isKana(hiragana[i + length - 1]);
            const bool inUser = !whole && data.user && length <= data.user->longestReading();
            if (!inDictionary && !inUser) {
                break;
            }
            const std::string key = toU8(std::u32string_view(hiragana).substr(i, length));
            if (inUser) {
                for (const UserWord *word : data.user->inSentence(key)) {
                    const int id = data.lattice->userPosId(word->pos);
                    words[i].push_back({word->text, length, id, id, kUserCost, true});
                }
            }
            if (!inDictionary) {
                continue;
            }
            for (auto &entry : data.dictionary->lookup(key, kMaxEntries)) {
                // (Nearly all of them are of other texts.)
                if (bytes.find(entry.word) == std::string::npos) {
                    continue;
                }
                const size_t tab = entry.extra.find('\t');
                int lid = -1, rid = -1;
                const char *const begin = entry.extra.data();
                if (tab == std::string::npos ||
                    std::from_chars(begin, begin + tab, lid).ec != std::errc{} ||
                    std::from_chars(begin + tab + 1, begin + entry.extra.size(), rid).ec !=
                        std::errc{}) {
                    continue;
                }
                words[i].push_back({std::move(entry.word), length, lid, rid, entry.cost});
            }
        }
        return words[i];
    };

    // The second time, with guesses for words no dictionary has.
    for (const bool guess : {false, true}) {
        if (guess && whole) {
            break;
        }
        std::deque<Node> nodes;
        // Those that end at a place of the reading and of the text.
        std::vector<std::map<size_t, std::vector<const Node *>>> ending(n + 1);
        ending[0][0]; // the start
        for (size_t i = 0; i < n; ++i) {
            for (const auto &[t, before] : ending[i]) {
                if (t >= m) {
                    continue;
                }
                auto add = [&, t = t, &before = before](size_t length, size_t textLength, int lid,
                                                        int rid, int cost, bool known,
                                                        bool user = false) {
                    Node node;
                    node.word = {i, i + length, t, t + textLength, lid, rid, known, user};
                    if (i == 0) {
                        node.total = data.connection->cost(0, lid) + cost;
                    }
                    for (const Node *p : before) {
                        const int total = p->total + data.connection->cost(p->word.rid, lid) + cost;
                        if (total < node.total) {
                            node.total = total;
                            node.previous = p;
                        }
                    }
                    nodes.push_back(node);
                    ending[i + length][t + textLength].push_back(&nodes.back());
                };
                const std::string_view rest = std::string_view(bytes).substr(byteAt[t]);
                for (const Word &word : wordsAt(i)) {
                    if (whole && ((i == 0 && (word.length == n || word.lid != whole->lid)) ||
                                  (i + word.length == n && word.rid != whole->rid))) {
                        continue;
                    }
                    if (rest.compare(0, word.text.size(), word.text) == 0) {
                        add(word.length, toU32(word.text).size(), word.lid, word.rid, word.cost,
                            true, word.user);
                    }
                }
                if (!whole && same(text[t], reading[i])) {
                    const bool kana = isKana(text[t]);
                    const bool letter = !kana && reading[i] < 0x80 && reading[i] > 0x20;
                    const int id = kana || letter ? noun : symbol;
                    add(1, 1, id, id, kana ? kKanaCost : kSameCost, false);
                }
                if (!guess || isKana(text[t])) {
                    continue;
                }
                for (size_t length = 1; length <= std::min(kMaxGuessedText, m - t); ++length) {
                    if (isKana(text[t + length - 1])) {
                        break; // (said by itself)
                    }
                    for (size_t k = 1; k <= std::min(kMaxGuessedReading, n - i); ++k) {
                        if (alignsWithReading(text.substr(t, length), reading.substr(i, k), true)) {
                            add(k, length, noun, noun, kGuessCost + static_cast<int>(k) * 100,
                                false);
                        }
                    }
                }
            }
        }
        const auto ends = ending[n].find(m);
        if (ends == ending[n].end()) {
            continue;
        }
        const Node *best = nullptr;
        int bestTotal = std::numeric_limits<int>::max();
        for (const Node *node : ends->second) {
            const int total = node->total + data.connection->cost(node->word.rid, 0);
            if (total < bestTotal) {
                bestTotal = total;
                best = node;
            }
        }
        std::vector<AlignedWord> out;
        for (const Node *node = best; node; node = node->previous) {
            out.push_back(node->word);
        }
        std::reverse(out.begin(), out.end());
        return out;
    }
    return {};
}

} // namespace

std::vector<AlignedWord> alignWords(std::u32string_view text, std::u32string_view reading,
                                    const SegmentData &data) {
    if (!data.dictionary || !data.connection || !data.lattice || !data.lattice->available()) {
        return {};
    }
    return align(text, reading, data, nullptr);
}

std::vector<AlignedWord> partsOf(std::u32string_view word, std::u32string_view reading, int lid,
                                 int rid, const SegmentData &data) {
    if (!data.dictionary || !data.connection || !data.connection->loaded()) {
        return {};
    }
    AlignedWord whole;
    whole.lid = lid;
    whole.rid = rid;
    return align(word, reading, data, &whole);
}

std::vector<TextSegment> findSegments(std::u32string_view text, std::u32string_view reading,
                                      const SegmentData &data) {
    const auto words = alignWords(text, reading, data);
    std::vector<TextSegment> out;
    auto starts = [](const std::string &name, std::string_view what) {
        return name.compare(0, what.size(), what) == 0;
    };
    std::string before; // what the word before is
    bool joins = false; // the next word belongs to it (a prefix, an opening bracket)
    for (const auto &word : words) {
        const std::u32string_view part =
            text.substr(word.textBegin, word.textEnd - word.textBegin);
        const std::string &name = data.connection->posName(word.lid);
        const bool opens = part.size() == 1 &&
                           std::u32string_view(U"「『（(【［[〈《｛{“‘").find(part[0]) !=
                               std::u32string_view::npos;
        bool depends = starts(name, "助詞") || starts(name, "助動詞") ||
                       starts(name, "名詞,接尾") || starts(name, "名詞,非自立") ||
                       starts(name, "動詞,接尾") || starts(name, "形容詞,接尾") ||
                       (starts(name, "記号") && !opens);
        if (starts(name, "動詞,非自立") || starts(name, "形容詞,非自立")) {
            // 見ている, but 学校へ行く
            depends = starts(before, "動詞") || starts(before, "形容詞") ||
                      starts(before, "助動詞") || starts(before, "助詞,接続助詞");
        }
        if (starts(name, "動詞,自立,*,*,サ変・スル") && starts(before, "名詞,サ変接続")) {
            depends = true; // 勉強する
        }
        if (starts(name, "名詞,数") && starts(before, "名詞,数")) {
            depends = true;
        }
        // Letters and digits typed one after the other are a word, and so are
        // kana no dictionary has.
        const bool typed = !word.known && !starts(name, "記号");
        if (typed && before == "typed") {
            depends = true;
        }
        if (out.empty() || (!depends && !joins)) {
            out.emplace_back();
        }
        out.back().text += part;
        out.back().reading += reading.substr(word.begin, word.end - word.begin);
        joins = opens || starts(name, "接頭詞");
        before = typed ? "typed" : data.connection->posName(word.rid);
    }
    return out;
}

std::vector<std::u32string> splitReading(std::u32string_view reading, std::u32string_view text,
                                         const SegmentData &data) {
    std::vector<TextSegment> segments;
    if (!text.empty()) {
        segments = findSegments(text, reading, data);
    }
    if (segments.empty() && data.lattice && data.lattice->available()) {
        const auto paths = data.lattice->convert(reading, 1, 0, data.user);
        if (!paths.empty()) {
            segments = findSegments(toU32(paths.front().text()), reading, data);
        }
    }
    std::vector<std::u32string> out;
    for (auto &segment : segments) {
        out.push_back(std::move(segment.reading));
    }
    return out;
}

} // namespace aster
