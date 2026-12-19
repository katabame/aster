#include "composer.h"

#include "kanalayout.h"
#include "utf8.h"

#include <algorithm>
#include <cctype>

namespace aster {

void Composer::insert(char c) {
    const bool upper = std::isupper(static_cast<unsigned char>(c));
    if (alphaMode_ || upper || (!table().accepts(c) && !table().continues(pending_, c))) {
        flush();
        insertLiteral(std::u32string(1, static_cast<char32_t>(c)));
        return;
    }
    auto out = table().feed(pending_, c);
    kana_.insert(cursor_, out);
    cursor_ += out.size();
}

void Composer::insertKana(char32_t kana) {
    flush();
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
    alphaMode_ = on;
}

void Composer::insertLiteral(std::u32string_view text) {
    flush();
    kana_.insert(cursor_, text);
    cursor_ += text.size();
}

void Composer::replaceBeforeCursor(size_t n, std::u32string_view text) {
    flush();
    n = std::min(n, cursor_);
    kana_.erase(cursor_ - n, n);
    cursor_ -= n;
    insertLiteral(text);
}

void Composer::flush() {
    if (pending_.empty()) {
        return;
    }
    auto out = table().flush(pending_);
    kana_.insert(cursor_, out);
    cursor_ += out.size();
}

void Composer::backspace() {
    if (!pending_.empty()) {
        pending_.pop_back();
        return;
    }
    if (cursor_ > 0) {
        kana_.erase(cursor_ - 1, 1);
        --cursor_;
    }
}

void Composer::del() {
    flush();
    if (cursor_ < kana_.size()) {
        kana_.erase(cursor_, 1);
    }
}

void Composer::insertFront(std::u32string_view text) {
    kana_.insert(0, text);
    cursor_ += text.size();
}

void Composer::moveLeft() {
    flush();
    if (cursor_ > 0) {
        --cursor_;
    }
}

void Composer::moveRight() {
    flush();
    if (cursor_ < kana_.size()) {
        ++cursor_;
    }
}

void Composer::moveHome() {
    flush();
    cursor_ = 0;
}

void Composer::moveEnd() {
    flush();
    cursor_ = kana_.size();
}

void Composer::clear() {
    kana_.clear();
    pending_.clear();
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
    n = std::min(n, kana_.size());
    kana_.erase(0, n);
    cursor_ = kana_.size();
}

} // namespace aster
