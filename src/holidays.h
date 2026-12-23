#pragma once

#include <chrono>
#include <optional>
#include <string_view>

namespace aster {

// Japan's public holidays, worked out from the law as it is since 2022. They
// are known up to 2099 (the equinoxes by a formula that holds until then).

// The name of the holiday (敬老の日, 振替休日, ...); empty: it is none, or a day
// of other years.
std::string_view holidayOn(std::chrono::sys_days day);

// The next day of the holiday that reads so (けいろうのひ), `from` included.
struct Holiday {
    std::chrono::sys_days day;
    std::string_view name;
};
std::optional<Holiday> nextHoliday(std::string_view reading, std::chrono::sys_days from);

// The day `count` working days after `from`, or before it (negative): not
// Saturdays, Sundays and holidays, nor December 29 to January 3. nullopt: that
// is outside of the years above.
struct WorkingDay {
    std::chrono::sys_days day;
    bool overNewYear = false; // some of the latter were left out
};
std::optional<WorkingDay> workingDayFrom(std::chrono::sys_days from, int count);

// How many working days there are after `from` until `to`, which counts too.
struct WorkingDays {
    int count = 0;
    bool overNewYear = false;
};
std::optional<WorkingDays> workingDaysUntil(std::chrono::sys_days from, std::chrono::sys_days to);

} // namespace aster
