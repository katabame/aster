#include "names.h"

#include "dictionary.h"
#include "kana.h"
#include "lattice.h"
#include "utf8.h"

#include <algorithm>

namespace aster {

namespace {

// Kana of a name: with fewer, too many are read alike.
constexpr size_t kLeastKana = 3, kMostKana = 24;
constexpr size_t kMaxNames = 40;    // with one reading
constexpr size_t kMaxEntries = 256; // of the dictionary, with one reading

bool isKana(char32_t c) { return (c >= U'ぁ' && c <= U'ゖ') || c == U'ー'; }

} // namespace

std::vector<NamePlace> findNames(std::u32string_view reading, const NameData &data, int cost,
                                 float least) {
    const int id = data.connection ? data.connection->posId("名詞,固有名詞,一般,*,*,*,*") : -1;
    if (!data.names || !data.dictionary || !data.lattice || id < 0) {
        return {};
    }
    std::vector<NamePlace> places;
    const std::u32string kana = katakanaToHiragana(reading);
    for (size_t begin = 0; begin < kana.size(); ++begin) {
        for (size_t end = begin; end < kana.size() && isKana(kana[end]) && end - begin < kMostKana;) {
            if (++end - begin < kLeastKana) {
                continue;
            }
            const std::string of = toU8(kana.substr(begin, end - begin));
            NamePlace place{begin, end, {}, 0.0f};
            for (auto &entry : data.names->lookup(of, kMaxNames)) {
                place.names.push_back(std::move(entry.word));
            }
            if (place.names.empty()) {
                continue;
            }
            for (const auto &known : data.dictionary->lookup(of, kMaxEntries)) {
                std::erase(place.names, known.word); // (which is a word of the lattice)
            }
            if (!place.names.empty()) {
                places.push_back(std::move(place));
            }
        }
    }
    if (places.empty()) {
        return places;
    }
    std::vector<LatticeWord> words;
    for (const auto &place : places) {
        words.push_back({{}, place.begin, place.end, id, id, cost, false});
    }
    const auto behind = data.lattice->behindWith(kana, words, data.user);
    for (size_t i = 0; i < places.size(); ++i) {
        places[i].lead = static_cast<float>(-behind[i]) / 500.0f;
    }
    std::erase_if(places, [&](const NamePlace &place) {
        return place.lead < least && place.end - place.begin < kana.size();
    });
    std::stable_sort(places.begin(), places.end(),
                     [](const NamePlace &a, const NamePlace &b) { return a.lead > b.lead; });
    return places;
}

} // namespace aster
