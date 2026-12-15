#include "keyshift.h"

#include "composer.h"

#include <array>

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
    for (const char32_t c : reading) {
        if (c < 0x80 && c != U'-' && !(c >= U'0' && c <= U'9')) {
            return false; // a letter or a symbol left over
        }
    }
    return true;
}

std::u32string readingOf(std::string_view typed) {
    Composer composer;
    for (const char c : typed) {
        composer.insert(c);
    }
    composer.flush();
    return composer.kana();
}

std::optional<std::u32string> correctKeyShift(std::string_view typed) {
    if (typed.empty() || isCleanReading(readingOf(typed))) {
        return std::nullopt;
    }
    std::optional<std::u32string> found;
    for (const int direction : {-1, 1}) {
        const auto shifted = shiftKeys(typed, direction);
        if (!shifted) {
            continue;
        }
        auto reading = readingOf(*shifted);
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
