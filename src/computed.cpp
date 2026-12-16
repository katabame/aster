#include "computed.h"

#include "kana.h"
#include "utf8.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <optional>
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

std::vector<Computed> dayForms(chrono::sys_days at, const std::string &comment) {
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
