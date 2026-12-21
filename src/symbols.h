#pragma once

#include <array>
#include <string>
#include <string_view>

namespace aster {

// The symbols to be written in full or in half width (the setting Symbols):
// those that are listed, in the form they are listed in (（）：!?).
class SymbolForms {
public:
    // The first form listed of a symbol counts. Letters, digits, and the , and
    // . of the setting Punctuation are passed over.
    static SymbolForms parse(std::string_view list);

    bool empty() const { return *this == SymbolForms(); }
    // What is written for the symbol of a key, such as '(' (0: not listed).
    char32_t of(char key) const { return forms_[static_cast<unsigned char>(key) & 0x7F]; }
    // Writes the symbols of a text so, each in the place of one character.
    // What is part of a word, a time or an address stays (Q&A, 12:30,
    // https://…), and nothing gets wider in a `secret` text.
    void apply(std::u32string &text, bool secret = false) const;

    bool operator==(const SymbolForms &) const = default;

private:
    std::array<char32_t, 128> forms_{};
};

} // namespace aster
