#pragma once

#include "pace.h"
#include "sharedfile.h"

#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace aster {

// How much was put into applications on a day: characters, and the conversions they came
// from. Nothing of the text, and not where it went.
struct UsageDay {
    std::chrono::sys_days day; // by the local clock
    uint64_t characters = 0;
    uint64_t conversions = 0;
    Pace pace{}; // of those that this is known of (since 0.26.0)
    bool operator==(const UsageDay &) const = default;
};

// The day it is, by the local clock, and the one it was at a time.
std::chrono::sys_days localToday();
std::chrono::sys_days localDay(std::chrono::sys_seconds time);

// The file of the setting KeepUsage (usage.tsv, next to history.tsv): a line for each day,
// 2026-12-24<TAB>characters<TAB>conversions, the oldest first, and if it is known the four
// numbers of the pace. Lines that cannot be read are passed over; those of one day are added
// up. (Versions before 0.26.0 read the first three, and write only these.)
std::vector<UsageDay> parseUsage(std::string_view text);
std::string usageText(const std::vector<UsageDay> &days);

// The numbers of a pace, for RequestKind::Pace.
std::string paceText(const Pace &pace);
std::optional<Pace> parsePace(std::string_view text);

// Characters a minute, as fast as they were typed; of a hundred keys, how many took something
// away again. nullopt: too little was typed to tell.
std::optional<uint64_t> speedOf(const Pace &pace);
std::optional<uint64_t> erasedOf(const Pace &pace);

// The `count` days until `last`, which is the last of them: nothing for those not in `days`.
std::vector<UsageDay> lastDays(const std::vector<UsageDay> &days, std::chrono::sys_days last,
                               int count);

// For the graph in the settings windows: how far apart its lines are if the highest value
// is `most` (1, 2 or 5 times a power of ten), so that `lines` of them reach it.
uint64_t gridStep(uint64_t most, int lines);
// 1234567 → "1,234,567".
std::string groupDigits(uint64_t n);
std::string shortDate(std::chrono::sys_days day); // "12/24"
std::string longDate(std::chrono::sys_days day);  // "2026年12月24日（木）"

// What the graph shows of each day.
enum class UsageMeasure { Characters, Speed };
uint64_t valueOf(const UsageDay &day, UsageMeasure measure); // 0: none
// What is told of a day there: that value first, and the date last.
std::vector<std::string> usageLines(const UsageDay &day, UsageMeasure measure);
// "毎分 98 文字・打ち直し 5%" (as far as it is known).
std::string paceLine(const Pace &pace);

// Counts what is put into applications. With a file to keep the days in, that is written a
// few seconds later, by a thread of its own; without one, only the numbers of today are
// known, as long as the program runs. For any thread.
class UsageLog {
public:
    using Clock = std::function<std::chrono::sys_days()>;
    explicit UsageLog(Clock clock = localToday,
                      std::chrono::milliseconds delay = std::chrono::seconds(5));
    ~UsageLog(); // (writes what is not in the file yet)
    UsageLog(const UsageLog &) = delete;
    UsageLog &operator=(const UsageLog &) = delete;

    // Where to keep the days ("": nowhere). What is counted while there is no file never
    // gets into one.
    void setPath(const std::string &path);
    void note(size_t characters, size_t conversions);
    void note(const Pace &pace);
    // The numbers of today: those in the file (another program may have written or deleted
    // it), and what is not there yet.
    UsageDay today();

private:
    struct Counts {
        uint64_t characters = 0, conversions = 0;
        Pace pace{};
        bool operator==(const Counts &) const = default;
    };

    void add(const Counts &counts);
    void run();
    bool read();  // with fileMutex_ held; false: the file is there, but cannot be read
    bool write(); // adds what is not in the file yet; false: try again later

    const Clock clock_;
    const std::chrono::milliseconds delay_;

    std::mutex fileMutex_; // taken before mutex_, never by note()
    SharedFile file_;
    std::vector<UsageDay> kept_; // what the file has

    std::mutex mutex_;
    std::condition_variable wake_;
    bool stop_ = false;
    bool keeping_ = false; // there is a file
    std::map<std::chrono::sys_days, Counts> pending_; // to go into it
    UsageDay unkept_; // of the last day that something was counted without a file
    std::thread thread_; // (started with the first file)
};

} // namespace aster
