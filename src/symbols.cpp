#include "symbols.h"

#include "utf8.h"

#include <algorithm>
#include <utility>
#include <vector>

namespace aster {

namespace {

constexpr char32_t kWide = U'！' - U'!'; // from ASCII to its full-width form

bool isDigit(char32_t c) { return c >= U'0' && c <= U'9'; }
bool isLetter(char32_t c) { return (c >= U'a' && c <= U'z') || (c >= U'A' && c <= U'Z'); }
bool isVisible(char32_t c) { return c > U' ' && c < 0x7F; }
bool isSymbol(char32_t c) { return isVisible(c) && !isDigit(c) && !isLetter(c); }

// The key that types the symbol, whichever width it has (0: none does).
char keyOf(char32_t c) {
    if (c == U'〜') {
        return '~';
    }
    if (c >= U'！' && c <= U'～') {
        c -= kWide;
    }
    return isSymbol(c) ? static_cast<char>(c) : '\0';
}

// Their keys type the full width in any case (！, ・): one in half width was
// typed as part of an English word, or is of a word of the dictionary.
bool isTypedWide(char key) { return std::string_view("!?~/[]").find(key) != std::string_view::npos; }

bool isBracket(char key) { return std::string_view("(){}").find(key) != std::string_view::npos; }

// Between letters or digits, with no other than symbols between.
bool isWithinWord(const std::u32string &text, size_t at) {
    size_t left = at, right = at + 1;
    while (left > 0 && isSymbol(text[left - 1])) {
        --left;
    }
    while (right < text.size() && isSymbol(text[right])) {
        ++right;
    }
    return left > 0 && right < text.size() && isVisible(text[left - 1]) && isVisible(text[right]);
}

bool isShortcode(std::u32string_view code) { // smile, +1
    return code.size() >= 2 && !std::all_of(code.begin(), code.end(), isDigit) &&
           std::all_of(code.begin(), code.end(), [](char32_t c) {
               return isDigit(c) || isLetter(c) || c == U'_' || c == U'-' || c == U'+';
           });
}

// Which characters are of an address (https://…) or of an emoji shortcode
// (:party_parrot:), which an application may know.
std::vector<bool> addressesIn(const std::u32string &text) {
    std::vector<bool> found(text.size(), false);
    auto mark = [&found](size_t begin, size_t end) {
        std::fill(found.begin() + static_cast<std::ptrdiff_t>(begin),
                  found.begin() + static_cast<std::ptrdiff_t>(end), true);
    };
    for (size_t begin = 0; begin < text.size(); ++begin) {
        size_t end = begin;
        while (end < text.size() && isVisible(text[end])) {
            ++end;
        }
        const auto run = std::u32string_view(text).substr(begin, end - begin);
        if (run.find(U"://") != std::u32string_view::npos) {
            mark(begin, end);
        } else {
            for (size_t open = run.find(U':'); open != std::u32string_view::npos;) {
                const size_t close = run.find(U':', open + 1);
                if (close == std::u32string_view::npos) {
                    break;
                }
                if (isShortcode(run.substr(open + 1, close - open - 1))) {
                    mark(begin + open, begin + close + 1);
                }
                open = close;
            }
        }
        begin = end;
    }
    return found;
}

} // namespace

SymbolForms SymbolForms::parse(std::string_view list) {
    // Other characters that are written for a key.
    constexpr std::pair<char32_t, char> kOthers[] = {
        {U'”', '"'}, {U'’', '\''}, {U'￥', '\\'}, {U'¥', '\\'}};
    SymbolForms forms;
    for (const char32_t c : toU32(std::string(list))) {
        char key = keyOf(c);
        for (const auto &[other, of] : kOthers) {
            key = c == other ? of : key;
        }
        if (key == '\0' || key == ',' || key == '.') {
            continue;
        }
        if (char32_t &form = forms.forms_[static_cast<size_t>(key)]; form == 0) {
            form = c;
        }
    }
    return forms;
}

void SymbolForms::apply(std::u32string &text, bool secret) const {
    if (empty()) {
        return;
    }
    const std::u32string plain = text;
    std::vector<bool> addresses; // (looked for once one is needed)
    for (size_t i = 0; i < plain.size(); ++i) {
        const char key = keyOf(plain[i]);
        const char32_t form = key ? of(key) : 0;
        const bool half = plain[i] == static_cast<char32_t>(key);
        if (form == 0) {
            continue;
        }
        if (form == static_cast<char32_t>(key)) {
            text[i] = form; // in half width
        } else if (!half) {
            // 〜 and ～ are both in full width. A date stays as it is typed.
            if (key == '~') {
                text[i] = form;
            } else if (key == '/' && i > 0 && i + 1 < plain.size() && isDigit(plain[i - 1]) &&
                       isDigit(plain[i + 1])) {
                text[i] = U'/';
            }
        } else if (!secret && !isTypedWide(key) && (isBracket(key) || !isWithinWord(plain, i))) {
            if (addresses.empty()) {
                addresses = addressesIn(plain);
            }
            text[i] = addresses[i] ? text[i] : form;
        }
    }
}

} // namespace aster
