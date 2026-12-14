#include "meanings.h"

#include "utf8.h"

#include <algorithm>

namespace aster {

std::string Meanings::describe(std::string_view text, size_t maxChars) const {
    if (text.empty() || !dictionary_.loaded()) {
        return {};
    }
    std::string key(text);
    // English words are listed in lower case.
    if (std::all_of(key.begin(), key.end(), [](char c) { return (c & 0x80) == 0; })) {
        for (char &c : key) {
            if (c >= 'A' && c <= 'Z') {
                c = static_cast<char>(c - 'A' + 'a');
            }
        }
    }
    std::string joined;
    for (const auto &entry : dictionary_.lookup(key, 2)) {
        if (!joined.empty()) {
            joined += " / ";
        }
        joined += entry.word;
    }
    std::u32string chars = toU32(joined);
    if (chars.size() > maxChars) {
        chars.resize(maxChars > 0 ? maxChars - 1 : 0);
        chars += U'…';
        return toU8(chars);
    }
    return joined;
}

} // namespace aster
