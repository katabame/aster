#include "towns.h"

#include "lattice.h"
#include "segments.h"
#include "utf8.h"

#include <algorithm>
#include <utility>

namespace aster {

namespace {

constexpr size_t kLongestCity = 12;  // characters
constexpr size_t kLongestTown = 24;  // kana
constexpr size_t kSureLength = 4;    // of a town that is not there by chance

bool endsCity(char32_t c) { return c == U'市' || c == U'区' || c == U'町' || c == U'村'; }

bool isDigit(char32_t c) { return (c >= U'0' && c <= U'9') || (c >= U'０' && c <= U'９'); }

// How many characters at the end of the text are a prefecture.
size_t prefectureBefore(std::u32string_view text) {
    static constexpr std::u32string_view kPrefectures[] = {
        U"北海道", U"青森県", U"岩手県", U"宮城県", U"秋田県", U"山形県", U"福島県", U"茨城県",
        U"栃木県", U"群馬県", U"埼玉県", U"千葉県", U"東京都", U"神奈川県", U"新潟県", U"富山県",
        U"石川県", U"福井県", U"山梨県", U"長野県", U"岐阜県", U"静岡県", U"愛知県", U"三重県",
        U"滋賀県", U"京都府", U"大阪府", U"兵庫県", U"奈良県", U"和歌山県", U"鳥取県", U"島根県",
        U"岡山県", U"広島県", U"山口県", U"徳島県", U"香川県", U"愛媛県", U"高知県", U"福岡県",
        U"佐賀県", U"長崎県", U"熊本県", U"大分県", U"宮崎県", U"鹿児島県", U"沖縄県"};
    for (const auto prefecture : kPrefectures) {
        if (text.ends_with(prefecture)) {
            return prefecture.size();
        }
    }
    return 0;
}

// What stands behind the name of a town, and in none.
bool endsTown(std::u32string_view rest) {
    return rest.empty() || isDigit(rest.front()) || rest.front() < 0x80 ||
           std::u32string_view(U"、。　（「」）・ー").find(rest.front()) != std::u32string_view::npos ||
           rest.starts_with(U"ちょうめ") || rest.starts_with(U"ばんち") || rest.starts_with(U"いっちょうめ") ||
           rest.starts_with(U"にちょうめ") || rest.starts_with(U"さんちょうめ");
}

} // namespace

bool Towns::isCity(std::string_view text) const {
    const auto found = dictionary_.lookup(text, 1);
    return !found.empty() && found.front().word == text;
}

Towns::Match Towns::find(std::string_view city, std::u32string_view reading) const {
    for (size_t length = std::min(kLongestTown, reading.size()); length > 1; --length) {
        Match match{length, {}};
        for (auto &entry : dictionary_.lookup(
                 std::string(city) + toU8(std::u32string(reading.substr(0, length))), 3)) {
            match.names.push_back(std::move(entry.word));
        }
        if (!match.names.empty()) {
            return match;
        }
    }
    return {};
}

std::vector<std::string> Towns::inConversion(const std::vector<std::string> &candidates,
                                             std::u32string_view reading, std::string_view before,
                                             const SegmentData &data) const {
    constexpr size_t kCandidates = 8, kMaxReading = 80;
    std::vector<std::string> best;
    if (!loaded() || candidates.empty() || reading.size() < 2 || reading.size() > kMaxReading) {
        return best;
    }
    // (高岡郡中土佐町 rather than 中土佐町 after another 郡.)
    std::pair<size_t, size_t> longest; // the kana of the town, and the city
    // The town after a city that ends at `at` of the text and `from` of the reading.
    auto look = [&](std::string_view city, const std::u32string &text,
                    const std::vector<AlignedWord> &words, size_t at, size_t from) {
        for (const bool skips : {false, true}) { // (渋谷区の神南)
            if (skips && (reading.substr(from, 1) != U"の" || text.substr(at, 1) != U"の")) {
                continue;
            }
            const size_t begin = from + (skips ? 1 : 0), textBegin = at + (skips ? 1 : 0);
            Match match = find(city, reading.substr(begin));
            const size_t end = begin + match.length;
            const std::pair found(match.length, city.size());
            if (match.names.empty() || found <= longest || (skips && match.length < 3)) {
                continue;
            }
            const auto next = std::find_if(words.begin(), words.end(),
                                           [&](const AlignedWord &word) { return word.begin == end; });
            if (!endsTown(reading.substr(end)) && next == words.end() && match.length < kSureLength) {
                continue; // (港区しばらく: not 芝)
            }
            std::u32string rest;
            const size_t digit = end < reading.size() && isDigit(reading[end])
                                     ? text.find(reading[end], textBegin)
                                     : std::u32string::npos;
            if (next != words.end()) {
                rest = text.substr(next->textBegin);
            } else if (digit != std::u32string::npos) { // (what follows the town is right there)
                rest = text.substr(digit);
            } else if (end < reading.size()) {
                const auto paths = data.lattice ? data.lattice->convert(reading.substr(end), 1, 0, data.user)
                                                : std::vector<LatticePath>();
                rest = paths.empty() ? std::u32string(reading.substr(end)) : toU32(paths.front().text());
            }
            longest = found;
            best.clear();
            for (const std::string &name : match.names) {
                best.push_back(toU8(text.substr(0, textBegin)) + name + toU8(rest));
            }
        }
    };
    // The end of the text left of it.
    const std::u32string left = toU32(std::string(before));
    std::string cityBefore;
    if (!left.empty() && endsCity(left.back())) {
        for (size_t length = std::min(kLongestCity, left.size()); length > 1 && cityBefore.empty();
             --length) {
            if (const std::string name = toU8(left.substr(left.size() - length)); isCity(name)) {
                cityBefore = name;
            }
        }
    }
    for (size_t i = 0; i < std::min(kCandidates, candidates.size()); ++i) {
        const std::u32string text = toU32(candidates[i]);
        const bool first = i == 0 && !cityBefore.empty();
        if (!first && std::none_of(text.begin(), text.end(), endsCity)) {
            continue;
        }
        const auto words = alignWords(text, reading, data);
        if (first) {
            look(cityBefore, text, words, 0, 0);
        }
        for (size_t w = 0; w < words.size(); ++w) {
            const size_t end = words[w].textEnd;
            if (end == 0 || !endsCity(text[end - 1]) || words[w].end >= reading.size()) {
                continue;
            }
            for (size_t from = 0; from <= w; ++from) { // (京都市山科区, not 山科区)
                const size_t begin = words[from].textBegin;
                if (end - begin > kLongestCity) {
                    continue;
                }
                if (const std::string city = toU8(text.substr(begin, end - begin)); isCity(city)) {
                    look(city, text, words, end, words[w].end);
                    break;
                }
            }
        }
    }
    if (!best.empty() && best.front() == candidates.front()) {
        return {}; // (it is right already)
    }
    return best;
}

std::optional<Towns::Address> Towns::addressIn(std::u32string_view text) const {
    constexpr size_t kMaxText = 100;
    if (!loaded() || text.size() > kMaxText) {
        return std::nullopt;
    }
    for (size_t end = 2; end < text.size(); ++end) {
        if (!endsCity(text[end - 1])) {
            continue;
        }
        for (size_t begin = end > kLongestCity ? end - kLongestCity : 0; begin + 1 < end; ++begin) {
            const std::string city = toU8(std::u32string(text.substr(begin, end - begin)));
            if (!isCity(city)) {
                continue;
            }
            const std::string rest = toU8(std::u32string(text.substr(end, kLongestTown)));
            std::string town, code;
            dictionary_.forEachStartingWith(city, [&](std::string_view key, Dictionary::Entry &&entry) {
                if (key.size() > city.size() && entry.word.size() > town.size() &&
                    rest.starts_with(entry.word)) {
                    town = entry.word;
                    code = entry.extra;
                }
                return true;
            });
            if (town.empty() || code.size() != 7) {
                break; // (what is longer than the city begins with it: another end)
            }
            return Address{code, begin - prefectureBefore(text.substr(0, begin)),
                           end + toU32(town).size()};
        }
    }
    return std::nullopt;
}

} // namespace aster
