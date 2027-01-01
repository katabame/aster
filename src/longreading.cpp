#include "longreading.h"

#include "utf8.h"

#include <algorithm>
#include <utility>

namespace aster {

namespace {

// So many kana at least are converted each time: what comes after a word tells which one it is.
// Once there are more than the most, the front goes on up to there.
constexpr size_t kLeast = 18, kMost = 36;
constexpr size_t kNoted = 20;   // kana from which on a conversion is kept
constexpr size_t kLatest = 6;   // conversions
constexpr size_t kContext = 40; // characters of the left context, as the session has them

} // namespace

LongReadings::Front LongReadings::frontOf(const ConversionRequest &request,
                                          const SegmentData &data) const {
    const std::u32string &reading = request.kana;
    if (reading.size() <= kLongReading) {
        return {};
    }
    for (const Known &known : known_) {
        const size_t common = static_cast<size_t>(
            std::mismatch(reading.begin(), reading.end(), known.reading.begin(), known.reading.end())
                .first - reading.begin());
        if (!(known.condition == request.condition) || common < known.front.kana ||
            reading.size() < known.front.kana + kLeast) {
            continue; // (something else, or taken back: an older one may have less)
        }
        Front front = known.front;
        if (front.kana > 0 && reading.size() - front.kana <= kMost) {
            return front;
        }
        const std::u32string text = toU32(known.text);
        const size_t shown = toU32(front.text).size();
        for (const auto &segment :
             findSegments(std::u32string_view(text).substr(std::min(shown, text.size())),
                          std::u32string_view(known.reading).substr(front.kana), data)) {
            if (front.kana + segment.reading.size() + kLeast > common) {
                break;
            }
            front.kana += segment.reading.size();
            front.text += toU8(segment.text);
        }
        if (front.kana > 0) {
            return front;
        }
    }
    return {};
}

ConversionRequest LongReadings::after(const ConversionRequest &request, const Front &front) {
    ConversionRequest rest = request;
    if (front.kana > 0) {
        rest.kana.erase(0, front.kana);
        rest.length = rest.kana.size();
        const std::u32string left = toU32(request.condition.leftContext) + toU32(front.text);
        rest.condition.leftContext =
            toU8(std::u32string_view(left).substr(left.size() - std::min(left.size(), kContext)));
    }
    return rest;
}

void LongReadings::note(const ConversionRequest &request, const Front &front,
                        const std::string &text) {
    if (request.kana.size() < kNoted || text.empty()) {
        return;
    }
    std::erase_if(known_, [&](const Known &known) {
        return known.reading == request.kana && known.condition == request.condition;
    });
    known_.push_front({request.condition, request.kana, text, front});
    known_.resize(std::min(known_.size(), kLatest));
}

} // namespace aster
