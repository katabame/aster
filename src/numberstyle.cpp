#include "numberstyle.h"

#include "utf8.h"

#include <algorithm>
#include <array>
#include <vector>

namespace aster {

namespace {

constexpr std::u32string_view kDigits = U"〇一二三四五六七八九";
constexpr std::u32string_view kPlaces = U"十百千", kLarge = U"万億兆";
constexpr uint64_t kLargeValues[] = {10000ull, 100000000ull, 1000000000000ull};
constexpr uint64_t kTooLarge = 10000000000000000ull;

struct Counter {
    std::u32string_view text;
    std::u32string_view readings; // with spaces between
    // 一 with it is a word more often than a number (一度, 一番, 一時).
    bool wordWithOne = false;
};
// The longer ones first, where one begins another.
constexpr Counter kCounters[] = {
    {U"時間", U"じかん"}, {U"時", U"じ", true}, {U"分間", U"ふんかん ぷんかん"},
    {U"分", U"ふん ぷん"}, {U"秒間", U"びょうかん"}, {U"秒", U"びょう"},
    {U"日間", U"にちかん"}, {U"日", U"にち", true}, {U"週間", U"しゅうかん"},
    {U"か月", U"かげつ"}, {U"ヶ月", U"かげつ"}, {U"カ月", U"かげつ"}, {U"ヵ月", U"かげつ"},
    {U"箇月", U"かげつ"}, {U"か所", U"かしょ"}, {U"ヶ所", U"かしょ"}, {U"カ所", U"かしょ"},
    {U"箇所", U"かしょ"}, {U"か国", U"かこく"}, {U"カ国", U"かこく"}, {U"ヶ国", U"かこく"},
    {U"月", U"がつ"}, {U"年間", U"ねんかん"}, {U"年度", U"ねんど"}, {U"年生", U"ねんせい"},
    {U"年代", U"ねんだい"}, {U"年", U"ねん"}, {U"世紀", U"せいき"}, {U"歳", U"さい"},
    {U"才", U"さい"}, {U"人", U"にん", true}, {U"名", U"めい"}, {U"円", U"えん"},
    {U"個", U"こ", true}, {U"本", U"ほん ぼん ぽん", true}, {U"枚", U"まい", true},
    {U"冊", U"さつ"}, {U"台", U"だい"}, {U"回", U"かい", true}, {U"階", U"かい がい"},
    {U"件", U"けん", true}, {U"匹", U"ひき びき ぴき", true}, {U"頭", U"とう", true},
    {U"羽", U"わ ば ぱ"}, {U"杯", U"はい ばい ぱい", true}, {U"着", U"ちゃく", true},
    {U"番目", U"ばんめ"}, {U"番", U"ばん", true}, {U"号室", U"ごうしつ"}, {U"号", U"ごう"},
    {U"位", U"い"}, {U"点", U"てん", true}, {U"度", U"ど", true}, {U"倍", U"ばい"},
    {U"割", U"わり"}, {U"章", U"しょう"}, {U"話", U"わ"}, {U"巻", U"かん"},
    {U"軒", U"けん げん"}, {U"丁目", U"ちょうめ"}, {U"番地", U"ばんち"},
    {U"泊", U"はく ぱく"}, {U"曲", U"きょく"}, {U"行", U"ぎょう", true}, {U"文字", U"もじ", true},
    {U"ページ", U"ぺーじ"}, {U"キロ", U"きろ"}, {U"メートル", U"めーとる"},
    {U"センチ", U"せんち"}, {U"ミリ", U"みり"}, {U"グラム", U"ぐらむ"},
    {U"リットル", U"りっとる"}, {U"パーセント", U"ぱーせんと"}, {U"ドル", U"どる"},
    {U"ユーロ", U"ゆーろ"},
};

// What is not a number, although it reads like one.
constexpr std::u32string_view kSet[] = {U"四十九日", U"千年", U"十月十日", U"一年中", U"二度"};

std::vector<std::u32string_view> split(std::u32string_view list) {
    std::vector<std::u32string_view> out;
    for (size_t at = 0; at < list.size();) {
        const size_t end = std::min(list.find(U' ', at), list.size());
        out.push_back(list.substr(at, end - at));
        at = end + 1;
    }
    return out;
}

char32_t asAscii(char32_t c) { return c >= U'０' && c <= U'９' ? c - U'０' + U'0' : c; }

bool isNumeral(char32_t c) {
    return (asAscii(c) >= U'0' && asAscii(c) <= U'9') || kDigits.find(c) != kDigits.npos ||
           kPlaces.find(c) != kPlaces.npos || kLarge.find(c) != kLarge.npos;
}

const Counter *counterAt(std::u32string_view text) {
    const Counter *found = nullptr;
    for (const auto &counter : kCounters) {
        if (text.starts_with(counter.text) && (!found || counter.text.size() > found->text.size())) {
            found = &counter;
        }
    }
    return found;
}

// The value of a number in digits or kanji: 1万2000, 二千五百, 二〇二六, 1,000.
std::optional<uint64_t> valueOf(std::u32string_view text, bool &arabic) {
    uint64_t total = 0, group = 0, digit = 0;
    size_t run = 0; // digits next to each other
    uint64_t last = kTooLarge;
    unsigned lastPlace = 4;
    bool kanji = false, places = false;
    arabic = false;
    for (size_t i = 0; i < text.size(); ++i) {
        const char32_t c = asAscii(text[i]);
        if (c == U',' && run > 0 && i + 3 < text.size()) {
            size_t n = 0;
            while (i + 1 + n < text.size() && asAscii(text[i + 1 + n]) >= U'0' &&
                   asAscii(text[i + 1 + n]) <= U'9') {
                ++n;
            }
            if (n != 3) {
                return std::nullopt;
            }
            continue;
        }
        if (c >= U'0' && c <= U'9') {
            arabic = true;
            digit = digit * 10 + (c - U'0');
            ++run;
        } else if (const size_t d = kDigits.find(c); d != kDigits.npos) {
            kanji = true;
            digit = digit * 10 + d;
            ++run;
        } else if (const size_t p = kPlaces.find(c); p != kPlaces.npos) {
            if (run > 1 || (run == 1 && digit == 0) || p + 1 >= lastPlace) {
                return std::nullopt;
            }
            kanji = places = true;
            group += (run ? digit : 1) * (p == 0 ? 10 : p == 1 ? 100 : 1000);
            lastPlace = static_cast<unsigned>(p + 1);
            digit = run = 0;
        } else if (const size_t l = kLarge.find(c); l != kLarge.npos) {
            const uint64_t value = group + digit;
            if (value == 0 || value >= 10000 || kLargeValues[l] >= last) {
                return std::nullopt;
            }
            total += value * kLargeValues[l];
            last = kLargeValues[l];
            lastPlace = 4;
            group = digit = run = 0;
        } else {
            return std::nullopt;
        }
        if (run > 12 || (places && run > 1)) {
            return std::nullopt;
        }
    }
    // (二三人 is two or three, and 〇 begins none.)
    if (kanji && !arabic && !places && run > 1 && run != 4 && text.find(U'〇') == text.npos) {
        return std::nullopt;
    }
    if (arabic && places) {
        return std::nullopt; // 3千
    }
    return total + group + digit;
}

using Kana = std::vector<std::u32string_view>;

// How a number below 10000 may begin `reading`: how much of it is left after each way.
void readGroup(std::u32string_view reading, uint64_t value, std::vector<std::u32string_view> &rests) {
    static const std::array<Kana, 10> kOnes = {{{U"れい", U"ぜろ", U"まる"},
                                                {U"いち", U"いっ"},
                                                {U"に"},
                                                {U"さん"},
                                                {U"よん", U"し", U"よ"},
                                                {U"ご"},
                                                {U"ろく", U"ろっ"},
                                                {U"なな", U"しち"},
                                                {U"はち", U"はっ"},
                                                {U"きゅう", U"く"}}};
    static const std::array<Kana, 3> kTens = {
        {{U"じゅう", U"じゅっ", U"じっ"},
         {U"ひゃく", U"びゃく", U"ぴゃく", U"ひゃっ", U"びゃっ", U"ぴゃっ"},
         {U"せん", U"ぜん"}}};
    std::vector<std::u32string_view> now = {reading};
    auto take = [&now](const Kana &words, bool optional = false) {
        std::vector<std::u32string_view> next;
        for (const auto rest : now) {
            if (optional) {
                next.push_back(rest);
            }
            for (const auto word : words) {
                if (rest.starts_with(word)) {
                    next.push_back(rest.substr(word.size()));
                }
            }
        }
        now = std::move(next);
    };
    if (value == 0) {
        take(kOnes[0]);
    }
    for (int place = 3; place > 0; --place) {
        const uint64_t unit = place == 3 ? 1000 : place == 2 ? 100 : 10;
        if (const uint64_t digit = value / unit % 10; digit > 0) {
            take(kOnes[digit], digit == 1);
            take(kTens[static_cast<size_t>(place - 1)]);
        }
    }
    if (value % 10 > 0) {
        take(kOnes[value % 10]);
    }
    rests.insert(rests.end(), now.begin(), now.end());
}

std::vector<std::u32string_view> restsAfter(std::u32string_view reading, uint64_t value) {
    static constexpr std::u32string_view kNames[] = {U"まん", U"おく", U"ちょう"};
    std::vector<std::u32string_view> now = {reading};
    for (size_t l = 3; l-- > 0;) {
        const uint64_t group = value / kLargeValues[l] % 10000;
        if (group == 0) {
            continue;
        }
        std::vector<std::u32string_view> next;
        for (const auto rest : now) {
            std::vector<std::u32string_view> after;
            readGroup(rest, group, after);
            for (const auto r : after) {
                if (r.starts_with(kNames[l])) {
                    next.push_back(r.substr(kNames[l].size()));
                }
            }
        }
        now = std::move(next);
    }
    if (value % 10000 > 0 || value == 0) {
        std::vector<std::u32string_view> next;
        for (const auto rest : now) {
            readGroup(rest, value % 10000, next);
        }
        now = std::move(next);
    }
    return now;
}

// The days that are read the Japanese way.
std::u32string_view dayOf(uint64_t value) {
    static constexpr std::u32string_view kDays[] = {U"",       U"ついたち", U"ふつか", U"みっか",
                                                    U"よっか", U"いつか",   U"むいか", U"なのか",
                                                    U"ようか", U"ここのか", U"とおか"};
    return value < std::size(kDays) ? kDays[value]
           : value == 14            ? U"じゅうよっか"
           : value == 20            ? U"はつか"
           : value == 24            ? U"にじゅうよっか"
                                    : U"";
}

std::u32string kanjiOf(uint64_t value, bool year) {
    std::u32string out;
    if (year && value >= 1000 && value < 10000) {
        for (const char c : std::to_string(value)) {
            out += kDigits[static_cast<size_t>(c - '0')];
        }
        return out;
    }
    if (value == 0) {
        return U"〇";
    }
    for (size_t l = 4; l-- > 0;) {
        const uint64_t unit = l == 0 ? 1 : kLargeValues[l - 1];
        const uint64_t group = value / unit % 10000;
        if (group == 0) {
            continue;
        }
        for (int place = 3; place >= 0; --place) {
            const uint64_t size = place == 3 ? 1000 : place == 2 ? 100 : place == 1 ? 10 : 1;
            const uint64_t digit = group / size % 10;
            if (digit == 0) {
                continue;
            }
            // 一 is left out before 十, 百 and 千, but not in 一千万.
            if (digit != 1 || place == 0 || (place == 3 && l > 0)) {
                out += kDigits[digit];
            }
            if (place > 0) {
                out += kPlaces[static_cast<size_t>(place - 1)];
            }
        }
        if (l > 0) {
            out += kLarge[l - 1];
        }
    }
    return out;
}

// 1万2000, 500, 3億: in digits, with 万 and the like where they end it or it is long.
std::u32string arabicOf(uint64_t value) {
    std::u32string out;
    for (size_t l = 4; l-- > 0;) {
        const uint64_t unit = l == 0 ? 1 : kLargeValues[l - 1];
        const uint64_t group = value / unit % 10000;
        if (group == 0 && !(l == 0 && out.empty())) {
            continue;
        }
        out += toU32(std::to_string(group));
        if (l > 0) {
            out += kLarge[l - 1];
        }
    }
    return out;
}

} // namespace

NumberStyle parseNumberStyle(std::string_view value) {
    return value == "arabic"  ? NumberStyle::Arabic
           : value == "kanji" ? NumberStyle::Kanji
                              : NumberStyle::Keep;
}

std::optional<CountedNumber> countedNumberAt(std::u32string_view text, size_t at) {
    auto isPart = [&](size_t i) {
        return isNumeral(text[i]) || text[i] == U'.' || text[i] == U',' || text[i] == U'．' ||
               text[i] == U'，';
    };
    // (Some, how many and the like: 数十人, 何百人, 幾千年. A part of a longer one is none.)
    if (at >= text.size() || !isNumeral(text[at]) ||
        (at > 0 && (isPart(at - 1) || std::u32string_view(U"数何幾").find(text[at - 1]) !=
                                          std::u32string_view::npos))) {
        return std::nullopt;
    }
    CountedNumber out;
    size_t end = at;
    while (end < text.size() && isPart(end)) {
        ++end;
    }
    const Counter *counter = counterAt(text.substr(end));
    const auto value = counter ? valueOf(text.substr(at, end - at), out.arabic) : std::nullopt;
    if (!value || *value >= kTooLarge) {
        return std::nullopt;
    }
    out.value = *value;
    out.digits = end - at;
    out.length = out.digits + counter->text.size();
    return out;
}

bool isReadAs(std::u32string_view reading, std::u32string_view counted, const CountedNumber &number,
              bool whole) {
    const Counter *counter = counterAt(counted.substr(number.digits));
    if (!counter) {
        return false;
    }
    const std::u32string_view behind = counted.substr(number.digits);
    for (size_t at = 0; at < reading.size(); ++at) {
        const auto rest = reading.substr(at);
        auto ends = [&](std::u32string_view left) { return !whole || left.empty(); };
        if (const auto day = behind.starts_with(U"日") ? dayOf(number.value) : U"";
            !day.empty() && rest.starts_with(day)) {
            const auto left = rest.substr(day.size());
            if (behind == U"日間" ? left.starts_with(U"かん") && ends(left.substr(2)) : ends(left)) {
                return true;
            }
        }
        for (const auto left : restsAfter(rest, number.value)) {
            for (const auto word : split(counter->readings)) {
                if (left.starts_with(word) && ends(left.substr(word.size()))) {
                    return true;
                }
            }
        }
        if (whole) {
            break;
        }
    }
    return false;
}

void dropOtherNumbers(std::vector<std::string> &candidates, std::u32string_view reading) {
    // Whether it is a number with a counter and nothing else, and whether it is the right one.
    auto isRight = [&](const std::string &text) -> std::optional<bool> {
        const auto whole = toU32(text);
        const auto number = countedNumberAt(whole, 0);
        if (!number || number->length != whole.size()) {
            return std::nullopt;
        }
        return isReadAs(reading, whole, *number);
    };
    if (std::any_of(candidates.begin(), candidates.end(),
                    [&](const std::string &text) { return isRight(text).value_or(false); })) {
        std::erase_if(candidates,
                      [&](const std::string &text) { return !isRight(text).value_or(true); });
    }
}

std::u32string inStyle(std::u32string_view counted, const CountedNumber &number, NumberStyle style) {
    const auto behind = counted.substr(number.digits);
    if (style == NumberStyle::Keep || (style == NumberStyle::Arabic) == number.arabic) {
        return std::u32string(counted);
    }
    const Counter *counter = counterAt(behind);
    if (style == NumberStyle::Arabic &&
        ((number.value == 1 && counter && counter->wordWithOne) ||
         std::find(std::begin(kSet), std::end(kSet), counted) != std::end(kSet))) {
        return std::u32string(counted);
    }
    const bool year = behind.starts_with(U"年") && !behind.starts_with(U"年間");
    return (style == NumberStyle::Arabic ? year && number.value >= 1000 && number.value < 10000
                                               ? toU32(std::to_string(number.value))
                                               : arabicOf(number.value)
                                         : kanjiOf(number.value, year)) +
           std::u32string(behind);
}

std::u32string inNumberStyle(std::u32string_view text, OwnNotation::Words &words,
                             NumberStyle style, size_t *changed, bool written) {
    static constexpr std::u32string_view kBefore[] = {
        U"令和", U"平成", U"昭和", U"大正", U"明治", U"第", U"約", U"午前", U"午後", U"全", U"計"};
    static constexpr std::u32string_view kBehind[] = {
        U"目", U"前", U"後", U"以上", U"以下", U"以内", U"未満", U"半", U"間", U"頃", U"ごろ", U"分"};
    auto isOneOf = [](std::u32string_view part, const auto &list) {
        return part.empty() || std::find(std::begin(list), std::end(list), part) != std::end(list);
    };
    if (style == NumberStyle::Keep) {
        return std::u32string(text);
    }
    std::u32string out;
    OwnNotation::Words after;
    size_t at = 0, next = 0; // the word that comes next
    // (Words that a number is in become one.)
    auto passWords = [&](size_t until) {
        for (; next < words.size() && words[next].end <= until; ++next) {
            const auto &word = words[next];
            const size_t length = word.end - word.begin;
            after.push_back({out.size() - (until - word.begin), 0, word.reading});
            after.back().end = after.back().begin + length;
        }
    };
    while (at < text.size()) {
        const auto number = countedNumberAt(text, at);
        if (!number) {
            out += text[at++];
            passWords(at);
            continue;
        }
        const auto counted = text.substr(at, number->length);
        size_t begin = text.size(), end = 0, last = next; // of the words it is in
        std::u32string reading;
        for (const auto &word : words) {
            if (word.begin < at + number->length && word.end > at) {
                begin = std::min(begin, word.begin);
                end = std::max(end, word.end);
                reading += word.reading;
                last = static_cast<size_t>(&word - words.data()) + 1;
            }
        }
        std::u32string now(counted);
        if (begin <= at && end >= at + number->length &&
            isOneOf(text.substr(begin, at - begin), kBefore) &&
            isOneOf(text.substr(at + number->length, end - at - number->length), kBehind) &&
            (isReadAs(reading, counted, *number, begin == at && end == at + number->length) ||
             (written && number->arabic &&
              reading.find(counted.substr(0, number->digits)) != reading.npos))) {
            now = inStyle(counted, *number, style);
        }
        if (changed && now != counted) {
            ++*changed;
        }
        if (now == counted) {
            out += counted;
            at += number->length;
            passWords(at);
            continue;
        }
        const size_t start = out.size() - (at - begin);
        out += now;
        out += text.substr(at + number->length, end - at - number->length);
        at = end;
        next = last;
        after.push_back({start, out.size(), std::move(reading)});
    }
    words = std::move(after);
    return out;
}

} // namespace aster
