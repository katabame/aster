#include "typo.h"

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

} // namespace

void forEachSlip(std::string_view typed, size_t first, size_t last,
                 const std::function<void(const std::string &keys, TypoFix::Kind kind)> &each) {
    const std::string keys(typed);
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
        for (const char c : std::string_view("aiueonkstrhmygdbzjpwf")) {
            std::string fixed = keys;
            fixed.insert(i, 1, c);
            each(fixed, TypoFix::Kind::Missing);
        }
    }
}

std::vector<TypoFix> typoFixes(std::string_view typed) {
    std::vector<TypoFix> out;
    if (typed.size() < kMinKeys || typed.size() > kMaxKeys ||
        !std::all_of(typed.begin(), typed.end(), [](char c) { return isLetter(c) || c == '-'; })) {
        return out;
    }
    std::unordered_set<std::u32string> seen{readingOf(typed)};
    forEachSlip(typed, 0, typed.size(), [&](const std::string &keys, TypoFix::Kind kind) {
        std::u32string reading = readingOf(keys);
        if (isCleanReading(reading) && seen.insert(reading).second) {
            out.push_back({std::move(reading), kind});
        }
    });
    return out;
}

std::optional<TypoCorrection> bestTypoFix(std::string_view typed, const LatticeConverter &lattice,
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
    const auto own = cost(readingOf(typed));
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

std::optional<std::u32string> correctTypo(std::string_view typed, const Dictionary &dictionary,
                                          const LatticeConverter &lattice,
                                          const UserDictionary *user,
                                          const std::function<bool()> &cancelled) {
    const std::string own = toU8(readingOf(typed));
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
