#include "lattice.h"

#include "dictionary.h"
#include "userdictionary.h"
#include "utf8.h"

#include <algorithm>
#include <charconv>
#include <fstream>
#include <limits>
#include <queue>
#include <unordered_set>

namespace aster {

namespace {

std::string readFile(const std::string &path) {
    std::ifstream in(pathFromUtf8(path), std::ios::binary | std::ios::ate);
    if (!in) {
        return {};
    }
    const auto size = in.tellg();
    if (size <= 0) {
        return {};
    }
    std::string text(static_cast<size_t>(size), '\0');
    in.seekg(0);
    if (!in.read(text.data(), static_cast<std::streamsize>(text.size()))) {
        return {};
    }
    return text;
}

bool isKana(char32_t c) {
    return (c >= U'ぁ' && c <= U'ゖ') || (c >= U'ァ' && c <= U'ヶ') || c == U'ー' ||
           c == U'ゔ';
}

char32_t toHiragana(char32_t c) { return c >= U'ァ' && c <= U'ヶ' ? c - 0x60 : c; }

bool isAscii(char32_t c) { return c > 0x20 && c < 0x7F; }

// Longest reading looked up in the dictionary, in kana.
constexpr size_t kMaxWordLength = 16;
// Entries looked up for one reading (short readings such as し have many).
constexpr size_t kMaxEntries = 256;
// Cost of a kana no dictionary word covers, and of a character Aster passes
// through (punctuation, English typed by the user).
constexpr int kUnknownKanaCost = 10000;
constexpr int kPassThroughCost = 1000;
// Paths the N-best search may look at before it gives up.
constexpr size_t kMaxPops = 20000;
constexpr int kInfinity = std::numeric_limits<int>::max() / 2;

} // namespace

bool Connection::load(const std::string &connectionPath, const std::string &posPath) {
    const std::string connection = readFile(connectionPath);
    const std::string pos = readFile(posPath);
    return !connection.empty() && !pos.empty() && assign(connection, pos);
}

bool Connection::assign(std::string_view connection, std::string_view pos) {
    size_ = 0;
    costs_.clear();
    pos_.clear();
    names_.clear();
    const char *p = connection.data();
    const char *end = p + connection.size();
    auto nextNumber = [&p, end](int &value) {
        while (p < end && (*p < '0' || *p > '9') && *p != '-') {
            ++p;
        }
        const auto result = std::from_chars(p, end, value);
        if (result.ec != std::errc{}) {
            return false;
        }
        p = result.ptr;
        return true;
    };
    int size = 0;
    if (!nextNumber(size) || size <= 0 || size > 10000) {
        return false;
    }
    std::vector<int16_t> costs(static_cast<size_t>(size) * size);
    for (auto &c : costs) {
        int value = 0;
        if (!nextNumber(value)) {
            return false;
        }
        c = static_cast<int16_t>(std::clamp(value, 0, 32767));
    }
    size_t pos0 = 0;
    while (pos0 < pos.size()) {
        size_t lineEnd = pos.find('\n', pos0);
        if (lineEnd == std::string_view::npos) {
            lineEnd = pos.size();
        }
        std::string_view line = pos.substr(pos0, lineEnd - pos0);
        pos0 = lineEnd + 1;
        if (!line.empty() && line.back() == '\r') {
            line.remove_suffix(1);
        }
        const size_t space = line.find(' ');
        int id = 0;
        if (space == std::string_view::npos ||
            std::from_chars(line.data(), line.data() + space, id).ec != std::errc{}) {
            continue;
        }
        pos_.emplace(std::string(line.substr(space + 1)), id);
        if (id >= 0 && id < size) {
            names_.resize(std::max(names_.size(), static_cast<size_t>(id) + 1));
            names_[static_cast<size_t>(id)] = line.substr(space + 1);
        }
    }
    size_ = size;
    costs_ = std::move(costs);
    return true;
}

int Connection::cost(int rid, int lid) const {
    if (rid < 0 || lid < 0 || rid >= size_ || lid >= size_) {
        return 32767;
    }
    return costs_[static_cast<size_t>(rid) * size_ + lid];
}

int Connection::posId(std::string_view name) const {
    const auto found = pos_.find(std::string(name));
    return found == pos_.end() ? -1 : found->second;
}

const std::string &Connection::posName(int id) const {
    static const std::string none;
    return id < 0 || static_cast<size_t>(id) >= names_.size() ? none
                                                              : names_[static_cast<size_t>(id)];
}

std::string LatticePath::text() const {
    std::string out;
    for (const auto &w : words) {
        out += w.text;
    }
    return out;
}

bool LatticePath::hasUserWord() const {
    return std::any_of(words.begin(), words.end(), [](const LatticeWord &w) { return w.user; });
}

LatticeConverter::LatticeConverter(const Dictionary &dictionary, const Connection &connection)
    : dictionary_(dictionary), connection_(connection) {
    nounId_ = connection.posId("名詞,一般,*,*,*,*,*");
    numberId_ = connection.posId("名詞,数,*,*,*,*,*");
    if (numberId_ < 0) {
        numberId_ = nounId_;
    }
    symbolId_ = connection.posId("記号,一般,*,*,*,*,*");
    periodId_ = connection.posId("記号,句点,*,*,*,*,。");
    commaId_ = connection.posId("記号,読点,*,*,*,*,、");
    if (periodId_ < 0) {
        periodId_ = symbolId_;
    }
    if (commaId_ < 0) {
        commaId_ = symbolId_;
    }
    // A dictionary with parts of speech has five columns.
    available_ = connection.loaded() && nounId_ >= 0 && symbolId_ >= 0 &&
                 dictionary.columns() >= 5;
}

// The part of speech of a user's word (Mozc's names for them), as a noun when
// it is something else.
int LatticeConverter::userPosId(const std::string &pos) const {
    static const std::unordered_map<std::string, const char *> names = {
        {"固有名詞", "名詞,固有名詞,一般,*,*,*,*"},
        {"人名", "名詞,固有名詞,人名,一般,*,*,*"},
        {"姓", "名詞,固有名詞,人名,姓,*,*,*"},
        {"名", "名詞,固有名詞,人名,名,*,*,*"},
        {"組織", "名詞,固有名詞,組織,*,*,*,*"},
        {"地名", "名詞,固有名詞,地域,一般,*,*,*"},
        {"名詞サ変", "名詞,サ変接続,*,*,*,*,*"},
        {"さ変名詞", "名詞,サ変接続,*,*,*,*,*"},
        {"名詞形動", "名詞,形容動詞語幹,*,*,*,*,*"},
        {"副詞", "副詞,一般,*,*,*,*,*"},
        {"数", "名詞,数,*,*,*,*,*"},
    };
    if (pos.find(',') != std::string::npos) { // a form of a verb or an adjective
        if (const int id = connection_.posId(pos); id >= 0) {
            return id;
        }
    }
    if (const auto it = names.find(pos); it != names.end()) {
        if (const int id = connection_.posId(it->second); id >= 0) {
            return id;
        }
    }
    return nounId_;
}

// The words that may be in a conversion, and which of them begin and end at
// each position.
struct LatticeConverter::Lattice {
    std::vector<LatticeWord> words;
    std::vector<std::vector<size_t>> beginning, ending;
    std::vector<int> forward; // lowest cost from the start through the end of each word
};

LatticeConverter::Lattice LatticeConverter::latticeOf(std::u32string_view reading, size_t boundary,
                                                      const UserDictionary *user) const {
    const size_t n = reading.size();
    if (boundary >= n) {
        boundary = 0;
    }
    auto crosses = [boundary](size_t begin, size_t end) {
        return boundary > 0 && begin < boundary && boundary < end;
    };
    Lattice lattice;
    auto &words = lattice.words;
    auto &beginning = lattice.beginning, &ending = lattice.ending;
    auto &forward = lattice.forward;
    beginning.resize(n + 1);
    ending.resize(n + 1);
    auto addWord = [&](LatticeWord w) {
        beginning[w.begin].push_back(words.size());
        ending[w.end].push_back(words.size());
        words.push_back(std::move(w));
    };
    std::u32string hiragana(reading);
    std::transform(hiragana.begin(), hiragana.end(), hiragana.begin(), toHiragana);
    for (size_t i = 0; i < n; ++i) {
        const char32_t c = reading[i];
        for (size_t len = 1; user && len <= user->longestReading() && i + len <= n; ++len) {
            if (crosses(i, i + len)) {
                break;
            }
            for (const UserWord *word : user->inSentence(toU8(hiragana.substr(i, len)))) {
                // Short readings would turn up inside other words.
                const int cost = len == 1 ? 9000 : len == 2 ? 5000 : 2500;
                const int id = userPosId(word->pos);
                addWord({word->text, i, i + len, id, id, cost, true});
            }
        }
        if (isKana(c)) {
            for (size_t len = 1; len <= kMaxWordLength && i + len <= n; ++len) {
                if (!isKana(reading[i + len - 1]) || crosses(i, i + len)) {
                    break;
                }
                for (auto &entry :
                     dictionary_.lookup(toU8(hiragana.substr(i, len)), kMaxEntries)) {
                    // extra: "left id<TAB>right id"
                    const size_t tab = entry.extra.find('\t');
                    int lid = -1, rid = -1;
                    if (tab == std::string::npos ||
                        std::from_chars(entry.extra.data(), entry.extra.data() + tab, lid).ec !=
                            std::errc{} ||
                        std::from_chars(entry.extra.data() + tab + 1,
                                        entry.extra.data() + entry.extra.size(), rid)
                                .ec != std::errc{}) {
                        continue;
                    }
                    addWord({std::move(entry.word), i, i + len, lid, rid, entry.cost, false});
                }
            }
            // A kana no word covers passes through as typed.
            addWord({toU8(std::u32string(1, c)), i, i + 1, nounId_, nounId_, kUnknownKanaCost,
                     false});
        } else if (isAscii(c)) {
            // English typed by the user: the whole run is one word.
            size_t j = i;
            while (j < n && isAscii(reading[j]) && !crosses(i, j + 1)) {
                ++j;
            }
            if (i == 0 || !isAscii(reading[i - 1]) || i == boundary) {
                const auto run = reading.substr(i, j - i);
                const bool number = std::all_of(run.begin(), run.end(), [](char32_t d) {
                    return (d >= U'0' && d <= U'9') || d == U'.' || d == U',';
                });
                const int id = number ? numberId_ : nounId_;
                addWord({toU8(run), i, j, id, id, kPassThroughCost, false});
            }
        } else {
            const int id = c == U'。' ? periodId_ : c == U'、' ? commaId_ : symbolId_;
            addWord({toU8(std::u32string(1, c)), i, i + 1, id, id, kPassThroughCost, false});
        }
    }

    forward.assign(words.size(), kInfinity);
    for (size_t pos = 0; pos < n; ++pos) {
        for (const size_t w : beginning[pos]) {
            int best = kInfinity;
            if (pos == 0) {
                best = connection_.cost(0, words[w].lid); // after the beginning (BOS)
            } else {
                for (const size_t p : ending[pos]) {
                    if (forward[p] < kInfinity) {
                        best = std::min(best, forward[p] + connection_.cost(words[p].rid,
                                                                            words[w].lid));
                    }
                }
            }
            if (best < kInfinity) {
                forward[w] = best + words[w].cost;
            }
        }
    }
    return lattice;
}

std::vector<int> LatticeConverter::behindWith(std::u32string_view reading,
                                              const std::vector<LatticeWord> &words,
                                              const UserDictionary *user) const {
    const size_t n = reading.size();
    if (!available_ || n == 0 || words.empty()) {
        return std::vector<int>(words.size(), kInfinity);
    }
    const Lattice lattice = latticeOf(reading, 0, user);
    // Lowest cost from the end of each word to the end of the reading.
    std::vector<int> backward(lattice.words.size(), kInfinity);
    auto after = [&](size_t pos, int rid) {
        int best = pos == n ? connection_.cost(rid, 0) : kInfinity; // (0: EOS)
        for (const size_t w : lattice.beginning[pos]) {
            if (backward[w] < kInfinity) {
                const LatticeWord &word = lattice.words[w];
                best = std::min(best, connection_.cost(rid, word.lid) + word.cost + backward[w]);
            }
        }
        return best;
    };
    for (size_t pos = n; pos > 0; --pos) {
        for (const size_t w : lattice.ending[pos]) {
            backward[w] = after(pos, lattice.words[w].rid);
        }
    }
    const int best = after(0, 0); // (0: BOS)
    std::vector<int> behind;
    for (const LatticeWord &word : words) {
        int left = word.begin == 0 ? connection_.cost(0, word.lid) : kInfinity;
        for (const size_t w : lattice.ending[word.begin]) {
            if (lattice.forward[w] < kInfinity) {
                left = std::min(left, lattice.forward[w] +
                                          connection_.cost(lattice.words[w].rid, word.lid));
            }
        }
        const int right = after(word.end, word.rid);
        behind.push_back(left < kInfinity && right < kInfinity && best < kInfinity
                             ? left + word.cost + right - best
                             : kInfinity);
    }
    return behind;
}

std::vector<LatticePath> LatticeConverter::convert(std::u32string_view reading, size_t maxPaths,
                                                   size_t boundary,
                                                   const UserDictionary *user) const {
    std::vector<LatticePath> out;
    const size_t n = reading.size();
    if (!available_ || n == 0 || maxPaths == 0) {
        return out;
    }
    const auto [words, beginning, ending, forward] = latticeOf(reading, boundary, user);

    // N-best: A* search backwards from the end (EOS), where a partial path's
    // estimate is the exact forward cost of the rest.
    struct State {
        size_t word;   // index into words, or npos for the end
        int suffix;    // cost of the path after this word
        size_t parent; // state of the next word, or npos
    };
    constexpr size_t npos = static_cast<size_t>(-1);
    std::vector<State> states;
    using Item = std::pair<int, size_t>; // estimate, state
    std::priority_queue<Item, std::vector<Item>, std::greater<>> queue;
    for (const size_t p : ending[n]) {
        if (forward[p] < kInfinity) {
            const int suffix = connection_.cost(words[p].rid, 0); // before the end (EOS)
            states.push_back({p, suffix, npos});
            queue.push({forward[p] + suffix, states.size() - 1});
        }
    }
    std::unordered_set<std::string> seen;
    size_t pops = 0;
    while (!queue.empty() && out.size() < maxPaths && pops++ < kMaxPops) {
        const auto [estimate, index] = queue.top();
        queue.pop();
        const State state = states[index];
        const LatticeWord &word = words[state.word];
        const int suffix = state.suffix + word.cost;
        if (word.begin == 0) {
            LatticePath path;
            path.cost = estimate;
            for (size_t s = index; s != npos; s = states[s].parent) {
                path.words.push_back(words[states[s].word]);
            }
            if (seen.insert(path.text()).second) {
                out.push_back(std::move(path));
            }
            continue;
        }
        for (const size_t p : ending[word.begin]) {
            if (forward[p] >= kInfinity) {
                continue;
            }
            const int s = suffix + connection_.cost(words[p].rid, word.lid);
            states.push_back({p, s, index});
            queue.push({forward[p] + s, states.size() - 1});
        }
    }
    return out;
}

} // namespace aster
