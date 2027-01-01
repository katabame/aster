#pragma once

#include "request.h"
#include "segments.h"

#include <cstddef>
#include <deque>
#include <string>

namespace aster {

// Long readings that are typed with live conversion. To convert a sentence of a hundred kana takes
// a third of a second, and with each key it is converted again. What was typed long ago no longer
// changes, though: its conversion is kept, and only the end is converted, as what comes after it.
class LongReadings {
public:
    struct Front {
        size_t kana = 0; // of the reading (0: nothing is kept)
        std::string text;
    };
    // What is kept for the beginning of this reading, by the conversions before.
    Front frontOf(const ConversionRequest &request, const SegmentData &data) const;
    // The request for what comes after it.
    static ConversionRequest after(const ConversionRequest &request, const Front &front);
    // All of a reading was converted to this, with that front.
    void note(const ConversionRequest &request, const Front &front, const std::string &text);
    void clear() { known_.clear(); }

private:
    struct Known {
        ZenzCondition condition;
        std::u32string reading;
        std::string text;
        Front front;
    };
    std::deque<Known> known_; // the latest first
};

} // namespace aster
