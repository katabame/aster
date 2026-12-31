// Phrases with blanks: 〔名前〕様 is filled in blank by blank, and committed as a whole.

#include "fill.h"

#include "utf8.h"

#include <algorithm>
#include <utility>

namespace aster {

std::string blankShown(const std::string &name) { return "〔" + name + "〕"; }

std::vector<Fill::Piece> Fill::piecesOf(const std::string &shown,
                                        const std::vector<std::string> &phrases) {
    std::vector<Piece> pieces;
    size_t at = 0;
    for (const auto &phrase : phrases) {
        for (size_t open = 0; (open = phrase.find("{?", open)) != std::string::npos;) {
            const size_t close = phrase.find('}', open);
            if (close == std::string::npos) {
                break;
            }
            const std::string name = phrase.substr(open + 2, close - open - 2);
            open = close + 1;
            const std::string blank = blankShown(name);
            const size_t found = shown.find(blank, at);
            if (found == std::string::npos) {
                continue;
            }
            if (found > at) {
                pieces.push_back({shown.substr(at, found - at), false});
            }
            pieces.push_back({name, true});
            at = found + blank.size();
        }
    }
    if (!pieces.empty() && at < shown.size()) {
        pieces.push_back({shown.substr(at), false});
    }
    return pieces;
}

Fill::Fill(Backend &backend, SessionHost &host, const SessionConfig &config,
           std::vector<Piece> pieces, std::string left,
           std::function<void(const SessionView &)> update)
    : host_(host), config_(config), pieces_(std::move(pieces)),
      left_(std::move(left)), blankOf_(pieces_.size()),
      update_(std::move(update)) {
    for (size_t i = 0; i < pieces_.size(); ++i) {
        if (!pieces_[i].blank) {
            continue;
        }
        // (The same name is the same text. Those without one are each another.)
        const auto same = std::find_if(blanks_.begin(), blanks_.end(), [&](const Blank &blank) {
            return !pieces_[i].text.empty() && pieces_[blank.piece].text == pieces_[i].text;
        });
        blankOf_[i] = static_cast<size_t>(same - blanks_.begin());
        if (same == blanks_.end()) {
            blanks_.push_back({i, {}});
        }
    }
    // What is offered after a commit would be in the way of the keys of the phrase.
    config_.predictNext = config_.checkHomophones = config_.suggestWords = false;
    config_.predictPhrases = config_.autoCloseBrackets = false;
    SessionHost &here = *this; // (nobody else has it as one)
    inner_ = std::make_unique<Session>(backend, here, config_);
}

std::string Fill::textOf(size_t begin, size_t end, bool shown) const {
    std::string out;
    for (size_t i = begin; i < end; ++i) {
        const std::string &text = pieces_[i].blank ? blanks_[blankOf_[i]].value : pieces_[i].text;
        out += text.empty() && shown ? blankShown(pieces_[i].text) : text;
    }
    return out;
}

std::string Fill::before() const { return textOf(0, blanks_[at_].piece, false) + blanks_[at_].value; }

std::string Fill::after() const {
    return textOf(blanks_[at_].piece + 1, pieces_.size(), false);
}

void Fill::commit(const std::string &text) { value() += text; }

std::optional<std::string> Fill::surroundingText() {
    return left_ + before();
}

std::string Fill::textAfterCaret() { return after() + host_.textAfterCaret(); }

std::optional<std::string> Fill::textBeforeCaret(size_t length) {
    const std::u32string all = toU32(value());
    return toU8(all.substr(all.size() - std::min(length, all.size())));
}

void Fill::deleteBeforeCaret(const std::string &text) {
    if (value().ends_with(text)) {
        value().erase(value().size() - text.size());
    }
}

void Fill::update(const SessionView &view) {
    view_ = view;
    show();
}

void Fill::show() {
    if (!inner_) {
        return; // (it is being made)
    }
    const size_t piece = blanks_[at_].piece;
    auto breaks = [](std::string text) {
        for (size_t at = 0; (at = text.find('\n', at)) != std::string::npos;) {
            text.replace(at, 1, "⏎");
        }
        return text;
    };
    SessionView view = view_;
    view.preedit.clear();
    auto add = [&view](std::string text, bool highlighted) {
        if (!text.empty()) {
            view.preedit.push_back({std::move(text), highlighted});
        }
    };
    add(breaks(textOf(0, piece, true)), false);
    add(breaks(value()), false);
    const size_t begin = view.preeditText().size();
    if (view_.preedit.empty()) {
        view.cursor = begin;
        if (value().empty()) {
            add(blankShown(pieces_[piece].text), true);
        }
    } else {
        view.cursor = begin + view_.cursor;
        view.preedit.insert(view.preedit.end(), view_.preedit.begin(), view_.preedit.end());
    }
    add(breaks(textOf(piece + 1, pieces_.size(), true)), false);
    std::string aux = pieces_[piece].text.empty() ? "定型文" : pieces_[piece].text;
    aux += "  [" + std::to_string(at_ + 1) + "/" + std::to_string(blanks_.size()) + "]";
    if (view_.preedit.empty() && view_.aux.empty()) {
        aux += at_ + 1 < blanks_.size() ? "  Enter で次へ" : "  Enter で確定";
    }
    view.aux = aux + (view_.aux.empty() ? "" : "  ") + view_.aux;
    update_(view);
}

void Fill::go(size_t to) {
    at_ = to;
    inner_->forgetCommit();
    show();
}

Fill::Done Fill::handleKey(const Key &key) {
    if (key.modifier) {
        inner_->processKey(key);
        return Done::No;
    }
    if (inner_->composing() || inner_->busy()) {
        inner_->processKey(key);
        return Done::No;
    }
    using A = KeyAction;
    const auto action = config_.keymap.lookup(key, KeyState::Input);
    if (key.sym == Key::Sym::Tab && key.shift) {
        go(at_ > 0 ? at_ - 1 : at_);
        return Done::No;
    }
    if (action == A::Commit || key.sym == Key::Sym::Tab) {
        if (at_ + 1 < blanks_.size()) {
            go(at_ + 1);
            return Done::No;
        }
        return action == A::Commit ? Done::Commit : Done::No;
    }
    if (action == A::Cancel) {
        return Done::Cancel;
    }
    if (action == A::Backspace) {
        std::u32string text = toU32(value());
        if (text.empty()) {
            go(at_ > 0 ? at_ - 1 : at_);
            return Done::No;
        }
        text.pop_back();
        value() = toU8(text);
        inner_->forgetCommit();
        show();
        return Done::No;
    }
    if (inner_->wantsKey(key) && inner_->processKey(key)) {
        return Done::No;
    }
    if (!key.ctrl && !key.alt && !key.super) {
        // (The input method leaves these to the application.)
        const char ch = key.sym == Key::Sym::Space ? ' ' : key.sym == Key::Sym::Char ? key.ch : '\0';
        if (ch != '\0') {
            value() += ch;
            show();
        }
    }
    return Done::No;
}

// The keys that the session gave back meanwhile.
Fill::Done Fill::handleGiven(Done done) {
    for (size_t i = 0; done == Done::No && i < given_.size(); ++i) {
        const Key key = given_[i];
        done = handleKey(key);
    }
    given_.clear();
    return done;
}

Fill::Done Fill::processKey(const Key &key) { return handleGiven(handleKey(key)); }

Fill::Done Fill::releaseKey(const Key &key) {
    inner_->releaseKey(key);
    return handleGiven(Done::No);
}

Fill::Done Fill::onResult(ConversionResult &result, bool &taken) {
    taken = inner_->onResult(result);
    return handleGiven(Done::No);
}

std::string Fill::finish() {
    inner_->reset();
    return textOf(0, pieces_.size(), false);
}

} // namespace aster
