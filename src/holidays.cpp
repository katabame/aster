#include "holidays.h"

#include <iterator>

namespace aster {

namespace chrono = std::chrono;

namespace {

constexpr int kFirstYear = 2022, kLastYear = 2099;

struct Rule {
    const char *name;
    const char *reading;
    unsigned month;
    unsigned day;    // 0: a Monday of the month, or an equinox
    unsigned monday; // which one
};
constexpr Rule kRules[] = {
    {"元日", "がんじつ", 1, 1, 0},
    {"成人の日", "せいじんのひ", 1, 0, 2},
    {"建国記念の日", "けんこくきねんのひ", 2, 11, 0},
    {"天皇誕生日", "てんのうたんじょうび", 2, 23, 0},
    {"春分の日", "しゅんぶんのひ", 3, 0, 0},
    {"昭和の日", "しょうわのひ", 4, 29, 0},
    {"憲法記念日", "けんぽうきねんび", 5, 3, 0},
    {"みどりの日", "みどりのひ", 5, 4, 0},
    {"こどもの日", "こどものひ", 5, 5, 0},
    {"海の日", "うみのひ", 7, 0, 3},
    {"山の日", "やまのひ", 8, 11, 0},
    {"敬老の日", "けいろうのひ", 9, 0, 3},
    {"秋分の日", "しゅうぶんのひ", 9, 0, 0},
    {"スポーツの日", "すぽーつのひ", 10, 0, 2},
    {"文化の日", "ぶんかのひ", 11, 3, 0},
    {"勤労感謝の日", "きんろうかんしゃのひ", 11, 23, 0},
};

// The day of the month of an equinox, from 1980 to 2099.
unsigned equinox(int year, unsigned month) {
    const int since = year - 1980;
    const double first = month == 3 ? 20.8431 : 23.2488;
    return static_cast<unsigned>(static_cast<int>(first + 0.242194 * since) - since / 4);
}

chrono::sys_days dayOf(const Rule &rule, chrono::year year) {
    const auto month = year / chrono::month(rule.month);
    if (rule.monday != 0) {
        return chrono::sys_days(month / chrono::Monday[rule.monday]);
    }
    const unsigned day =
        rule.day != 0 ? rule.day : equinox(static_cast<int>(year), rule.month);
    return chrono::sys_days(month / chrono::day(day));
}

// The holidays the law names.
std::string_view namedOn(chrono::sys_days at) {
    const chrono::year_month_day day(at);
    for (const auto &rule : kRules) {
        if (chrono::month(rule.month) == day.month() && dayOf(rule, day.year()) == at) {
            return rule.name;
        }
    }
    return {};
}

bool isKnown(chrono::sys_days at) {
    const int year = static_cast<int>(chrono::year_month_day(at).year());
    return year >= kFirstYear && year <= kLastYear;
}

} // namespace

std::string_view holidayOn(chrono::sys_days day) {
    if (!isKnown(day)) {
        return {};
    }
    if (const auto name = namedOn(day); !name.empty()) {
        return name;
    }
    const chrono::days one(1);
    // One on a Sunday makes a holiday of the next day that is none.
    for (chrono::sys_days before = day - one; !namedOn(before).empty(); before -= one) {
        if (chrono::weekday(before) == chrono::Sunday) {
            return "振替休日";
        }
    }
    // And so do two of the day between them.
    if (!namedOn(day - one).empty() && !namedOn(day + one).empty()) {
        return "国民の休日";
    }
    return {};
}

std::optional<Holiday> nextHoliday(std::string_view reading, chrono::sys_days from) {
    for (const auto &rule : kRules) {
        if (reading == rule.reading) {
            const chrono::year year = chrono::year_month_day(from).year();
            chrono::sys_days day = dayOf(rule, year);
            if (day < from) {
                day = dayOf(rule, year + chrono::years(1));
            }
            return isKnown(day) ? std::optional(Holiday{day, rule.name}) : std::nullopt;
        }
    }
    return std::nullopt;
}

namespace {

enum class Work { Yes, No, NewYear };

Work workOn(chrono::sys_days at) {
    if (chrono::weekday(at).iso_encoding() > 5 || !holidayOn(at).empty()) {
        return Work::No;
    }
    const chrono::year_month_day day(at);
    const unsigned date =
        static_cast<unsigned>(day.month()) * 100 + static_cast<unsigned>(day.day());
    return date >= 1229 || date <= 103 ? Work::NewYear : Work::Yes;
}

} // namespace

std::optional<WorkingDay> workingDayFrom(chrono::sys_days from, int count) {
    WorkingDay found{from};
    const chrono::days step(count < 0 ? -1 : 1);
    while (count != 0) {
        found.day += step;
        if (!isKnown(found.day)) {
            return std::nullopt;
        }
        const Work work = workOn(found.day);
        found.overNewYear = found.overNewYear || work == Work::NewYear;
        if (work == Work::Yes) {
            count -= static_cast<int>(step.count());
        }
    }
    return found;
}

std::optional<WorkingDays> workingDaysUntil(chrono::sys_days from, chrono::sys_days to) {
    WorkingDays found;
    for (auto day = from + chrono::days(1); day <= to; day += chrono::days(1)) {
        if (!isKnown(day)) {
            return std::nullopt;
        }
        const Work work = workOn(day);
        found.count += work == Work::Yes;
        found.overNewYear = found.overNewYear || work == Work::NewYear;
    }
    return found;
}

} // namespace aster
