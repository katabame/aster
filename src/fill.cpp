// Phrases with blanks: 〔名前〕様 is filled in blank by blank, and committed as a whole.

#include "fill.h"

#include "computed.h"
#include "utf8.h"

#include <algorithm>
#include <deque>
#include <utility>

namespace aster {

std::string blankShown(const std::string &name) { return "〔" + name + "〕"; }

std::vector<Fill::Piece> Fill::piecesOf(const std::string &shown,
                                        const std::vector<std::string> &phrases, const Look &look,
                                        const std::function<std::string()> &clipboard) {
    std::vector<Piece> pieces;
    std::optional<std::string> copied; // (asked for once)
    size_t at = 0;
    for (const auto &phrase : phrases) {
        for (size_t open = 0; (open = phrase.find('{', open)) != std::string::npos;) {
            const size_t close = phrase.find('}', open);
            if (close == std::string::npos) {
                break;
            }
            const std::string_view mark = std::string_view(phrase).substr(open + 1, close - open - 1);
            const bool copies = mark == "clipboard" && clipboard;
            if (!copies && !mark.starts_with('?')) {
                ++open;
                continue;
            }
            open = close + 1;
            PhraseBlank made = copies ? PhraseBlank() : blankOf(mark.substr(1));
            std::string blank = copies ? kClipboardShown : blankShown(made.name);
            size_t found = shown.find(blank, at);
            if (const std::string looks = look ? look(blank) : blank;
                shown.find(looks, at) < found) {
                found = shown.find(looks, at);
                blank = looks;
            }
            if (found == std::string::npos) {
                continue;
            }
            if (found > at) {
                pieces.push_back({shown.substr(at, found - at), false});
            }
            if (copies) {
                copied = copied ? copied : clipboard();
                pieces.push_back({*copied, false});
            } else {
                pieces.push_back({std::move(made.name), true, std::move(made.choices)});
            }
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
        } else if (auto &first = pieces_[same->piece].choices; first.empty()) {
            first = pieces_[i].choices; // ({?名前} … {?名前=田中})
        }
    }
    // What is offered after a commit would be in the way of the keys of the phrase.
    config_.predictNext = config_.checkHomophones = config_.suggestWords = false;
    config_.predictPhrases = config_.autoCloseBrackets = false;
    SessionHost &here = *this; // (nobody else has it as one)
    inner_ = std::make_unique<Session>(backend, here, config_);
}

const std::string &Fill::textIn(const Blank &blank) const {
    const auto &choices = pieces_[blank.piece].choices;
    return blank.touched || choices.empty() ? blank.value : choices[blank.chosen];
}

bool Fill::choosing() const {
    return !blanks_[at_].touched && choices().size() > 1 && view_.preedit.empty() && !inner_->busy() &&
           !inner_->pressesKeys();
}

std::string Fill::textOf(size_t begin, size_t end, bool shown) const {
    std::string out;
    for (size_t i = begin; i < end; ++i) {
        const std::string &text = pieces_[i].blank ? textIn(blanks_[blankOf_[i]]) : pieces_[i].text;
        out += text.empty() && shown ? blankShown(pieces_[i].text) : text;
    }
    return out;
}

std::string Fill::before() const { return textOf(0, blanks_[at_].piece, false) + blanks_[at_].value; }

std::string Fill::after() const {
    return textOf(blanks_[at_].piece + 1, pieces_.size(), false);
}

void Fill::commit(const std::string &text) {
    value() += text;
    blanks_[at_].touched = true;
}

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
    const bool whole = !blanks_[at_].touched && !choices().empty();
    if (view_.preedit.empty() && whole && !textIn(blanks_[at_]).empty()) {
        add(breaks(textIn(blanks_[at_])), true); // (what is typed takes its place)
        view.cursor = view.preeditText().size();
    } else if (view_.preedit.empty()) {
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
        aux += choosing() ? "  Space で選ぶ、" : whole ? "  打つと置き換え、" : "  ";
        aux += at_ + 1 < blanks_.size() ? "Enter で次へ" : "Enter で確定";
    }
    if (choosing()) {
        view.conversion = true;
        for (const std::string &choice : choices()) {
            view.candidates.push_back({choice.empty() ? "（なし）" : breaks(choice), ""});
        }
        view.selected = static_cast<int>(blanks_[at_].chosen);
    }
    view.aux = aux + (view_.aux.empty() ? "" : "  ") + view_.aux;
    update_(view);
}

void Fill::go(size_t to) {
    at_ = to;
    inner_->forgetText();
    show();
}

// What a key does in the blank that is not for the session there.
Fill::Done Fill::take(const Key &key) {
    using A = KeyAction;
    if (key.modifier) {
        return Done::No;
    }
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
        if (!blanks_[at_].touched && !choices().empty()) { // (it may be left empty, too)
            blanks_[at_].touched = true;
            show();
            return Done::No;
        }
        if (text.empty()) {
            go(at_ > 0 ? at_ - 1 : at_);
            return Done::No;
        }
        text.pop_back();
        value() = toU8(text);
        inner_->forgetText();
        show();
        return Done::No;
    }
    if (!key.ctrl && !key.alt && !key.super) {
        // (The input method leaves these to the application.)
        const char ch = key.sym == Key::Sym::Space ? ' ' : key.sym == Key::Sym::Char ? key.ch : '\0';
        if (ch != '\0') {
            value() += ch;
            blanks_[at_].touched = true;
            show();
        }
    }
    return Done::No;
}

// Chooses one of several (nullopt: the key is not for that).
std::optional<Fill::Done> Fill::choose(const Key &key) {
    using A = KeyAction;
    size_t &chosen = blanks_[at_].chosen;
    const bool plain = !key.ctrl && !key.alt && !key.super;
    if (plain && key.sym == Key::Sym::Char && key.ch >= '1' && key.ch <= '9' &&
        static_cast<size_t>(key.ch - '1') < choices().size()) {
        chosen = static_cast<size_t>(key.ch - '1');
        return take(Key::special(Key::Sym::Return));
    }
    switch (config_.keymap.lookup(key, KeyState::Conversion).value_or(A::Convert)) {
    case A::NextCandidate: chosen = (chosen + 1) % choices().size(); break;
    case A::PrevCandidate: chosen = (chosen + choices().size() - 1) % choices().size(); break;
    default: return std::nullopt;
    }
    show();
    return Done::No;
}

// The keys that the session gave back, one after the other. Those typed after them go on then,
// and may give back more.
Fill::Done Fill::takeGiven() {
    while (!given_.empty()) {
        const Key key = given_.front();
        given_.erase(given_.begin());
        inner_->keyPassed(key);
        if (const Done done = take(key); done != Done::No) {
            return done;
        }
        if (!given_.empty()) {
            continue;
        }
        // (One by one: in the next blank they may choose what is in it.)
        const std::deque<Key> ahead = inner_->takeQueuedKeys();
        inner_->keyArrived();
        for (auto next = ahead.begin(); next != ahead.end();) {
            if (const Done done = takeOver(*next++); done != Done::No) {
                given_.insert(given_.end(), next, ahead.end());
                return done;
            }
        }
    }
    return Done::No;
}

Fill::Done Fill::processKey(const Key &key) {
    if (choosing() && !key.modifier) {
        if (const auto done = choose(key)) {
            return *done;
        }
    }
    // (A list that is open there has its keys first: Enter chooses from it.)
    const bool wanted = key.modifier || inner_->wantsKey(key);
    if (wanted && inner_->processKey(key)) {
        return takeGiven();
    }
    if (!wanted) {
        inner_->keyPassed(key);
    }
    if (const Done done = takeGiven(); done != Done::No) {
        given_.push_back(key);
        return done;
    }
    return take(key);
}

Fill::Done Fill::takeOver(const Key &key) {
    if (choosing() && !key.modifier && key.kana == 0) {
        // (Of a key of a layout, what is on it: 2 is 2.)
        const Key pressed = key.output && key.pressed.size() == 1 ? Key::character(key.pressed[0]) : key;
        if (const auto done = choose(pressed)) {
            return *done;
        }
    }
    inner_->takeOver(key);
    return takeGiven();
}

Fill::Done Fill::releaseKey(const Key &key) {
    inner_->releaseKey(key);
    return takeGiven();
}

Fill::Done Fill::onResult(ConversionResult &result, bool &taken) {
    taken = inner_->onResult(result);
    return takeGiven();
}

Fill::Done Fill::selectCandidate(int index) {
    if (choosing() && index >= 0 && static_cast<size_t>(index) < choices().size()) {
        blanks_[at_].chosen = static_cast<size_t>(index);
        return take(Key::special(Key::Sym::Return));
    }
    inner_->selectCandidate(index);
    return takeGiven();
}

std::vector<Key> Fill::takeKeysLeft() {
    std::vector<Key> keys = std::exchange(given_, {});
    for (Key &key : inner_->takeQueuedKeys()) {
        keys.push_back(std::move(key));
    }
    return keys;
}

void Fill::switchSettings(const Switched &what) {
    host_.switchSettings(what);
    what.apply(config_); // (the session in the blank has settings of its own)
}

std::string Fill::finish() {
    inner_->reset();
    return textOf(0, pieces_.size(), false);
}

} // namespace aster
