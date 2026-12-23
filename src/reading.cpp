#include "reading.h"

#include "dictionary.h"
#include "kana.h"
#include "kanjireadings.h"
#include "lattice.h"
#include "userdictionary.h"
#include "utf8.h"

#include <algorithm>
#include <charconv>
#include <limits>
#include <utility>
#include <vector>

namespace aster {

namespace {

// Costs on the scale of Mozc's: of a kana or kanji no word covers, of other
// characters (kept as they are), and of a word of the user's.
constexpr int kKanaCost = 10000;
constexpr int kKanjiCost = 14000;
constexpr int kUnreadCost = 100000; // (no words are passed over for it)
constexpr int kOtherCost = 1000;
constexpr int kUserCost = 500;
// Of a name in names.tsv. (With less, ordinary words are read as titles, too: 審判
// as アルビテル.)
constexpr int kNameCost = 7000;
// A word after another when the parts of speech are not known.
constexpr int kPlainConnection = 3000;

// Readings that a kanji by itself hardly has as a suffix (横浜市, 投稿者), and as a
// noun, although they cost the least in the dictionary: they cost more here.
struct OddReading {
    std::string_view word, reading;
};
constexpr OddReading kNoSuffixes[] = {{"上", "うえ"}, {"中", "なか"}, {"人", "ひと"}, {"力", "りき"},
                                      {"川", "かわ"}, {"市", "いち"}, {"店", "みせ"}, {"日", "ひ"},
                                      {"者", "もの"}, {"車", "くるま"}};
constexpr OddReading kRareNouns[] = {{"上", "かみ"}, {"下", "しも"}, {"魚", "うお"}};
constexpr int kOddCost = 1500;

bool isKana(char32_t c) {
    return (c >= U'ぁ' && c <= U'ゖ') || (c >= U'ァ' && c <= U'ヶ') || c == U'ー';
}

bool isKanji(char32_t c) {
    return c == U'々' || (c >= 0x3400 && c <= 0x4DBF) || (c >= 0x4E00 && c <= 0x9FFF) ||
           (c >= 0xF900 && c <= 0xFAFF) || (c >= 0x20000 && c <= 0x3FFFF);
}

struct Node {
    size_t begin = 0;
    size_t end = 0;
    std::u32string reading;
    int lid = -1;
    int rid = -1;
    int cost = 0;
    bool known = false;
    // Of the best way here.
    int total = std::numeric_limits<int>::max();
    const Node *previous = nullptr;
};

// The first three bytes of a word, to pass over nearly all of the dictionary.
constexpr size_t kHeads = 0x10000;
size_t headOf(std::string_view s) {
    size_t h = 0;
    for (size_t i = 0; i < 3 && i < s.size(); ++i) {
        h = h * 31 + static_cast<unsigned char>(s[i]);
    }
    return h % kHeads;
}

} // namespace

std::optional<std::u32string> findReading(std::u32string_view text, const ReadingData &data) {
    const auto words = findWords(text, data);
    if (!words) {
        return std::nullopt;
    }
    std::u32string reading;
    for (const auto &word : *words) {
        if (word.reading.empty()) {
            return std::nullopt;
        }
        reading += word.reading;
    }
    return reading;
}

std::optional<std::vector<ReadWord>> findWords(std::u32string_view text, const ReadingData &data) {
    const size_t n = text.size();
    if (n == 0) {
        return std::nullopt;
    }
    const std::string bytes = toU8(text);
    // Byte offsets of the characters, and back.
    std::vector<size_t> byteAt, charAt(bytes.size() + 1, 0);
    for (size_t i = 0, at = 0; i < n; ++i) {
        byteAt.push_back(at);
        charAt[at] = i;
        at += toU8(std::u32string(1, text[i])).size();
    }
    charAt[bytes.size()] = n;
    // Where words with these first bytes may be: the first character (n: none),
    // and the one after each.
    std::vector<size_t> firstOf(kHeads, n), nextOf(n, n);
    for (size_t i = n; i-- > 0;) {
        size_t &first = firstOf[headOf(std::string_view(bytes).substr(byteAt[i]))];
        nextOf[i] = std::exchange(first, i);
    }

    // The first place of a word, and the next one after `last` (n: none).
    auto placeOf = [&](std::string_view word, std::optional<size_t> last = std::nullopt) {
        const bool brief = word.size() < 3; // (AI: the text has more bytes there)
        auto after = [&](size_t i) { return brief ? i + 1 : nextOf[i]; };
        size_t i = last ? after(*last) : brief ? 0 : firstOf[headOf(word)];
        while (i < n && bytes.compare(byteAt[i], word.size(), word) != 0) {
            i = after(i);
        }
        return i;
    };

    std::vector<std::vector<Node>> from(n); // by begin
    auto add = [&](std::string_view word, std::string_view reading, int lid, int rid, int cost) {
        for (size_t i = placeOf(word); i < n; i = placeOf(word, i)) {
            Node node;
            node.begin = i;
            node.end = charAt[byteAt[i] + word.size()];
            node.reading = toU32(reading);
            node.lid = lid;
            node.rid = rid;
            node.cost = cost;
            node.known = true;
            from[node.begin].push_back(std::move(node));
        }
    };
    if (data.dictionary) {
        data.dictionary->forEach([&](std::string_view reading, std::string_view word,
                                     std::string_view rest) {
            // (Words of one or two bytes are ASCII, which reads as it is.)
            if (word.size() < 3 || placeOf(word) == n) {
                return;
            }
            // 三月 is also listed as 3がつ.
            auto digit = [](char c) { return c >= '0' && c <= '9'; };
            if (std::any_of(reading.begin(), reading.end(), digit) &&
                std::none_of(word.begin(), word.end(), digit)) {
                return;
            }
            int values[3] = {0, -1, -1}; // cost, left and right part of speech
            const char *p = rest.data();
            const char *const end = p + rest.size();
            for (int &value : values) {
                const auto parsed = std::from_chars(p, end, value);
                if (parsed.ec != std::errc{}) {
                    break;
                }
                p = parsed.ptr < end ? parsed.ptr + 1 : end;
            }
            if (word.size() == 3 && data.connection) {
                const std::string &pos = data.connection->posName(values[1]);
                auto isThis = [&](const OddReading &odd) {
                    return odd.word == word && odd.reading == reading;
                };
                if (pos.starts_with("名詞,接尾")
                        ? std::any_of(std::begin(kNoSuffixes), std::end(kNoSuffixes), isThis)
                        : pos.starts_with("名詞,一般") &&
                              std::any_of(std::begin(kRareNouns), std::end(kRareNouns), isThis)) {
                    values[0] += kOddCost;
                }
            }
            add(word, reading, values[1], values[2], values[0]);
        });
    }
    if (data.names) {
        const int name = data.connection ? data.connection->posId("名詞,固有名詞,一般,*,*,*,*") : -1;
        data.names->forEach([&](std::string_view reading, std::string_view word, std::string_view) {
            if (word.size() >= 6 && placeOf(word) < n) {
                add(word, reading, name, name, kNameCost);
            }
        });
    }
    const int noun = data.connection ? data.connection->posId("名詞,一般,*,*,*,*,*") : -1;
    if (data.user) {
        for (const auto &word : data.user->words()) {
            if (toU32(word.text).size() >= 2) {
                add(word.text, word.reading, noun, noun, kUserCost);
            }
        }
        for (const auto &[reading, forms] : data.user->inflected()) {
            for (const auto &word : forms) {
                const int id = data.connection ? data.connection->posId(word.pos) : -1;
                if (toU32(word.text).size() >= 2) {
                    add(word.text, word.reading, id < 0 ? noun : id, id < 0 ? noun : id,
                        kUserCost);
                }
            }
        }
    }
    for (size_t i = 0; i < n; ++i) {
        const char32_t c = text[i];
        Node node;
        node.begin = i;
        node.end = i + 1;
        node.lid = node.rid = noun;
        if (isKanji(c)) {
            if (data.readings) {
                node.reading = data.readings->commonReading(c == U'々' && i > 0 ? text[i - 1] : c);
            }
            node.cost = node.reading.empty() ? kUnreadCost : kKanjiCost;
        } else {
            node.reading = katakanaToHiragana(std::u32string(1, c));
            node.cost = isKana(c) ? kKanaCost : kOtherCost;
        }
        from[i].push_back(std::move(node));
    }

    auto connect = [&](int rid, int lid) {
        return data.connection && data.connection->loaded() && rid >= 0 && lid >= 0
                   ? data.connection->cost(rid, lid)
                   : kPlainConnection;
    };
    // Id 0 is the start and the end of a sentence.
    std::vector<std::vector<const Node *>> to(n + 1); // reachable, by end
    for (size_t i = 0; i < n; ++i) {
        for (Node &node : from[i]) {
            if (i == 0) {
                node.total = connect(0, node.lid) + node.cost;
            }
            for (const Node *before : to[i]) {
                const int total = before->total + connect(before->rid, node.lid) + node.cost;
                if (total < node.total) {
                    node.total = total;
                    node.previous = before;
                }
            }
            if (i == 0 || node.previous) {
                to[node.end].push_back(&node);
            }
        }
    }
    const Node *best = nullptr;
    int bestTotal = std::numeric_limits<int>::max();
    for (const Node *node : to[n]) {
        // (Often only part of a sentence is chosen, so how it ends says little.)
        const int total = node->total + connect(node->rid, 0) / 2;
        if (total < bestTotal) {
            bestTotal = total;
            best = node;
        }
    }
    if (!best) {
        return std::nullopt;
    }
    std::vector<ReadWord> words;
    const Node *after = nullptr;
    for (const Node *node = best; node; after = std::exchange(node, node->previous)) {
        auto costHere = [&](const Node &word) {
            return connect(node->previous ? node->previous->rid : 0, word.lid) + word.cost +
                   (after ? connect(word.rid, after->lid) : connect(word.rid, 0) / 2);
        };
        int otherwise = node->known ? std::numeric_limits<int>::max() : 0;
        for (const Node &other : from[node->begin]) {
            if (node->known && other.end == node->end && other.reading != node->reading) {
                otherwise = std::min(otherwise, costHere(other) - costHere(*node));
            }
        }
        words.push_back({node->begin, node->end, node->reading, node->lid, node->rid, node->known,
                         otherwise});
    }
    std::reverse(words.begin(), words.end());
    return words;
}

} // namespace aster
