#include "usage.h"

#include <algorithm>
#include <charconv>
#include <ctime>
#include <optional>
#include <system_error>
#include <utility>

namespace aster {

namespace chrono = std::chrono;

namespace {

// (More than anybody types: such a line is not one of ours.)
constexpr uint64_t kMost = 1'000'000'000;

std::string padded(unsigned n, size_t width) {
    std::string digits = std::to_string(n);
    return digits.size() < width ? std::string(width - digits.size(), '0') + digits : digits;
}

template <typename Number>
std::optional<Number> numberIn(std::string_view text) {
    Number n{};
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), n);
    return error == std::errc{} && end == text.data() + text.size() && !text.empty()
               ? std::optional(n)
               : std::nullopt;
}

// 2026-12-24
std::optional<chrono::sys_days> dateIn(std::string_view text) {
    if (text.size() != 10 || text[4] != '-' || text[7] != '-') {
        return std::nullopt;
    }
    const auto year = numberIn<unsigned>(text.substr(0, 4));
    const auto month = numberIn<unsigned>(text.substr(5, 2));
    const auto day = numberIn<unsigned>(text.substr(8, 2));
    if (!year || !month || !day) {
        return std::nullopt;
    }
    const chrono::year_month_day date{chrono::year(static_cast<int>(*year)), chrono::month(*month),
                                      chrono::day(*day)};
    return date.ok() ? std::optional(chrono::sys_days(date)) : std::nullopt;
}

std::string_view upTo(char end, std::string_view &text) {
    const size_t at = text.find(end);
    const std::string_view part = text.substr(0, at);
    text.remove_prefix(at == std::string_view::npos ? text.size() : at + 1);
    return part;
}

// Into its place among the days, which are in order.
void add(std::vector<UsageDay> &days, const UsageDay &more) {
    const auto at = std::lower_bound(days.begin(), days.end(), more.day,
                                     [](const UsageDay &d, chrono::sys_days day) { return d.day < day; });
    if (at == days.end() || at->day != more.day) {
        days.insert(at, more);
        return;
    }
    at->characters += more.characters;
    at->conversions += more.conversions;
    at->pace += more.pace;
}

UsageDay on(const std::vector<UsageDay> &days, chrono::sys_days day) {
    const auto at = std::lower_bound(days.begin(), days.end(), day,
                                     [](const UsageDay &d, chrono::sys_days other) { return d.day < other; });
    return at != days.end() && at->day == day ? *at : UsageDay{day};
}

} // namespace

chrono::sys_days localToday() {
    return localDay(chrono::floor<chrono::seconds>(chrono::system_clock::now()));
}

chrono::sys_days localDay(chrono::sys_seconds time) {
    const auto when = static_cast<std::time_t>(time.time_since_epoch().count());
    std::tm tm{};
#ifdef _WIN32
    localtime_s(&tm, &when);
#else
    localtime_r(&when, &tm);
#endif
    return chrono::sys_days(chrono::year_month_day{
        chrono::year(tm.tm_year + 1900), chrono::month(static_cast<unsigned>(tm.tm_mon + 1)),
        chrono::day(static_cast<unsigned>(tm.tm_mday))});
}

namespace {

std::string numbersOf(const Pace &pace, const char *between) {
    return std::to_string(pace.characters) + between + std::to_string(pace.milliseconds) + between +
           std::to_string(pace.keys) + between + std::to_string(pace.erased);
}

std::optional<Pace> numbersIn(std::string_view text, char between) {
    uint64_t numbers[4];
    for (uint64_t &number : numbers) {
        const auto n = numberIn<uint64_t>(upTo(between, text));
        if (!n || *n > kMost) {
            return std::nullopt;
        }
        number = *n;
    }
    return Pace{numbers[0], numbers[1], numbers[2], numbers[3]};
}

} // namespace

std::vector<UsageDay> parseUsage(std::string_view text) {
    std::vector<UsageDay> days;
    while (!text.empty()) {
        std::string_view line = upTo('\n', text);
        if (!line.empty() && line.back() == '\r') {
            line.remove_suffix(1);
        }
        const auto day = dateIn(upTo('\t', line));
        const auto characters = numberIn<uint64_t>(upTo('\t', line));
        const auto conversions = numberIn<uint64_t>(upTo('\t', line));
        if (day && characters && conversions && *characters <= kMost && *conversions <= kMost) {
            add(days, {*day, *characters, *conversions, numbersIn(line, '\t').value_or(Pace{})});
        }
    }
    return days;
}

std::string usageText(const std::vector<UsageDay> &days) {
    std::string text;
    for (const auto &day : days) {
        const chrono::year_month_day date(day.day);
        text += padded(static_cast<unsigned>(static_cast<int>(date.year())), 4) + "-" +
                padded(static_cast<unsigned>(date.month()), 2) + "-" +
                padded(static_cast<unsigned>(date.day()), 2) + "\t" +
                std::to_string(day.characters) + "\t" + std::to_string(day.conversions) +
                (day.pace == Pace{} ? "" : "\t" + numbersOf(day.pace, "\t")) + "\n";
    }
    return text;
}

std::string paceText(const Pace &pace) { return numbersOf(pace, " "); }

std::optional<Pace> parsePace(std::string_view text) { return numbersIn(text, ' '); }

std::optional<uint64_t> speedOf(const Pace &pace) {
    constexpr uint64_t kLeast = 10'000, kMinute = 60'000; // milliseconds
    if (pace.milliseconds < kLeast || pace.characters == 0) {
        return std::nullopt;
    }
    return std::max<uint64_t>((pace.characters * kMinute + pace.milliseconds / 2) / pace.milliseconds, 1);
}

std::optional<uint64_t> erasedOf(const Pace &pace) {
    constexpr uint64_t kLeast = 50;
    if (pace.keys < kLeast) {
        return std::nullopt;
    }
    return (std::min(pace.erased, pace.keys) * 100 + pace.keys / 2) / pace.keys;
}

std::vector<UsageDay> lastDays(const std::vector<UsageDay> &days, chrono::sys_days last, int count) {
    std::vector<UsageDay> out;
    for (int before = count - 1; before >= 0; --before) {
        out.push_back(on(days, last - chrono::days(before)));
    }
    return out;
}

uint64_t gridStep(uint64_t most, int lines) {
    const uint64_t n = static_cast<uint64_t>(std::max(lines, 1));
    for (uint64_t power = 1;; power *= 10) {
        for (const uint64_t step : {power, 2 * power, 5 * power}) {
            if (step * n >= most) {
                return step;
            }
        }
        if (power >= 1'000'000'000'000'000) { // (never so many)
            return power;
        }
    }
}

std::string groupDigits(uint64_t n) {
    const std::string digits = std::to_string(n);
    std::string out;
    for (size_t i = 0; i < digits.size(); ++i) {
        if (i > 0 && (digits.size() - i) % 3 == 0) {
            out += ',';
        }
        out += digits[i];
    }
    return out;
}

std::string shortDate(chrono::sys_days day) {
    const chrono::year_month_day date(day);
    return std::to_string(static_cast<unsigned>(date.month())) + "/" +
           std::to_string(static_cast<unsigned>(date.day()));
}

std::string longDate(chrono::sys_days day) {
    static constexpr const char *kWeekdays[] = {"日", "月", "火", "水", "木", "金", "土"};
    const chrono::year_month_day date(day);
    return std::to_string(static_cast<int>(date.year())) + "年" +
           std::to_string(static_cast<unsigned>(date.month())) + "月" +
           std::to_string(static_cast<unsigned>(date.day())) + "日（" +
           kWeekdays[chrono::weekday(day).c_encoding()] + "）";
}

uint64_t valueOf(const UsageDay &day, UsageMeasure measure) {
    return measure == UsageMeasure::Speed ? speedOf(day.pace).value_or(0) : day.characters;
}

namespace {

std::string speedLine(uint64_t speed) { return "毎分 " + groupDigits(speed) + " 文字"; }
std::string erasedLine(uint64_t erased) { return "打ち直し " + std::to_string(erased) + "%"; }

} // namespace

std::string paceLine(const Pace &pace) {
    const auto speed = speedOf(pace), erased = erasedOf(pace);
    return (speed ? speedLine(*speed) : "") + (speed && erased ? "・" : "") +
           (erased ? erasedLine(*erased) : "");
}

std::vector<std::string> usageLines(const UsageDay &day, UsageMeasure measure) {
    const std::string characters = groupDigits(day.characters) + " 文字",
                      conversions = "変換 " + groupDigits(day.conversions) + " 回";
    std::vector<std::string> lines;
    if (measure == UsageMeasure::Speed) {
        const auto speed = speedOf(day.pace), erased = erasedOf(day.pace);
        lines.push_back(speed ? speedLine(*speed) : "速さの記録なし");
        if (erased) {
            lines.push_back(erasedLine(*erased));
        }
        lines.push_back(characters + "・" + conversions);
    } else {
        lines = {characters, conversions};
        if (const auto pace = paceLine(day.pace); !pace.empty()) {
            lines.push_back(pace);
        }
    }
    lines.push_back(longDate(day.day));
    return lines;
}

UsageLog::UsageLog(Clock clock, chrono::milliseconds delay)
    : clock_(std::move(clock)), delay_(delay) {}

UsageLog::~UsageLog() {
    {
        std::lock_guard lock(mutex_);
        stop_ = true;
    }
    wake_.notify_all();
    if (thread_.joinable()) {
        thread_.join();
    }
    write();
}

void UsageLog::setPath(const std::string &path) {
    {
        std::lock_guard file(fileMutex_);
        if (path == file_.path()) {
            return;
        }
    }
    write(); // (that belongs to the former one)
    std::lock_guard file(fileMutex_);
    file_.setPath(path);
    std::lock_guard lock(mutex_);
    keeping_ = !path.empty();
    if (keeping_ && !thread_.joinable()) {
        thread_ = std::thread([this] { run(); });
    }
}

void UsageLog::note(size_t characters, size_t conversions) {
    add({characters, conversions, {}});
}

void UsageLog::note(const Pace &pace) { add({0, 0, pace}); }

void UsageLog::add(const Counts &more) {
    if (more == Counts{}) {
        return;
    }
    const auto day = clock_();
    {
        std::lock_guard lock(mutex_);
        if (!keeping_) {
            if (unkept_.day != day) {
                unkept_ = {day};
            }
            unkept_.characters += more.characters;
            unkept_.conversions += more.conversions;
            unkept_.pace += more.pace;
            return;
        }
        Counts &counts = pending_[day];
        counts.characters += more.characters;
        counts.conversions += more.conversions;
        counts.pace += more.pace;
    }
    wake_.notify_all();
}

UsageDay UsageLog::today() {
    std::lock_guard file(fileMutex_);
    if (!file_.path().empty()) {
        read(); // (if that fails: as it was)
    }
    UsageDay sum = on(kept_, clock_());
    std::lock_guard lock(mutex_);
    if (const auto it = pending_.find(sum.day); it != pending_.end()) {
        sum.characters += it->second.characters;
        sum.conversions += it->second.conversions;
        sum.pace += it->second.pace;
    }
    if (unkept_.day == sum.day) {
        sum.characters += unkept_.characters;
        sum.conversions += unkept_.conversions;
        sum.pace += unkept_.pace;
    }
    return sum;
}

bool UsageLog::read() {
    std::string text;
    switch (file_.read(text)) {
    case SharedFile::Read::Failed:
        return false;
    case SharedFile::Read::Changed:
        kept_ = parseUsage(text);
        break;
    case SharedFile::Read::Same:
        break;
    }
    return true;
}

bool UsageLog::write() {
    std::lock_guard file(fileMutex_);
    std::map<chrono::sys_days, Counts> added;
    {
        std::lock_guard lock(mutex_);
        added = pending_;
    }
    if (added.empty() || file_.path().empty()) {
        return true;
    }
    if (!read()) {
        return false; // (what is in it would be lost)
    }
    auto days = kept_;
    for (const auto &[day, counts] : added) {
        aster::add(days, {day, counts.characters, counts.conversions, counts.pace});
    }
    if (!file_.write(usageText(days))) {
        return false;
    }
    kept_ = std::move(days);
    std::lock_guard lock(mutex_);
    for (const auto &[day, counts] : added) { // (more may have come meanwhile)
        const auto it = pending_.find(day);
        Counts &left = it->second;
        left.characters -= counts.characters;
        left.conversions -= counts.conversions;
        left.pace.characters -= counts.pace.characters;
        left.pace.milliseconds -= counts.pace.milliseconds;
        left.pace.keys -= counts.pace.keys;
        left.pace.erased -= counts.pace.erased;
        if (left == Counts{}) {
            pending_.erase(it);
        }
    }
    return true;
}

void UsageLog::run() {
    auto delay = delay_;
    std::unique_lock lock(mutex_);
    while (true) {
        wake_.wait(lock, [this] { return stop_ || (keeping_ && !pending_.empty()); });
        // (What comes within a few seconds is written at once.)
        if (wake_.wait_for(lock, delay, [this] { return stop_; })) {
            return;
        }
        lock.unlock();
        delay = write() ? delay_ : 12 * delay_; // (a full disk, say: not so often)
        lock.lock();
    }
}

} // namespace aster
