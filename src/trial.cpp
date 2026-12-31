#include "trial.h"

#include "utf8.h"

#include <algorithm>
#include <utility>

namespace aster {

void Trial::Asking::submit(ConversionRequest request) {
    // (What only tells something: it is not to be kept.)
    if (request.kind == RequestKind::Suggest || request.kind == RequestKind::Phrase ||
        request.kind == RequestKind::Pace) {
        return;
    }
    request.useHistory = false;
    backend.submit(std::move(request));
}

Trial::Trial(Backend &backend, const Data &data, std::function<void()> changed)
    : backend_(backend), changed_(std::move(changed)) {
    if (!data.extras.empty()) {
        extras_.load(data.extras);
    }
    if (!data.shortcodes.empty()) {
        shortcodes_.load(data.shortcodes);
    }
    if (!data.english.empty()) {
        english_.load(data.english);
    }
    SessionHost &host = *this; // (nobody else has it as one)
    session_ = std::make_unique<Session>(backend_, host, config_);
}

void Trial::setConfig(const SessionConfig &config) {
    session_->reset();
    session_->forgetCommit();
    config_ = config;
    session_->abandon(); // (what the keys do is another now)
    changed_();
}

void Trial::press(const Key &key) {
    told_.clear();
    if (!session_->wantsKey(key) || !session_->processKey(key)) {
        take(key);
        session_->keyPassed(key);
    }
    changed_();
}

void Trial::clear() {
    session_->abandon();
    session_->forgetCommit();
    left_.clear();
    right_.clear();
    told_.clear();
    changed_();
}

void Trial::take(const Key &key) {
    using S = Key::Sym;
    if (key.modifier || key.ctrl || key.alt || key.super) {
        return;
    }
    switch (key.sym) {
    case S::Char: left_ += static_cast<char32_t>(static_cast<unsigned char>(key.ch)); break;
    case S::Space: left_ += U' '; break;
    case S::BackSpace:
        if (!left_.empty()) {
            left_.pop_back();
        }
        break;
    case S::Delete: right_.erase(0, 1); break;
    case S::Left:
        if (!left_.empty()) {
            right_.insert(0, 1, left_.back());
            left_.pop_back();
        }
        break;
    case S::Right:
        if (!right_.empty()) {
            left_ += right_.front();
            right_.erase(0, 1);
        }
        break;
    case S::Home: right_ = std::exchange(left_, {}) + right_; break;
    case S::End: left_ += std::exchange(right_, {}); break;
    default: break;
    }
}

void Trial::commit(const std::string &text) { left_ += toU32(text); }

void Trial::commitAround(const std::string &left, const std::string &right) {
    left_ += toU32(left);
    right_ = toU32(right) + right_;
}

void Trial::moveRight() {
    if (!right_.empty()) {
        left_ += right_.front();
        right_.erase(0, 1);
    }
}

void Trial::update(const SessionView &view) {
    view_ = view;
    changed_();
}

void Trial::notify(const std::string &text) {
    told_ = text;
    changed_();
}

std::optional<std::string> Trial::surroundingText() { return toU8(left_); }

std::string Trial::textAfterCaret() { return toU8(right_.substr(0, 40)); }

std::optional<std::string> Trial::textBeforeCaret(size_t length) {
    return toU8(left_.substr(left_.size() - std::min(length, left_.size())));
}

void Trial::deleteBeforeCaret(const std::string &text) {
    if (const std::u32string chars = toU32(text); left_.ends_with(chars)) {
        left_.resize(left_.size() - chars.size());
    }
}

void Trial::deleteAround(const std::string &left, const std::string &right) {
    deleteBeforeCaret(left);
    if (const std::u32string chars = toU32(right); right_.starts_with(chars)) {
        right_.erase(0, chars.size());
    }
}

} // namespace aster
