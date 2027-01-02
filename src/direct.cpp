// The part of the session for what is typed as it is though the input method is on: a command
// at the beginning of a message (/clear), whose keys go to the application, which may complete
// it (設定 CommandApps), and the marks at the beginning of a line (- and a space).

#include "session.h"

#include "kanalayout.h"
#include "letters.h"
#include "thumbshift.h"
#include "utf8.h"

#include <algorithm>
#include <utility>

namespace aster {

namespace {

// As the length of a line: something is there.
constexpr size_t kSomething = size_t{1} << 30;

// What is typed before a space for a list, a heading or a quotation (Markdown).
bool isLineMark(std::string_view keys) {
    if (keys == "-" || keys == "*" || keys == "+" || keys == ">") {
        return true;
    }
    const size_t signs = std::min(keys.find_first_not_of('#'), keys.size());
    if (signs > 0) {
        return signs == keys.size() && signs <= 6;
    }
    const size_t digits = std::min(keys.find_first_not_of("0123456789"), keys.size());
    return digits > 0 && digits <= 3 && digits + 1 == keys.size() &&
           (keys.back() == '.' || keys.back() == ')');
}

} // namespace

// Where the caret is, if nothing is composed: as the application tells, or by the keys that
// went to it since the last Enter.
Session::Place Session::place() {
    if (const auto left = host_.textBeforeCaret(1)) {
        return left->empty()                                    ? Place::Message
               : left->back() == '\n' || left->back() == '\r' ? Place::Line
                                                                : Place::Within;
    }
    return line_.length > 0 || !host_.selectedText().empty() ? Place::Within : line_.begins;
}

// Whether the key of a sign types something else here (め for /, 、 for @), but for the mark that
// / types in romaji, too.
bool Session::typesOther(const Key &key) const {
    char32_t typed = kanaOf(key);
    if (config_.thumbShift && typed == 0 && !key.shift) {
        typed = thumbKana(key.code, ThumbFace::Plain);
    } else if (const unsigned code = layoutKeyOf(key)) {
        const auto *made = key.shift ? config_.kanaLayout->shifted(code) : config_.kanaLayout->find({code});
        const LayoutStep *only = made && made->steps.size() == 1 ? &made->steps[0] : nullptr;
        typed = !only                 ? U'\uFFFD' // (several, or nothing without other keys)
                : only->ch == key.ch ? 0
                : only->kana != 0    ? only->kana
                                     : U'\uFFFD'; // (BackSpace, say)
    }
    return typed != 0 && typed != U'・';
}

// What the key begins, if it is typed now.
Session::Direct Session::commandOf(const Key &key) {
    const bool sign = key.sym == Key::Sym::Char && !hasModifier(key) &&
                      (key.ch == '/' || key.ch == '@' || key.ch == '!');
    if (!sign || typesOther(key) || !host_.takesCommands()) {
        return Direct::No;
    }
    // (@ is the name of a file or of somebody, also within what is written. Elsewhere the names
    // of people may be Japanese, and ！ begins a sentence of a chat.)
    const bool terminal = host_.terminal();
    if (key.ch == '@') {
        return terminal ? Direct::Word : Direct::No;
    }
    if ((key.ch == '!' && !terminal) || place() != Place::Message) {
        return Direct::No;
    }
    return key.ch == '!' ? Direct::Line : Direct::Word;
}

// Whether the key belongs to a command, or begins one: it is for the application. `ahead`: it was
// pressed before the keys that are down and have yet to type something.
bool Session::goesDirect(const Key &key, bool ahead) const {
    const bool composes = ahead ? !isEmpty() || mode_ == Mode::Conversion || fill_ : composing();
    if (composes || pendingId_ != 0 || host_.pressing() || proof_ || menu_ || assist_ ||
        nextSelected_ >= 0 || hasModifier(key) || (key.sym != Key::Sym::Char && key.sym != Key::Sym::Space)) {
        return false; // (a key that is on its way there may be Enter)
    }
    // (Asking the application what is in it changes nothing in the session. A space ends a word:
    // it is half as wide, too.)
    return direct_ != Direct::No || const_cast<Session &>(*this).commandOf(key) != Direct::No;
}

// A key went to the application, with nothing composed.
void Session::notePassed(const Key &key) {
    notePassage(key);
    using S = Key::Sym;
    if (key.modifier || key.sym == S::Other || key.sym == S::Sentence) {
        return;
    }
    pressedLast_.reset(); // (what the application does with it is no typing)
    const bool plain = !hasModifier(key), space = key.sym == S::Space;
    if (plain && (space || key.sym == S::Char)) {
        if (direct_ == Direct::No) {
            direct_ = commandOf(key);
            directKeys_ = 0;
            run_.spaced = space && run_.words > 0;
            run_ = space ? run_ : Run{};
        } else if (space && direct_ == Direct::Word) {
            direct_ = Direct::No;
            run_ = {1, true, {}}; // (what follows may be English: /effort max)
        }
        ++directKeys_;
        ++line_.length;
        return;
    }
    const bool control = key.ctrl && !key.alt && !key.super && key.sym == S::Char;
    if ((plain && key.sym == S::BackSpace) || (control && key.ch == 'h')) {
        if (direct_ != Direct::No && --directKeys_ == 0) {
            direct_ = Direct::No;
        }
        run_ = std::exchange(run_.spaced, false) ? run_ : Run{};
        if (line_.length > 0) {
            --line_.length;
        } else if (line_.begins == Place::Line) {
            line_.length = kSomething; // (what is on the line before)
        }
        return;
    }
    direct_ = Direct::No;
    run_ = {};
    if (key.sym == S::Return || (control && (key.ch == 'm' || key.ch == 'j'))) {
        // (With Shift and the like, a message has another line.)
        const bool sent = (key.sym == S::Return && plain && !key.shift) || (control && key.ch == 'm');
        line_ = {sent ? Place::Message : Place::Line, 0};
    } else if (control && (key.ch == 'c' || key.ch == 'd' || key.ch == 'u')) {
        line_ = {}; // (in a terminal what was typed is gone)
    } else if (!hasModifier(key) && key.sym != S::Escape) {
        line_.length = kSomething; // (the caret moved, or something was completed)
    }
}

// Before the first key of a composition.
void Session::noteLine(char key) {
    const std::string_view marks = "-*+>#0123456789";
    atLine_ = config_.keepTyped && marks.find(key) != std::string_view::npos && place() != Place::Within;
}

// A space after such a mark: both go in as they were typed, and nothing is converted.
bool Session::commitLineMark() {
    if (!atLine_ || typedEdited_ || !isLineMark(typed_) || kanaTyped() != composer_.kana() ||
        composer_.displayCursor() < composer_.displayText().size()) {
        return false;
    }
    const std::string mark = typed_ + " ";
    clear();
    commitText(mark, false);
    updateUI();
    return true;
}

} // namespace aster
