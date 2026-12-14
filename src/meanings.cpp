#include "meanings.h"

#include "utf8.h"

#include <algorithm>

namespace aster {

std::string Meanings::describe(std::string_view text, size_t maxChars) const {
    if (text.empty() || !loaded()) {
        return {};
    }
    std::string key(text);
    // English words are listed in lower case.
    const bool ascii =
        std::all_of(key.begin(), key.end(), [](char c) { return (c & 0x80) == 0; });
    if (ascii) {
        for (char &c : key) {
            if (c >= 'A' && c <= 'Z') {
                c = static_cast<char>(c - 'A' + 'a');
            }
        }
    }
    std::vector<Dictionary::Entry> entries;
    if (!ascii) {
        entries = japanese_.lookup(key, 2);
    }
    if (entries.empty()) {
        entries = dictionary_.lookup(key, 2);
    }
    std::string joined;
    for (const auto &entry : entries) {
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
