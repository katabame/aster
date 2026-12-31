#include "composer.h"

#include "kanalayout.h"
#include "letters.h"
#include "tokens.h"
#include "utf8.h"

#include <algorithm>
#include <cctype>
#include <utility>

namespace aster {

void Composer::insert(char c) {
    if (alphaMode_ || !keepTyped_) {
        type(c);
        return;
    }
    if (c == ' ') { // (between words of English: what is typed as it is ends)
        flush();
        forgetKeys();
        put(U" ");
        return;
    }
    if (keys_.empty()) {
        keysBegin_ = cursor_;
        keys_ = pending_; // (left by BackSpace)
        if (pending_.empty() && resumeToken()) {
            put(std::u32string(1, static_cast<char32_t>(c)));
            return;
        }
    }
    keys_ += c;
    if (verbatim_) {
        put(std::u32string(1, static_cast<char32_t>(c)));
        return;
    }
    const size_t before = cursor_;
    const bool digit = isAsciiDigit(static_cast<unsigned char>(c));
    std::string number; // what the key may go on with
    if (isNumberKey(c) && (digit || pending_.empty())) {
        if (number_.empty()) {
            findNumber(true);
        }
        number = number_;
    }
    number_.clear();
    type(c);
    // (A number begins with a digit, or with the minus that is typed first.)
    if (isNumberKey(c) && pending_.empty() && cursor_ > before &&
        (digit || (cursor_ == before + 1 && (!number.empty() || (c == '-' && before == 0))))) {
        // (Letters may have come between them: 1.5n3.)
        number_ = (cursor_ == before + 1 ? number : std::string()) + c;
        spellNumber();
    } else if (const auto begin = beginOfToken(keys_, beginsWord(keysBegin_))) {
        Composer kana; // of what is before it
        kana.setTable(table_);
        kana.setKeepTyped(true);
        for (const char key : std::string_view(keys_).substr(0, *begin)) {
            kana.insert(key);
        }
        pending_.clear();
        kana_.erase(keysBegin_, cursor_ - keysBegin_);
        cursor_ = keysBegin_;
        put(kana.kana());
        tokenBegin_ = cursor_;
        put(toU32(keys_.substr(*begin)));
        verbatim_ = true;
    }
}

void Composer::type(char c) {
    const bool upper = std::isupper(static_cast<unsigned char>(c));
    if (alphaMode_ || upper || (!table().accepts(c) && !table().continues(pending_, c))) {
        resolve();
        put(std::u32string(1, static_cast<char32_t>(c)));
    } else {
        put(table().feed(pending_, c));
    }
}

void Composer::put(std::u32string_view text) {
    kana_.insert(cursor_, text);
    cursor_ += text.size();
}

void Composer::forgetKeys() {
    number_.clear();
    keys_.clear();
    verbatim_ = false;
}

bool Composer::beginsWord(size_t at) const { return at == 0 || kana_[at - 1] == U' '; }

bool Composer::resumeToken() {
    size_t begin = cursor_, end = cursor_;
    while (begin > 0 && isVisibleAscii(kana_[begin - 1])) {
        --begin;
    }
    while (end < kana_.size() && isVisibleAscii(kana_[end])) {
        ++end;
    }
    if (begin == cursor_) {
        return false;
    }
    const std::string run = toU8(kana_.substr(begin, end - begin));
    if (cursor_ < end) { // (main.|pp)
        return std::any_of(run.begin(), run.end(), isAsciiLetter) &&
               std::any_of(run.begin(), run.end(),
                           [](char32_t c) { return !isAsciiLetter(c) && !isAsciiDigit(c); });
    }
    if (const auto at = tokenWithin(run, beginsWord(begin))) {
        tokenBegin_ = begin + *at;
        keysBegin_ = begin;
        keys_ = run;
        verbatim_ = true; // (the key goes to them)
    }
    return false;
}

void Composer::findNumber(bool word) {
    size_t begin = cursor_;
    while (begin > 0 && kana_[begin - 1] < 0x80 && isNumberKey(static_cast<char>(kana_[begin - 1]))) {
        --begin;
    }
    if (!word && begin > 0 && isAsciiLetter(kana_[begin - 1])) {
        return;
    }
    while (begin < cursor_ && !isAsciiDigit(kana_[begin]) && !(begin == 0 && kana_[0] == U'-')) {
        ++begin;
    }
    number_ = toU8(kana_.substr(begin, cursor_ - begin));
}

void Composer::spellNumber() {
    const auto kept = symbolsOfNumber(number_);
    const size_t begin = cursor_ - number_.size();
    for (size_t i = 0; i < number_.size(); ++i) {
        const char c = number_[i];
        if (isAsciiDigit(static_cast<unsigned char>(c))) {
            continue;
        }
        std::string pending;
        const std::u32string made =
            !kept[i] && table().accepts(c) ? table().feed(pending, c) : std::u32string();
        kana_[begin + i] = made.size() == 1 ? made.front() : static_cast<char32_t>(c);
    }
}

void Composer::insertKana(char32_t kana) {
    flush();
    forgetKeys();
    if (cursor_ > 0) {
        if (const char32_t marked = addVoicedMark(kana_[cursor_ - 1], kana)) {
            kana_[cursor_ - 1] = marked;
            return;
        }
    }
    insertLiteral(std::u32string(1, kana));
}

void Composer::setAlphaMode(bool on) {
    if (on) {
        flush();
    }
    if (on != alphaMode_) {
        forgetKeys();
    }
    alphaMode_ = on;
}

void Composer::insertLiteral(std::u32string_view text) {
    flush();
    forgetKeys();
    put(text);
}

void Composer::replaceBeforeCursor(size_t n, std::u32string_view text) {
    flush();
    n = std::min(n, cursor_);
    kana_.erase(cursor_ - n, n);
    cursor_ -= n;
    insertLiteral(text);
}

void Composer::flush() {
    if (!pending_.empty()) {
        resolve();
        forgetKeys(); // (n, and then a: んあ)
    }
}

void Composer::resolve() { put(table().flush(pending_)); }

void Composer::backspace() {
    if (verbatim_) { // (without the last of them, they may make kana again)
        const std::string keys = keys_.substr(0, keys_.size() - 1);
        kana_.erase(keysBegin_, cursor_ - keysBegin_);
        cursor_ = keysBegin_;
        forgetKeys();
        for (const char key : keys) {
            insert(key);
        }
        return;
    }
    if (!pending_.empty()) {
        pending_.pop_back();
        keys_.resize(keys_.size() - std::min<size_t>(keys_.size(), 1));
        return;
    }
    keys_.clear();
    if (cursor_ > 0) {
        if (keepTyped_ && !alphaMode_ && number_.empty()) {
            findNumber(false);
        }
        kana_.erase(cursor_ - 1, 1);
        --cursor_;
        if (!number_.empty()) {
            number_.pop_back();
            spellNumber();
        }
    }
}

void Composer::del() {
    flush();
    forgetKeys();
    if (cursor_ < kana_.size()) {
        kana_.erase(cursor_, 1);
    }
}

void Composer::insertFront(std::u32string_view text) {
    kana_.insert(0, text);
    cursor_ += text.size();
    keysBegin_ += text.size();
    tokenBegin_ += text.size();
}

void Composer::moveLeft() {
    flush();
    forgetKeys();
    if (cursor_ > 0) {
        --cursor_;
    }
}

void Composer::moveRight() {
    flush();
    forgetKeys();
    if (cursor_ < kana_.size()) {
        ++cursor_;
    }
}

void Composer::moveHome() {
    flush();
    forgetKeys();
    cursor_ = 0;
}

void Composer::moveEnd() {
    flush();
    forgetKeys();
    cursor_ = kana_.size();
}

void Composer::moveTo(size_t at) {
    flush();
    forgetKeys();
    cursor_ = std::min(at, kana_.size());
}

void Composer::eraseTo(size_t at) {
    flush();
    forgetKeys();
    at = std::min(at, kana_.size());
    const size_t begin = std::min(at, cursor_), end = std::max(at, cursor_);
    kana_.erase(begin, end - begin);
    cursor_ = begin;
}

void Composer::clear() {
    kana_.clear();
    pending_.clear();
    forgetKeys();
    cursor_ = 0;
    alphaMode_ = false;
}

std::u32string Composer::displayText() const {
    std::u32string s = kana_.substr(0, cursor_);
    s += toU32(pending_);
    s += kana_.substr(cursor_);
    return s;
}

size_t Composer::displayCursor() const { return cursor_ + pending_.size(); }

std::u32string Composer::kana() const {
    std::string pending = pending_;
    std::u32string s = kana_.substr(0, cursor_);
    s += table().flush(pending);
    s += kana_.substr(cursor_);
    return s;
}

void Composer::eraseFront(size_t n) {
    flush();
    forgetKeys();
    n = std::min(n, kana_.size());
    kana_.erase(0, n);
    cursor_ = kana_.size();
}

} // namespace aster
