#pragma once

#include <filesystem>
#include <optional>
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

// The file to write for `path`: what it links to, so that replacing the file
// keeps a symbolic link (of a directory with the user's settings, say).
inline std::filesystem::path linkTarget(const std::filesystem::path &path) {
    std::error_code ec;
    if (!std::filesystem::is_symlink(path, ec)) {
        return path;
    }
    auto target = std::filesystem::canonical(path, ec);
    return ec ? path : target;
}

// All that is in a file. nullopt: it cannot be read (now), or is a folder. Files that are
// read whole are read with this: it does not throw.
std::optional<std::string> fileContents(const std::filesystem::path &path);
// The text in `bytes`, of a file in UTF-8 or UTF-16 (with a byte order mark).
// nullopt: it is in another encoding, or no text.
std::optional<std::string> decodeText(std::string_view bytes);

// Puts `tmp` in the place of `target` as one step. On Windows that fails while
// another program reads the file: it is tried for a moment.
bool replaceFile(const std::filesystem::path &tmp, const std::filesystem::path &target);
// The same for taking a file away. False: it is still there.
bool removeFile(const std::filesystem::path &path);

// The UTF-8 form of a filesystem path.
inline std::string toU8Path(const std::filesystem::path &path) {
    const std::u8string s = path.u8string();
    return std::string(s.begin(), s.end());
}

} // namespace aster
