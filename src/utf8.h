#pragma once

#include <filesystem>
#include <string>
#include <string_view>

namespace aster {

std::u32string toU32(std::string_view s);
std::string toU8(std::u32string_view s);
std::string toU8(char32_t c);

enum class Utf8State {
    Valid,
    IncompleteTail, // valid so far, but the last character is cut off
    Invalid,
};
// Validates UTF-8. Byte-level BPE models emit a multi-byte character in
// several tokens, so a partial output may legitimately end mid-character.
Utf8State checkUtf8(std::string_view s);

// For a string ending in an incomplete character, the range of code points
// that character can still become. Returns false when the string does not
// end in an incomplete character.
bool incompleteTailRange(std::string_view s, char32_t *low, char32_t *high);

// A filesystem path from UTF-8 (on Windows, narrow paths are in the ANSI
// code page, which cannot hold every file name).
inline std::filesystem::path pathFromUtf8(const std::string &utf8) {
    return std::filesystem::path(std::u8string(utf8.begin(), utf8.end()));
}

} // namespace aster
