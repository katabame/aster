#include "meanings.h"

#include "utf8.h"

#include <algorithm>

namespace aster {

namespace {

bool isKanji(char32_t c) {
    return (c >= 0x3400 && c <= 0x9fff) || (c >= 0xf900 && c <= 0xfaff) || c == U'々';
}

// Two kanji or more, and nothing else.
bool isCompound(std::string_view text) {
    const std::u32string chars = toU32(text);
    return chars.size() > 1 && std::all_of(chars.begin(), chars.end(), isKanji);
}

} // namespace

std::string Meanings::compare(std::string_view text) const {
    const auto notes = notes_.lookup(std::string(text), 1);
    return notes.empty() ? describe(text) : std::string(notes.front().word);
}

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
    // The dictionaries give every way to write a word of Japanese origin what its reading
    // means (変える: a frog). The words from Chinese have entries of their own, which tell more
    // than the notes.
    std::vector<Dictionary::Entry> entries;
    if (!ascii && !isCompound(text)) {
        entries = notes_.lookup(key, 1);
    }
    if (!ascii && entries.empty()) {
        entries = japanese_.lookup(key, 2);
    }
    if (entries.empty()) {
        entries = dictionary_.lookup(key, 2);
    }
    if (!ascii && entries.empty()) {
        entries = notes_.lookup(key, 1);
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
