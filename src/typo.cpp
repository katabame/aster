#include "typo.h"

#include "chord.h"
#include "dictionary.h"
#include "keyshift.h"
#include "lattice.h"
#include "userdictionary.h"
#include "utf8.h"

#include <algorithm>
#include <unordered_set>
#include <utility>

namespace aster {

namespace {

constexpr size_t kMinKeys = 4;
constexpr size_t kMaxKeys = 24;

// The letters next to each one (the same on US and JIS keyboards).
std::string_view neighbors(char c) {
    static constexpr std::pair<char, std::string_view> kNeighbors[] = {
        {'q', "wa"},    {'w', "qes"},   {'e', "wrd"},   {'r', "etf"},   {'t', "ryg"},
        {'y', "tuh"},   {'u', "yij"},   {'i', "uok"},   {'o', "ipl"},   {'p', "o"},
        {'a', "sqz"},   {'s', "adwz"},  {'d', "sfex"},  {'f', "dgrc"},  {'g', "fhtv"},
        {'h', "gjyb"},  {'j', "hkun"},  {'k', "jlim"},  {'l', "ko"},    {'z', "xas"},
        {'x', "zcsd"},  {'c', "xvdf"},  {'v', "cbfg"},  {'b', "vngh"},  {'n', "bmhj"},
        {'m', "nkj"},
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
        !std::all_of(own.begin(), own.end(), [](char c) { return isLetter(c) || c == '-'; })) {
        return out;
    }
    std::unordered_set<std::u32string> seen{readingOf(own)};
    forEachSlip(typed, 0, own.size(), [&](const std::string &keys, TypoFix::Kind kind) {
        std::u32string reading = readingOf(keys);
        if (isCleanReading(reading) && seen.insert(reading).second) {
            out.push_back({std::move(reading), kind});
        }
    });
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
    const auto own = cost(readingOf(typed.keys));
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
                                          const std::function<bool()> &cancelled) {
    const std::string own = toU8(readingOf(typed.keys));
    if (!dictionary.lookup(own, 1).empty() || (user && !user->lookup(own).empty())) {
        return std::nullopt; // a word
    }
    const auto best = bestTypoFix(typed, lattice, user, cancelled);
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
