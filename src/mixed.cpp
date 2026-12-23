#include "mixed.h"

#include "dictionary.h"
#include "keyshift.h"
#include "lattice.h"
#include "letters.h"
#include "romaji.h"
#include "tokens.h"
#include "typo.h"
#include "userdictionary.h"
#include "utf8.h"
#include "wordlist.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <fstream>
#include <limits>
#include <sstream>
#include <unordered_set>
#include <utility>

namespace aster {

namespace {

constexpr size_t kMaxKeys = 200;
constexpr size_t kMaxReading = 16;  // kana of a word of the dictionary
constexpr size_t kMaxEntries = 256; // words of one reading
constexpr size_t kMaxLetters = 20;  // of an English word
constexpr int kUnknownKana = 10000; // these two as the lattice has them
constexpr int kPassThrough = 1000;
constexpr int kLeftLetter = 10000;  // of no kana and no word
constexpr int kUnfinishedKana = 6000; // a word that goes on, while typing: so much
constexpr int kUnfinishedEach = 2000; // and this for each kana
constexpr int kAfterLetter = 1000;    // a token that may begin in a word of kana
constexpr int kWithinToken = 3000;    // or one that leaves out what is joined to it
constexpr int kNoParticle = 5000;     // other than a particle after what may go on
constexpr int kAfterCut = 4000;       // or one of a vowel after n for ん (hanako@)
constexpr size_t kNameRank = 2000;    // of a name in the list of words
constexpr int kInfinity = std::numeric_limits<int>::max() / 2;

bool isLetter(char c) { return c >= 'a' && c <= 'z'; }
bool isDigit(char32_t c) { return c >= U'0' && c <= U'9'; }

// (ー too)
bool isKana(char32_t c) { return (c >= U'ぁ' && c <= U'ゖ') || c == U'ー'; }

// (ー may follow a digit: it is the key of a minus.)
bool isNatural(std::u32string_view kana) {
    kana.remove_prefix(std::min(kana.find_first_not_of(U'ー'), kana.size()));
    return kana.empty() || isNaturalReading(kana);
}

// Without the っ that a double consonant has begun.
std::u32string_view unfinished(std::u32string_view kana) {
    return kana.substr(0, kana.size() - (!kana.empty() && kana.back() == U'っ' ? 1 : 0));
}

// What the keys make from some place on: a kana, or a symbol or a digit.
struct Unit {
    std::u32string text;
    size_t end = 0; // the keys after it
};

std::optional<Unit> unitAt(std::string_view typed, size_t begin, const RomajiTable &table) {
    std::string pending;
    Unit unit;
    size_t i = begin;
    for (; i < typed.size() && unit.text.empty(); ++i) {
        const char c = typed[i];
        if (pending == "n" && !isLetter(c) && c != '\'') {
            break; // ん, apart from the 、 after it
        }
        if (!table.accepts(c) && !table.continues(pending, c)) {
            if (!pending.empty()) {
                break;
            }
            unit.text = static_cast<char32_t>(static_cast<unsigned char>(c)); // 3, (
        } else {
            unit.text = table.feed(pending, c);
        }
    }
    if (unit.text.empty()) {
        unit.text = table.flush(pending); // n before a digit, or at the end
        pending.clear();
    }
    unit.end = i - pending.size();
    if (unit.text.empty() || unit.end <= begin ||
        std::any_of(unit.text.begin(), unit.text.end(), isAsciiLetter)) {
        return std::nullopt; // letters are left
    }
    return unit;
}

// What the word costs that the last keys, of no whole kana yet, begin: nullopt
// if they are not the beginning of a kana. (Few begin a small one: xw.)
std::optional<int> costOfRest(std::string_view keys, const RomajiTable &table) {
    std::string pending;
    for (const char c : keys) {
        if ((!table.accepts(c) && !table.continues(pending, c)) || !table.feed(pending, c).empty()) {
            return std::nullopt;
        }
    }
    return keys.empty() ? 0 : keys.front() == 'x' || keys.front() == 'l' ? 8000 : 3000;
}

// A word of the lattice, over the keys [begin, end).
struct Node {
    enum class Kind { Kana, Symbol, Letter, English, Token };
    std::u32string text;
    size_t begin = 0;
    size_t end = 0;
    int lid = 0;
    int rid = 0;
    int cost = 0;
    Kind kind = Kind::Kana;
    bool cut = false; // ends in a ん that is one only if no kana follows
    bool open = false; // a token that might as well go on
    int total = kInfinity;
    size_t before = static_cast<size_t>(-1);
};

// How common the word is. Those of the names, and of the user's dictionary, are
// the ones that are typed among Japanese.
std::optional<size_t> rankOf(const std::string &word, const MixedData &data) {
    std::optional<size_t> rank = data.words ? data.words->rank(word) : std::nullopt;
    if ((data.names && data.names->find(word)) || (data.user && !data.user->lookup(word).empty())) {
        rank = std::min(rank.value_or(kNameRank), kNameRank);
    }
    return rank;
}

// What an English word costs: the rarer, the more. `last`: more is typed after it, and it
// may be the beginning of a word (githu).
std::optional<int> costOf(const std::string &word, const MixedData &data, bool last) {
    if (std::all_of(word.begin(), word.end(), [&](char c) { return c == word.front(); })) {
        return std::nullopt; // www: laughing
    }
    constexpr size_t kMaxBeginning = 5000;
    std::optional<size_t> rank = rankOf(word, data);
    int more = 0;
    if (!rank && last && word.size() >= 3) {
        if (const auto words = data.words->complete(word, 1); !words.empty()) {
            rank = data.words->rank(words.front());
        }
        if (data.names && data.names->continues(word)) {
            rank = std::min(rank.value_or(kNameRank), kNameRank);
        }
        if (rank && *rank > kMaxBeginning) {
            rank.reset();
        }
        more = 2000;
    }
    if (!rank) {
        return std::nullopt;
    }
    // Japanese is more likely where the kana are natural (san: さん), those at
    // least that are there (duk: づk).
    const std::string_view vowels = "aiueo";
    const size_t whole = last ? word.find_last_of(vowels) + 1 : word.size();
    if (!mayHaveEnglish(readingOf(std::string_view(word).substr(0, whole)))) {
        more += 2000;
    }
    return 5000 + more + static_cast<int>(500.0 * std::log(static_cast<double>(*rank) + 1.0));
}

// Which of the keys are the symbols of a number, as the composer has it: one
// begins with a digit, or with a minus before anything else.
std::vector<bool> numberSymbolsIn(std::string_view typed) {
    std::vector<bool> out(typed.size(), false);
    for (size_t i = 0; i < typed.size(); ++i) {
        if (!isAsciiDigit(static_cast<unsigned char>(typed[i])) && (i > 0 || typed[i] != '-')) {
            continue;
        }
        size_t end = i;
        while (end < typed.size() && isNumberKey(typed[end])) {
            ++end;
        }
        const auto kept = symbolsOfNumber(typed.substr(i, end - i));
        std::copy(kept.begin(), kept.end(), out.begin() + static_cast<std::ptrdiff_t>(i));
        i = end;
    }
    return out;
}

// The places where the keys stop making natural kana.
std::vector<size_t> breaksIn(std::string_view typed) {
    const RomajiTable &table = RomajiTable::standard();
    std::vector<size_t> out;
    std::u32string run; // the kana before, natural so far
    for (size_t i = 0; i < typed.size();) {
        const auto unit = unitAt(typed, i, table);
        if (!unit) {
            out.push_back(i++);
            run.clear();
            continue;
        }
        if (!isKana(unit->text.front())) {
            run.clear();
        } else if (unit->text == U"っ" && unit->end < typed.size()) {
            run += unit->text; // (judged with the kana after it)
        } else if (isNatural(run + unit->text)) {
            run += unit->text;
        } else {
            out.push_back(i);
            run.clear();
        }
        i = unit->end;
    }
    return out;
}

} // namespace

bool EnglishNames::load(const std::string &path) {
    std::ifstream in(pathFromUtf8(path), std::ios::binary);
    if (!in) {
        return false;
    }
    std::ostringstream text;
    text << in.rdbuf();
    assign(text.str());
    return !names_.empty();
}

void EnglishNames::assign(std::string_view text) {
    names_.clear();
    std::istringstream in{std::string(text)};
    std::string line;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        const size_t tab = line.find('\t');
        if (line.empty() || line.front() == '#' || tab == 0 || tab == std::string::npos ||
            tab + 1 == line.size()) {
            continue;
        }
        names_.emplace(line.substr(0, tab), line.substr(tab + 1));
    }
}

const std::string *EnglishNames::find(const std::string &typed) const {
    const auto it = names_.find(typed);
    return it == names_.end() ? nullptr : &it->second;
}

bool EnglishNames::continues(std::string_view typed) const {
    return std::any_of(names_.begin(), names_.end(), [typed](const auto &name) {
        return name.first.size() > typed.size() && name.first.compare(0, typed.size(), typed) == 0;
    });
}

bool mayHaveEnglish(std::u32string_view reading) {
    std::u32string kana;
    for (const char32_t c : reading) {
        if (isAsciiLetter(c)) {
            return true;
        }
        if (isKana(c)) {
            kana += c;
        } else if (!isNatural(kana)) {
            return true;
        } else {
            kana.clear();
        }
    }
    return !isNatural(kana);
}

std::optional<MixedReading> bestMixed(std::string_view typed, const MixedData &data,
                                      const std::function<bool()> &cancelled,
                                      std::optional<size_t> complete) {
    const bool english = data.english && data.words && !data.words->empty();
    const bool tokens = data.tokens && mayHaveToken(typed);
    if (typed.size() < 3 || typed.size() > kMaxKeys || !data.dictionary || !data.connection ||
        !data.lattice || !data.lattice->available() || (!english && !tokens)) {
        return std::nullopt;
    }
    const RomajiTable &table = RomajiTable::standard();
    const Connection &connection = *data.connection;
    const int noun = connection.posId("名詞,一般,*,*,*,*,*");
    int verbal = connection.posId("名詞,サ変接続,*,*,*,*,*"); // (pushする)
    int number = connection.posId("名詞,数,*,*,*,*,*");
    const int symbol = connection.posId("記号,一般,*,*,*,*,*");
    int period = connection.posId("記号,句点,*,*,*,*,。");
    int comma = connection.posId("記号,読点,*,*,*,*,、");
    verbal = verbal < 0 ? noun : verbal;
    number = number < 0 ? noun : number;
    period = period < 0 ? symbol : period;
    comma = comma < 0 ? symbol : comma;

    const size_t n = typed.size();
    const size_t whole = std::min(complete.value_or(n), n);
    auto kanaAt = [&](size_t i) { // (the っ of a double consonant looks at the second)
        auto unit = unitAt(typed, i, table);
        return unit && unit->end <= whole ? unit : std::nullopt;
    };
    const std::vector<bool> ofNumber =
        data.tokens ? numberSymbolsIn(typed) : std::vector<bool>(n, false);
    auto inNumber = [&](size_t i) {
        return isDigit(static_cast<unsigned char>(typed[i])) || ofNumber[i];
    };
    std::optional<TokenFinder> finder;
    if (tokens) {
        finder.emplace(typed, [&data](const std::string &word) { return rankOf(word, data); },
                       complete.has_value());
    }
    // What may follow a token that might as well go on: a particle, or the like.
    std::unordered_map<int, bool> particles;
    auto isParticle = [&](int id) {
        const auto [it, added] = particles.try_emplace(id, false);
        if (added) {
            const std::string &name = connection.posName(id);
            it->second = name.starts_with("助詞") || name.starts_with("助動詞") ||
                         name.starts_with("記号") || name.starts_with("名詞,接尾");
        }
        return it->second;
    };
    std::vector<Node> nodes;
    std::vector<std::vector<size_t>> ending(n + 1);
    const size_t none = static_cast<size_t>(-1);
    std::vector<Node> here;
    for (size_t at = 0; at < whole; ++at) {
        if (at > 0 && ending[at].empty()) {
            continue;
        }
        if (cancelled && cancelled()) {
            return std::nullopt;
        }
        here.clear();
        // The words of the dictionary that the keys make from here on.
        std::u32string kana;
        for (size_t i = at; i < whole && kana.size() < kMaxReading;) {
            const auto unit = kanaAt(i);
            auto words = [&](const std::u32string &reading, size_t end, bool cut) {
                const std::string key = toU8(reading);
                for (const auto &entry : data.dictionary->lookup(key, kMaxEntries)) {
                    const size_t tab = entry.extra.find('\t');
                    const char *text = entry.extra.data();
                    int lid = -1, rid = -1;
                    if (tab == std::string::npos ||
                        std::from_chars(text, text + tab, lid).ec != std::errc{} ||
                        std::from_chars(text + tab + 1, text + entry.extra.size(), rid).ec !=
                            std::errc{}) {
                        continue;
                    }
                    here.push_back({reading, at, end, lid, rid, entry.cost, Node::Kind::Kana, cut, false});
                }
                if (data.user && reading.size() <= data.user->longestReading()) {
                    for (const UserWord *word : data.user->inSentence(key)) {
                        const int id = data.lattice->userPosId(word->pos);
                        const int cost = reading.size() == 1 ? 9000 : reading.size() == 2 ? 5000 : 2500;
                        here.push_back({reading, at, end, id, id, cost, Node::Kind::Kana, cut, false});
                    }
                }
                if (i == at) { // (a kana that no word covers)
                    here.push_back({reading, at, end, noun, noun,
                                    kUnknownKana * static_cast<int>(reading.size()),
                                    Node::Kind::Kana, cut, false});
                }
            };
            // n is ん before a word that begins with a vowel, too.
            if (typed[i] == 'n' && (!unit || unit->text != U"ん" || unit->end != i + 1)) {
                words(kana + U"ん", i + 1, true);
            }
            if (!unit || !isKana(unit->text.front())) {
                break;
            }
            kana += unit->text;
            words(kana, unit->end, false);
            i = unit->end;
            if (complete && i == whole && isNatural(unfinished(kana))) {
                here.push_back({kana, at, i, noun, noun,
                                kUnfinishedKana + kUnfinishedEach * static_cast<int>(kana.size()),
                                Node::Kind::Kana, false, false});
            }
        }
        if (inNumber(at)) {
            size_t end = at;
            while (end < whole && inNumber(end)) {
                ++end;
            }
            here.push_back({toU32(typed.substr(at, end - at)), at, end, number, number, kPassThrough,
                            Node::Kind::Symbol, false, false});
        } else if (const auto unit = kanaAt(at); !unit) {
            if (isLetter(typed[at]) && typed[at] != 'n') {
                here.push_back({toU32(typed.substr(at, 1)), at, at + 1, noun, noun, kLeftLetter,
                                Node::Kind::Letter, false, false});
            }
        } else if (!isKana(unit->text.front())) {
            const int id = unit->text == U"。" ? period : unit->text == U"、" ? comma : symbol;
            here.push_back({unit->text, at, unit->end, id, id, kPassThrough, Node::Kind::Symbol,
                            false, false});
        }
        if (finder && (at == 0 || !inNumber(at) || !inNumber(at - 1))) {
            const char before = at > 0 ? typed[at - 1] : '\0';
            const bool after = isLetter(before) && isLetter(typed[at]);
            const bool within = std::string_view("/.@_:\\-").find(before) != std::string_view::npos;
            for (const Token &token : finder->at(at)) {
                here.push_back({toU32(typed.substr(at, token.end - at)), at, token.end, noun, noun,
                                token.cost + (after && !token.known ? kAfterLetter : 0) +
                                    (at > 0 && within ? kWithinToken : 0),
                                Node::Kind::Token, false, token.open});
            }
        }
        for (size_t length = 1; english && length <= kMaxLetters && at + length <= n &&
                                isLetter(typed[at + length - 1]);
             ++length) {
            const std::string word(typed.substr(at, length));
            if (length < 2) {
                continue;
            }
            if (auto cost = costOf(word, data, complete && at + length == n)) {
                if (length <= 3 && at > 0 && isDigit(static_cast<unsigned char>(typed[at - 1])) &&
                    mayHaveEnglish(readingOf(word))) {
                    *cost -= 5000; // a unit (5km, but not 5man)
                }
                for (const int id : {noun, verbal}) {
                    here.push_back({toU32(word), at, at + length, id, id, *cost,
                                    Node::Kind::English, false, false});
                }
            }
        }
        // The best way to each of them.
        std::unordered_map<int, std::pair<int, size_t>> best[3]; // by lid: before kana,
                                                                 // English, tokens
        const bool vowel = std::string_view("aiueoy").find(typed[at]) != std::string_view::npos;
        for (auto &node : here) {
            if (at == 0) {
                node.total = connection.cost(0, node.lid) + node.cost;
                continue;
            }
            const bool token = node.kind == Node::Kind::Token;
            const bool word = token || node.kind == Node::Kind::English;
            auto [it, added] = best[token ? 2 : word].try_emplace(node.lid, kInfinity, none);
            if (added) {
                for (const size_t p : ending[at]) {
                    const Node &left = nodes[p];
                    // No kana after n for ん, no English after っ.
                    if (word ? left.text.back() == U'っ' : left.cut) {
                        continue;
                    }
                    const int total = left.total + connection.cost(left.rid, node.lid) +
                                      (left.open && !isParticle(node.lid) ? kNoParticle : 0) +
                                      (left.cut && token && vowel ? kAfterCut : 0);
                    if (total < it->second.first) {
                        it->second = {total, p};
                    }
                }
            }
            if (it->second.first < kInfinity) {
                node.total = it->second.first + node.cost;
                node.before = it->second.second;
            }
        }
        for (auto &node : here) {
            if (node.total < kInfinity) {
                ending[node.end].push_back(nodes.size());
                nodes.push_back(std::move(node));
            }
        }
    }
    size_t last = none;
    MixedReading found;
    found.cost = kInfinity;
    for (size_t end = n + 1; end-- > 0;) {
        const auto rest = costOfRest(typed.substr(end), table);
        if (!rest || (end < n && !complete)) {
            break;
        }
        for (const size_t p : ending[end]) {
            const int total = nodes[p].total + connection.cost(nodes[p].rid, 0) + *rest;
            if (total < found.cost) {
                found.cost = total;
                found.length = end;
                last = p;
            }
        }
    }
    bool joins = false; // the word after this one is English too
    for (size_t p = last; p != none; p = nodes[p].before) {
        found.reading.insert(0, nodes[p].text);
        const std::string word = toU8(nodes[p].text);
        if (nodes[p].kind != Node::Kind::English) {
            joins = false;
            if (nodes[p].kind == Node::Kind::Token) {
                found.words.insert(found.words.begin(), {word, word});
            }
            continue;
        }
        const std::vector<std::string> own =
            data.user ? data.user->lookup(word) : std::vector<std::string>{};
        const std::string *name = data.names ? data.names->find(word) : nullptr;
        const std::string written = !own.empty() ? own.front() : name ? *name : word;
        if (joins) { // pullrequest: pull request
            auto &after = found.words.front();
            after = {word + after.typed, written + " " + after.written};
        } else {
            found.words.insert(found.words.begin(), {word, written});
        }
        joins = true;
    }
    if (found.words.empty()) {
        return std::nullopt;
    }
    // One slip breaks the kana in one place.
    const std::string_view kanaKeys = typed.substr(0, whole);
    const auto breaks = breaksIn(kanaKeys);
    if (!breaks.empty() && breaks.back() - breaks.front() <= 4) {
        const size_t first = breaks.front() > 3 ? breaks.front() - 3 : 0;
        std::unordered_set<std::u32string> seen;
        const int rest = costOfRest(typed.substr(whole), table).value_or(0);
        forEachSlip(kanaKeys, first, std::min(whole, breaks.back() + 4),
                    [&](const std::string &keys, TypoFix::Kind) {
                        std::u32string reading = readingOf(keys, nullptr, data.tokens);
                        if (whole < n) {
                            reading = unfinished(reading);
                        }
                        if ((cancelled && cancelled()) || mayHaveEnglish(reading) ||
                            !seen.insert(reading).second) {
                            return;
                        }
                        const auto paths = data.lattice->convert(reading, 1, 0, data.user);
                        if (!paths.empty() &&
                            (!found.slip || paths.front().cost + rest < *found.slip)) {
                            found.slip = paths.front().cost + rest;
                        }
                    });
    }
    return found;
}

std::optional<MixedReading> findEnglish(std::string_view typed, const MixedData &data,
                                        const std::function<bool()> &cancelled,
                                        std::optional<size_t> complete) {
    auto found = bestMixed(typed, data, cancelled, complete);
    constexpr int kMargin = -7000;
    if (!found || (cancelled && cancelled()) || (found->slip && *found->slip < found->cost + kMargin)) {
        return std::nullopt;
    }
    return found;
}

} // namespace aster
