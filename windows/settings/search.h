#pragma once

// Finding a setting by what is typed in the settings window.

#include "kana.h"
#include "utf8.h"

#include <algorithm>
#include <string>
#include <string_view>

namespace aster::win {

// Without what does not matter: case, width, and which kana.
inline std::u32string searchForm(std::string_view text) {
    std::u32string form = toU32(std::string(text));
    for (char32_t &c : form) {
        if (c >= U'！' && c <= U'～') {
            c = c - U'！' + U'!';
        } else if (c == U'　') {
            c = U' ';
        }
        if (c >= U'A' && c <= U'Z') {
            c = c - U'A' + U'a';
        }
    }
    return katakanaToHiragana(form);
}

// Whether all words of `query` are in `text`. Nothing is asked for: false.
inline bool findsSetting(std::string_view text, std::string_view query) {
    const std::u32string in = searchForm(text), words = searchForm(query);
    bool any = false;
    for (size_t at = 0; at < words.size();) {
        const size_t end = std::min(words.find(U' ', at), words.size());
        if (end > at) {
            if (in.find(words.substr(at, end - at)) == std::u32string::npos) {
                return false;
            }
            any = true;
        }
        at = end + 1;
    }
    return any;
}

} // namespace aster::win
