// The part of the session that converts again what is in the application
// already: the selected text or, with nothing selected, what is left of the
// caret. That is the last commit, letters that were typed with the input method
// off (kyouha), or the last segment (文節) of a Japanese text.

#include "session.h"

#include "apps.h"
#include "kanalayout.h"
#include "keyshift.h"
#include "letters.h"
#include "segments.h"
#include "utf8.h"

#include <algorithm>
#include <deque>
#include <utility>

namespace aster {

namespace {

constexpr size_t kMaxLetters = 80; // (about 40 kana)
constexpr size_t kMaxLeft = 40;    // characters read to find the last segment

} // namespace

// What a key does with nothing composed.
std::optional<KeyAction> Session::idleAction(const Key &key) const {
    const auto action = config_.keymap.lookup(key, KeyState::Idle);
    if (action && leavesKey(*action, bindingOf(key), host_.program())) {
        return std::nullopt;
    }
    return action;
}

// Whether the key converts what is left of the caret again when nothing is
// selected. Not one that is pressed for something else at any time: a thumb
// key, or a key that turns the input method on.
bool Session::reconvertsLeft(const Key &key, std::optional<KeyAction> action) const {
    return (action == KeyAction::Reconvert || action == KeyAction::EditSelection) &&
           thumbOf(key) == ThumbFace::Plain && !host_.turnsOn(key);
}

// The kana of a text of letters that was meant to be Japanese, typed while the
// input method was off (kyouha). Empty: it is not all kana.
std::u32string Session::kanaOfLetters(const std::string &text) const {
    auto letter = [](char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); };
    if (text.size() > kMaxLetters || std::none_of(text.begin(), text.end(), letter) ||
        std::any_of(text.begin(), text.end(), [](char c) { return c <= ' ' || c > '~'; })) {
        return {};
    }
    std::u32string kana;
    if (config_.kanaLayout) { // (which keys those letters are is not known)
        return {};
    }
    if (config_.kanaInput && !config_.thumbShift) {
        for (const char c : text) {
            const char32_t typed = kanaOfCharacter(c);
            const char32_t voiced = kana.empty() ? 0 : addVoicedMark(kana.back(), typed);
            if (voiced != 0) {
                kana.back() = voiced;
            } else {
                kana += typed;
            }
        }
    } else {
        kana = readingOf(text, config_.thumbShift ? nullptr : romajiTable(), config_.keepTyped);
        if (!isNaturalReading(kana)) { // hello: へっぉ
            return {};
        }
    }
    const bool whole = std::all_of(kana.begin(), kana.end(), [](char32_t c) {
        return c != 0 && !isAsciiLetter(c) && c != U'゛' && c != U'゜';
    });
    return whole ? kana : std::u32string();
}

// The selected text, if it is something to convert again.
std::string Session::reconvertible() { return reconvertible(host_.selectedText()); }

std::string Session::reconvertible(const std::string &text) const {
    return !wordIn(text).empty() || (!host_.sensitive() && !kanaOfLetters(text).empty())
               ? text
               : std::string();
}

// What is left of the caret to convert again, but for the last commit.
Session::LeftText Session::leftOfCaret() {
    const std::u32string before =
        toU32(host_.textBeforeCaret(kMaxLetters + 1).value_or(std::string()));
    if (before.empty() || host_.sensitive()) { // (known once the application was read)
        return {};
    }
    // Letters: with all that is joined to them or, if that is no kana
    // (x(kyouha,), without what is before them.
    size_t joined = before.size();
    while (joined > 0 && before[joined - 1] > U' ' && before[joined - 1] <= U'~') {
        --joined;
    }
    size_t only = before.size();
    while (only > joined && std::u32string_view(U",.!?").find(before[only - 1]) !=
                                std::u32string_view::npos) {
        --only;
    }
    while (only > joined && (isAsciiLetter(before[only - 1]) || before[only - 1] == U'-' ||
                             before[only - 1] == U'\'')) {
        --only;
    }
    for (const size_t from : {joined, only}) {
        std::string text = toU8(before.substr(from));
        if (std::u32string kana = kanaOfLetters(text); !kana.empty()) {
            return {std::move(text), std::move(kana)};
        }
    }
    // Japanese text, as far as the mark, the space or the line break before it.
    size_t begin = before.size();
    while (begin > 0 && before.size() - begin < kMaxLeft &&
           (isJapaneseLetter(before[begin - 1]) || isAlnum(before[begin - 1]))) {
        --begin;
    }
    return isJapaneseLetter(before.back()) ? LeftText{toU8(before.substr(begin)), {}} : LeftText{};
}

// Takes back the last commit to choose again. Escape puts it back.
bool Session::reconvertCommit() {
    if (!canUndo() || undo_->kana.empty()) { // (a selected text that was changed)
        return false;
    }
    return undoCommit([this, taken = *undo_] {
        if (mode_ == Mode::Input && pendingId_ == 0) { // committed without converting
            convertTyped();
        }
        reconverted_ = taken.shown;
        takenBack_ = taken;
    });
}

bool Session::reconvert() {
    if (composing() || busy()) {
        return false;
    }
    if (dismissAfterCommit()) {
        updateUI();
    }
    keepFormer(); // (as after any other key)
    added_.reset();
    return reconvertSelected();
}

// Converts the selected text again. False: there is none, or it is nothing to
// convert.
bool Session::reconvertSelected() {
    std::string text = reconvertible();
    if (text.empty()) {
        return false;
    }
    if (const std::u32string kana = kanaOfLetters(text); !kana.empty()) {
        convertAgain(text, kana, false);
    } else {
        askAbout(text, [this, text] { requestReading(text, false); });
    }
    return true;
}

// The same with what is left of the caret.
bool Session::reconvertLeft() {
    const LeftText left = leftOfCaret();
    if (left.text.empty()) {
        return false;
    }
    // (First of all: GTK 3 tells where the caret is when the key goes up.)
    whenSettled({}, [this, left] {
        if (!left.kana.empty()) {
            convertAgain(left.text, left.kana, true);
        } else {
            requestReading(left.text, true);
        }
    });
    return true;
}

// Asks how the text reads.
void Session::requestReading(std::string text, bool left) {
    ConversionRequest request;
    request.id = newRequestId();
    request.kind = RequestKind::Reading;
    request.kana = toU32(unstyled(text));
    request.length = request.kana.size();
    request.useHistory = canLearn();
    reread_ = Reread{std::move(text), left, {}};
    readingId_ = pendingId_ = request.id; // keys typed meanwhile wait
    submit(std::move(request));
}

void Session::onReading(const ConversionResult &result) {
    Reread text = std::move(reread_);
    reread_ = {};
    readingId_ = 0;
    pendingId_ = 0;
    // (Something else is there by now: it is left alone.)
    const bool same = text.left
                          ? host_.textBeforeCaret(toU32(text.text).size()) == text.text
                          : host_.selectedText() == text.text;
    if (!text.reading.empty()) { // (its segments came)
        if (same) {
            convertLast(text, result);
        }
        replayQueuedKeys();
        return;
    }
    std::u32string reading;
    if (result.kind == RequestKind::Reading && !result.candidates.empty()) {
        reading = toU32(result.candidates.front());
    }
    if (!same) {
        // (nothing)
    } else if (reading.empty()) {
        std::deque<Key> typed = std::exchange(queuedKeys_, {});
        leaveText("読みが分かりません");
        if (text.left) { // (nothing is selected that these would replace)
            queuedKeys_ = std::move(typed);
        }
    } else if (!text.left) {
        convertAgain(text.text, reading, false);
    } else {
        // Which part of it is the last segment.
        ConversionRequest request;
        request.id = newRequestId();
        request.kind = RequestKind::Segments;
        request.kana = reading + kSegmentsSeparator + toU32(unstyled(text.text));
        request.length = request.kana.size();
        request.useHistory = false;
        text.reading = std::move(reading);
        reread_ = std::move(text);
        readingId_ = pendingId_ = request.id;
        submit(std::move(request));
        return;
    }
    replayQueuedKeys();
}

// Converts the last segment of a text left of the caret (all of it if it cannot
// be taken apart).
void Session::convertLast(const Reread &text, const ConversionResult &result) {
    std::u32string last = toU32(text.text), reading = text.reading;
    if (result.kind == RequestKind::Segments && !result.candidates.empty() &&
        result.candidates.size() == result.learned.size()) {
        const std::u32string all = toU32(unstyled(text.text));
        const std::u32string word = toU32(result.candidates.back());
        const std::u32string kana = toU32(result.learned.back());
        if (!word.empty() && !kana.empty() && all.ends_with(word) && reading.ends_with(kana)) {
            last.erase(0, last.size() - word.size()); // (as it is shown: ３月)
            reading = kana;
        }
    }
    convertAgain(toU8(last), reading, true);
}

// Converts `kana` in the place of `text`, which is selected or left of the
// caret (settled already).
void Session::convertAgain(const std::string &text, const std::u32string &kana, bool left) {
    if (!left) {
        whenSettled(text, [this, text, kana] {
            host_.deleteSelection();
            forgetRow();
            startAgain(text, kana);
        });
        return;
    }
    host_.deleteBeforeCaret(text);
    noteDeleted(toU32(text));
    startAgain(text, kana);
}

void Session::startAgain(const std::string &text, const std::u32string &kana) {
    clear();
    composer_.insertLiteral(kana);
    reconverted_ = text;
    ownBracket_ = true;
    startConversion(composer_.kana().size());
}

// Gives up converting a text again: puts it back as it was.
bool Session::restoreReconverted() {
    if (reconverted_.empty()) {
        return false;
    }
    const std::string text = std::move(reconverted_);
    std::optional<Undo> taken = std::move(takenBack_);
    clear();
    host_.commit(text);
    noteAdded(toU32(text));
    if (taken) { // as if it had stayed
        for (const auto &item : taken->learned) {
            backend_.record(item.reading, item.text);
        }
        keepUndo(std::move(taken));
    }
    return true;
}

} // namespace aster
