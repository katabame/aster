#include "computed.h"

#include "holidays.h"
#include "kana.h"
#include "utf8.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <iterator>
#include <optional>
#include <tuple>
#include <unordered_map>

namespace aster {

namespace {

namespace chrono = std::chrono;

// The keys typed for a formula or a number: romaji input turns some of them
// into Japanese punctuation (- → ー, / → ・). Empty if there is anything else.
std::string toAscii(std::u32string_view reading) {
    constexpr size_t kMaxLength = 64;
    if (reading.size() > kMaxLength) {
        return {};
    }
    std::string out;
    for (char32_t c : reading) {
        if (c >= U'！' && c <= U'～') {
            c = c - U'！' + U'!';
        }
        switch (c) {
        case U'ー': case U'−': c = U'-'; break;
        case U'・': case U'÷': c = U'/'; break;
        case U'×': c = U'*'; break;
        case U'。': c = U'.'; break;
        case U'、': c = U','; break;
        default: break;
        }
        if (!(c >= U'0' && c <= U'9') &&
            std::u32string_view(U"+-*/().,=").find(c) == std::u32string_view::npos) {
            return {};
        }
        out += static_cast<char>(c);
    }
    return out;
}

bool isDigit(char c) { return c >= '0' && c <= '9'; }

bool allDigits(std::string_view s) {
    return !s.empty() && std::all_of(s.begin(), s.end(), isDigit);
}

// 1234567 → 1,234,567
std::string grouped(const std::string &digits) {
    std::string out;
    for (size_t i = 0; i < digits.size(); ++i) {
        if (i > 0 && (digits.size() - i) % 3 == 0) {
            out += ',';
        }
        out += digits[i];
    }
    return out;
}

// + - * / and parentheses.
class Parser {
public:
    explicit Parser(std::string_view text) : text_(text) {}

    std::optional<double> parse() {
        const double value = sum();
        if (failed_ || at_ != text_.size() || operators_ == 0 || !std::isfinite(value)) {
            return std::nullopt;
        }
        return value;
    }

private:
    bool take(char c) {
        if (at_ < text_.size() && text_[at_] == c) {
            ++at_;
            return true;
        }
        return false;
    }
    double sum() {
        double value = product();
        while (!failed_) {
            if (take('+')) {
                ++operators_;
                value += product();
            } else if (take('-')) {
                ++operators_;
                value -= product();
            } else {
                break;
            }
        }
        return value;
    }
    double product() {
        double value = factor();
        while (!failed_) {
            if (take('*')) {
                ++operators_;
                value *= factor();
            } else if (take('/')) {
                ++operators_;
                const double divisor = factor();
                if (divisor == 0.0) {
                    failed_ = true;
                    return 0.0;
                }
                value /= divisor;
            } else {
                break;
            }
        }
        return value;
    }
    double factor() {
        if (take('-')) {
            return -primary();
        }
        take('+');
        return primary();
    }
    double primary() {
        if (take('(')) {
            const double value = sum();
            if (!take(')')) {
                failed_ = true;
            }
            return value;
        }
        std::string number;
        bool point = false, digit = false;
        for (; at_ < text_.size(); ++at_) {
            const char c = text_[at_];
            if (isDigit(c)) {
                digit = true;
                number += c;
            } else if (c == '.' && !point) {
                point = true;
                number += c;
            } else if (c == ',' && digit && !point && at_ + 3 < text_.size() &&
                       allDigits(text_.substr(at_ + 1, 3))) {
                // 1,000
            } else {
                break;
            }
        }
        if (!digit || number.back() == '.') {
            failed_ = true;
            return 0.0;
        }
        // By hand: std::stod goes by the locale.
        double value = 0.0, scale = 1.0;
        bool fraction = false;
        for (const char c : number) {
            if (c == '.') {
                fraction = true;
                continue;
            }
            value = value * 10.0 + (c - '0');
            scale *= fraction ? 10.0 : 1.0;
        }
        return value / scale;
    }

    std::string_view text_;
    size_t at_ = 0;
    int operators_ = 0;
    bool failed_ = false;
};

// A result without the noise of binary fractions (0.1+0.2 → 0.3). Empty when
// it cannot be shown exactly enough.
std::string formatValue(double value) {
    constexpr double kMax = 1e15; // whole numbers are exact up to here
    const double size = std::fabs(value);
    if (size >= kMax) {
        return {};
    }
    int decimals = 0;
    if (value != std::floor(value)) {
        const int whole = size < 1.0 ? 1 : static_cast<int>(std::floor(std::log10(size))) + 1;
        decimals = std::max(0, 12 - whole);
    }
    char buffer[64];
    std::snprintf(buffer, sizeof buffer, "%.*f", decimals, size);
    std::string text = buffer;
    for (char &c : text) {
        if (c == ',') {
            c = '.'; // a locale's decimal point
        }
    }
    if (decimals > 0) {
        text.erase(text.find_last_not_of('0') + 1);
        if (text.back() == '.') {
            text.pop_back();
        }
    }
    if (text == "0") {
        return value == 0.0 ? text : std::string();
    }
    return value < 0.0 ? "-" + text : text;
}

const char32_t *const kDigits = U"〇一二三四五六七八九";

// 1234 → 千二百三十四, 10000000 → 一千万. Empty when it is too long.
std::string kanjiNumber(const std::string &digits) {
    static const char32_t *const kLarge[] = {U"", U"万", U"億", U"兆", U"京"};
    static const char32_t *const kPlaces[] = {U"", U"十", U"百", U"千"};
    if (digits.size() > 20) {
        return {};
    }
    if (digits == "0") {
        return "〇";
    }
    std::u32string out;
    bool any = false; // a digit of this group of four
    for (size_t i = 0; i < digits.size(); ++i) {
        const size_t place = digits.size() - 1 - i;
        const int digit = digits[i] - '0';
        if (digit != 0) {
            any = true;
            // 一 is left out before 十, 百 and 千, but not in 一千万.
            if (digit != 1 || place % 4 == 0 || (place % 4 == 3 && place > 3)) {
                out += kDigits[digit];
            }
            out += kPlaces[place % 4];
        }
        if (place % 4 == 0) {
            if (any) {
                out += kLarge[place / 4];
            }
            any = false;
        }
    }
    return toU8(out);
}

std::string number(int value, int width = 1) {
    char buffer[16];
    std::snprintf(buffer, sizeof buffer, "%0*d", width, value);
    return buffer;
}

// 令和8年; empty before 昭和.
std::string era(chrono::year_month_day day) {
    using namespace std::chrono_literals;
    const int year = static_cast<int>(day.year());
    const chrono::sys_days at = day;
    const char *name;
    int first;
    if (at >= chrono::sys_days(2019y / 5 / 1)) {
        name = "令和", first = 2019;
    } else if (at >= chrono::sys_days(1989y / 1 / 8)) {
        name = "平成", first = 1989;
    } else if (at >= chrono::sys_days(1926y / 12 / 25)) {
        name = "昭和", first = 1926;
    } else {
        return {};
    }
    const int n = year - first + 1;
    return std::string(name) + (n == 1 ? "元" : number(n)) + "年";
}

const char *const kWeekdays[] = {"日", "月", "火", "水", "木", "金", "土"};

std::vector<Computed> dayForms(chrono::sys_days at, std::string comment) {
    if (const std::string holiday(holidayOn(at));
        !holiday.empty() && comment.find(holiday) == std::string::npos) {
        comment += "（" + holiday + "）";
    }
    const chrono::year_month_day day(at);
    const int y = static_cast<int>(day.year());
    const int m = static_cast<int>(static_cast<unsigned>(day.month()));
    const int d = static_cast<int>(static_cast<unsigned>(day.day()));
    const std::string monthDay = number(m) + "月" + number(d) + "日";
    std::vector<Computed> out = {
        {number(y) + "/" + number(m, 2) + "/" + number(d, 2), comment},
        {number(y) + "-" + number(m, 2) + "-" + number(d, 2), comment},
        {monthDay + "（" + kWeekdays[chrono::weekday(at).c_encoding()] + "）", comment},
        {number(y) + "年" + monthDay, comment},
    };
    if (const std::string e = era(day); !e.empty()) {
        out.push_back({e + monthDay, comment});
    }
    return out;
}

} // namespace

std::vector<Computed> dateCandidates(std::u32string_view reading, const std::tm &now) {
    static const std::unordered_map<std::string, std::pair<int, const char *>> days = {
        {"きょう", {0, "今日"}},      {"ほんじつ", {0, "本日"}},
        {"あした", {1, "明日"}},      {"あす", {1, "明日"}},
        {"みょうにち", {1, "明日"}},  {"あさって", {2, "明後日"}},
        {"みょうごにち", {2, "明後日"}}, {"しあさって", {3, "明々後日"}},
        {"きのう", {-1, "昨日"}},     {"さくじつ", {-1, "昨日"}},
        {"おととい", {-2, "一昨日"}}, {"おとつい", {-2, "一昨日"}},
        {"いっさくじつ", {-2, "一昨日"}}, {"さきおととい", {-3, "一昨々日"}},
    };
    static const std::unordered_map<std::string, std::pair<int, const char *>> months = {
        {"こんげつ", {0, "今月"}},      {"らいげつ", {1, "来月"}},
        {"さらいげつ", {2, "再来月"}},  {"せんげつ", {-1, "先月"}},
        {"せんせんげつ", {-2, "先々月"}},
    };
    static const std::unordered_map<std::string, std::pair<int, const char *>> years = {
        {"ことし", {0, "今年"}},     {"ほんねん", {0, "本年"}},
        {"らいねん", {1, "来年"}},   {"みょうねん", {1, "明年"}},
        {"さらいねん", {2, "再来年"}}, {"きょねん", {-1, "去年"}},
        {"さくねん", {-1, "昨年"}},  {"おととし", {-2, "一昨年"}},
        {"いっさくねん", {-2, "一昨年"}},
    };
    static const std::unordered_map<std::string, unsigned> weekdays = {
        {"にちようび", 0}, {"げつようび", 1}, {"かようび", 2},  {"すいようび", 3},
        {"もくようび", 4}, {"きんようび", 5}, {"どようび", 6},
    };
    const std::string key = toU8(katakanaToHiragana(reading));
    const chrono::year_month_day today{chrono::year(now.tm_year + 1900),
                                       chrono::month(static_cast<unsigned>(now.tm_mon + 1)),
                                       chrono::day(static_cast<unsigned>(now.tm_mday))};
    const chrono::sys_days at = today;

    if (const auto it = days.find(key); it != days.end()) {
        return dayForms(at + chrono::days(it->second.first), it->second.second);
    }
    if (const auto it = weekdays.find(key); it != weekdays.end()) {
        // The next one, today included.
        const chrono::days ahead = chrono::weekday(it->second) - chrono::weekday(at);
        return dayForms(at + ahead, ahead.count() == 0 ? "今日"
                                                       : number(static_cast<int>(ahead.count())) +
                                                             "日後");
    }
    if (const auto holiday = nextHoliday(key, at)) {
        return dayForms(holiday->day,
                        holiday->day == at ? "今日" : "次の" + std::string(holiday->name));
    }
    if (const auto it = months.find(key); it != months.end()) {
        const std::string comment = it->second.second;
        const auto month = today.year() / today.month() + chrono::months(it->second.first);
        const int y = static_cast<int>(month.year());
        const int m = static_cast<int>(static_cast<unsigned>(month.month()));
        std::vector<Computed> out = {{number(y) + "年" + number(m) + "月", comment},
                                     {number(y) + "/" + number(m, 2), comment},
                                     {number(m) + "月", comment}};
        if (const std::string e = era(month / 1); !e.empty()) {
            out.push_back({e + number(m) + "月", comment});
        }
        return out;
    }
    if (const auto it = years.find(key); it != years.end()) {
        const std::string comment = it->second.second;
        const chrono::year year = today.year() + chrono::years(it->second.first);
        std::vector<Computed> out = {{number(static_cast<int>(year)) + "年", comment}};
        // A year is named after the era it ends in (2019: 令和元年).
        if (const std::string e = era(year / 12 / 31); !e.empty()) {
            out.push_back({e, comment});
        }
        return out;
    }
    if (key == "いま" || key == "じこく") {
        const int h = now.tm_hour, m = now.tm_min;
        const std::string minutes = number(m) + "分", comment = "現在の時刻";
        return {{number(h, 2) + ":" + number(m, 2), comment},
                {number(h) + "時" + minutes, comment},
                {(h < 12 ? "午前" : "午後") + number(h % 12) + "時" + minutes, comment}};
    }
    return {};
}

namespace {

chrono::year_month_day dayOf(const std::tm &now) {
    return {chrono::year(now.tm_year + 1900), chrono::month(static_cast<unsigned>(now.tm_mon + 1)),
            chrono::day(static_cast<unsigned>(now.tm_mday))};
}

bool take(std::string_view &text, std::string_view prefix) {
    if (text.substr(0, prefix.size()) != prefix) {
        return false;
    }
    text.remove_prefix(prefix.size());
    return true;
}

// A whole number at the start of the text, in digits (half or full width).
std::optional<int> takeDigits(std::string_view &text) {
    static const char *const kWide[] = {"０", "１", "２", "３", "４", "５", "６", "７", "８", "９"};
    int value = 0, count = 0;
    while (count < 5) {
        int digit = -1;
        if (!text.empty() && isDigit(text[0])) {
            digit = text[0] - '0';
            text.remove_prefix(1);
        } else {
            for (int i = 0; i < 10 && digit < 0; ++i) {
                if (take(text, kWide[i])) {
                    digit = i;
                }
            }
        }
        if (digit < 0) {
            break;
        }
        value = value * 10 + digit;
        ++count;
    }
    return count > 0 ? std::optional<int>(value) : std::nullopt;
}

enum class Span { Day, Week, Month, Year };

constexpr std::pair<const char *, int> kNumbers[] = {
    {"いち", 1}, {"いっ", 1}, {"に", 2},   {"さん", 3}, {"よん", 4}, {"よ", 4},     {"ご", 5},
    {"ろく", 6}, {"ろっ", 6}, {"なな", 7}, {"しち", 7}, {"はち", 8}, {"はっ", 8},   {"きゅう", 9},
    {"じゅう", 10}, {"じゅっ", 10}, {"じっ", 10}};

// "3にち", "みっか", "いっしゅうかん", "にかげつ", ... at the start.
std::optional<std::pair<int, Span>> takeSpan(std::string_view &text) {
    static const std::pair<const char *, int> kDays[] = {
        {"いちにち", 1}, {"ふつか", 2}, {"みっか", 3}, {"よっか", 4},   {"いつか", 5},  {"むいか", 6},
        {"なのか", 7},   {"ようか", 8}, {"ここのか", 9}, {"とおか", 10}, {"はつか", 20}};
    static const std::pair<const char *, Span> kUnits[] = {
        {"にち", Span::Day}, {"しゅうかん", Span::Week}, {"かげつ", Span::Month}, {"ねん", Span::Year}};
    auto unit = [](std::string_view &rest) -> std::optional<Span> {
        for (const auto &[name, span] : kUnits) {
            if (take(rest, name)) {
                return span;
            }
        }
        return std::nullopt;
    };
    for (const auto &[name, days] : kDays) {
        if (take(text, name)) {
            return std::pair{days, Span::Day};
        }
    }
    if (take(text, "はんとし")) {
        return std::pair{6, Span::Month};
    }
    std::string_view rest = text;
    if (const auto number = takeDigits(rest)) {
        if (const auto span = unit(rest)) {
            text = rest;
            return std::pair{*number, *span};
        }
        return std::nullopt;
    }
    for (const auto &[name, number] : kNumbers) {
        rest = text;
        if (take(rest, name)) {
            // (A day count such as ににち is not how it is read.)
            if (const auto span = unit(rest); span && *span != Span::Day) {
                text = rest;
                return std::pair{number, *span};
            }
        }
    }
    return std::nullopt;
}

// How many working days from now, and how it is written: 3えいぎょうびご,
// さんえいぎょうびまえ, よくえいぎょうび.
std::optional<std::pair<int, std::string>> workingDays(std::string_view text) {
    static const std::tuple<const char *, int, const char *> kNames[] = {
        {"よくえいぎょうび", 1, "翌営業日"},
        {"よくよくえいぎょうび", 2, "翌々営業日"},
        {"ぜんえいぎょうび", -1, "前営業日"}};
    for (const auto &[reading, days, name] : kNames) {
        if (text == reading) {
            return std::pair{days, std::string(name)};
        }
    }
    auto number = takeDigits(text);
    for (auto it = std::begin(kNumbers); !number && it != std::end(kNumbers); ++it) {
        std::string_view rest = text;
        if (take(rest, it->first) && rest.substr(0, 9) == "えいぎ") {
            number = it->second;
            text = rest;
        }
    }
    if (!number || *number == 0 || !take(text, "えいぎょうび") || (text != "ご" && text != "まえ")) {
        return std::nullopt;
    }
    const std::string name = std::to_string(*number) + "営業日";
    return text == "ご" ? std::pair{*number, name + "後"} : std::pair{-*number, name + "前"};
}

// The same day of another month, or its last day if it has no such day.
chrono::sys_days monthsFrom(chrono::year_month_day day, int months) {
    const auto month = day.year() / day.month() + chrono::months(months);
    const chrono::year_month_day same = month / day.day();
    return same.ok() ? chrono::sys_days(same) : chrono::sys_days(month / chrono::last);
}

struct Era {
    const char *reading;
    const char *name;
    int first;
    int last;
};
constexpr Era kEras[] = {{"れいわ", "令和", 2019, 9999},
                         {"へいせい", "平成", 1989, 2019},
                         {"しょうわ", "昭和", 1926, 1989},
                         {"たいしょう", "大正", 1912, 1926},
                         {"めいじ", "明治", 1868, 1912}};

std::vector<Computed> yearCandidates(std::string_view text) {
    std::vector<Computed> out;
    for (const auto &era : kEras) {
        std::string_view rest = text;
        if (!take(rest, era.reading)) {
            continue;
        }
        const bool first = take(rest, "がん");
        const auto number = first ? std::optional<int>(1) : takeDigits(rest);
        if (number && *number > 0 && rest == "ねん" && era.first + *number - 1 <= era.last) {
            const std::string year = std::to_string(era.first + *number - 1) + "年";
            const std::string name =
                std::string(era.name) + (*number == 1 ? "元" : std::to_string(*number)) + "年";
            out.push_back({year, name});
            out.push_back({name + "（" + year + "）", "和暦と西暦"});
        }
        return out;
    }
    if (const auto year = takeDigits(text); year && text == "ねん") {
        for (const auto &era : kEras) {
            if (*year >= era.first && *year <= era.last) {
                const int n = *year - era.first + 1;
                const std::string name =
                    std::string(era.name) + (n == 1 ? "元" : std::to_string(n)) + "年";
                const std::string western = std::to_string(*year) + "年";
                out.push_back({name, western});
                if (out.size() == 1) {
                    out.push_back({western + "（" + name + "）", "西暦と和暦"});
                }
            }
        }
    }
    return out;
}

} // namespace

std::vector<Computed> relativeDateCandidates(std::u32string_view reading, const std::tm &now) {
    constexpr size_t kMaxLength = 24;
    if (reading.size() > kMaxLength) {
        return {};
    }
    const std::string key = toU8(katakanaToHiragana(reading));
    const chrono::year_month_day today = dayOf(now);
    const chrono::sys_days at = today;

    std::string_view text = key;
    if (const auto span = takeSpan(text)) {
        const int sign = text == "ご" ? 1 : text == "まえ" ? -1 : 0;
        const bool tooFar = span->second == Span::Year && span->first > 9999;
        if (sign != 0 && span->first > 0 && !tooFar) {
            static const char *const kNames[] = {"日", "週間", "か月", "年"};
            const std::string comment = std::to_string(span->first) +
                                        kNames[static_cast<int>(span->second)] +
                                        (sign > 0 ? "後" : "前");
            const int n = sign * span->first;
            chrono::sys_days day = at;
            switch (span->second) {
            case Span::Day: day = at + chrono::days(n); break;
            case Span::Week: day = at + chrono::days(7 * n); break;
            case Span::Month: day = monthsFrom(today, n); break;
            case Span::Year: day = monthsFrom(today, 12 * n); break;
            }
            const int year = static_cast<int>(chrono::year_month_day(day).year());
            return year > 0 && year < 10000 ? dayForms(day, comment) : std::vector<Computed>{};
        }
    }

    if (auto days = workingDays(key)) {
        const auto found = workingDayFrom(at, days->first);
        // (What is left out besides holidays is told where it matters.)
        return found ? dayForms(found->day, days->second +
                                                (found->overNewYear ? "（12/29〜1/3 も除く）" : ""))
                     : std::vector<Computed>{};
    }

    static const std::pair<const char *, std::pair<int, const char *>> kWeeks[] = {
        {"こんしゅう", {0, "今週"}},   {"らいしゅう", {1, "来週"}}, {"さらいしゅう", {2, "再来週"}},
        {"せんせんしゅう", {-2, "先々週"}}, {"せんしゅう", {-1, "先週"}}};
    static const char *const kDays[] = {"にちよう", "げつよう", "かよう", "すいよう",
                                        "もくよう", "きんよう", "どよう"};
    text = key;
    for (const auto &[name, week] : kWeeks) {
        if (!take(text, name)) {
            continue;
        }
        take(text, "の");
        for (int d = 0; d < 7; ++d) {
            std::string_view rest = text;
            if (take(rest, kDays[d]) && (rest.empty() || rest == "び")) {
                // Weeks start on Monday.
                const int fromMonday = static_cast<int>(chrono::weekday(at).iso_encoding()) - 1;
                const int wanted = (d + 6) % 7;
                return dayForms(at + chrono::days(7 * week.first - fromMonday + wanted),
                                std::string(week.second) + "の" + kWeekdays[d] + "曜日");
            }
        }
        return {};
    }

    static const std::pair<const char *, std::pair<int, const char *>> kMonthEnds[] = {
        {"げつまつ", {0, "今月末"}},   {"こんげつまつ", {0, "今月末"}},
        {"らいげつまつ", {1, "来月末"}}, {"せんげつまつ", {-1, "先月末"}}};
    for (const auto &[name, month] : kMonthEnds) {
        if (key == name) {
            const auto wanted = today.year() / today.month() + chrono::months(month.first);
            return dayForms(chrono::sys_days(wanted / chrono::last), month.second);
        }
    }
    return yearCandidates(key);
}

std::vector<Computed> unitCandidates(std::string_view text) {
    if (text.empty() || text.size() > 32) {
        return {};
    }
    // The number.
    size_t end = 0;
    double value = 0.0, scale = 1.0;
    bool point = false, digit = false;
    for (; end < text.size(); ++end) {
        const char c = text[end];
        if (isDigit(c)) {
            digit = true;
            value = value * 10.0 + (c - '0');
            scale *= point ? 10.0 : 1.0;
        } else if (c == '.' && digit && !point) {
            point = true;
        } else {
            break;
        }
    }
    if (!digit || end == text.size() || text[end - 1] == '.') {
        return {};
    }
    value /= scale;
    std::string unit(text.substr(end));
    for (char &c : unit) {
        if (c >= 'A' && c <= 'Z') {
            c = static_cast<char>(c - 'A' + 'a');
        }
    }
    struct Conversion {
        const char *from;
        const char *shown;
        double factor;
        const char *to;
    };
    static constexpr Conversion kConversions[] = {
        {"km", "km", 1000, "m"},       {"km", "km", 1 / 1.609344, "mi"},
        {"m", "m", 100, "cm"},         {"m", "m", 1 / 0.3048, "ft"},
        {"cm", "cm", 0.01, "m"},       {"cm", "cm", 1 / 2.54, "in"},
        {"mm", "mm", 0.1, "cm"},       {"mm", "mm", 1 / 25.4, "in"},
        {"in", "in", 2.54, "cm"},      {"inch", "in", 2.54, "cm"},
        {"ft", "ft", 0.3048, "m"},     {"ft", "ft", 30.48, "cm"},
        {"yd", "yd", 0.9144, "m"},     {"mi", "mi", 1.609344, "km"},
        {"mile", "mi", 1.609344, "km"},
        {"t", "t", 1000, "kg"},        {"kg", "kg", 1000, "g"},
        {"kg", "kg", 1 / 0.45359237, "lb"}, {"g", "g", 0.001, "kg"},
        {"g", "g", 1 / 28.349523125, "oz"}, {"mg", "mg", 0.001, "g"},
        {"lb", "lb", 0.45359237, "kg"}, {"oz", "oz", 28.349523125, "g"},
        {"l", "L", 1000, "mL"},        {"l", "L", 1 / 3.785411784, "gal"},
        {"ml", "mL", 0.001, "L"},      {"cc", "cc", 0.001, "L"},
        {"gal", "gal", 3.785411784, "L"},
        {"tb", "TB", 1000, "GB"},      {"tb", "TB", 1024, "GB"},
        {"gb", "GB", 1000, "MB"},      {"gb", "GB", 1024, "MB"},
        {"mb", "MB", 1000, "KB"},      {"mb", "MB", 1024, "KB"},
        {"kb", "KB", 1000, "B"},       {"kb", "KB", 1024, "B"},
        {"つぼ", "坪", 400.0 / 121.0, "㎡"},
        {"へいべい", "㎡", 121.0 / 400.0, "坪"},
        {"へいほうめーとる", "㎡", 121.0 / 400.0, "坪"},
        {"へくたーる", "ヘクタール", 10000, "㎡"},
        {"まいる", "マイル", 1.609344, "km"},
        {"いんち", "インチ", 2.54, "cm"},
        {"ふぃーと", "フィート", 0.3048, "m"},
        {"ぽんど", "ポンド", 0.45359237, "kg"},
        {"おんす", "オンス", 28.349523125, "g"},
        {"がろん", "ガロン", 3.785411784, "L"},
    };
    // Four significant digits, and no fewer than the whole number has.
    auto rounded = [](double v) {
        const double size = std::fabs(v);
        if (size == 0.0) {
            return formatValue(0.0);
        }
        const double exact = std::round(size * 1e6) / 1e6;
        if (exact == std::floor(exact) && size >= 1.0) {
            return formatValue(std::copysign(exact, v));
        }
        const int digits = std::max(0, 3 - static_cast<int>(std::floor(std::log10(size))));
        const double power = std::pow(10.0, std::min(digits, 12));
        return formatValue(std::round(v * power) / power);
    };
    const std::string amount = formatValue(value);
    std::vector<Computed> out;
    auto add = [&](double result, const char *to, const std::string &from) {
        if (const std::string number = rounded(result); !number.empty() && number != "0") {
            out.push_back({number + to, from});
        }
    };
    if (unit == "c" || unit == "f") {
        const bool celsius = unit == "c";
        const std::string result = rounded(celsius ? value * 1.8 + 32.0 : (value - 32.0) / 1.8);
        if (!result.empty()) {
            out.push_back({result + (celsius ? "°F" : "℃"), amount + (celsius ? "℃" : "°F")});
        }
        return out;
    }
    for (const auto &c : kConversions) {
        if (unit == c.from) {
            add(value * c.factor, c.to, amount + c.shown);
        }
    }
    return out;
}

std::optional<std::string> expandTemplate(const std::string &text, const std::tm &now) {
    if (text.find('{') == std::string::npos) {
        return std::nullopt;
    }
    const chrono::year_month_day today = dayOf(now);
    const chrono::sys_days at = today;
    const std::string y = number(now.tm_year + 1900);
    const std::string m = number(now.tm_mon + 1), d = number(now.tm_mday);
    const std::string mm = number(now.tm_mon + 1, 2), dd = number(now.tm_mday, 2);
    const std::pair<const char *, std::string> values[] = {
        {"{date}", y + "/" + mm + "/" + dd},
        {"{date:/}", y + "/" + mm + "/" + dd},
        {"{date:-}", y + "-" + mm + "-" + dd},
        {"{date:年}", y + "年" + m + "月" + d + "日"},
        {"{date:和}", era(today) + m + "月" + d + "日"},
        {"{time}", number(now.tm_hour, 2) + ":" + number(now.tm_min, 2)},
        {"{year}", y},
        {"{month}", m},
        {"{day}", d},
        {"{weekday}", kWeekdays[chrono::weekday(at).c_encoding()]},
        {"{br}", "\n"},
    };
    std::string out;
    bool any = false;
    for (size_t i = 0; i < text.size();) {
        bool found = false;
        if (text[i] == '{') {
            for (const auto &[name, value] : values) {
                const std::string_view key = name;
                if (text.compare(i, key.size(), key) == 0) {
                    out += value;
                    i += key.size();
                    found = any = true;
                    break;
                }
            }
        }
        if (!found) {
            out += text[i++];
        }
    }
    return any ? std::optional<std::string>(std::move(out)) : std::nullopt;
}

std::vector<Computed> calculatorCandidates(std::u32string_view reading) {
    const std::string text = toAscii(reading);
    if (text.size() < 2 || text.back() != '=') {
        return {};
    }
    const auto value = Parser(std::string_view(text).substr(0, text.size() - 1)).parse();
    const std::string result = value ? formatValue(*value) : std::string();
    if (result.empty()) {
        return {};
    }
    std::vector<Computed> out = {{result, "計算結果"}};
    const size_t sign = result[0] == '-' ? 1 : 0;
    const size_t point = std::min(result.find('.'), result.size());
    if (point - sign > 3) {
        out.push_back({result.substr(0, sign) + grouped(result.substr(sign, point - sign)) +
                           result.substr(point),
                       "計算結果"});
    }
    out.push_back({text + result, "式と計算結果"});
    return out;
}

size_t missingBrackets(std::u32string_view reading) {
    constexpr size_t kMaxBrackets = 8;
    const std::string text = toAscii(reading);
    if (text.empty() || text.back() != '=') {
        return 0;
    }
    int depth = 0, lowest = 0;
    for (const char c : text) {
        depth += c == '(' ? 1 : c == ')' ? -1 : 0;
        lowest = std::min(lowest, depth);
    }
    const auto missing = static_cast<size_t>(-lowest);
    if (missing == 0 || missing > kMaxBrackets ||
        calculatorCandidates(std::u32string(missing, U'(') + std::u32string(reading)).empty()) {
        return 0;
    }
    return missing;
}

std::vector<Computed> numberCandidates(std::u32string_view reading) {
    const std::string text = toAscii(reading);
    const size_t point = std::min(text.find('.'), text.size());
    const std::string whole = text.substr(0, point);
    if (!allDigits(whole) ||
        (point != text.size() && !allDigits(std::string_view(text).substr(point + 1)))) {
        return {};
    }
    const std::string wide = toU8(toFullWidthAscii(toU32(text)));
    if (point != text.size()) {
        return {{text, "小数"}, {wide, "全角"}}; // typed as 3。14
    }
    std::vector<Computed> out;
    if (whole.size() == 1 || whole[0] != '0') {
        if (whole.size() > 3) {
            out.push_back({grouped(whole), "桁区切り"});
        }
        if (const std::string kanji = kanjiNumber(whole); !kanji.empty()) {
            out.push_back({kanji, "漢数字"});
        }
    }
    std::u32string plain;
    for (const char c : whole) {
        plain += kDigits[c - '0'];
    }
    out.push_back({toU8(plain), "漢数字"});
    out.push_back({wide, "全角"});
    return out;
}

std::string postalCode(std::u32string_view reading) {
    std::string text = toAscii(reading);
    if (text.size() == 8 && text[3] == '-') {
        text.erase(3, 1);
    }
    return text.size() == 7 && allDigits(text) ? text : std::string();
}

std::tm localTime() {
    const std::time_t now = std::time(nullptr);
    std::tm out{};
#ifdef _WIN32
    localtime_s(&out, &now);
#else
    localtime_r(&now, &out);
#endif
    return out;
}

} // namespace aster
