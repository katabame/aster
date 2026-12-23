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
#include <numeric>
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
constexpr int kAtOnce = 2500;         // a word with a syllable whose keys went down at once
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

// Where a word of the lattice may begin and end. What makes kana is read from the
// romaji, and the words that stay as they are typed from the keys as they were
// pressed: the same, but within a chord.
struct Place {
    size_t line = 0;    // the romaji that it goes on with,
    size_t offset = 0;  // from there on
    size_t pressed = 0; // among the pressed keys. kNone: between the letters of
                        // the romaji of a chord, where no such word begins
};

constexpr size_t kNone = static_cast<size_t>(-1);

// The places among the keys, each before those that come after it.
class Places {
public:
    Places(const std::string &romaji, const PressedKeys &pressed) : pressed_(pressed) {
        lines_.push_back({romaji, romaji.size() + 1, 0, {}});
        lines_[0].places.assign(romaji.size() + 1, kNone);
        auto chord = pressed.chords().begin();
        const auto last = pressed.chords().end();
        for (size_t p = 0; p <= pressed.keys().size(); ++p) {
            while (chord != last && chord->end <= p) {
                ++chord;
            }
            size_t line = 0, offset = 0, end = 0;
            if (chord == last || p < chord->begin) {
                offset = *pressed.romajiAt(p);
                end = offset + 1;
            } else if (p == chord->begin) {
                offset = chord->romajiBegin;
                end = chord->romajiEnd;
            } else { // a word may end here: the rest of the chord is read by itself
                line = lines_.size();
                std::string rest = pressed.romaji(p, chord->end);
                end = rest.size();
                lines_.push_back({rest + romaji.substr(chord->romajiEnd), end, chord->romajiEnd,
                                  std::vector<size_t>(end, kNone)});
            }
            byKey_.push_back(places_.size());
            for (size_t at = offset; at < end; ++at) {
                lines_[line].places[at] = places_.size();
                places_.push_back({line, at, at == offset ? p : kNone});
            }
        }
        // Those of the romaji where the same keys were pressed up to there.
        same_.resize(places_.size());
        for (const auto &c : pressed.chords()) {
            for (size_t from = c.begin; from < c.end; ++from) {
                const Place place = places_[byKey_[from]];
                const std::string &keys = lines_[place.line].keys;
                for (size_t p = from + 1; p < c.end; ++p) {
                    const size_t at = place.offset + (p - from);
                    if (keys[at - 1] != pressed.keys()[p - 1] || at >= endOfChord(place, c)) {
                        break;
                    }
                    same_[byKey_[p]].push_back(lines_[place.line].places[at]);
                }
            }
        }
    }

    size_t size() const { return places_.size(); }
    const Place &operator[](size_t i) const { return places_[i]; }
    const std::string &romajiOf(const Place &place) const { return lines_[place.line].keys; }
    // The place of an offset in the same romaji.
    size_t at(const Place &place, size_t offset) const {
        const Line &line = lines_[place.line];
        return offset < line.own ? line.places[offset]
                                 : lines_[0].places[offset - line.own + line.joins];
    }
    // How many of the keys of its romaji there are up to the first `count` of all.
    size_t limit(const Place &place, size_t count) const {
        const Line &line = lines_[place.line];
        return place.line == 0 ? count : count < line.joins ? 0 : count - line.joins + line.own;
    }
    size_t ofRomaji(size_t offset) const { return lines_[0].places[offset]; }
    size_t ofPressed(size_t key) const { return byKey_[key]; }
    // Places that are the same for a word that follows them.
    const std::vector<size_t> &same(size_t place) const { return same_[place]; }

private:
    struct Line {
        std::string keys;
        size_t own;   // so many of them are its own; the rest is that of the
        size_t joins; // whole from there on
        std::vector<size_t> places;
    };
    size_t endOfChord(const Place &place, const PressedKeys::Chord &chord) const {
        return place.line == 0 ? chord.romajiEnd : lines_[place.line].own;
    }

    const PressedKeys &pressed_;
    std::vector<Line> lines_;
    std::vector<Place> places_;
    std::vector<size_t> byKey_; // the place of each of the pressed keys
    std::vector<std::vector<size_t>> same_;
};

// A word of the lattice, from one place to another.
struct Node {
    enum class Kind { Kana, Symbol, Letter, English, Token };
    std::u32string text;
    size_t end = 0;
    int lid = 0;
    int rid = 0;
    int cost = 0;
    Kind kind = Kind::Kana;
    bool cut = false; // ends in a ん that is one only if no kana follows
    bool open = false; // a token that might as well go on
    int total = kInfinity;
    size_t before = kNone;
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

std::optional<MixedReading> bestMixed(const TypedKeys &keys, const MixedData &data,
                                      const std::function<bool()> &cancelled) {
    const std::string &typed = keys.keys; // in romaji
    const PressedKeys asPressed(typed, keys.chords);
    const std::string &pressed = asPressed.keys();
    const bool english = data.english && data.words && !data.words->empty();
    const bool tokens = data.tokens && mayHaveToken(pressed);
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
    const bool typing = keys.complete.has_value();
    const size_t whole = std::min(keys.complete.value_or(n), n);
    const Places places(typed, asPressed);
    const std::vector<bool> ofNumber =
        data.tokens ? numberSymbolsIn(pressed) : std::vector<bool>(pressed.size(), false);
    auto inNumber = [&](size_t key) {
        return isDigit(static_cast<unsigned char>(pressed[key])) || ofNumber[key];
    };
    std::optional<TokenFinder> finder;
    if (tokens) {
        finder.emplace(pressed, [&data](const std::string &word) { return rankOf(word, data); },
                       typing, &asPressed);
    }
    // What a word that stays as it is typed costs more for the chords in it (up to
    // each key), and which keys end in one of n alone: it may be a letter, not ん.
    std::vector<int> atOnce(pressed.size() + 1, 0);
    std::vector<bool> loneN(pressed.size() + 1, false);
    for (const auto &chord : chordsIn(typed, keys.chords)) {
        const size_t begin = *asPressed.pressedAt(chord.begin);
        const size_t count = chord.pressed.size();
        loneN[begin + count] = chord.pressed == "n";
        if (isAtOnce(chord) && isNatural(readingOf(chord.romaji))) {
            for (size_t i = begin; i < begin + count; ++i) {
                atOnce[i + 1] = kAtOnce / static_cast<int>(count);
            }
        }
    }
    std::partial_sum(atOnce.begin(), atOnce.end(), atOnce.begin());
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
    std::vector<std::vector<size_t>> ending(places.size());
    std::vector<Node> here;
    std::vector<size_t> alsoBefore; // words that stay as they are typed
    for (size_t at = 0; at < places.size(); ++at) {
        const Place &place = places[at];
        const std::string &romaji = places.romajiOf(place);
        const size_t limit = places.limit(place, whole);
        alsoBefore.clear();
        for (const size_t same : places.same(at)) {
            alsoBefore.insert(alsoBefore.end(), ending[same].begin(), ending[same].end());
        }
        if (place.offset >= limit || (at > 0 && ending[at].empty() && alsoBefore.empty())) {
            continue;
        }
        if (cancelled && cancelled()) {
            return std::nullopt;
        }
        auto kanaAt = [&](size_t i) { // (the っ of a double consonant looks at the second)
            auto unit = unitAt(romaji, i, table);
            return unit && unit->end <= limit ? unit : std::nullopt;
        };
        here.clear();
        // The words of the dictionary that the keys make from here on.
        std::u32string kana;
        for (size_t i = place.offset; i < limit && kana.size() < kMaxReading;) {
            const auto unit = kanaAt(i);
            auto words = [&](const std::u32string &reading, size_t last, bool cut) {
                const size_t end = places.at(place, last);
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
                    here.push_back({reading, end, lid, rid, entry.cost, Node::Kind::Kana, cut, false});
                }
                if (data.user && reading.size() <= data.user->longestReading()) {
                    for (const UserWord *word : data.user->inSentence(key)) {
                        const int id = data.lattice->userPosId(word->pos);
                        const int cost = reading.size() == 1 ? 9000 : reading.size() == 2 ? 5000 : 2500;
                        here.push_back({reading, end, id, id, cost, Node::Kind::Kana, cut, false});
                    }
                }
                if (i == place.offset) { // (a kana that no word covers)
                    here.push_back({reading, end, noun, noun,
                                    kUnknownKana * static_cast<int>(reading.size()),
                                    Node::Kind::Kana, cut, false});
                }
            };
            // n is ん before a word that begins with a vowel, too.
            if (romaji[i] == 'n' && (!unit || unit->text != U"ん" || unit->end != i + 1)) {
                words(kana + U"ん", i + 1, true);
            }
            if (!unit || !isKana(unit->text.front())) {
                break;
            }
            kana += unit->text;
            words(kana, unit->end, false);
            i = unit->end;
            if (typing && i == limit && isNatural(unfinished(kana))) {
                here.push_back({kana, places.at(place, i), noun, noun,
                                kUnfinishedKana + kUnfinishedEach * static_cast<int>(kana.size()),
                                Node::Kind::Kana, false, false});
            }
        }
        const size_t key = place.pressed;
        if (key != kNone && inNumber(key)) { // (which are the same in the romaji)
            size_t end = key;
            while (end < pressed.size() && inNumber(end) &&
                   place.offset + (end - key) < limit) {
                ++end;
            }
            here.push_back({toU32(pressed.substr(key, end - key)), places.ofPressed(end), number,
                            number, kPassThrough, Node::Kind::Symbol, false, false});
        } else if (const auto unit = kanaAt(place.offset); !unit) {
            const char letter = romaji[place.offset];
            if (isLetter(letter) && letter != 'n') {
                here.push_back({toU32(std::string(1, letter)), places.at(place, place.offset + 1),
                                noun, noun, kLeftLetter, Node::Kind::Letter, false, false});
            }
        } else if (!isKana(unit->text.front())) {
            const int id = unit->text == U"。" ? period : unit->text == U"、" ? comma : symbol;
            here.push_back({unit->text, places.at(place, unit->end), id, id, kPassThrough,
                            Node::Kind::Symbol, false, false});
        }
        const char before = key != kNone && key > 0 ? pressed[key - 1] : '\0';
        if (finder && key != kNone && (key == 0 || !inNumber(key) || !inNumber(key - 1))) {
            const bool after = isLetter(before) && isLetter(pressed[key]);
            const bool within = std::string_view("/.@_:\\-").find(before) != std::string_view::npos;
            for (const Token &token : finder->at(key)) {
                here.push_back({toU32(pressed.substr(key, token.end - key)),
                                places.ofPressed(token.end), noun, noun,
                                token.cost + (after && !token.known ? kAfterLetter : 0) +
                                    (key > 0 && within ? kWithinToken : 0) +
                                    atOnce[token.end] - atOnce[key],
                                Node::Kind::Token, false, token.open});
            }
        }
        for (size_t length = 1; english && key != kNone && length <= kMaxLetters &&
                                key + length <= pressed.size() && isLetter(pressed[key + length - 1]);
             ++length) {
            const std::string word = pressed.substr(key, length);
            if (length < 2) {
                continue;
            }
            if (auto cost = costOf(word, data, typing && key + length == pressed.size())) {
                if (length <= 3 && isDigit(static_cast<unsigned char>(before)) &&
                    mayHaveEnglish(readingOf(word))) {
                    *cost -= 5000; // a unit (5km, but not 5man)
                }
                *cost += atOnce[key + length] - atOnce[key];
                for (const int id : {noun, verbal}) {
                    here.push_back({toU32(word), places.ofPressed(key + length), id, id, *cost,
                                    Node::Kind::English, false, false});
                }
            }
        }
        // The best way to each of them.
        std::unordered_map<int, std::pair<int, size_t>> best[3]; // by lid: before kana,
                                                                 // English, tokens
        const bool vowel = key != kNone && std::string_view("aiueoy").find(pressed[key]) !=
                                               std::string_view::npos;
        for (auto &node : here) {
            if (at == 0) {
                node.total = connection.cost(0, node.lid) + node.cost;
                continue;
            }
            const bool token = node.kind == Node::Kind::Token;
            const bool word = token || node.kind == Node::Kind::English;
            auto [it, added] = best[token ? 2 : word].try_emplace(node.lid, kInfinity, kNone);
            if (added) {
                auto from = [&](const std::vector<size_t> &those) {
                    for (const size_t p : those) {
                        const Node &left = nodes[p];
                        // No kana after n for ん, no English after っ.
                        if (word ? left.text.back() == U'っ' : left.cut) {
                            continue;
                        }
                        const int total = left.total + connection.cost(left.rid, node.lid) +
                                          (left.open && !isParticle(node.lid) ? kNoParticle : 0) +
                                          (token && vowel && (left.cut || (key > 0 && loneN[key]))
                                               ? kAfterCut
                                               : 0);
                        if (total < it->second.first) {
                            it->second = {total, p};
                        }
                    }
                };
                from(ending[at]);
                if (word) {
                    from(alsoBefore);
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
    size_t last = kNone;
    MixedReading found;
    found.cost = kInfinity;
    for (size_t end = n + 1; end-- > 0;) {
        const auto rest = costOfRest(std::string_view(typed).substr(end), table);
        if (!rest || (end < n && !typing)) {
            break;
        }
        for (const size_t p : ending[places.ofRomaji(end)]) {
            const int total = nodes[p].total + connection.cost(nodes[p].rid, 0) + *rest;
            if (total < found.cost) {
                found.cost = total;
                found.length = end;
                last = p;
            }
        }
    }
    bool joins = false; // the word after this one is English too
    for (size_t p = last; p != kNone; p = nodes[p].before) {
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
    TypedKeys kanaKeys = keys;
    kanaKeys.keys.resize(whole);
    kanaKeys.chords = chordsIn(kanaKeys.keys, keys.chords);
    const auto breaks = breaksIn(kanaKeys.keys);
    if (!breaks.empty() && breaks.back() - breaks.front() <= 4) {
        const size_t first = breaks.front() > 3 ? breaks.front() - 3 : 0;
        std::unordered_set<std::u32string> seen;
        const int rest = costOfRest(std::string_view(typed).substr(whole), table).value_or(0);
        forEachSlip(kanaKeys, first, std::min(whole, breaks.back() + 4),
                    [&](const std::string &slipped, TypoFix::Kind) {
                        std::u32string reading = readingOf(slipped, nullptr, data.tokens);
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

std::optional<MixedReading> findEnglish(const TypedKeys &typed, const MixedData &data,
                                        const std::function<bool()> &cancelled) {
    auto found = bestMixed(typed, data, cancelled);
    constexpr int kMargin = -7000;
    if (!found || (cancelled && cancelled()) || (found->slip && *found->slip < found->cost + kMargin)) {
        return std::nullopt;
    }
    return found;
}

std::optional<std::string> nameBeforePeriod(TypedKeys typed, const MixedData &data,
                                            const std::function<bool()> &cancelled) {
    if (!data.tokens || !data.lattice || !typed.keys.ends_with('.')) {
        return std::nullopt;
    }
    typed.complete.reset();
    // The sentence that it would be the end of.
    int sentence = kInfinity;
    const std::u32string kana = readingOf(typed.keys, nullptr, true);
    if (std::none_of(kana.begin(), kana.end(), isAsciiLetter)) {
        if (const auto paths = data.lattice->convert(kana, 1, 0, data.user); !paths.empty()) {
            sentence = paths.front().cost;
        }
    }
    if (const auto found = bestMixed(typed, data, cancelled);
        found && found->reading.ends_with(U'。')) {
        sentence = std::min(sentence, found->cost);
    }
    // The shortest name that it would be the beginning of.
    static constexpr std::string_view kMore = "c";
    typed.keys += kMore;
    const auto found = bestMixed(typed, data, cancelled);
    if (!found || !found->words.back().typed.ends_with("." + std::string(kMore))) {
        return std::nullopt;
    }
    const std::string &token = found->words.back().typed;
    const std::string name = token.substr(0, token.size() - 1 - kMore.size());
    // How much likelier than the sentence it has to be. By itself a common word is
    // rather a name than a sentence (node.js, ので。). Rare ones hardly anybody writes
    // (sore, nani), nor what is no word at all.
    constexpr size_t kKnown = 20000, kCommon = 10000;
    const size_t rank = rankOf(name, data).value_or(kKnown);
    const bool alone = token.size() == PressedKeys(typed.keys, typed.chords).keys().size();
    const int margin = alone && rank < kCommon ? -500 : rank < kKnown ? 1500 : 5000;
    return found->cost + margin < sentence ? std::optional(name) : std::nullopt;
}

} // namespace aster
