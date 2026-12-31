#include "utf8.h"

#include <chrono>
#include <cstdint>
#include <fstream>
#include <system_error>
#include <thread>

namespace aster {

std::u32string toU32(std::string_view s) {
    std::u32string out;
    out.reserve(s.size());
    size_t i = 0;
    while (i < s.size()) {
        unsigned char c = static_cast<unsigned char>(s[i]);
        char32_t cp;
        int len;
        if (c < 0x80) {
            cp = c;
            len = 1;
        } else if ((c >> 5) == 0x6) {
            cp = c & 0x1F;
            len = 2;
        } else if ((c >> 4) == 0xE) {
            cp = c & 0x0F;
            len = 3;
        } else if ((c >> 3) == 0x1E) {
            cp = c & 0x07;
            len = 4;
        } else {
            ++i; // invalid lead byte: skip
            continue;
        }
        if (i + len > s.size()) {
            break;
        }
        bool ok = true;
        for (int k = 1; k < len; ++k) {
            unsigned char cc = static_cast<unsigned char>(s[i + k]);
            if ((cc >> 6) != 0x2) {
                ok = false;
                break;
            }
            cp = (cp << 6) | (cc & 0x3F);
        }
        if (ok) {
            out.push_back(cp);
            i += len;
        } else {
            ++i;
        }
    }
    return out;
}

static void append(std::string &out, char32_t c) {
    if (c < 0x80) {
        out.push_back(static_cast<char>(c));
    } else if (c < 0x800) {
        out.push_back(static_cast<char>(0xC0 | (c >> 6)));
        out.push_back(static_cast<char>(0x80 | (c & 0x3F)));
    } else if (c < 0x10000) {
        out.push_back(static_cast<char>(0xE0 | (c >> 12)));
        out.push_back(static_cast<char>(0x80 | ((c >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (c & 0x3F)));
    } else {
        out.push_back(static_cast<char>(0xF0 | (c >> 18)));
        out.push_back(static_cast<char>(0x80 | ((c >> 12) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | ((c >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (c & 0x3F)));
    }
}

std::string toU8(std::u32string_view s) {
    std::string out;
    out.reserve(s.size() * 3);
    for (char32_t c : s) {
        append(out, c);
    }
    return out;
}

std::string toU8(char32_t c) {
    std::string out;
    append(out, c);
    return out;
}

Utf8State checkUtf8(std::string_view s) {
    size_t i = 0;
    while (i < s.size()) {
        const unsigned char c = static_cast<unsigned char>(s[i]);
        size_t len;
        if (c < 0x80) {
            len = 1;
        } else if (c >= 0xC2 && c <= 0xDF) {
            len = 2;
        } else if (c >= 0xE0 && c <= 0xEF) {
            len = 3;
        } else if (c >= 0xF0 && c <= 0xF4) {
            len = 4;
        } else {
            return Utf8State::Invalid;
        }
        for (size_t k = 1; k < len; ++k) {
            if (i + k >= s.size()) {
                return Utf8State::IncompleteTail;
            }
            if ((static_cast<unsigned char>(s[i + k]) & 0xC0) != 0x80) {
                return Utf8State::Invalid;
            }
        }
        i += len;
    }
    return Utf8State::Valid;
}

bool incompleteTailRange(std::string_view s, char32_t *low, char32_t *high) {
    // Find the lead byte of the last character.
    size_t start = s.size();
    while (start > 0 && s.size() - start < 4) {
        --start;
        if ((static_cast<unsigned char>(s[start]) & 0xC0) != 0x80) {
            break;
        }
    }
    if (start >= s.size()) {
        return false;
    }
    const unsigned char lead = static_cast<unsigned char>(s[start]);
    size_t len;
    char32_t value;
    if (lead >= 0xC2 && lead <= 0xDF) {
        len = 2;
        value = lead & 0x1F;
    } else if (lead >= 0xE0 && lead <= 0xEF) {
        len = 3;
        value = lead & 0x0F;
    } else if (lead >= 0xF0 && lead <= 0xF4) {
        len = 4;
        value = lead & 0x07;
    } else {
        return false;
    }
    const size_t have = s.size() - start;
    if (have >= len) {
        return false; // complete
    }
    for (size_t k = 1; k < have; ++k) {
        value = (value << 6) | (static_cast<unsigned char>(s[start + k]) & 0x3F);
    }
    char32_t lo = value, hi = value;
    for (size_t k = have; k < len; ++k) {
        lo = (lo << 6) | 0x00;
        hi = (hi << 6) | 0x3F;
    }
    *low = lo;
    *high = hi;
    return true;
}

std::optional<std::string> fileContents(const std::filesystem::path &path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        return std::nullopt;
    }
    // (Not with an istreambuf_iterator, which throws where reading fails. That is so for a
    // folder on Linux: it can be opened like a file.)
    constexpr size_t kPart = 1 << 16;
    std::string contents;
    size_t size = 0;
    while (in) {
        contents.resize(size + kPart);
        in.read(contents.data() + size, kPart);
        size += static_cast<size_t>(in.gcount());
    }
    contents.resize(size);
    // (Windows takes an error for the end. The size is asked of the file that was read: another
    // may be in its place by now.)
    const bool failed = in.bad();
    in.clear();
    in.seekg(0, std::ios::end);
    const auto whole = in.tellg();
    if (failed || (whole > 0 && size < static_cast<size_t>(whole))) {
        return std::nullopt;
    }
    return contents;
}

bool replaceFile(const std::filesystem::path &tmp, const std::filesystem::path &target) {
    std::error_code ec;
    std::filesystem::rename(tmp, target, ec);
#ifdef _WIN32
    for (int tries = 0; ec && tries < 10; ++tries) {
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
        std::filesystem::rename(tmp, target, ec);
    }
#endif
    return !ec;
}

bool removeFile(const std::filesystem::path &path) {
    std::error_code ec;
    std::filesystem::remove(path, ec);
#ifdef _WIN32
    for (int tries = 0; ec && tries < 10; ++tries) {
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
        std::filesystem::remove(path, ec);
    }
#endif
    return !ec;
}

std::optional<std::string> decodeText(std::string_view bytes) {
    if (bytes.substr(0, 3) == "\xEF\xBB\xBF") {
        bytes.remove_prefix(3);
    }
    const bool little = bytes.substr(0, 2) == "\xFF\xFE";
    if (!little && bytes.substr(0, 2) != "\xFE\xFF") {
        if (checkUtf8(bytes) != Utf8State::Valid) {
            return std::nullopt;
        }
        return std::string(bytes);
    }
    bytes.remove_prefix(2);
    std::u32string text;
    char32_t high = 0;
    for (size_t i = 0; i + 1 < bytes.size(); i += 2) {
        const auto a = static_cast<unsigned char>(bytes[i]);
        const auto b = static_cast<unsigned char>(bytes[i + 1]);
        const char32_t unit = little ? a | b << 8 : b | a << 8;
        if (unit >= 0xD800 && unit < 0xDC00) {
            high = unit;
        } else if (unit >= 0xDC00 && unit < 0xE000) {
            if (high != 0) {
                text += 0x10000 + ((high - 0xD800) << 10) + (unit - 0xDC00);
            }
            high = 0;
        } else {
            text += unit;
            high = 0;
        }
    }
    return toU8(text);
}

} // namespace aster
