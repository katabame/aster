#include "reading.h"

#include "dictionary.h"
#include "kana.h"
#include "kanjireadings.h"
#include "lattice.h"
#include "userdictionary.h"
#include "utf8.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <functional>
#include <limits>
#include <queue>
#include <span>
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

std::vector<Way> findWays(std::u32string_view text, const ReadingData &data, size_t count,
                          int within) {
    const size_t n = text.size();
    if (n == 0) {
        return {};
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
                }
            }
            if (node.total != std::numeric_limits<int>::max()) {
                to[node.end].push_back(&node);
            }
        }
    }
    // From the end back, the best ways first: what is before a word costs what it cost to
    // get there, so nothing is looked at in vain.
    struct Step {
        int total = 0; // of the whole way, at best
        int after = 0; // of what is behind the word
        const Node *node = nullptr;
        int next = -1; // the step behind it
    };
    std::vector<Step> steps;
    auto later = [&](int a, int b) {
        const Step &x = steps[static_cast<size_t>(a)], &y = steps[static_cast<size_t>(b)];
        return x.total != y.total ? x.total > y.total : a > b;
    };
    std::priority_queue<int, std::vector<int>, decltype(later)> queue(later);
    auto addStep = [&](const Node *node, int after, int next) {
        steps.push_back({node->total + after, after, node, next});
        queue.push(static_cast<int>(steps.size()) - 1);
    };
    for (const Node *node : to[n]) {
        // (Often only part of a sentence is chosen, so how it ends says little.)
        addStep(node, connect(node->rid, 0) / 2, -1);
    }
    std::vector<Way> ways;
    std::vector<std::u32string> found;
    constexpr size_t kMostSteps = 20000;
    while (!queue.empty() && ways.size() < count && steps.size() < kMostSteps) {
        const int at = queue.top();
        queue.pop();
        const Step step = steps[static_cast<size_t>(at)];
        if (!ways.empty() && step.total - ways[0].cost > within) {
            break;
        }
        if (step.node->begin > 0) {
            const int cost = step.node->cost + step.after;
            for (const Node *before : to[step.node->begin]) {
                addStep(before, connect(before->rid, step.node->lid) + cost, at);
            }
            continue;
        }
        std::vector<const Node *> path;
        std::u32string reading;
        for (int i = at; i >= 0; i = steps[static_cast<size_t>(i)].next) {
            path.push_back(steps[static_cast<size_t>(i)].node);
            reading += path.back()->reading;
        }
        if (std::find(found.begin(), found.end(), reading) != found.end()) {
            continue; // (the same in other words)
        }
        found.push_back(std::move(reading));
        Way way;
        way.cost = step.total;
        for (size_t i = 0; i < path.size(); ++i) {
            const Node *node = path[i];
            auto costHere = [&](const Node &word) {
                return connect(i > 0 ? path[i - 1]->rid : 0, word.lid) + word.cost +
                       (i + 1 < path.size() ? connect(word.rid, path[i + 1]->lid)
                                            : connect(word.rid, 0) / 2);
            };
            int otherwise = node->known ? std::numeric_limits<int>::max() : 0;
            for (const Node &other : from[node->begin]) {
                if (node->known && other.end == node->end && other.reading != node->reading) {
                    otherwise = std::min(otherwise, costHere(other) - costHere(*node));
                }
            }
            way.words.push_back({node->begin, node->end, node->reading, node->lid, node->rid,
                                 node->known, otherwise});
        }
        ways.push_back(std::move(way));
    }
    return ways;
}

namespace {

// Other words for some of those of a way: they read the same characters differently.
struct Change {
    size_t first = 0; // the words they are in place of
    size_t count = 0;
    std::vector<ReadWord> words;
    int cost = 0; // how much more the way costs with them
};

// What another way has in place of the words of `best`, each place on its own.
std::vector<Change> changesOf(const std::vector<ReadWord> &best, const std::vector<ReadWord> &other) {
    std::vector<Change> out;
    size_t i = 0, k = 0;
    while (i < best.size() && k < other.size()) {
        Change change;
        change.first = i;
        std::u32string before, after;
        size_t end = best[i].begin, otherEnd = end;
        do { // up to where both have the end of a word
            if (end <= otherEnd) {
                before += best[i].reading;
                end = best[i++].end;
            } else {
                after += other[k].reading;
                otherEnd = other[k].end;
                change.words.push_back(other[k++]);
            }
        } while (end != otherEnd);
        change.count = i - change.first;
        if (before != after) {
            out.push_back(std::move(change));
        }
    }
    return out;
}

} // namespace

std::optional<std::vector<ReadWord>>
chooseWords(std::u32string_view text, const ReadingData &data,
            const std::function<std::vector<float>(const std::vector<std::u32string> &)> &score) {
    // Tuned with the readings of Mozc's evaluation data and some hundreds of sentences.
    constexpr size_t kWays = 40, kMostChanges = 24;
    constexpr int kWithin = 6000;
    constexpr float kCostWeight = 0.7f / 500, kSurely = 2.0f, kOdd = 6.0f;
    auto ways = findWays(text, data, score ? kWays : 1, kWithin);
    if (ways.empty()) {
        return std::nullopt;
    }
    std::vector<ReadWord> &best = ways[0].words;
    const auto plain = readingOfWords(best);
    if (ways.size() == 1 || !plain) {
        return std::move(best);
    }
    auto with = [&](const Change &change) {
        std::vector<ReadWord> words(best.begin(), best.begin() + static_cast<std::ptrdiff_t>(change.first));
        words.insert(words.end(), change.words.begin(), change.words.end());
        words.insert(words.end(),
                     best.begin() + static_cast<std::ptrdiff_t>(change.first + change.count), best.end());
        return words;
    };
    std::vector<Change> changes;
    std::vector<std::u32string> readings = {*plain};
    for (size_t w = 1; w < ways.size() && changes.size() < kMostChanges; ++w) {
        auto found = changesOf(best, ways[w].words);
        // (Of two at once it is not known what each costs. They come alone, too.)
        if (found.size() != 1) {
            continue;
        }
        // (日本 is read in two ways, and both are right.)
        if (std::any_of(found[0].words.begin(), found[0].words.end(), [](const ReadWord &word) {
                return word.reading.starts_with(U"にっぽん");
            })) {
            continue;
        }
        auto reading = readingOfWords(with(found[0]));
        if (reading && std::find(readings.begin(), readings.end(), *reading) == readings.end()) {
            found[0].cost = ways[w].cost - ways[0].cost;
            changes.push_back(std::move(found[0]));
            readings.push_back(std::move(*reading));
        }
    }
    const auto scores = score(readings);
    if (changes.empty() || scores.size() != readings.size() || !std::isfinite(scores[0])) {
        return std::move(best);
    }
    // A word taken apart into kanji read one by one (日米, 日 and 米), or a kanji read as
    // somebody's name (明, あきら): the model has to be much surer.
    auto isOdd = [&](const Change &change) {
        auto longest = [&](std::span<const ReadWord> words) {
            size_t most = 0;
            for (const auto &word : words) {
                const auto written = text.substr(word.begin, word.end - word.begin);
                size_t run = 0; // (赤い車 is no such word)
                for (const char32_t c : written) {
                    run = isKanji(c) ? run + 1 : 0;
                    most = std::max(most, run);
                }
            }
            return most;
        };
        const size_t before = longest(std::span(best).subspan(change.first, change.count));
        return (before > 1 && longest(change.words) < before) ||
               std::any_of(change.words.begin(), change.words.end(), [&](const ReadWord &word) {
                   return word.end - word.begin == 1 && word.lid >= 0 && data.connection &&
                          data.connection->posName(word.lid).starts_with("名詞,固有名詞,人名");
               });
    };
    // The surest first; those that are in the same place then are not.
    std::vector<std::pair<float, const Change *>> sure;
    for (size_t i = 0; i < changes.size(); ++i) {
        const float by = scores[i + 1] - scores[0] - kCostWeight * static_cast<float>(changes[i].cost);
        if (by > kSurely + (isOdd(changes[i]) ? kOdd : 0.0f)) {
            sure.emplace_back(by, &changes[i]);
        }
    }
    std::stable_sort(sure.begin(), sure.end(),
                     [](const auto &a, const auto &b) { return a.first > b.first; });
    std::vector<const Change *> taken;
    for (const auto &[by, change] : sure) {
        if (std::none_of(taken.begin(), taken.end(), [&, c = change](const Change *t) {
                return c->first < t->first + t->count && t->first < c->first + c->count;
            })) {
            taken.push_back(change);
        }
    }
    std::sort(taken.begin(), taken.end(),
              [](const Change *a, const Change *b) { return a->first > b->first; });
    for (const Change *change : taken) {
        best = with(*change);
    }
    return std::move(best);
}

std::optional<std::u32string> readingOfWords(const std::vector<ReadWord> &words) {
    std::u32string reading;
    for (const auto &word : words) {
        if (word.reading.empty()) {
            return std::nullopt;
        }
        reading += word.reading;
    }
    return reading;
}

std::optional<std::u32string> findReading(std::u32string_view text, const ReadingData &data) {
    const auto words = findWords(text, data);
    return words ? readingOfWords(*words) : std::nullopt;
}

std::optional<std::vector<ReadWord>> findWords(std::u32string_view text, const ReadingData &data) {
    auto ways = findWays(text, data, 1);
    return ways.empty() ? std::nullopt : std::optional(std::move(ways[0].words));
}

} // namespace aster
