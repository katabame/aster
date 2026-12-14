#pragma once

#include <string>

namespace aster {

// Incremental romaji → hiragana converter.
//
// The caller keeps the unresolved romaji in `pending`. Each call to feed()
// appends one ASCII character and returns the kana that became fixed.
class Romaji {
public:
    // Feeds one character. Returns the newly determined kana.
    static std::u32string feed(std::string &pending, char c);
    // Resolves whatever is left in `pending` (e.g. trailing "n" → "ん").
    static std::u32string flush(std::string &pending);
    // Whether `c` may start or continue a romaji sequence / maps to a symbol.
    static bool accepts(char c);
    // Whether `pending` + `c` is a (prefix of a) romaji sequence.
    static bool continues(const std::string &pending, char c);
};

} // namespace aster
