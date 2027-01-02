#include "keyshift.h"

#include "composer.h"
#include "letters.h"

#include <array>
#include <utility>

namespace aster {

namespace {

// The letter rows, with the keys right of P, L and M (US and JIS: P is
// followed by [ on US keyboards and by @ on JIS ones).
constexpr std::array<std::string_view, 4> kRows = {"qwertyuiop[", "qwertyuiop@", "asdfghjkl;",
                                                   "zxcvbnm,"};

bool isSmallKana(char32_t c) {
    switch (c) {
    case U'ぁ': case U'ぃ': case U'ぅ': case U'ぇ': case U'ぉ':
    case U'ゃ': case U'ゅ': case U'ょ': case U'ゎ': case U'っ': case U'ー':
        return true;
    default:
        return false;
    }
}

} // namespace

std::optional<std::string> shiftKeys(std::string_view typed, int direction) {
    std::string out;
    out.reserve(typed.size());
    for (const char c : typed) {
        bool found = false;
        for (const auto row : kRows) {
            const size_t i = row.find(c);
            if (i == std::string_view::npos) {
                continue;
            }
            const long j = static_cast<long>(i) + direction;
            if (j < 0 || j >= static_cast<long>(row.size())) {
                return std::nullopt;
            }
            out += row[static_cast<size_t>(j)];
            found = true;
            break;
        }
        if (!found) {
            out += c;
        }
    }
    return out;
}

bool isCleanReading(std::u32string_view reading) {
    if (reading.empty() || isSmallKana(reading.front())) {
        return false;
    }
    for (size_t i = 0; i < reading.size(); ++i) {
        const char32_t c = reading[i];
        const bool ofNumber = (c == U'.' || c == U',' || c == U'/') && i > 0 &&
                              i + 1 < reading.size() && isAsciiDigit(reading[i - 1]) &&
                              isAsciiDigit(reading[i + 1]);
        if (c < 0x80 && c != U'-' && !isAsciiDigit(c) && !ofNumber) {
            return false; // a letter or a symbol left over
        }
    }
    return true;
}

std::u32string readingOf(std::string_view typed, std::shared_ptr<const RomajiTable> table,
                         bool keepTyped) {
    Composer composer;
    composer.setTable(std::move(table));
    composer.setKeepTyped(keepTyped);
    for (const char c : typed) {
        composer.insert(c);
    }
    composer.flush();
    return composer.kana();
}

bool isNaturalReading(std::u32string_view reading) {
    if (!isCleanReading(reading)) {
        return false;
    }
    auto in = [](char32_t c, std::u32string_view set) {
        return set.find(c) != std::u32string_view::npos;
    };
    for (size_t i = 0; i < reading.size(); ++i) {
        const char32_t c = reading[i];
        const char32_t before = i > 0 ? reading[i - 1] : 0;
        bool natural = true;
        switch (c) {
        case U'ゔ': natural = false; break; // (typed for ヴ only)
        case U'ぁ': natural = in(before, U"ふつ"); break;
        case U'ぃ': natural = in(before, U"ふうてでつ"); break;
        case U'ぅ': natural = in(before, U"とど"); break;
        case U'ぇ': natural = in(before, U"ふうしじちつ"); break;
        case U'ぉ': natural = in(before, U"ふうつ"); break;
        case U'ゃ':
        case U'ゅ':
        case U'ょ': natural = in(before, U"きしちにひみりぎじぢびぴ"); break;
        case U'っ':
            // Not at the end, nor before a vowel, ん, or another small kana
            // (はっぉ: hello).
            natural = i + 1 < reading.size() && !isSmallKana(reading[i + 1]) &&
                      !in(reading[i + 1], U"あいうえおん");
            break;
        default: break;
        }
        if (!natural) {
            return false;
        }
    }
    return true;
}

std::optional<std::u32string> correctKeyShift(std::string_view typed,
                                              const std::shared_ptr<const RomajiTable> &table) {
    constexpr size_t kLeast = 4; // (fewer are a name as well: erp is no うぇお)
    if (typed.size() < kLeast || isCleanReading(readingOf(typed, table))) {
        return std::nullopt;
    }
    std::optional<std::u32string> found;
    for (const int direction : {-1, 1}) {
        const auto shifted = shiftKeys(typed, direction);
        if (!shifted) {
            continue;
        }
        auto reading = readingOf(*shifted, table);
        if (isCleanReading(reading)) {
            if (found) {
                return std::nullopt; // either way: no telling
            }
            found = std::move(reading);
        }
    }
    return found;
}

} // namespace aster
