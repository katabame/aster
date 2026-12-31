#include "kanjiparts.h"

#include "kana.h"
#include "utf8.h"

#include <algorithm>
#include <charconv>
#include <cstdlib>
#include <iterator>
#include <map>

namespace aster {

namespace {

constexpr size_t kMaxReading = 24;
constexpr size_t kMaxName = 8; // characters of けいさんかんむり
constexpr size_t kMaxParts = 4;

int toInt(std::string_view text) {
    int value = 0;
    std::from_chars(text.data(), text.data() + text.size(), value);
    return value;
}

// What a name in the reading may stand for.
struct Part {
    std::u32string parts; // sorted
    char32_t kanji = 0;   // 0: a radical
    int strokes = 0;
};

struct Name {
    size_t length = 0;
    bool radical = false;
    std::vector<Part> meanings;
};

} // namespace

bool KanjiParts::load(const std::string &path) {
    kanji_.clear();
    if (!dictionary_.load(path)) {
        return false;
    }
    dictionary_.forEach([this](std::string_view key, std::string_view parts, std::string_view rest) {
        const size_t strokes = rest.find('\t');
        const size_t readings = strokes == std::string_view::npos ? strokes
                                                                   : rest.find('\t', strokes + 1);
        const std::u32string kanji = toU32(std::string(key));
        if (readings == std::string_view::npos || kanji.size() != 1) {
            return; // a name
        }
        Kanji entry;
        entry.kanji = kanji[0];
        entry.parts = toU32(std::string(parts));
        std::sort(entry.parts.begin(), entry.parts.end());
        entry.frequency = toInt(rest);
        entry.strokes = toInt(rest.substr(strokes + 1));
        entry.readings = std::string(rest.substr(readings + 1));
        kanji_.push_back(std::move(entry));
    });
    std::sort(kanji_.begin(), kanji_.end(),
              [](const Kanji &a, const Kanji &b) { return a.kanji < b.kanji; });
    return true;
}

const KanjiParts::Kanji *KanjiParts::find(char32_t kanji) const {
    const auto it = std::lower_bound(kanji_.begin(), kanji_.end(), kanji,
                                     [](const Kanji &a, char32_t b) { return a.kanji < b; });
    return it != kanji_.end() && it->kanji == kanji ? &*it : nullptr;
}

std::string KanjiParts::readingsOf(const std::string &kanji) const {
    const std::u32string text = toU32(kanji);
    const Kanji *found = text.size() == 1 ? find(text[0]) : nullptr;
    return found ? found->readings : std::string();
}

std::vector<KanjiParts::Found> KanjiParts::lookup(std::u32string_view typed, size_t limit) const {
    if (kanji_.empty() || typed.size() < 4 || typed.size() > kMaxReading) {
        return {};
    }
    std::u32string reading = katakanaToHiragana(typed);
    // 11かく at the end.
    std::optional<int> wanted;
    if (reading.size() > 3 && reading.ends_with(U"かく")) {
        size_t begin = reading.size() - 2;
        auto digit = [](char32_t c) {
            return c >= U'0' && c <= U'9'     ? static_cast<int>(c - U'0')
                   : c >= U'０' && c <= U'９' ? static_cast<int>(c - U'０')
                                              : -1;
        };
        int value = 0, scale = 1;
        while (begin > 0 && digit(reading[begin - 1]) >= 0 && scale <= 10) {
            value += scale * digit(reading[--begin]);
            scale *= 10;
        }
        if (scale > 1) {
            wanted = value;
            reading.resize(begin);
        }
    }
    // The names that start at each place.
    std::vector<std::vector<Name>> names(reading.size());
    bool radical = false;
    for (size_t at = 0; at < reading.size(); ++at) {
        for (size_t n = 1; n <= std::min(kMaxName, reading.size() - at); ++n) {
            Name name;
            name.length = n;
            for (const auto &entry : dictionary_.lookup(toU8(reading.substr(at, n)), 60)) {
                const std::u32string word = toU32(entry.word);
                if (word.size() != 1) {
                    continue;
                }
                Part part;
                part.strokes = toInt(entry.extra);
                if (entry.cost == 0) {
                    part.parts = word;
                    name.radical = true;
                } else if (const Kanji *kanji = find(word[0])) {
                    part.parts = kanji->parts;
                    part.kanji = word[0];
                } else {
                    continue;
                }
                name.meanings.push_back(std::move(part));
            }
            // (Not あ at the start, as in あまだれ.)
            if (!name.meanings.empty() && (name.radical || n > 1 || at > 0)) {
                radical = radical || name.radical;
                names[at].push_back(std::move(name));
            }
        }
    }
    if (!radical) {
        return {};
    }
    // Every way to take the reading apart into names, the kanji that have them.
    struct Match {
        const Kanji *kanji;
        int rest; // what the parts do not say: elements, and strokes off
    };
    std::map<char32_t, Match> matches;
    std::vector<const Name *> chosen;
    auto has = [](const Kanji &kanji, const Part &part) {
        return kanji.kanji != part.kanji &&
               std::includes(kanji.parts.begin(), kanji.parts.end(), part.parts.begin(),
                             part.parts.end());
    };
    auto match = [&] {
        for (const auto &kanji : kanji_) {
            if (wanted && kanji.strokes != *wanted) {
                continue;
            }
            // The strokes of the parts and what is in them, for each choice
            // of their meanings.
            std::vector<std::pair<int, std::u32string>> sums = {{0, U""}};
            for (const Name *name : chosen) {
                std::vector<std::pair<int, std::u32string>> next;
                for (const auto &part : name->meanings) {
                    if (has(kanji, part)) {
                        for (const auto &[sum, said] : sums) {
                            std::u32string all;
                            std::set_union(said.begin(), said.end(), part.parts.begin(),
                                           part.parts.end(), std::back_inserter(all));
                            next.emplace_back(sum + part.strokes, std::move(all));
                        }
                    }
                }
                std::sort(next.begin(), next.end());
                next.erase(std::unique(next.begin(), next.end()), next.end());
                sums = std::move(next);
                if (sums.empty()) {
                    break;
                }
            }
            for (const auto &[sum, said] : sums) {
                const int rest = static_cast<int>(kanji.parts.size() - said.size()) +
                                 2 * std::abs(kanji.strokes - sum);
                const auto [it, added] = matches.emplace(kanji.kanji, Match{&kanji, rest});
                if (!added) {
                    it->second.rest = std::min(it->second.rest, rest);
                }
            }
        }
    };
    auto split = [&](auto &self, size_t at, bool named) -> void {
        if (at == reading.size()) {
            if (named && chosen.size() > 1) {
                match();
            }
            return;
        }
        if (chosen.size() >= kMaxParts) {
            return;
        }
        for (const auto &name : names[at]) {
            chosen.push_back(&name);
            self(self, at + name.length, named || name.radical);
            chosen.pop_back();
        }
    };
    split(split, 0, false);
    std::vector<Match> found;
    for (const auto &[kanji, item] : matches) {
        found.push_back(item);
    }
    std::sort(found.begin(), found.end(), [](const Match &a, const Match &b) {
        // (A stroke less is how a part may be written in the kanji.)
        const int x = std::max(a.rest, 2), y = std::max(b.rest, 2);
        return x != y ? x < y
               : a.kanji->frequency != b.kanji->frequency
                   ? a.kanji->frequency < b.kanji->frequency
                   : a.kanji->kanji < b.kanji->kanji;
    });
    std::vector<Found> out;
    for (const auto &item : found) {
        if (out.size() >= limit || item.rest > std::max(found.front().rest, 2) + 6) {
            break;
        }
        out.push_back({toU8(std::u32string(1, item.kanji->kanji)), item.kanji->readings});
    }
    return out;
}

} // namespace aster
