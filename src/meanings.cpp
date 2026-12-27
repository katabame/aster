#include "meanings.h"

#include "utf8.h"

#include <algorithm>
#include <utility>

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
    std::string joined;
    for (const std::string &sense : senses(text, 2)) {
        joined += (joined.empty() ? "" : " / ") + sense;
    }
    std::u32string chars = toU32(joined);
    if (chars.size() > maxChars) {
        chars.resize(maxChars > 0 ? maxChars - 1 : 0);
        chars += U'…';
        return toU8(chars);
    }
    return joined;
}

std::vector<std::string> Meanings::senses(std::string_view text, size_t limit) const {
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
    std::vector<std::string> out;
    // (What only names the word again tells nothing: 網膜炎 is 網膜炎, おねがいの漢字表記.)
    auto look = [&](const Dictionary &dictionary) {
        if (!out.empty()) {
            return;
        }
        for (auto &entry : dictionary.lookup(key, limit)) {
            if (entry.word != key && !entry.word.ends_with("漢字表記")) {
                out.push_back(std::move(entry.word));
            }
        }
    };
    // The dictionaries give every way to write a word of Japanese origin what its reading
    // means (変える: a frog). The words from Chinese have entries of their own, which tell more
    // than the notes.
    const bool compound = isCompound(text);
    if (!ascii && !compound) {
        look(notes_);
    }
    if (!ascii) {
        look(japanese_);
    }
    if (compound) {
        look(notes_);
    }
    look(dictionary_);
    return out;
}

} // namespace aster
