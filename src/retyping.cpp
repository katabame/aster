// The part of the session that changes what is composed by more than a character: word by
// word while it is typed, and the reading of one segment of a conversion.

#include "session.h"

#include "letters.h"
#include "segments.h"
#include "utf8.h"

#include <algorithm>
#include <utility>

namespace aster {

namespace {

bool isSpace(char32_t c) { return c == U' ' || c == U'　'; }
bool isLetter(char32_t c) { return isAsciiLetter(c) || isAsciiDigit(c); }

// Where the words of a text begin, but for the first of them. `parts`: the text in pieces
// (or they are not known).
std::vector<size_t> wordStarts(const std::u32string &text, const std::vector<std::string> &parts) {
    std::vector<bool> starts(text.size() + 1);
    std::u32string all;
    for (const auto &part : parts) {
        starts[std::min(all.size(), text.size())] = true;
        all += toU32(part);
    }
    const bool known = all == text;
    std::vector<size_t> out;
    for (size_t i = 1; i < text.size(); ++i) {
        const bool before = isLetter(text[i - 1]), after = isLetter(text[i]);
        if ((known ? starts[i] : before != after) || isSpace(text[i - 1])) {
            // (Letters go together, however they are read.)
            if (!(before && after) && !isSpace(text[i])) {
                out.push_back(i);
            }
        }
    }
    return out;
}

} // namespace

// The caret goes to the word before or after it, or that before it is deleted. The words
// (文節) are those of what is shown.
void Session::goByWord(const Key &key, KeyAction action) {
    if (liveId_ != 0) { // (what is shown is about to be something else)
        keepForLive(key);
        return;
    }
    if (const Live *words = action == KeyAction::DeleteWord ? endsInWord() : nullptr) {
        // (It is shown as it was typed: hello.)
        for (size_t left = words->words.back().first.size(); left > 0 && !typed_.empty(); --left) {
            dropLastKey(true);
        }
        typedEdited_ = true;
        retype(composer_);
        leaveLead();
        if (isEmpty()) {
            clear();
        }
        updateUI();
        return;
    }
    std::optional<Live> live;
    if (const Live *shown = liveShown(); shown && !shown->plain && !shown->guessed) {
        live = *shown;
    }
    settleWords();
    composer_.flush();
    const std::u32string kana = composer_.kana();
    const size_t cursor = composer_.displayCursor();
    if (action == KeyAction::WordRight ? cursor >= kana.size() : cursor == 0) {
        updateUI();
        return;
    }
    clearPrediction();
    cancelLive();
    ConversionRequest request;
    request.id = newRequestId();
    request.kind = RequestKind::Words;
    request.kana = kana;
    if (live && !live->reading.empty() && kana.starts_with(live->reading)) {
        request.kana += kSegmentsSeparator + toU32(live->text) + kana.substr(live->reading.size());
    }
    request.length = kana.size();
    request.useHistory = false;
    wordsFor_ = action;
    wordsId_ = pendingId_ = request.id; // keys typed meanwhile wait
    submit(std::move(request));
}

void Session::onWords(const ConversionResult &result) {
    wordsId_ = pendingId_ = 0;
    const std::u32string text = composer_.kana();
    const size_t cursor = composer_.displayCursor();
    size_t before = 0, after = text.size();
    for (const size_t start :
         wordStarts(text, result.kind == RequestKind::Words ? result.candidates
                                                            : std::vector<std::string>())) {
        if (start < cursor) {
            before = start;
        } else if (start > cursor) {
            after = std::min(after, start);
        }
    }
    if (wordsFor_ == KeyAction::DeleteWord) {
        composer_.eraseTo(before);
        trimTyped();
        leaveLead();
        if (isEmpty()) {
            clear();
        }
    } else {
        composer_.moveTo(wordsFor_ == KeyAction::WordLeft ? before : after);
    }
    updateUI();
    replayQueuedKeys();
}

// The active segment becomes kana again, to be changed; the others stay as they are.
void Session::editSegment() {
    storeSegment();
    clearFurigana();
    correctionId_ = 0; // superseded
    Edited edited;
    edited.state = saveConverting();
    edited.segments = segments_;
    edited.active = active_;
    edited.composer = composer_;
    edited.typed = std::exchange(typed_, {});
    edited.chords = std::exchange(chords_, {});
    edited.typedEdited = typedEdited_;
    edited.keyShift = std::exchange(keyShiftTyped_, {});
    edited.word = std::exchange(englishTyped_, {});
    edited.english = std::exchange(englishWords_, {});
    edited.spaceTyped = std::exchange(spaceTyped_, std::nullopt);
    edited.run = std::exchange(run_, {});
    edited.lead = std::exchange(lead_, 0);
    edited.leadWritten = std::exchange(leadWritten_, {});
    edited_ = std::make_unique<Edited>(std::move(edited));
    editReading();
}

void Session::editReading() {
    mode_ = Mode::Input;
    candidates_.clear();
    clearSegments();
    clearLive();
    clearPrediction();
    composer_.clear();
    composer_.setTable(romajiTable());
    composer_.setKeepTyped(config_.keepTyped);
    composer_.insertLiteral(edited_->segments[edited_->active].reading);
    typed_.clear();
    chords_.clear();
    typedEdited_ = true;
    updateUI();
}

// A key while a segment is changed. nullopt: it does what it does to all that is typed.
std::optional<bool> Session::handleEditingKey(const Key &key) {
    if (composer_.alphaMode() && key.sym == Key::Sym::Space && !hasModifier(key)) {
        return std::nullopt; // (it ends the English word)
    }
    using A = KeyAction;
    const auto action = config_.keymap.lookup(key, KeyState::Input);
    if (!action) {
        return std::nullopt;
    }
    switch (*action) {
    case A::Convert:
    case A::Commit:
    case A::Predict: putBackEdited(); return true;
    case A::Cancel: restoreEdited(); return true;
    case A::Hiragana:
    case A::Katakana:
    case A::HalfKatakana:
    case A::FullAlpha:
    case A::HalfAlpha:
    case A::EditSelection: // (these two are of what it is converted to)
    case A::Translate:
        putBackEdited();
        if (pendingId_ != 0) {
            queuedKeys_.push_front(key); // once there are candidates to choose it from
        }
        return true;
    case A::Backspace:
    case A::DeleteWord:
        if (!composer_.empty()) {
            return std::nullopt;
        }
        // Nothing is left of the segment: that before it is next.
        edited_->segments.erase(edited_->segments.begin() +
                                static_cast<std::ptrdiff_t>(edited_->active));
        if (edited_->active == 0) {
            showEdited(std::nullopt);
        } else {
            --edited_->active;
            editReading();
        }
        return true;
    default: return std::nullopt;
    }
}

// The segment is converted again, between the others.
void Session::putBackEdited() {
    composer_.flush();
    const std::u32string reading = composer_.kana();
    if (reading.empty()) {
        edited_->segments.erase(edited_->segments.begin() +
                                static_cast<std::ptrdiff_t>(edited_->active));
        showEdited(std::nullopt);
        return;
    }
    const std::string text = toU8(reading);
    showEdited(Segment{reading, text, styled(text), {}, true});
}

// Back to the segments, with this in the place of the active one (nullopt: it is gone).
void Session::showEdited(std::optional<Segment> segment) {
    takeEdited(std::move(segment));
    if (segments_.empty()) {
        clear();
        updateUI();
        return;
    }
    activateSegment(active_);
}

void Session::takeEdited(std::optional<Segment> segment) {
    const auto edited = std::exchange(edited_, nullptr);
    if (segment) {
        edited->segments[edited->active] = std::move(*segment);
    }
    segments_ = std::move(edited->segments);
    active_ = std::min(edited->active, segments_.size() - std::min<size_t>(segments_.size(), 1));
    whole_.reset(); // (it is another one now)
    std::u32string kana;
    for (const auto &one : segments_) {
        kana += one.reading;
    }
    composer_.clear();
    composer_.insertLiteral(kana);
    typed_.clear();
    chords_.clear();
    keyShiftTyped_.clear();
    englishTyped_.clear();
    englishWords_ = std::move(edited->english);
    run_ = edited->run;
    mode_ = Mode::Conversion;
}

// Everything as it was before the segment was changed.
void Session::restoreEdited() {
    const auto edited = std::exchange(edited_, nullptr);
    composer_ = std::move(edited->composer);
    typed_ = std::move(edited->typed);
    chords_ = std::move(edited->chords);
    typedEdited_ = edited->typedEdited;
    keyShiftTyped_ = std::move(edited->keyShift);
    englishWords_ = std::move(edited->english);
    spaceTyped_ = std::move(edited->spaceTyped);
    run_ = edited->run;
    lead_ = edited->lead;
    leadWritten_ = std::move(edited->leadWritten);
    restoreConverting(std::move(edited->state)); // (with englishTyped_)
    if (candidates_.empty()) { // they had yet to come
        activateSegment(active_);
        return;
    }
    updateUI();
}

// The field is left: what is seen goes in.
void Session::commitEdited() {
    composer_.flush();
    const std::u32string reading = composer_.kana();
    if (reading.empty()) {
        edited_->segments.erase(edited_->segments.begin() +
                                static_cast<std::ptrdiff_t>(edited_->active));
        takeEdited(std::nullopt);
    } else {
        const std::string text = toU8(reading);
        takeEdited(Segment{reading, text, toU8(styledInput(reading)), text});
    }
    if (segments_.empty()) {
        clear();
        updateUI();
        return;
    }
    commitSegments(false);
}

void Session::viewEdited(SessionView &view) const {
    for (size_t i = 0; i < edited_->segments.size(); ++i) {
        const std::string before = view.preeditText();
        if (i == edited_->active) {
            const std::u32string text = styledInput(composer_.displayText());
            view.preedit.push_back({toU8(text), false});
            view.cursor =
                before.size() +
                toU8(text.substr(0, std::min(composer_.displayCursor(), text.size()))).size();
        } else {
            const std::string all = joined(before, edited_->segments[i].shown);
            view.preedit.push_back({all.substr(before.size()), false});
        }
    }
    std::erase_if(view.preedit, [](const auto &part) { return part.text.empty(); });
    view.aux = "文節 " + std::to_string(edited_->active + 1) + "/" +
               std::to_string(edited_->segments.size()) + " を直しています" +
               hint(KeyAction::Convert, " で変換", "  ") + hint(KeyAction::Cancel, " で元に戻す", "  ");
}

} // namespace aster
