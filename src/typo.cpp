#include "typo.h"

#include "chord.h"
#include "dictionary.h"
#include "keyshift.h"
#include "lattice.h"
#include "letters.h"
#include "romaji.h"
#include "userdictionary.h"
#include "utf8.h"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <unordered_set>
#include <utility>

namespace aster {

namespace {

constexpr size_t kMinKeys = 4;
constexpr size_t kMaxKeys = 24; // that are read as a whole with every slip,
constexpr size_t kMostKeys = 400; // and that are looked at

// The letters that touch each one (the same on US and JIS keyboards).
std::string_view neighbors(char c) {
    static constexpr std::pair<char, std::string_view> kNeighbors[] = {
        {'q', "wa"}, {'w', "qeas"}, {'e', "wrsd"}, {'r', "etdf"}, {'t', "ryfg"}, {'y', "tugh"},
        {'u', "yihj"}, {'i', "uojk"}, {'o', "ipkl"}, {'p', "ol"}, {'a', "sqwz"}, {'s', "adwezx"},
        {'d', "sferxc"}, {'f', "dgrtcv"}, {'g', "fhtyvb"}, {'h', "gjyubn"}, {'j', "hkuinm"},
        {'k', "jliom"}, {'l', "kop"}, {'z', "xas"}, {'x', "zcsd"}, {'c', "xvdf"}, {'v', "cbfg"},
        {'b', "vngh"}, {'n', "bmhj"}, {'m', "njk"},
    };
    for (const auto &[key, near] : kNeighbors) {
        if (key == c) {
            return near;
        }
    }
    return {};
}

bool isLetter(char c) { return c >= 'a' && c <= 'z'; }

// A key that was left out may have been any of these.
constexpr std::string_view kMissing = "aiueonkstrhmygdbzjpwf";

// All the chords of the keys, those of one key too.
std::vector<TypedChord> allChords(const TypedKeys &typed) {
    std::vector<TypedChord> out;
    size_t next = 0;
    for (size_t i = 0; i < typed.keys.size();) {
        if (next < typed.chords.size() && typed.chords[next].begin == i) {
            out.push_back(typed.chords[next]);
            if (hasN(typed.keys, typed.chords, next++)) { // (N, N: one ん)
                out.back().romaji += 'n';
                out.back().pressed += 'n';
            }
            i += out.back().romaji.size();
        } else {
            const std::string key = typed.keys.substr(i, 1);
            out.push_back({i++, key, key});
        }
    }
    return out;
}

void forEachChordSlip(const TypedKeys &typed, size_t first, size_t last,
                      const std::function<void(const std::string &, TypoFix::Kind)> &each) {
    using K = TypoFix::Kind;
    const auto chords = allChords(typed);
    // The keys with other romaji for `count` of the chords.
    auto with = [&](size_t i, size_t count, const std::string &romaji, K kind) {
        const size_t begin = i < chords.size() ? chords[i].begin : typed.keys.size();
        const size_t end = i + count < chords.size() ? chords[i + count].begin : typed.keys.size();
        each(typed.keys.substr(0, begin) + romaji + typed.keys.substr(end), kind);
    };
    auto areLetters = [](const std::string &keys) {
        return std::all_of(keys.begin(), keys.end(), isLetter);
    };
    for (size_t i = 0; i < chords.size(); ++i) {
        const std::string &keys = chords[i].pressed;
        if (chords[i].begin + chords[i].romaji.size() <= first || chords[i].begin >= last) {
            continue;
        }
        for (const char c : kMissing) { // a chord of one key before it
            with(i, 0, chordRomaji(std::string(1, c)), K::Missing);
        }
        if (keys.size() == 1) { // (no whole syllable is typed by accident)
            with(i, 1, "", K::Extra);
        }
        if (!areLetters(keys)) {
            continue; // ー
        }
        for (size_t j = 0; j < keys.size(); ++j) {
            for (const char c : neighbors(keys[j])) {
                if (keys.find(c) == std::string::npos) {
                    std::string meant = keys;
                    meant[j] = c;
                    with(i, 1, chordRomaji(meant), K::Neighbor);
                }
            }
            if (keys.size() > 1) {
                with(i, 1, chordRomaji(std::string(keys).erase(j, 1)), K::Extra);
            }
        }
        for (const char c : kMissing) {
            if (keys.find(c) == std::string::npos) {
                with(i, 1, chordRomaji(keys + c), K::Missing);
            }
        }
        for (size_t cut = 1; cut < keys.size(); ++cut) {
            with(i, 1, chordRomaji(keys.substr(0, cut)) + chordRomaji(keys.substr(cut)), K::Joined);
        }
        // N twice is one ん (joinsN), but one of them may be of another syllable: な in こんな,
        // ね in ごねん. That is without its vowel, or this came before or after it.
        const bool twice = keys.ends_with("nn"), alone = keys == "nn";
        for (const char c : std::string_view(twice ? "aiueo" : "")) {
            const std::string syllable = std::string("n") + c;
            with(i, 1, chords[i].romaji + syllable, K::Missing);
            if (alone) {
                with(i, 1, syllable + "nn", K::Missing);
            }
        }
        if (i + 1 < chords.size() && areLetters(chords[i + 1].pressed)) {
            const std::string &next = chords[i + 1].pressed;
            with(i, 2, chords[i + 1].romaji + chords[i].romaji, K::Swap);
            if (next.find_first_of(keys) == std::string::npos) {
                with(i, 2, chordRomaji(keys + next), K::Split);
                if (twice) {
                    with(i, 2, chords[i].romaji + chordRomaji("n" + next), K::Split);
                } else if (next == "nn") {
                    with(i, 2, chordRomaji(keys + "n") + "nn", K::Split);
                }
            }
        }
    }
    if (last >= typed.keys.size()) {
        for (const char c : kMissing) {
            with(chords.size(), 0, chordRomaji(std::string(1, c)), K::Missing);
        }
    }
}

} // namespace

void forEachSlip(const TypedKeys &typed, size_t first, size_t last,
                 const std::function<void(const std::string &keys, TypoFix::Kind kind)> &each) {
    if (typed.chorded) {
        forEachChordSlip(typed, first, last, each);
        return;
    }
    const std::string &keys = typed.keys;
    last = std::min(last, keys.size());
    for (size_t i = first; i < last && i + 1 < keys.size(); ++i) {
        std::string fixed = keys;
        std::swap(fixed[i], fixed[i + 1]);
        each(fixed, TypoFix::Kind::Swap);
    }
    for (size_t i = first; i < last; ++i) {
        for (const char c : neighbors(keys[i])) {
            std::string fixed = keys;
            fixed[i] = c;
            each(fixed, TypoFix::Kind::Neighbor);
        }
    }
    for (size_t i = first; i < last; ++i) {
        std::string fixed = keys;
        fixed.erase(i, 1);
        each(fixed, TypoFix::Kind::Extra);
    }
    for (size_t i = first; i <= last; ++i) {
        for (const char c : kMissing) {
            std::string fixed = keys;
            fixed.insert(i, 1, c);
            each(fixed, TypoFix::Kind::Missing);
        }
    }
}

std::vector<TypoFix> typoFixes(const TypedKeys &typed) {
    std::vector<TypoFix> out;
    const std::string &own = typed.keys;
    if (own.size() < kMinKeys || own.size() > kMaxKeys ||
        !std::all_of(own.begin(), own.end(), [&](char c) {
            return isLetter(c) || c == '-' || (typed.table && typed.table->accepts(c));
        })) {
        return out;
    }
    std::unordered_set<std::u32string> seen{readingOf(own, typed.table)};
    forEachSlip(typed, 0, own.size(), [&](const std::string &keys, TypoFix::Kind kind) {
        std::u32string reading = readingOf(keys, typed.table);
        if (isCleanReading(reading) && seen.insert(reading).second) {
            out.push_back({std::move(reading), kind});
        }
    });
    return out;
}

namespace {

// Keys as the composer types them (but for the symbols of numbers), a few of them at a time.
class Reader {
public:
    explicit Reader(const RomajiTable &table) : table_(table) {}
    void type(std::string_view keys) {
        for (const char c : keys) {
            if (!table_.accepts(c) && !table_.continues(pending_, c)) {
                end();
                kana_ += static_cast<char32_t>(static_cast<unsigned char>(c));
            } else {
                kana_ += table_.feed(pending_, c);
            }
        }
    }
    void end() { kana_ += table_.flush(pending_); }
    bool between() const { return pending_.empty(); } // nothing waits for the next key
    const std::u32string &kana() const { return kana_; }

private:
    const RomajiTable &table_;
    std::string pending_;
    std::u32string kana_;
};

bool mayBeTyped(char c) {
    return isLetter(c) || (c >= '0' && c <= '9') ||
           std::string_view("-,.!?[]/~").find(c) != std::string_view::npos;
}

bool isLeftOver(char32_t c) { return isAsciiLetter(c); }

// What a slip may have been meant to be: no arrow (zj).
bool isOfText(char32_t c) {
    return (c >= U'ぁ' && c <= U'ゖ') ||
           std::u32string_view(U"ー、。，．！？「」・〜0123456789").find(c) != std::u32string_view::npos;
}

} // namespace

std::vector<TypoCorrection> likelyFixes(const TypedKeys &typed, const LatticeConverter &lattice,
                                        const UserDictionary *user, size_t most, int least,
                                        const std::function<bool()> &cancelled) {
    std::vector<TypoCorrection> out;
    const std::string &own = typed.keys;
    if (own.size() < kMinKeys || own.size() > kMostKeys ||
        !std::all_of(own.begin(), own.end(), [&](char c) {
            return mayBeTyped(c) || (typed.table && typed.table->accepts(c)); // (; is っ in AZIK)
        })) {
        return out;
    }
    // Where what follows is read by itself.
    struct Cut {
        size_t key = 0, kana = 0;
    };
    const RomajiTable &table = typed.table ? *typed.table : RomajiTable::standard();
    std::vector<Cut> cuts = {{}};
    Reader all(table);
    for (size_t i = 0; i < own.size(); ++i) {
        all.type(std::string_view(own).substr(i, 1));
        if (all.between()) {
            cuts.push_back({i + 1, all.kana().size()});
        }
    }
    const size_t begun = cuts.size(); // (what comes after the last key may belong to it)
    all.end();
    const std::u32string &kana = all.kana();
    if (cuts.back().key != own.size()) {
        cuts.push_back({own.size(), kana.size()});
    }
    const auto paths = lattice.convert(kana, 1, 0, user);
    if (paths.empty() || kana != readingOf(own, typed.table)) {
        return out;
    }
    const auto &words = paths.front().words;
    const Connection &connection = lattice.connection();
    const auto ridBefore = [&](size_t word) { return word == 0 ? 0 : words[word - 1].rid; };
    const auto lidAt = [&](size_t word) { return word < words.size() ? words[word].lid : 0; };
    std::vector<int> upTo = {0}; // the cost of the words before each one
    for (size_t i = 0; i < words.size(); ++i) {
        upTo.push_back(upTo.back() + connection.cost(ridBefore(i), words[i].lid) + words[i].cost);
    }
    const size_t left = static_cast<size_t>(std::count_if(kana.begin(), kana.end(), isLeftOver));

    struct Change {
        size_t begin = 0, end = 0; // of the kana,
        std::u32string instead;
        TypoFix::Kind kind = TypoFix::Kind::Swap;
        int gain = 0;
    };
    std::vector<Change> best;
    std::unordered_set<std::u32string> seen;
    LatticeConverter::Between between(lattice, user);
    size_t looked = 0;
    forEachSlip(typed, 0, own.size(), [&](const std::string &keys, TypoFix::Kind kind) {
        if (++looked % 64 == 0 && cancelled && cancelled()) {
            best.clear();
            looked = 0;
            return;
        }
        // What is read in another way, up to where both go on alike.
        const size_t shorter = std::min(keys.size(), own.size());
        size_t same = 0, rest = 0;
        while (same < shorter && keys[same] == own[same]) {
            ++same;
        }
        while (rest < shorter - same && keys[keys.size() - 1 - rest] == own[own.size() - 1 - rest]) {
            ++rest;
        }
        const auto from = std::prev(
            std::upper_bound(cuts.begin(), cuts.begin() + static_cast<std::ptrdiff_t>(begun), same,
                             [](size_t key, const Cut &cut) { return key < cut.key; }));
        auto to = std::lower_bound(cuts.begin(), cuts.end(), own.size() - rest,
                                   [](const Cut &cut, size_t key) { return cut.key < key; });
        if (to->key < from->key) {
            to = from;
        }
        Reader reader(table);
        size_t at = from->key;
        const auto readTo = [&](size_t key) {
            const size_t end = keys.size() - (own.size() - key);
            reader.type(std::string_view(keys).substr(at, end - at));
            at = end;
        };
        readTo(to->key);
        while (!reader.between() && std::next(to) != cuts.end()) {
            readTo((++to)->key);
        }
        reader.end();
        Change change{from->kana, to->kana, reader.kana(), kind, 0};
        // (Without what is alike.)
        while (change.begin < change.end && !change.instead.empty() &&
               change.instead.front() == kana[change.begin]) {
            change.instead.erase(0, 1);
            ++change.begin;
        }
        while (change.begin < change.end && !change.instead.empty() &&
               change.instead.back() == kana[change.end - 1]) {
            change.instead.pop_back();
            --change.end;
        }
        const std::u32string_view whole = kana;
        const auto removed = whole.substr(change.begin, change.end - change.begin);
        if ((removed.empty() && change.instead.empty()) ||
            !std::all_of(change.instead.begin(), change.instead.end(), isOfText) ||
            static_cast<size_t>(std::count_if(removed.begin(), removed.end(), isLeftOver)) != left) {
            return; // (a slip alone does not leave letters elsewhere)
        }
        constexpr size_t kUnsettled = 2;
        if (typed.complete && change.end + kUnsettled > kana.size()) {
            return;
        }
        std::u32string place = {static_cast<char32_t>(change.begin + 1),
                                static_cast<char32_t>(change.end + 1)};
        if (!seen.insert(place + change.instead).second) {
            return;
        }
        // The words around it, as they are and with it: what is further away stays as it is.
        constexpr size_t kAround = 5;
        size_t first = 0, last = words.size() - 1;
        while (first + 1 < words.size() && words[first + 1].begin + kAround <= change.begin) {
            ++first;
        }
        while (last > first && words[last - 1].end >= change.end + kAround) {
            --last;
        }
        std::u32string reading(whole.substr(words[first].begin, change.begin - words[first].begin));
        reading += change.instead;
        reading += whole.substr(change.end, words[last].end - change.end);
        if (reading.empty()) {
            return;
        }
        const int now = upTo[last + 1] - upTo[first] +
                        connection.cost(words[last].rid, lidAt(last + 1));
        change.gain = now - between.cost(reading, change.begin - words[first].begin,
                                         ridBefore(first), lidAt(last + 1));
        if (change.gain < least) {
            return;
        }
        const auto place2 = std::upper_bound(
            best.begin(), best.end(), change,
            [](const Change &a, const Change &b) { return a.gain > b.gain; });
        best.insert(place2, std::move(change));
        best.resize(std::min(best.size(), most));
    });
    for (Change &change : best) {
        std::u32string reading = kana;
        reading.replace(change.begin, change.end - change.begin, change.instead);
        const auto meant = lattice.convert(reading, 1, 0, user);
        if (!meant.empty()) {
            out.push_back({std::move(reading), change.kind, meant.front().cost, paths.front().cost});
        }
    }
    std::stable_sort(out.begin(), out.end(),
                     [](const auto &a, const auto &b) { return a.cost < b.cost; });
    return out;
}

std::optional<TypoCorrection> bestTypoFix(const TypedKeys &typed, const LatticeConverter &lattice,
                                          const UserDictionary *user,
                                          const std::function<bool()> &cancelled) {
    const auto fixes = typoFixes(typed);
    if (fixes.empty()) {
        return std::nullopt;
    }
    const auto cost = [&](std::u32string_view reading) -> std::optional<int> {
        const auto paths = lattice.convert(reading, 1, 0, user);
        return paths.empty() ? std::nullopt : std::optional<int>(paths.front().cost);
    };
    const auto own = cost(readingOf(typed.keys, typed.table));
    if (!own) {
        return std::nullopt;
    }
    std::optional<TypoCorrection> best;
    for (const auto &fix : fixes) {
        if (cancelled && cancelled()) {
            return std::nullopt;
        }
        if (const auto c = cost(fix.reading); c && (!best || *c < best->cost)) {
            best = TypoCorrection{fix.reading, fix.kind, *c, *own};
        }
    }
    return best;
}

std::optional<std::u32string> correctTypo(const TypedKeys &typed, const Dictionary &dictionary,
                                          const LatticeConverter &lattice,
                                          const UserDictionary *user,
                                          const std::function<bool()> &cancelled,
                                          const TypedScores &scores) {
    const std::u32string kana = readingOf(typed.keys, typed.table);
    const std::string own = toU8(kana);
    if (!dictionary.lookup(own, 1).empty() || (user && !user->lookup(own).empty())) {
        return std::nullopt; // a word
    }
    if (scores) {
        // (すごいw is meant so.)
        const auto end = std::find_if(kana.rbegin(), kana.rend(), [](char32_t c) { return c != U'w'; });
        const bool left = std::any_of(end, kana.rend(), isLeftOver);
        if (!left && end != kana.rbegin()) {
            return std::nullopt;
        }
        // Measured with slips at random in 950 sentences: those of more than 24 keys are put right
        // in 88% of them, the others in 68%. Of 2,140 that were typed right 0.3% are touched.
        constexpr size_t kMost = 6;
        constexpr int kCheaper = 2000, kLettersCost = 8000; // (what is left of the keys costs nearly nothing)
        constexpr float kNats = 3.0f, kNeeded = 12.0f, kNeededOfLetters = 10.0f;
        const auto fixes = likelyFixes(typed, lattice, user, kMost,
                                       left ? kCheaper - kLettersCost : kCheaper, cancelled);
        std::vector<std::string> readings = {own};
        for (const auto &fix : fixes) {
            readings.push_back(toU8(fix.reading));
        }
        const auto likely = fixes.empty() || (cancelled && cancelled()) ? std::vector<float>()
                                                                        : scores(readings, !typed.complete);
        const TypoCorrection *best = nullptr;
        float most = left ? kNeededOfLetters : kNeeded;
        for (size_t i = 0; likely.size() == readings.size() && i < fixes.size(); ++i) {
            const float nats = likely[i + 1] - likely[0];
            const float sure = nats + static_cast<float>(fixes[i].typedCost - fixes[i].cost) / 1000.0f;
            if (std::isfinite(nats) && nats >= kNats && sure >= most) {
                best = &fixes[i];
                most = sure;
            }
        }
        return best ? std::optional(best->reading) : std::nullopt;
    }
    const auto best = typed.keys.size() <= kMaxKeys
                          ? bestTypoFix(typed, lattice, user, cancelled)
                          : [&] {
                                const auto fixes = likelyFixes(typed, lattice, user, 1, 0, cancelled);
                                return fixes.empty() ? std::nullopt : std::optional(fixes.front());
                            }();
    // Mozc's costs are about 500 a nat. Of 3,300 phrases typed right, 0.1%
    // would be "corrected" at this margin, and about half of the slips are
    // (aster-cli -T shows the costs).
    constexpr int kMargin = 6000;
    if (!best || best->typedCost - best->cost < kMargin) {
        return std::nullopt;
    }
    return best->reading;
}

} // namespace aster
