#include "computed.h"

#include "holidays.h"
#include "kana.h"
#include "utf8.h"
#include "worldtime.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <iterator>
#include <optional>
#include <random>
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
            std::u32string_view(U"+-*/().,=^%:").find(c) == std::u32string_view::npos) {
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
        const bool percents = percent_; // (10%+5% is 15%)
        while (!failed_) {
            const bool less = at_ < text_.size() && text_[at_] == '-';
            if (!take('+') && !take('-')) {
                break;
            }
            ++operators_;
            const double other = product();
            // (1200+10%: of what there is, as a pocket calculator has it.)
            value += (less ? -other : other) * (percent_ && !percents ? value : 1.0);
        }
        return value;
    }
    double product() {
        double value = factor();
        while (!failed_) {
            const bool divides = at_ < text_.size() && text_[at_] == '/';
            if (!take('*') && !take('/')) {
                return value; // (and percent_ is that of the only factor)
            }
            ++operators_;
            const double other = factor();
            percent_ = false;
            if (divides && other == 0.0) {
                failed_ = true;
                return 0.0;
            }
            value = divides ? value / other : value * other;
        }
        return value;
    }
    double factor() {
        if (take('-')) {
            return -power();
        }
        take('+');
        return power();
    }
    double power() {
        double value = primary();
        percent_ = false;
        if (take('%')) {
            ++operators_;
            value /= 100.0;
            percent_ = true;
        }
        if (take('^')) {
            ++operators_;
            value = std::pow(value, factor());
            percent_ = false;
        }
        return value;
    }
    double primary() {
        // 0xff, 0b101.
        if (const auto base = text_.substr(at_, 2); base == "0x" || base == "0X" || base == "0b" || base == "0B") {
            const int of = base[1] == 'x' || base[1] == 'X' ? 16 : 2;
            at_ += 2;
            double value = 0.0;
            size_t digits = 0;
            for (; at_ < text_.size(); ++at_, ++digits) {
                const char c = text_[at_];
                const int digit = c >= '0' && c <= '9'   ? c - '0'
                                  : c >= 'a' && c <= 'f' ? c - 'a' + 10
                                  : c >= 'A' && c <= 'F' ? c - 'A' + 10
                                                         : of;
                if (digit >= of) {
                    break;
                }
                value = value * of + digit;
            }
            failed_ = failed_ || digits == 0;
            ++operators_; // (one alone is worth telling)
            return value;
        }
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
    bool percent_ = false; // the last operand was just 10%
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
    static constexpr std::string_view kDate = "date";
    std::vector<Computed> out = {
        {number(y) + "/" + number(m, 2) + "/" + number(d, 2), comment, kDate, "y/m/d"},
        {number(y) + "-" + number(m, 2) + "-" + number(d, 2), comment, kDate, "y-m-d"},
        {monthDay + "（" + kWeekdays[chrono::weekday(at).c_encoding()] + "）", comment, kDate,
         "m月d日（曜）"},
        {number(y) + "年" + monthDay, comment, kDate, "y年m月d日"},
    };
    if (const std::string e = era(day); !e.empty()) {
        out.push_back({e + monthDay, comment, kDate, "和暦"});
    }
    out.push_back({monthDay, comment, kDate, "m月d日"});
    return out;
}

std::vector<Computed> timeForms(int hour, int minute, const std::string &comment) {
    const std::string minutes = number(minute) + "分";
    return {{number(hour, 2) + ":" + number(minute, 2), comment, "time", "h:m"},
            {number(hour) + "時" + minutes, comment, "time", "h時m分"},
            {(hour < 12 ? "午前" : "午後") + number(hour % 12) + "時" + minutes, comment, "time",
             "午後h時m分"}};
}

// (Of those that begin alike, the longest first.)
constexpr std::pair<const char *, std::pair<int, const char *>> kDayNames[] = {
    {"きょう", {0, "今日"}},      {"ほんじつ", {0, "本日"}},
    {"あした", {1, "明日"}},      {"あす", {1, "明日"}},
    {"みょうにち", {1, "明日"}},  {"あさって", {2, "明後日"}},
    {"みょうごにち", {2, "明後日"}}, {"しあさって", {3, "明々後日"}},
    {"きのう", {-1, "昨日"}},     {"さくじつ", {-1, "昨日"}},
    {"おととい", {-2, "一昨日"}}, {"おとつい", {-2, "一昨日"}},
    {"いっさくじつ", {-2, "一昨日"}}, {"さきおととい", {-3, "一昨々日"}}};

} // namespace

std::vector<Computed> dateCandidates(std::u32string_view reading, const std::tm &now) {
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

    for (const auto &[name, day] : kDayNames) {
        if (key == name) {
            return dayForms(at + chrono::days(day.first), day.second);
        }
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
        std::vector<Computed> out = {
            {number(y) + "年" + number(m) + "月", comment, "month", "y年m月"},
            {number(y) + "/" + number(m, 2), comment, "month", "y/m"},
            {number(m) + "月", comment, "month", "m月"}};
        if (const std::string e = era(month / 1); !e.empty()) {
            out.push_back({e + number(m) + "月", comment, "month", "和暦"});
        }
        return out;
    }
    if (const auto it = years.find(key); it != years.end()) {
        const std::string comment = it->second.second;
        const chrono::year year = today.year() + chrono::years(it->second.first);
        std::vector<Computed> out = {
            {number(static_cast<int>(year)) + "年", comment, "year", "y年"}};
        // A year is named after the era it ends in (2019: 令和元年).
        if (const std::string e = era(year / 12 / 31); !e.empty()) {
            out.push_back({e, comment, "year", "和暦"});
        }
        return out;
    }
    if (key == "いま" || key == "じこく") {
        return timeForms(now.tm_hour, now.tm_min, "現在の時刻");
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
std::optional<int> takeDigits(std::string_view &text, int *digits = nullptr) {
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
    if (digits) {
        *digits = count;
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
            out.push_back({year, name, "era", "other"});
            out.push_back({name + "（" + year + "）", "和暦と西暦", "era", "both"});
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
                out.push_back({name, western, "era", "other"});
                if (out.size() == 1) {
                    out.push_back({western + "（" + name + "）", "西暦と和暦", "era", "both"});
                }
            }
        }
    }
    return out;
}

// 来週の月曜日 at the start: the day, and how it is called.
std::optional<std::pair<chrono::sys_days, std::string>> takeDayOfWeek(std::string_view &text,
                                                                      chrono::sys_days at) {
    static const std::pair<const char *, std::pair<int, const char *>> kWeeks[] = {
        {"こんしゅう", {0, "今週"}},   {"らいしゅう", {1, "来週"}}, {"さらいしゅう", {2, "再来週"}},
        {"せんせんしゅう", {-2, "先々週"}}, {"せんしゅう", {-1, "先週"}}};
    static const char *const kDays[] = {"にちよう", "げつよう", "かよう", "すいよう",
                                        "もくよう", "きんよう", "どよう"};
    std::string_view rest = text;
    for (const auto &[name, week] : kWeeks) {
        if (!take(rest, name)) {
            continue;
        }
        take(rest, "の");
        for (int d = 0; d < 7; ++d) {
            if (take(rest, kDays[d])) {
                take(rest, "び");
                text = rest;
                // Weeks start on Monday.
                const int fromMonday = static_cast<int>(chrono::weekday(at).iso_encoding()) - 1;
                const int wanted = (d + 6) % 7;
                return std::pair{at + chrono::days(7 * week.first - fromMonday + wanted),
                                 std::string(week.second) + "の" + kWeekdays[d] + "曜日"};
            }
        }
        return std::nullopt;
    }
    for (int d = 0; d < 7; ++d) {
        if (take(rest, kDays[d])) { // the next one, today included
            take(rest, "び");
            text = rest;
            const chrono::days ahead = chrono::weekday(static_cast<unsigned>(d)) - chrono::weekday(at);
            return std::pair{at + ahead, std::string(kWeekdays[d]) + "曜日"};
        }
    }
    return std::nullopt;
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

    text = key;
    if (const auto day = takeDayOfWeek(text, at); day && text.empty() && key.find("しゅう") != std::string::npos) {
        return dayForms(day->first, day->second); // (a day alone is one of dateCandidates)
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

namespace {

// A month and a day in digits at the start, with or without the year: 12/25,
// 2026/12/25, 2026-12-25, 12がつ25にち. Without it, it is the year in which the day is
// nearest to today, or the next one (`ahead`).
std::optional<chrono::sys_days> takeDay(std::string_view &text, chrono::sys_days today,
                                        bool ahead) {
    // What follows the year, the month and the day.
    static constexpr std::string_view kWays[][3] = {
        {"/", "/", ""},   {"・", "・", ""}, {"／", "／", ""},
        {"-", "-", ""},   {"ー", "ー", ""}, {"ねん", "がつ", "にち"}};
    for (const auto &[afterYear, afterMonth, afterDay] : kWays) {
        std::string_view rest = text;
        int digits = 0;
        std::optional<int> year, month = takeDigits(rest, &digits);
        if (digits == 4) {
            year = month;
            if (!take(rest, afterYear)) {
                continue;
            }
            month = takeDigits(rest);
        } else if (afterMonth == "-" || afterMonth == "ー") {
            continue; // 3-4 is none
        }
        if (!month || !take(rest, afterMonth)) {
            continue;
        }
        const auto day = takeDigits(rest);
        if (!day || !take(rest, afterDay) || *month < 1 || *month > 12 || *day < 1 || *day > 31) {
            continue;
        }
        auto in = [&](int y) {
            return chrono::year(y) / *month / *day;
        };
        std::optional<chrono::sys_days> found;
        const int now = static_cast<int>(chrono::year_month_day(today).year());
        // (February 29 is not in every year.)
        for (int y = year.value_or(now - 8); y <= year.value_or(now + 8); ++y) {
            if (!in(y).ok() || (ahead && !year && chrono::sys_days(in(y)) < today)) {
                continue;
            }
            const chrono::sys_days one = in(y);
            if (!found || chrono::abs(one - today) < chrono::abs(*found - today)) {
                found = one;
            }
        }
        if (found) {
            text = rest;
        }
        return found;
    }
    return std::nullopt;
}

// A number below 100 at the start, in digits or as it reads (さんじゅうご).
std::optional<int> takeNumber(std::string_view &text) {
    if (const auto digits = takeDigits(text)) {
        return digits;
    }
    auto one = [](std::string_view &rest) {
        for (const auto &[name, value] : kNumbers) {
            if (value < 10 && take(rest, name)) {
                return value;
            }
        }
        return take(rest, "く") ? 9 : 0;
    };
    int value = one(text);
    if (take(text, "じゅう") || take(text, "じゅっ") || take(text, "じっ")) {
        value = std::max(value, 1) * 10;
        value += one(text);
    }
    return value > 0 ? std::optional<int>(value) : std::nullopt;
}

// 14:35 at the start, in minutes. The hours of a night go on after 24 (25:30).
std::optional<int> takeClock(std::string_view &text) {
    std::string_view rest = text;
    int digits = 0;
    const auto hour = takeDigits(rest, &digits);
    if (!hour || digits > 2 || *hour > 29 || (!take(rest, ":") && !take(rest, "："))) {
        return std::nullopt;
    }
    const auto minute = takeDigits(rest, &digits);
    if (!minute || digits != 2 || *minute > 59) {
        return std::nullopt;
    }
    text = rest;
    return *hour * 60 + *minute;
}

std::string clock(int minutes) { return number(minutes / 60) + ":" + number(minutes % 60, 2); }

// 65 → 1時間5分, 65分, 1:05.
std::vector<Computed> durationForms(int minutes, const std::string &comment) {
    static constexpr std::string_view kDuration = "duration";
    const int hours = minutes / 60, rest = minutes % 60;
    std::vector<Computed> out;
    if (hours > 0) {
        out.push_back({number(hours) + "時間" + (rest > 0 ? number(rest) + "分" : ""), comment,
                       kDuration, "h時間m分"});
    }
    out.push_back({number(minutes) + "分", comment, kDuration, "m分"});
    out.push_back({clock(minutes), comment, kDuration, "h:m"});
    if (minutes % 3 == 0) { // (it takes no more than two decimals)
        out.push_back({formatValue(minutes / 60.0) + "時間", comment, kDuration, "h.h時間"});
    }
    return out;
}

} // namespace

std::vector<Computed> typedDateCandidates(std::u32string_view reading, const std::tm &now) {
    constexpr size_t kMaxLength = 24;
    if (reading.size() > kMaxLength) {
        return {};
    }
    const std::string key = toU8(reading);
    const chrono::sys_days at = dayOf(now);
    std::string_view text = key;
    if (const auto day = takeDay(text, at, true); day && text == "まで") {
        const int days = static_cast<int>((*day - at).count());
        const std::string comment = dayForms(*day, "")[2].text + "まで";
        if (days < 0) {
            return {};
        }
        if (days == 0) {
            return {{"今日まで", comment}, {"本日まで", comment}};
        }
        std::vector<Computed> out = {
            {"あと" + number(days) + "日", comment, "until", "あと"},
            {"残り" + number(days) + "日", comment, "until", "残り"}};
        constexpr int kMaxDays = 2 * 366; // (nobody plans further than that by working days)
        if (days <= kMaxDays) {
            if (const auto work = workingDaysUntil(at, *day); work && work->count > 0) {
                out.push_back({"あと" + number(work->count) + "営業日",
                               comment + (work->overNewYear ? "（12/29〜1/3 も除く）" : ""),
                               "until", "営業日"});
            }
        }
        return out;
    }
    text = key;
    const auto day = takeDay(text, at, false);
    if (!day || !text.empty() || key.find("にち") != std::string::npos) {
        return {}; // (12がつ25にち becomes 12月25日 anyway)
    }
    const int days = static_cast<int>((*day - at).count());
    auto forms = dayForms(*day, days == 0  ? "今日"
                                : days > 0 ? number(days) + "日後"
                                           : number(-days) + "日前");
    // 12月25日 is what 12/25 is written for, and 12月25日（金）.
    std::rotate(forms.begin(), forms.end() - 1, forms.end());
    std::rotate(forms.begin() + 1, forms.begin() + 3, forms.begin() + 4);
    forms.erase(std::remove_if(forms.begin(), forms.end(),
                               [&](const Computed &form) { return form.text == key; }),
                forms.end());
    return forms;
}

std::vector<Computed> timeCandidates(std::u32string_view reading, const std::tm &now) {
    constexpr size_t kMaxLength = 24;
    if (reading.size() > kMaxLength) {
        return {};
    }
    const std::string key = toU8(katakanaToHiragana(reading));
    std::string_view text = key;
    if (const auto from = takeClock(text)) {
        bool between = false;
        for (const char *dash : {"-", "ー", "−", "–", "〜", "～", "~", "から"}) {
            between = between || take(text, dash);
        }
        const auto to = between ? takeClock(text) : std::nullopt;
        if (!to || (!text.empty() && text != "まで") || *to == *from) {
            return {};
        }
        constexpr int kDay = 24 * 60;
        const bool next = *to < *from;
        return durationForms(*to - *from + (next ? kDay : 0),
                             clock(*from) + "〜" + (next ? "翌" : "") + clock(*to));
    }
    // 1じかん30ぷんご, 1じかんはんまえ
    int minutes = 0;
    std::string told;
    std::string_view rest = text;
    if (const auto hours = takeNumber(rest); hours && take(rest, "じかん")) {
        text = rest;
        minutes = *hours * 60;
        told = number(*hours) + "時間";
        if (take(text, "はん")) {
            minutes += 30;
            told += "半";
        }
    }
    rest = text;
    if (const auto some = takeNumber(rest);
        some && (take(rest, "ふん") || take(rest, "ぷん")) &&
        (told.empty() || (*some < 60 && told.find("半") == std::string::npos))) {
        text = rest;
        minutes += *some;
        told += number(*some) + "分";
    }
    const int sign = text == "ご" ? 1 : text == "まえ" ? -1 : 0;
    if (sign == 0 || minutes == 0) {
        return {};
    }
    const chrono::sys_days today = dayOf(now);
    const auto at = today + chrono::minutes(now.tm_hour * 60 + now.tm_min + sign * minutes);
    const auto day = chrono::floor<chrono::days>(at);
    const int left = static_cast<int>((at - day).count());
    std::string comment = told + (sign > 0 ? "後" : "前");
    if (const auto days = (day - today).count(); days != 0) {
        const chrono::year_month_day date(day);
        comment += days == 1    ? "（明日）"
                   : days == -1 ? "（昨日）"
                                : "（" + number(static_cast<int>(static_cast<unsigned>(date.month()))) +
                                      "/" + number(static_cast<int>(static_cast<unsigned>(date.day()))) +
                                      "）";
    }
    return timeForms(left / 60, left % 60, comment);
}

namespace {

// 21じはん, ごご3じ15ふん or 21:30 at the start, in minutes. (Not the 12 of 午前 and 午後,
// which people mean differently.)
std::optional<int> takeTimeOfDay(std::string_view &text) {
    static constexpr std::pair<const char *, int> kParts[] = {
        {"ごぜん", 0}, {"あさの", 0}, {"あさ", 0},     {"ごご", 12},       {"よるの", 12},
        {"よる", 12},  {"ゆうがたの", 12}, {"ゆうがた", 12}, {"おひるの", 12}, {"ひるの", 12}};
    if (take(text, "しょうご")) {
        return 12 * 60;
    }
    std::string_view rest = text;
    int later = -1; // hours, if a part of the day is told
    for (const auto &[name, hours] : kParts) {
        if (take(rest, name)) {
            later = hours;
            break;
        }
    }
    int minutes = 0;
    if (const auto shown = takeClock(rest)) {
        minutes = *shown;
    } else {
        const bool zero = take(rest, "れい");
        const auto hour = zero ? std::optional<int>(0) : takeNumber(rest);
        if (!hour || *hour > 29 || !take(rest, "じ") || rest.starts_with("かん")) {
            return std::nullopt;
        }
        minutes = *hour * 60;
        if (take(rest, "はん")) {
            minutes += 30;
        } else if (std::string_view some = rest; !some.empty()) {
            const auto more = takeNumber(some);
            if (more && *more < 60 && (take(some, "ふん") || take(some, "ぷん"))) {
                rest = some;
                minutes += *more;
            }
        }
    }
    if (later >= 0) {
        if (minutes >= 12 * 60) {
            return std::nullopt;
        }
        minutes += later * 60;
    }
    text = rest;
    return minutes;
}

// The clock of this computer at a moment, and back.
std::tm hereAt(std::time_t at) {
    std::tm out{};
#ifdef _WIN32
    localtime_s(&out, &at);
#else
    localtime_r(&at, &out);
#endif
    return out;
}

std::time_t momentHere(chrono::sys_days day, int minutes) {
    const chrono::year_month_day date(day);
    std::tm local{};
    local.tm_year = static_cast<int>(date.year()) - 1900;
    local.tm_mon = static_cast<int>(static_cast<unsigned>(date.month())) - 1;
    local.tm_mday = static_cast<int>(static_cast<unsigned>(date.day()));
    local.tm_min = minutes;
    local.tm_isdst = -1;
    return std::mktime(&local);
}

// A day that is told, not later than what follows it: あした, らいしゅうのげつようび, 3にちご, 12/25.
std::optional<std::pair<chrono::sys_days, std::string>> takeAnyDay(std::string_view &text,
                                                                   chrono::sys_days at) {
    for (const auto &[name, day] : kDayNames) {
        if (take(text, name)) {
            return std::pair{at + chrono::days(day.first), std::string(day.second)};
        }
    }
    if (const auto day = takeDayOfWeek(text, at)) {
        return day;
    }
    std::string_view rest = text;
    if (const auto span = takeSpan(rest);
        span && span->first < 1000 && (span->second == Span::Day || span->second == Span::Week)) {
        const bool after = take(rest, "ご");
        if (after || take(rest, "まえ")) {
            const int days = span->first * (span->second == Span::Week ? 7 : 1);
            text = rest;
            return std::pair{at + chrono::days(after ? days : -days),
                             number(span->first) + (span->second == Span::Week ? "週間" : "日") +
                                 (after ? "後" : "前")};
        }
    }
    if (const auto day = takeDay(text, at, false)) {
        return std::pair{*day, std::string()};
    }
    return std::nullopt;
}

// 21時, or 21時30分.
std::string hours(int minutes) {
    return number(minutes / 60) + "時" + (minutes % 60 != 0 ? number(minutes % 60) + "分" : "");
}

} // namespace

std::vector<Computed> momentCandidates(std::u32string_view reading, const std::tm &now,
                                       bool discord) {
    constexpr size_t kMaxLength = 32;
    if (reading.size() > kMaxLength) {
        return {};
    }
    const std::string key = toU8(katakanaToHiragana(reading));
    std::string_view text = key;
    auto day = takeAnyDay(text, dayOf(now));
    if (!day) {
        return {};
    }
    while (take(text, "の") || take(text, "、") || take(text, " ") || take(text, "　")) {
    }
    const auto told = takeTimeOfDay(text);
    if (!told || !text.empty()) {
        return {};
    }
    // (25時 is of the next day.)
    constexpr int kDay = 24 * 60;
    const chrono::sys_days on = day->first + chrono::days(*told / kDay);
    const int minutes = *told % kDay;
    const auto forms = dayForms(on, day->second);
    const std::string clock = number(minutes / 60, 2) + ":" + number(minutes % 60, 2);
    static constexpr std::string_view kMoment = "moment";
    const std::string &comment = forms[0].comment;
    std::vector<Computed> out = {
        {forms[0].text + " " + clock, comment, kMoment, "y/m/d h:m"},
        {forms[2].text + hours(minutes), comment, kMoment, "m月d日（曜）h時"},
        {forms[2].text + clock, comment, kMoment, "m月d日（曜）h:m"},
        {forms[3].text + " " + clock, comment, kMoment, "y年m月d日 h:m"},
        {forms[1].text + "T" + clock, comment, kMoment, "y-m-dTh:m"}};
    if (discord) {
        if (const std::time_t at = momentHere(on, minutes); at > 0) {
            const std::string seconds = std::to_string(static_cast<long long>(at));
            const std::string when = forms[2].text + clock;
            out.insert(out.begin() + 1,
                       {{"<t:" + seconds + ":F>", "Discord の日時: " + when, kMoment, "<t:F>"},
                        {"<t:" + seconds + ":R>", "Discord の「3 時間後」など: " + when, kMoment, "<t:R>"}});
        }
    }
    return out;
}

std::vector<Computed> worldTimeCandidates(std::u32string_view reading, const std::tm &now) {
    constexpr size_t kMaxLength = 32;
    if (reading.size() > kMaxLength) {
        return {};
    }
    const std::string key = toU8(katakanaToHiragana(reading));
    std::string_view text = key;
    const auto place = takeWorldPlace(text);
    if (!place) {
        return {};
    }
    const std::time_t moment = momentHere(dayOf(now), now.tm_hour * 60 + now.tm_min);
    if (moment <= 0) {
        return {};
    }
    const chrono::sys_seconds at{chrono::seconds(moment)};
    const auto there = at + chrono::minutes(worldOffset(*place, at));
    const auto dayThere = chrono::floor<chrono::days>(there);
    auto minutesOf = [](auto time) {
        return static_cast<int>(
            chrono::floor<chrono::minutes>(time - chrono::floor<chrono::days>(time)).count());
    };
    if (text == "のいま" || text == "のじこく" || text == "のじかん" || text == "じかん") {
        const int minutes = minutesOf(there);
        const std::string date = dayForms(dayThere, "")[2].text;
        auto out = timeForms(minutes / 60, minutes % 60, place->name + "の今（" + date + "）");
        out.push_back({date + number(minutes / 60, 2) + ":" + number(minutes % 60, 2),
                       place->name + "の今", "moment", "m月d日（曜）h:m"});
        return out;
    }
    take(text, "じかん");
    if (!take(text, "の")) {
        return {};
    }
    // A time there: of today, as they have it, or of the day that is told.
    chrono::sys_days day = dayThere;
    if (std::string_view rest = text; true) {
        if (const auto told = takeAnyDay(rest, dayThere)) {
            take(rest, "の");
            day = told->first;
            text = rest;
        }
    }
    const auto minutes = takeTimeOfDay(text);
    if (!minutes || !text.empty()) {
        return {};
    }
    const auto meant = worldMoment(*place, chrono::sys_seconds(day) + chrono::minutes(*minutes));
    const std::tm here = hereAt(static_cast<std::time_t>(meant.time_since_epoch().count()));
    if (here.tm_hour * 60 + here.tm_min == *minutes % (24 * 60)) {
        return {}; // (the clocks are the same here)
    }
    const chrono::sys_days dayHere = dayOf(here);
    const auto apart = (dayHere - day).count();
    const std::string comment = place->name + "の" + hours(*minutes) + "は、こちらの" +
                                (apart == 0   ? ""
                                 : apart == 1 ? "翌日"
                                 : apart < 0  ? "前日"
                                              : "翌々日") +
                                hours(here.tm_hour * 60 + here.tm_min);
    auto out = timeForms(here.tm_hour, here.tm_min, comment);
    out.push_back({dayForms(dayHere, "")[2].text + number(here.tm_hour, 2) + ":" + number(here.tm_min, 2),
                   comment, "moment", "m月d日（曜）h:m"});
    return out;
}

std::vector<Computed> ageCandidates(std::u32string_view reading, const std::tm &now) {
    constexpr size_t kMaxLength = 24;
    if (reading.size() > kMaxLength) {
        return {};
    }
    const std::string key = toU8(katakanaToHiragana(reading));
    const chrono::year_month_day today = dayOf(now);
    const int thisYear = static_cast<int>(today.year());
    std::string_view text = key;
    int digits = 0;
    {
        std::string_view rest = text;
        takeDigits(rest, &digits);
    }
    if (std::string_view rest = text; digits == 4) { // 1985/6/1うまれ
        if (const auto born = takeDay(rest, chrono::sys_days(today), false); born && rest == "うまれ") {
            const chrono::year_month_day day(*born);
            const bool before = today.month() / today.day() < day.month() / day.day();
            const int age = thisYear - static_cast<int>(day.year()) - (before ? 1 : 0);
            std::vector<Computed> out;
            if (age >= 0 && age <= 150) {
                out.push_back({number(age) + "歳", dayForms(*born, "")[3].text + "生まれ", "age", "歳"});
            }
            return out;
        }
    }
    // The year, in either calendar, or by its name.
    std::optional<int> year;
    std::string name;
    static constexpr std::pair<const char *, int> kYears[] = {
        {"ことし", 0}, {"らいねん", 1}, {"さらいねん", 2}, {"きょねん", -1}, {"おととし", -2}};
    for (const auto &[told, offset] : kYears) {
        if (!year && take(text, told)) {
            year = thisYear + offset;
        }
    }
    for (const auto &era : kEras) {
        std::string_view rest = text;
        if (year || !take(rest, era.reading)) {
            continue;
        }
        const bool first = take(rest, "がん");
        const auto count = first ? std::optional<int>(1) : takeDigits(rest);
        if (count && *count > 0 && era.first + *count - 1 <= era.last && take(rest, "ねん")) {
            year = era.first + *count - 1;
            name = std::string(era.name) + (*count == 1 ? "元" : number(*count)) + "年";
            text = rest;
        }
    }
    if (std::string_view rest = text; !year) {
        const auto western = takeDigits(rest);
        if (!western || digits != 4 || !take(rest, "ねん")) {
            return {};
        }
        year = western;
        text = rest;
    }
    if (name.empty()) {
        name = number(*year) + "年";
    }
    if (text == "うまれ") {
        const int age = thisYear - *year;
        if (age < 0 || age > 150) {
            return {};
        }
        std::vector<Computed> out = {{number(age) + "歳", name + "生まれ、今年の誕生日の後", "age", "歳"}};
        if (age > 0) {
            out.push_back({number(age - 1) + "歳", name + "生まれ、今年の誕生日の前", "age", "歳"});
        }
        return out;
    }
    if (text == "のえと" && *year > 3) {
        static constexpr std::tuple<const char *, const char *, const char *> kAnimals[] = {
            {"子", "ねずみ", "ね"}, {"丑", "うし", "うし"},   {"寅", "とら", "とら"},
            {"卯", "うさぎ", "う"}, {"辰", "たつ", "たつ"},   {"巳", "へび", "み"},
            {"午", "うま", "うま"}, {"未", "ひつじ", "ひつじ"}, {"申", "さる", "さる"},
            {"酉", "とり", "とり"}, {"戌", "いぬ", "いぬ"},   {"亥", "いのしし", "い"}};
        static constexpr std::pair<const char *, const char *> kStems[] = {
            {"甲", "きのえ"}, {"乙", "きのと"},   {"丙", "ひのえ"}, {"丁", "ひのと"}, {"戊", "つちのえ"},
            {"己", "つちのと"}, {"庚", "かのえ"}, {"辛", "かのと"}, {"壬", "みずのえ"}, {"癸", "みずのと"}};
        const auto &[kanji, animal, read] = kAnimals[(*year - 4) % 12];
        const auto &[stem, stemRead] = kStems[(*year - 4) % 10];
        const std::string comment = name + "（" + animal + "）";
        return {{kanji, comment, "animal", "未"},
                {std::string(kanji) + "年", comment, "animal", "未年"},
                {std::string(animal) + "年", name, "animal", "ひつじ年"},
                {std::string(stem) + kanji, name + "（" + stemRead + read + "）", "animal", "丁未"}};
    }
    return {};
}

std::vector<Computed> priceCandidates(std::u32string_view reading) {
    constexpr size_t kMaxLength = 32;
    if (reading.size() > kMaxLength) {
        return {};
    }
    const std::string key = toU8(katakanaToHiragana(toFullWidthKana(reading)));
    std::string_view text = key;
    // The price: digits, maybe with commas, and 円.
    std::string digits;
    while (!text.empty()) {
        int one = 0;
        if (std::string_view rest = text; const auto digit = takeDigits(rest, &one)) {
            digits += text.size() - rest.size() == static_cast<size_t>(one)
                          ? std::string(text.substr(0, static_cast<size_t>(one)))
                          : number(*digit, one);
            text = rest;
        } else if (digits.empty() || (!take(text, ",") && !take(text, "、"))) {
            break;
        }
    }
    constexpr size_t kMaxDigits = 12;
    if (digits.empty() || digits.size() > kMaxDigits) {
        return {};
    }
    long long price = 0;
    for (const char c : digits) {
        price = price * 10 + (c - '0');
    }
    const bool yen = take(text, "えん");
    const std::string unit = yen ? "円" : "";
    const std::string shown = grouped(std::to_string(price)) + unit;
    auto forms = [&](long long value, const std::string &comment) {
        const std::string plain = std::to_string(value);
        std::vector<Computed> out = {{grouped(plain) + unit, comment, "price", "1,000円"}};
        if (grouped(plain) != plain) {
            out.push_back({plain + unit, comment, "price", "1000円"});
        }
        return out;
    };
    take(text, "の");
    // The consumption tax.
    const bool with = text == "ぜいこみ", without = text == "ぜいぬき";
    if ((with || without) && price > 0) {
        std::vector<Computed> out;
        for (const int percent : {10, 8}) {
            // (What is less than a yen is left out of the tax. Without it: the price it was put on.)
            const long long value = with ? price * (100 + percent) / 100
                                         : (price * 100 + percent + 99) / (100 + percent);
            const std::string rate = "（" + number(percent) + "%）";
            for (auto &form : forms(value, shown + (with ? "の税込" : "の税抜") + rate)) {
                out.push_back(std::move(form));
            }
        }
        std::stable_partition(out.begin(), out.end(), [](const Computed &form) {
            return form.form == "1,000円";
        });
        return out;
    }
    // 3わり5ぶびき, 20%びき: in thousandths.
    int off = 0;
    std::string told;
    std::string_view rest = text;
    if (const auto tenths = takeNumber(rest); tenths && *tenths < 10 && take(rest, "わり")) {
        off = *tenths * 100;
        told = number(*tenths) + "割";
        if (std::string_view more = rest; const auto hundredths = takeNumber(more)) {
            if (*hundredths < 10 && take(more, "ぶ")) {
                off += *hundredths * 10;
                told += number(*hundredths) + "分";
                rest = more;
            }
        }
    } else if (std::string_view percent = text; const auto count = takeDigits(percent)) {
        if (*count < 100 && (take(percent, "%") || take(percent, "％") || take(percent, "ぱーせんと"))) {
            off = *count * 10;
            told = number(*count) + "%";
            rest = percent;
        }
    }
    const bool reduced = rest == "びき" || rest == "おふ";
    if (off == 0 || (!reduced && !rest.empty())) {
        return {};
    }
    const long long parts = price * (reduced ? 1000 - off : off);
    auto out = forms(parts / 1000, shown + "の" + told + (reduced ? "引き" : "") +
                                       (parts % 1000 != 0 ? "（1 円未満は切り捨て）" : ""));
    return out;
}

namespace {

bool isName(std::string_view text, std::string_view name) {
    return std::equal(text.begin(), text.end(), name.begin(), name.end(), [](char a, char b) {
        return (a >= 'A' && a <= 'Z' ? static_cast<char>(a - 'A' + 'a') : a) == b;
    });
}

} // namespace

std::vector<Computed> unixTimeCandidates(std::string_view text, const std::tm &now) {
    if (!isName(text, "unixtime") && text != "ゆにっくすたいむ") {
        return {};
    }
    std::tm local = now;
    local.tm_isdst = -1;
    const std::time_t seconds = std::mktime(&local);
    if (seconds < 0) {
        return {};
    }
    const std::string value = std::to_string(static_cast<long long>(seconds));
    return {{value, "現在の UNIX 時間（秒）", "unixtime", "s"},
            {value + "000", "現在の UNIX 時間（ミリ秒）", "unixtime", "ms"}};
}

std::vector<Computed> uuidCandidates(std::string_view text) {
    if (!isName(text, "uuid") && text != "ゆーゆーあいでぃー") {
        return {};
    }
    std::random_device random;
    auto make = [&random](int version) {
        unsigned char bytes[16];
        for (unsigned char &byte : bytes) {
            byte = static_cast<unsigned char>(random() & 0xFF);
        }
        if (version == 7) { // begins with the time, in milliseconds
            const auto now = static_cast<std::uint64_t>(
                chrono::duration_cast<chrono::milliseconds>(
                    chrono::system_clock::now().time_since_epoch())
                    .count());
            for (int i = 0; i < 6; ++i) {
                bytes[i] = static_cast<unsigned char>(now >> (8 * (5 - i)));
            }
        }
        bytes[6] = static_cast<unsigned char>((bytes[6] & 0x0F) | (version << 4));
        bytes[8] = static_cast<unsigned char>((bytes[8] & 0x3F) | 0x80);
        static constexpr char kHex[] = "0123456789abcdef";
        std::string out;
        for (int i = 0; i < 16; ++i) {
            if (i == 4 || i == 6 || i == 8 || i == 10) {
                out += '-';
            }
            out += kHex[bytes[i] >> 4];
            out += kHex[bytes[i] & 0x0F];
        }
        return out;
    };
    const std::string plain = make(4);
    std::string upper = plain;
    for (char &c : upper) {
        c = c >= 'a' && c <= 'f' ? static_cast<char>(c - 'a' + 'A') : c;
    }
    return {{plain, "新しい UUID（v4）", "uuid", "v4"},
            {make(7), "新しい UUID（v7、時刻順）", "uuid", "v7"},
            {upper, "新しい UUID（v4、大文字）", "uuid", "V4"}};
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

namespace {

// What stands for a date in a phrase, without its braces: date, date:年, date+7:/, weekday-1,
// date+3営業日, month+1. nullopt: something else.
std::optional<std::string> dateMark(std::string_view mark, const std::tm &now) {
    std::string_view name = mark;
    for (const std::string_view known : {"date", "year", "month", "day", "weekday"}) {
        if (mark.starts_with(known) && (mark.size() == known.size() || mark[known.size()] == '+' ||
                                        mark[known.size()] == '-' || mark[known.size()] == ':')) {
            name = known;
        }
    }
    if (name.size() == mark.size() && name != "date" && name != "year" && name != "month" &&
        name != "day" && name != "weekday") {
        return std::nullopt;
    }
    mark.remove_prefix(name.size());
    chrono::year_month_day day = dayOf(now);
    if (!mark.empty() && mark[0] != ':') {
        const bool back = mark[0] == '-';
        mark.remove_prefix(1);
        const auto count = takeDigits(mark);
        constexpr int kMost = 9999;
        if (!count || *count > kMost) {
            return std::nullopt;
        }
        const int by = back ? -*count : *count;
        const bool inMonths = name == "month" && (mark.empty() || mark[0] == ':');
        const bool inYears = name == "year" && (mark.empty() || mark[0] == ':');
        if (take(mark, "営業日")) {
            const auto found = workingDayFrom(day, by);
            if (!found) {
                return std::nullopt;
            }
            day = found->day;
        } else if (take(mark, "週間") || take(mark, "週")) {
            day = chrono::sys_days(day) + chrono::days(7 * by);
        } else if (inMonths || take(mark, "か月") || take(mark, "ヶ月") || take(mark, "カ月") ||
                   take(mark, "月")) {
            day = monthsFrom(day, by);
        } else if (inYears || take(mark, "年")) {
            day = monthsFrom(day, 12 * by);
        } else {
            take(mark, "日");
            day = chrono::sys_days(day) + chrono::days(by);
        }
    }
    if (!mark.empty() && (!take(mark, ":") || name != "date")) {
        return std::nullopt;
    }
    const int year = static_cast<int>(day.year());
    const unsigned month = static_cast<unsigned>(day.month()), date = static_cast<unsigned>(day.day());
    const std::string short_ = number(static_cast<int>(month)) + "月" + number(static_cast<int>(date)) + "日";
    const std::string weekday = kWeekdays[chrono::weekday(chrono::sys_days(day)).c_encoding()];
    if (name == "year") {
        return number(year);
    }
    if (name == "month") {
        return number(static_cast<int>(month));
    }
    if (name == "day") {
        return number(static_cast<int>(date));
    }
    if (name == "weekday") {
        return weekday;
    }
    if (mark.empty() || mark == "/" || mark == "-") {
        const std::string between = mark == "-" ? "-" : "/";
        return number(year) + between + number(static_cast<int>(month), 2) + between +
               number(static_cast<int>(date), 2);
    }
    if (mark == "年") {
        return number(year) + "年" + short_;
    }
    if (mark == "和") {
        return era(day) + short_;
    }
    if (mark == "月") {
        return short_;
    }
    if (mark == "曜") {
        return short_ + "（" + weekday + "）";
    }
    return std::nullopt;
}

} // namespace

PhraseBlank blankOf(std::string_view written) {
    // (｜ and ＝ do as well: they are what is typed in Japanese.)
    std::string mark(written);
    for (const auto &[wide, narrow] : {std::pair{std::string_view("｜"), "|"}, {std::string_view("＝"), "="}}) {
        for (size_t at = 0; (at = mark.find(wide, at)) != std::string::npos;) {
            mark.replace(at, wide.size(), narrow);
        }
    }
    PhraseBlank blank;
    const size_t equals = mark.find('=');
    blank.name = mark.substr(0, equals);
    for (size_t at = equals; at != mark.npos;) {
        const size_t end = mark.find('|', at + 1);
        blank.choices.push_back(mark.substr(at + 1, end == mark.npos ? end : end - at - 1));
        at = end;
    }
    return blank;
}

std::optional<std::string> expandTemplate(const std::string &text, const std::tm &now,
                                          size_t *behind) {
    if (text.find('{') == std::string::npos) {
        return std::nullopt;
    }
    std::string out;
    std::optional<size_t> caret;
    bool any = false;
    for (size_t i = 0; i < text.size();) {
        bool found = false;
        constexpr std::string_view kCursor = "{cursor}";
        if (text.compare(i, kCursor.size(), kCursor) == 0) {
            caret = caret.value_or(out.size()); // (there is only one)
            i += kCursor.size();
            any = true;
            continue;
        }
        // {?名前} is to be typed (see Fill).
        if (const size_t close = text.compare(i, 2, "{?") == 0 ? text.find('}', i) : text.npos;
            close != text.npos) {
            out += "〔" + blankOf(std::string_view(text).substr(i + 2, close - i - 2)).name + "〕";
            i = close + 1;
            any = true;
            continue;
        }
        if (const size_t close = text[i] == '{' ? text.find('}', i) : text.npos; close != text.npos) {
            const std::string_view mark = std::string_view(text).substr(i + 1, close - i - 1);
            const auto value =
                mark == "br"     ? std::optional<std::string>("\n")
                : mark == "time" ? std::optional(number(now.tm_hour, 2) + ":" + number(now.tm_min, 2))
                // (What is there is asked for when it is put in, and not before: see Fill.)
                : mark == "clipboard" ? std::optional<std::string>(kClipboardShown)
                                      : dateMark(mark, now);
            if (value) {
                out += *value;
                i = close + 1;
                found = any = true;
            }
        }
        if (!found) {
            out += text[i++];
        }
    }
    if (behind) {
        *behind = caret ? toU32(std::string_view(out).substr(*caret)).size() : 0;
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
    std::vector<Computed> out = {{result, "計算結果", "result", "1234"}};
    const size_t sign = result[0] == '-' ? 1 : 0;
    const size_t point = std::min(result.find('.'), result.size());
    if (point - sign > 3) {
        out.push_back({result.substr(0, sign) + grouped(result.substr(sign, point - sign)) +
                           result.substr(point),
                       "計算結果", "result", "1,234"});
    }
    out.push_back({text + result, "式と計算結果", "result", "="});
    return out;
}

std::vector<Computed> baseCandidates(std::string_view text) {
    constexpr size_t kMaxLength = 64;
    if (text.size() < 4 || text.size() > kMaxLength || text.back() != '=' ||
        (text.find("0x") == text.npos && text.find("0X") == text.npos && text.find("0b") == text.npos &&
         text.find("0B") == text.npos)) {
        return {};
    }
    text.remove_suffix(1);
    const auto value = Parser(text).parse();
    const std::string result = value ? formatValue(*value) : std::string();
    if (result.empty()) {
        return {};
    }
    std::vector<Computed> out = {{result, "計算結果（10 進）", "result", "1234"}};
    constexpr double kMost = 4294967295.0;
    if (*value >= 0.0 && *value <= kMost && *value == std::floor(*value)) {
        const auto whole = static_cast<uint32_t>(*value);
        char hex[16];
        std::snprintf(hex, sizeof(hex), "0x%x", whole);
        std::string bits;
        for (uint32_t rest = whole; rest != 0 || bits.empty(); rest >>= 1) {
            bits.insert(bits.begin(), static_cast<char>('0' + (rest & 1)));
        }
        for (const auto &[written, name] : {std::pair{std::string(hex), "16 進"}, {"0b" + bits, "2 進"}}) {
            if (written != text) {
                out.push_back({written, name});
            }
        }
    }
    return out;
}

namespace {

// 9:00 or 1:30:15, in seconds.
std::optional<int64_t> takeClock(std::string_view &text, bool &seconds) {
    std::string_view rest = text;
    int digits = 0;
    const auto hours = takeDigits(rest, &digits);
    if (!hours || digits > 3 || !take(rest, ":")) {
        return std::nullopt;
    }
    const auto minutes = takeDigits(rest, &digits);
    if (!minutes || digits != 2 || *minutes > 59) {
        return std::nullopt;
    }
    int64_t value = *hours * 3600 + *minutes * 60;
    if (take(rest, ":")) {
        const auto more = takeDigits(rest, &digits);
        if (!more || digits != 2 || *more > 59) {
            return std::nullopt;
        }
        value += *more;
        seconds = true;
    }
    text = rest;
    return value;
}

} // namespace

std::vector<Computed> clockCandidates(std::u32string_view reading) {
    const std::string all = toAscii(reading);
    std::string_view text = all;
    if (text.size() < 6 || text.back() != '=' || text.find(':') == text.npos) {
        return {};
    }
    text.remove_suffix(1);
    bool seconds = false;
    int64_t sum = 0;
    size_t operators = 0;
    for (bool less = false;;) {
        auto value = takeClock(text, seconds);
        if (!value) {
            return {};
        }
        // (1:30*3: so often.)
        while (!text.empty() && (text[0] == '*' || text[0] == '/')) {
            const bool divides = text[0] == '/';
            text.remove_prefix(1);
            int digits = 0;
            const auto times = takeDigits(text, &digits);
            if (!times || *times == 0 || digits > 4 || (!text.empty() && text[0] == ':')) {
                return {};
            }
            *value = divides ? *value / *times : *value * *times;
            ++operators;
        }
        sum += less ? -*value : *value;
        if (text.empty()) {
            break;
        }
        if (text[0] != '+' && text[0] != '-') {
            return {};
        }
        less = text[0] == '-';
        text.remove_prefix(1);
        ++operators;
    }
    constexpr int64_t kMost = 3600LL * 10000;
    if (operators == 0 || sum < 0 || sum >= kMost) {
        return {};
    }
    const int hours = static_cast<int>(sum / 3600), minutes = static_cast<int>(sum / 60 % 60),
              rest = static_cast<int>(sum % 60);
    seconds = seconds || rest != 0;
    const std::string clock = number(hours) + ":" + number(minutes, 2) + (seconds ? ":" + number(rest, 2) : "");
    std::string said = (hours > 0 ? number(hours) + "時間" : "") + (minutes > 0 ? number(minutes) + "分" : "") +
                       (rest > 0 ? number(rest) + "秒" : "");
    return {{clock, "時間の計算", "clock", "h:mm"},
            {said.empty() ? "0分" : said, "時間の計算", "clock", "h時間"},
            {all + clock, "式と計算結果", "clock", "="}};
}

namespace {

// 2026/12/16, or 12/16 (of this year).
std::optional<chrono::sys_days> takeDay(std::string_view &text, int thisYear, bool &whole) {
    std::string_view rest = text;
    int digits = 0;
    auto first = takeDigits(rest, &digits);
    if (!first || !take(rest, "/")) {
        return std::nullopt;
    }
    int year = thisYear;
    if (digits == 4) {
        year = *first;
        whole = true;
        first = takeDigits(rest, &digits);
        if (!first || !take(rest, "/")) {
            return std::nullopt;
        }
    }
    const auto day = takeDigits(rest, &digits);
    if (!day || digits > 2) {
        return std::nullopt;
    }
    const auto found = chrono::year(year) / *first / *day;
    if (!found.ok()) {
        return std::nullopt;
    }
    text = rest;
    return chrono::sys_days(found);
}

} // namespace

std::vector<Computed> dayFormulaCandidates(std::u32string_view reading, const std::tm &now) {
    const std::string all = toAscii(reading);
    std::string_view text = all;
    if (text.size() < 6 || text.back() != '=') {
        return {};
    }
    text.remove_suffix(1);
    const int thisYear = now.tm_year + 1900;
    bool whole = false, wholeToo = false;
    const auto from = takeDay(text, thisYear, whole);
    if (!from || text.empty() || (text[0] != '+' && text[0] != '-')) {
        return {};
    }
    const bool less = text[0] == '-';
    text.remove_prefix(1);
    auto written = [](chrono::sys_days at) {
        const chrono::year_month_day day = at;
        return number(static_cast<int>(day.year())) + "/" + number(static_cast<int>(static_cast<unsigned>(day.month())), 2) +
               "/" + number(static_cast<int>(static_cast<unsigned>(day.day())), 2);
    };
    std::string_view rest = text;
    if (auto to = less ? takeDay(rest, thisYear, wholeToo) : std::nullopt; to && rest.empty()) {
        if (whole != wholeToo) {
            return {};
        }
        // (1/10-12/20: the one of next year.)
        chrono::sys_days later = *from;
        if (!whole && later < *to) {
            later = monthsFrom(later, 12);
        }
        const auto days = (later - *to).count();
        const int count = static_cast<int>(days < 0 ? -days : days);
        const std::string between = written(std::min(later, *to)) + " から " + written(std::max(later, *to)) + " まで";
        std::vector<Computed> out = {{number(count) + "日", between}};
        if (count >= 7) {
            out.push_back({number(count / 7) + "週間" + (count % 7 != 0 ? "と" + number(count % 7) + "日" : ""), between});
        }
        return out;
    }
    int digits = 0;
    const auto count = takeDigits(text, &digits);
    if (!whole || !count || digits > 5 || !text.empty()) {
        return {}; // (12/16+10 is a number)
    }
    const chrono::sys_days at = *from + chrono::days(less ? -*count : *count);
    return {{written(at), std::string("（") + kWeekdays[chrono::weekday(at).c_encoding()] + "）"}};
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
    static constexpr std::string_view kNumber = "number";
    if (point != text.size()) {
        return {{text, "小数", kNumber, "1.2"}, {wide, "全角", kNumber, "１２"}}; // typed as 3。14
    }
    std::vector<Computed> out;
    if (whole.size() == 1 || whole[0] != '0') {
        if (whole.size() > 3) {
            out.push_back({grouped(whole), "桁区切り", kNumber, "1,234"});
        }
        if (const std::string kanji = kanjiNumber(whole); !kanji.empty()) {
            out.push_back({kanji, "漢数字", kNumber, "十二"});
        }
    }
    std::u32string plain;
    for (const char c : whole) {
        plain += kDigits[c - '0'];
    }
    out.push_back({toU8(plain), "漢数字", kNumber, "一二"});
    out.push_back({wide, "全角", kNumber, "１２"});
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

namespace {

// 27日（日）: the weekday at the end is taken away (0: Sunday).
std::optional<unsigned> takeWeekday(std::string_view &text) {
    for (unsigned d = 0; d < 7; ++d) {
        const std::string name = kWeekdays[d];
        for (const std::string &written :
             {"（" + name + "）", "(" + name + ")", name + "曜日", name + "曜"}) {
            if (text.size() > written.size() && text.ends_with(written)) {
                text.remove_suffix(written.size());
                while (text.ends_with(" ")) {
                    text.remove_suffix(1);
                }
                return d;
            }
        }
    }
    return std::nullopt;
}

// The year of 令和8年 or R8. at the start.
std::optional<int> takeEraYear(std::string_view &text, std::string_view &after) {
    static constexpr std::pair<const char *, const char *> kLetters[] = {
        {"令和", "R"}, {"平成", "H"}, {"昭和", "S"}, {"大正", "T"}, {"明治", "M"}};
    for (const auto &[name, letter] : kLetters) {
        std::string_view rest = text;
        const bool named = take(rest, name);
        if (!named && !take(rest, letter)) {
            continue;
        }
        const auto year = named && take(rest, "元") ? std::optional<int>(1) : takeDigits(rest);
        const auto era = std::find_if(std::begin(kEras), std::end(kEras),
                                      [&](const Era &e) { return e.name == std::string_view(name); });
        if (!year || *year < 1 || era->first + *year - 1 > era->last) {
            return std::nullopt;
        }
        for (const std::string_view way : {"年", ".", "/", "-"}) {
            if (take(rest, way)) {
                if (named != (way == "年")) {
                    return std::nullopt;
                }
                after = way;
                text = rest;
                return era->first + *year - 1;
            }
        }
        return std::nullopt;
    }
    return std::nullopt;
}

std::vector<Computed> dateWritings(std::string_view text, const std::tm &now) {
    const auto weekday = takeWeekday(text);
    std::string_view way;
    std::optional<int> year = takeEraYear(text, way);
    int digits = 0;
    if (!year) {
        std::string_view rest = text;
        if (const auto first = takeDigits(rest, &digits); first && digits == 4) {
            for (const std::string_view each : {"年", "/", "-", "."}) {
                if (take(rest, each)) {
                    way = each;
                    year = first;
                    text = rest;
                    break;
                }
            }
            if (!year) {
                return {};
            }
        }
    }
    const auto month = takeDigits(text);
    const bool kanji = way.empty() ? text.starts_with("月") : way == "年";
    if (!month || !take(text, kanji ? "月" : way.empty() ? "/" : way)) {
        return {};
    }
    const auto day = takeDigits(text);
    if (!day || (kanji && !take(text, "日")) || !text.empty()) {
        return {};
    }
    const chrono::sys_days today = dayOf(now);
    std::optional<chrono::sys_days> found;
    const int thisYear = now.tm_year + 1900;
    for (int y = year.value_or(thisYear - 8); y <= year.value_or(thisYear + 8); ++y) {
        const auto date = chrono::year(y) / *month / *day;
        if (!date.ok()) {
            continue;
        }
        const chrono::sys_days at = date;
        // (Without a year, the weekday tells which one is meant.)
        if (!year && weekday && chrono::weekday(at).c_encoding() != *weekday) {
            continue;
        }
        if (!found || chrono::abs(at - today) < chrono::abs(*found - today)) {
            found = at;
        }
    }
    if (!found) {
        return {};
    }
    const std::string written = kWeekdays[chrono::weekday(*found).c_encoding()];
    const std::string told = weekday && kWeekdays[*weekday] != written ? "本当は" : "";
    auto forms = dayForms(*found, year ? told + written + "曜日"
                                       : number(static_cast<int>(
                                             chrono::year_month_day(*found).year())) + "年");
    const std::string full = forms[3].text;
    forms.insert(forms.begin() + 4, {full + "（" + written + "）", forms[3].comment});
    // The two that text has most, first.
    std::rotate(forms.begin(), forms.begin() + 3, forms.begin() + 5);
    return forms;
}

std::vector<Computed> timeWritings(std::string_view text) {
    const bool afternoon = take(text, "午後");
    const bool half = !afternoon && take(text, "午前");
    int digits = 0;
    const auto hour = takeDigits(text, &digits);
    if (!hour || digits > 2 || *hour > ((afternoon || half) ? 12 : 23)) {
        return {};
    }
    int minute = 0;
    if (take(text, "時")) {
        if (text == "半") {
            minute = 30;
        } else if (!text.empty()) {
            const auto some = takeDigits(text);
            if (!some || text != "分") {
                return {};
            }
            minute = *some;
        }
    } else if (take(text, ":")) {
        const auto some = takeDigits(text, &digits);
        if (!some || digits != 2 || !text.empty()) {
            return {};
        }
        minute = *some;
    } else {
        return {};
    }
    if (minute > 59) {
        return {};
    }
    return timeForms(*hour % (afternoon || half ? 12 : 24) + (afternoon ? 12 : 0), minute, "時刻");
}

// The year of the western calendar or of an era: 2026年, 令和8年.
std::vector<Computed> yearWritings(std::string_view text) {
    std::string key;
    std::string_view rest = text;
    for (const auto &era : kEras) {
        if (take(rest, era.name)) {
            key = era.reading;
            break;
        }
    }
    if (!key.empty() && take(rest, "元")) {
        key += "がん";
    } else {
        const std::string_view from = rest;
        int digits = 0;
        if (!takeDigits(rest, &digits) || digits > 4 || (key.empty() && digits != 4)) {
            return {};
        }
        key += from.substr(0, from.size() - rest.size());
    }
    return rest == "年" ? yearCandidates(key + "ねん") : std::vector<Computed>{};
}

int kanjiDigit(char32_t c) {
    const size_t at = std::u32string_view(kDigits).find(c);
    return at != std::u32string_view::npos ? static_cast<int>(at) : c == U'零' ? 0 : -1;
}

// A whole number at the start of the text in any way it is written: 1,234, 千二百, 二〇二六,
// 1億2000万. Its digits.
std::optional<std::string> takeWritten(std::u32string_view &text) {
    constexpr std::uint64_t kMost = 1'000'000'000'000'000'000ULL;
    std::uint64_t all = 0, group = 0, digits = 0;
    std::uint64_t last = 0; // the last of 億 and 万 (each only once, the larger first)
    size_t run = 0, at = 0; // of digits
    std::uint64_t place = 0; // the last of 千, 百 and 十
    bool any = false, arabic = false;
    size_t since = 0; // digits since a comma
    bool comma = false;
    for (; at < text.size(); ++at) {
        const char32_t c = text[at];
        const bool plain = c >= U'0' && c <= U'9';
        const int digit = plain ? static_cast<int>(c - U'0') : kanjiDigit(c);
        if (digit >= 0) {
            if (run > 0 && plain != arabic) {
                return std::nullopt; // 1二
            }
            if (run >= 18 || (comma && since == 3)) {
                return std::nullopt;
            }
            arabic = plain;
            digits = digits * 10 + static_cast<std::uint64_t>(digit);
            ++run;
            ++since;
            any = true;
            continue;
        }
        if (c == U',' && arabic && run > 0 && at + 3 < text.size() && (comma ? since == 3 : run <= 3) &&
            std::all_of(text.begin() + static_cast<std::ptrdiff_t>(at) + 1,
                        text.begin() + static_cast<std::ptrdiff_t>(at) + 4,
                        [](char32_t d) { return d >= U'0' && d <= U'9'; })) {
            comma = true;
            since = 0;
            continue;
        }
        const std::uint64_t small = c == U'十' ? 10 : c == U'百' ? 100 : c == U'千' ? 1000 : 0;
        const std::uint64_t large = c == U'万'   ? 10'000
                                    : c == U'億' ? 100'000'000
                                    : c == U'兆' ? 1'000'000'000'000
                                                 : 0;
        if (small > 0) {
            if ((place > 0 && small >= place) || run > 1) {
                return std::nullopt;
            }
            group += (run > 0 ? digits : 1) * small;
            place = small;
            any = true;
        } else if (large > 0 && (group > 0 || run > 0)) {
            group += digits;
            if ((last > 0 && large >= last) || group == 0 || group >= kMost / large) {
                return std::nullopt;
            }
            all += group * large;
            last = large;
            group = 0;
            place = 0;
        } else {
            break;
        }
        digits = 0;
        run = since = 0;
        comma = false;
    }
    if (!any || (place > 0 && run > 1)) {
        return std::nullopt;
    }
    text.remove_prefix(at);
    return std::to_string(all + group + digits);
}

// 120000000 → 1億2,000万.
std::string mixedNumber(const std::string &digits) {
    static const char *const kLarge[] = {"", "万", "億", "兆", "京"};
    std::string out;
    for (size_t left = digits.size(); left > 0;) {
        const size_t some = (left - 1) % 4 + 1;
        const std::string part = digits.substr(digits.size() - left, some);
        left -= some;
        if (const size_t start = part.find_first_not_of('0'); start != std::string::npos) {
            out += grouped(part.substr(start)) + kLarge[left / 4];
        }
    }
    return out;
}

std::vector<Computed> numberWritings(std::u32string_view text) {
    static constexpr std::u32string_view kCounted[] = {
        U"", U"円", U"人", U"個", U"件", U"回", U"年", U"月", U"日", U"時", U"分", U"秒", U"歳", U"才",
        U"名", U"枚", U"本", U"冊", U"台", U"階", U"番", U"倍", U"度", U"匹", U"点", U"位", U"%", U"割",
        U"つ", U"頭", U"羽", U"杯", U"軒", U"戸", U"社", U"校", U"県", U"章", U"節", U"行", U"字", U"文字",
        U"語", U"曲", U"話", U"巻", U"号", U"期", U"代", U"世紀", U"周年", U"年間", U"年生", U"か月",
        U"ヶ月", U"カ月", U"ヵ月", U"箇月", U"か所", U"ヶ所", U"カ所", U"ヵ所", U"箇所", U"か国", U"ヶ国",
        U"カ国", U"週間", U"日間", U"時間", U"時間半", U"分間", U"秒間", U"人前", U"番目", U"回目", U"種類",
        U"ドル", U"ユーロ", U"ポンド", U"ページ", U"キロ", U"メートル", U"グラム", U"パーセント", U"ポイント"};
    const std::u32string_view whole = text;
    const std::string before = !text.empty() && (text[0] == U'¥' || text[0] == U'￥') ? "¥" : "";
    if (!before.empty()) {
        text.remove_prefix(1);
    }
    const auto digits = takeWritten(text);
    if (!digits || std::find(std::begin(kCounted), std::end(kCounted), text) == std::end(kCounted)) {
        return {};
    }
    // (007 and 0120 are names rather than numbers.)
    const size_t written = whole.size() - text.size() - (before.empty() ? 0 : 1);
    if (whole[before.empty() ? 0 : 1] == U'0' && written > 1) {
        return {};
    }
    const std::string after = toU8(text);
    std::vector<Computed> out;
    if (digits->size() > 3) {
        out.push_back({before + grouped(*digits) + after, "桁区切り"});
    }
    out.push_back({before + *digits + after, "数字"});
    if (digits->size() > 4) {
        out.push_back({before + mixedNumber(*digits) + after, "万・億"});
    }
    if (before.empty()) {
        out.push_back({kanjiNumber(*digits) + after, "漢数字"});
        std::u32string plain;
        for (const char c : *digits) {
            plain += kDigits[c - '0'];
        }
        if (digits->size() > 1) {
            out.push_back({toU8(plain) + after, "漢数字"});
        }
    }
    return out;
}

// 5km, 30坪, 20℃.
std::vector<Computed> unitWritings(std::string_view text) {
    size_t end = 0;
    while (end < text.size() && (isDigit(text[end]) || text[end] == '.' || text[end] == ',')) {
        ++end;
    }
    std::string amount(text.substr(0, end)), unit(text.substr(end));
    std::erase(amount, ',');
    while (unit.starts_with(" ")) {
        unit.erase(0, 1);
    }
    static constexpr std::pair<std::string_view, std::string_view> kUnits[] = {
        {"坪", "つぼ"},   {"㎡", "へいべい"}, {"平米", "へいべい"}, {"平方メートル", "へいべい"},
        {"m²", "へいべい"}, {"℃", "c"},       {"°C", "c"},         {"度", ""},
        {"°F", "f"},      {"℉", "f"},        {"㎞", "km"},        {"㎝", "cm"},
        {"㎜", "mm"},     {"㎏", "kg"},       {"キロメートル", "km"}, {"キログラム", "kg"},
        {"センチ", "cm"}, {"メートル", "m"},  {"グラム", "g"},     {"リットル", "l"}};
    for (const auto &[written, known] : kUnits) {
        if (unit == written) {
            unit = known;
            break;
        }
    }
    return amount.empty() || unit.empty()
               ? std::vector<Computed>{}
               : unitCandidates(amount + toU8(katakanaToHiragana(toU32(unit))));
}

} // namespace

std::vector<Computed> sumWritings(std::string_view text) {
    constexpr size_t kMaxLength = 1000, kMaxUnit = 4;
    const std::u32string chars = toHalfWidthAscii(toU32(text));
    if (chars.size() > kMaxLength) {
        return {};
    }
    auto isDigitAt = [&](size_t at) { return at < chars.size() && chars[at] >= U'0' && chars[at] <= U'9'; };
    // (A comma stands between two, unless three digits follow it, as in 1,200.)
    auto isBetween = [&](size_t at) {
        return std::u32string_view(U"\n\r\t 、;").find(chars[at]) != std::u32string_view::npos ||
               (chars[at] == U',' && !(at > 0 && isDigitAt(at - 1) && isDigitAt(at + 1) && isDigitAt(at + 2) &&
                                       isDigitAt(at + 3) && !isDigitAt(at + 4)));
    };
    // Numbers with the same before and after them: 1,200円、3,400円.
    std::vector<double> values;
    std::u32string sign, unit;
    char32_t between = U' ';
    bool groups = false, tight = false;
    size_t last = 0; // (behind the last of them)
    for (size_t i = 0; i < chars.size();) {
        size_t end = i;
        while (end < chars.size() && !isBetween(end)) {
            ++end;
        }
        std::u32string_view one = std::u32string_view(chars).substr(i, end - i);
        i = end + 1;
        if (one.empty()) {
            between = between == U' ' && !values.empty() && end < chars.size() ? chars[end] : between;
            continue;
        }
        last = end;
        tight = tight || (end < chars.size() && chars[end] == U',' && isDigitAt(end + 1));
        if (values.size() == 1 && between == U' ') { // what comes between the first two
            between = chars[i - 1 - one.size() - 1];
        }
        const std::u32string before(
            one.substr(0, std::u32string_view(U"¥￥$€£").find(one.front()) != std::u32string_view::npos ? 1 : 0));
        one.remove_prefix(before.size());
        const size_t digit = one.find_last_of(U"0123456789");
        if (digit == one.npos || one.size() - digit - 1 > kMaxUnit) {
            return {};
        }
        const std::u32string after(one.substr(digit + 1));
        std::string figures;
        for (const char32_t c : one.substr(0, digit + 1)) {
            if (c == U',') {
                groups = true;
            } else if ((c >= U'0' && c <= U'9') || c == U'.' || (c == U'-' && figures.empty())) {
                figures += static_cast<char>(c);
            } else {
                return {};
            }
        }
        if (figures.size() > 1 && figures[0] == '0' && figures[1] != '.') {
            return {}; // (090 1234 5678 is no such thing)
        }
        if (values.empty()) {
            sign = before;
            unit = after;
        } else if (sign != before || unit != after) {
            return {};
        }
        const auto value = Parser("0+" + figures).parse();
        if (!value) {
            return {};
        }
        values.push_back(*value);
    }
    if (values.size() < (tight ? 3u : 2u)) { // (12,34 may be one that is written wrong)
        return {};
    }
    double sum = 0.0;
    for (const double value : values) {
        sum += value;
    }
    auto shown = [&](double value) {
        std::string result = formatValue(std::round(value * 100.0) / 100.0);
        if (groups && !result.empty()) {
            const size_t minus = result[0] == '-' ? 1 : 0, point = std::min(result.find('.'), result.size());
            const std::string whole = result.substr(minus, point - minus);
            result = result.substr(0, minus) + (whole.size() > 3 ? grouped(whole) : whole) + result.substr(point);
        }
        return result.empty() ? result : toU8(sign) + result + toU8(unit);
    };
    const std::string all = shown(sum), mean = shown(sum / static_cast<double>(values.size()));
    if (all.empty() || mean.empty()) {
        return {};
    }
    // (As one more of them, and before a line break at the end.)
    const std::u32string whole = toU32(text); // (as long as it is in half width)
    const std::string apart = between == U'\n' || between == U'\r' ? "\n合計 " : between == U'\t' ? "\t" : " 合計 ";
    return {{all, kSumName},
            {mean, "平均"},
            {toU8(whole.substr(0, last)) + apart + all + toU8(whole.substr(last)), "合計を後ろに足す"}};
}

std::vector<Computed> rewritings(std::string_view text, const std::tm &now) {
    if (auto sums = sumWritings(text); !sums.empty()) {
        return sums;
    }
    constexpr size_t kMaxLength = 32;
    std::u32string chars = toHalfWidthAscii(toU32(text));
    if (chars.empty() || chars.size() > kMaxLength) {
        return {};
    }
    const std::string plain = toU8(chars);
    std::vector<Computed> out = dateWritings(plain, now);
    for (const auto &more : {timeWritings(plain), yearWritings(plain), numberWritings(chars),
                             unitWritings(plain)}) {
        // (2026年 is a year, and no number of them; 12/27 is no more than a day.)
        if (out.empty()) {
            out = more;
        }
    }
    std::vector<Computed> others;
    for (auto &one : out) {
        if (one.text != text && std::none_of(others.begin(), others.end(), [&](const Computed &other) {
                return other.text == one.text;
            })) {
            others.push_back(std::move(one));
        }
    }
    return others;
}

} // namespace aster
