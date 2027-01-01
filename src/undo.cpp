// The part of the session that takes back what was committed: the last commit
// and, asked again, those before it that it goes on from.

#include "session.h"

#include "utf8.h"

#include <algorithm>
#include <utility>

namespace aster {

namespace {

constexpr size_t kMaxFormer = 4;   // commits before the last one
constexpr size_t kMaxJoined = 120; // kana to be converted as one
constexpr size_t kMaxRow = 1000;   // characters

bool isPlainAscii(const std::string &text) {
    return !text.empty() && std::all_of(text.begin(), text.end(),
                                        [](char c) { return c > ' ' && c <= '~'; });
}

} // namespace

bool takesOneKeyEach(const std::u32string &text) {
    return std::none_of(text.begin(), text.end(), [](char32_t c) {
        return c < 0x20 || (c >= 0x7F && c < 0xA0) || c == 0xAD || (c >= 0x300 && c < 0x370) ||
               (c >= 0x200B && c < 0x2010) || (c >= 0x2028 && c < 0x2030) ||
               (c >= 0x2060 && c < 0x2070) || (c >= 0x20D0 && c < 0x2100) || c == 0x3099 ||
               c == 0x309A || (c >= 0xFE00 && c < 0xFE30) || c == 0xFEFF || c == 0xFF9E ||
               c == 0xFF9F || c > 0xFFFF;
    });
}

// What was written in a window that keeps no history is no context of what is written elsewhere
// (with which that would be learned).
void Session::forgetPrivate() {
    if (historyPrivate_ && !host_.learningDisabled()) {
        history_.clear();
        historyPrivate_ = false;
    }
}

// What goes into the application left of the caret.
void Session::noteAdded(const std::u32string &text) {
    writePassage(text);
    const size_t lines = text.find_last_of(U'\n');
    line_ = lines == std::u32string::npos
                ? Line{line_.begins, line_.length + text.size()}
                : Line{Place::Line, text.size() - lines - 1};
    if (host_.sensitive()) { // (nothing of a password is kept)
        history_.clear();
        row_.clear();
        return;
    }
    forgetPrivate();
    historyPrivate_ = host_.learningDisabled();
    for (const auto &[kept, limit] : {std::pair{&history_, kHistoryLength}, {&row_, kMaxRow}}) {
        *kept += text;
        if (kept->size() > limit) {
            kept->erase(0, kept->size() - limit);
        }
    }
}

// What is taken out of there.
void Session::noteDeleted(const std::u32string &text) {
    takeFromPassage(text);
    line_.length -= std::min(line_.length, text.size());
    const size_t length = std::min(history_.size(), text.size());
    if (history_.compare(history_.size() - length, length, text, text.size() - length, length) == 0) {
        history_.erase(history_.size() - length);
    }
    if (row_.ends_with(text)) {
        row_.erase(row_.size() - text.size());
    } else {
        row_.clear();
    }
}

// Something else may be left of the caret from now on.
void Session::forgetRow() {
    closers_.clear();
    row_.clear();
    former_.clear();
}

// What takes back the commit of `text`, all that is composed now (with the
// pieces committed before it).
std::optional<Session::Undo> Session::undoFor(const std::string &text,
                                              const std::string &shown) {
    const auto caret = carets_.find(text);
    placing_ = caret != carets_.end() && committed_.text.empty() ? caret->second : 0;
    if (host_.sensitive() || text.empty()) {
        return std::nullopt; // do not keep a password
    }
    Undo undo = committed_;
    undo.pieces = !committed_.text.empty();
    undo.text += text;
    undo.shown += shown;
    undo.kana += composer_.kana();
    undo.learned.insert(undo.learned.end(), learning_.begin(), learning_.end());
    undo.carets = carets_;
    undo.templates = templates_; // (also of a prediction or the live conversion)
    if (!undo.pieces) {
        undo.run = run_;
        undo.lead = lead_;
        undo.leadWritten = leadWritten_;
        // (Among keys that end in English no more words were looked for.)
        undo.typed = composer_.alphaMode() ? std::string() : typed_;
        undo.chords = chords_;
        undo.typedEdited = typedEdited_;
        undo.keyShift = keyShiftTyped_;
        undo.word = englishTyped_;
        undo.reconverted = reconverted_;
        undo.shortcode = shortcodeMode_;
        const size_t length = composer_.displayText().size();
        undo.right = length - std::min(composer_.displayCursor(), length);
    }
    undo.english = englishWords_;
    if (mode_ == Mode::Conversion && !undo.pieces) {
        undo.converting = true;
        undo.predicted = predicted_;
        undo.computed = computed_.count(text) > 0;
        undo.state = saveConverting();
    }
    return undo;
}

// What was just committed can be taken back, and is in the list of what to put in
// again.
void Session::keepUndo(std::optional<Undo> undo) {
    undo_ = std::move(undo);
    if (undo_) {
        undo_->behind = std::exchange(placed_, {});
        noteRecent(undo_->text, undo_->shown);
    }
}

// (What takes BackSpaces may have characters that take more or less than one.)
bool Session::canErase(const std::string &shown) const {
    return !host_.erasesWithKeys(shown) || takesOneKeyEach(toU32(shown));
}

// Whether the text is left of the caret for sure and can be taken back.
bool Session::canTakeBack(const std::string &shown) const {
    const std::u32string text = toU32(shown);
    if (host_.terminal()) {
        return !text.empty() && row_.ends_with(text) && takesOneKeyEach(text);
    }
    return host_.textBeforeCaret(text.size()) == shown && canErase(shown);
}

// Takes it back and goes on with `then`: at once or, if it takes BackSpaces (in a terminal), once
// those are there. Keys typed meanwhile wait.
void Session::takeBack(const std::string &shown, std::function<void()> then) {
    const std::u32string text = toU32(shown);
    if (!host_.erasesWithKeys(shown)) {
        host_.deleteBeforeCaret(shown);
        noteDeleted(text);
        then();
        return;
    }
    const uint64_t id = newRequestId();
    settlingId_ = pendingId_ = id;
    host_.whenReleased([this, id, text, then = std::move(then)](bool safe) {
        if (settlingId_ != id) {
            return; // given up meanwhile
        }
        settlingId_ = pendingId_ = 0;
        if (safe) {
            host_.update(SessionView()); // (what is composed is right of it)
        }
        if (safe && host_.backspace(text.size())) {
            noteDeleted(text);
            waitForKey();
            if (pendingId_ != 0) {
                afterKeys_ = then;
                return;
            }
            then();
        } else {
            updateUI();
            if (!safe && !host_.terminal()) { // (it was moved, without a word of that before)
                host_.notify("カーソルの位置が変わったので、戻しませんでした");
            }
        }
        replayQueuedKeys();
    });
}

// Whether what was committed last is still left of the caret.
bool Session::canUndo() { return toldOfCommit() == Told::All; }

// How much of what was committed last is told left of the caret. Only all of it
// can be taken back; some applications tell no more than its end (GTK 4 a line,
// Chrome some 600 characters).
Session::Told Session::toldOfCommit() {
    if (!undo_) {
        return Told::Nothing;
    }
    if (host_.terminal()) {
        return canTakeBack(undo_->shown) ? Told::All : Told::Nothing;
    }
    // (RichEdit still tells the sign shown while composing where the commit
    // put a line break.)
    auto plain = [](const std::string &text) {
        std::u32string out = toU32(text);
        std::replace(out.begin(), out.end(), U'⏎', U'\n');
        return out;
    };
    std::u32string shown = plain(undo_->shown);
    const std::u32string behind = plain(undo_->behind);
    shown.resize(shown.size() - behind.size());
    const auto before = host_.textBeforeCaret(shown.size());
    if (!before) { // (the application would delete a word of it at that key)
        return host_.tellsNoMore() ? Told::End : Told::Nothing;
    }
    const std::u32string left = plain(*before);
    if (!behind.empty()) { // (the caret is within it)
        const std::u32string after = plain(host_.textAfterCaret());
        const bool all = after.starts_with(behind) && !host_.erasesWithKeys(undo_->shown);
        if (left != shown || !(after.starts_with(behind) || (!after.empty() && behind.starts_with(after)))) {
            return Told::Nothing;
        }
        return all ? Told::All : Told::End;
    }
    return left == shown                               ? canErase(undo_->shown) ? Told::All : Told::End
           : !left.empty() && shown.ends_with(left) ? Told::End
                                                       : Told::Nothing;
}

// Takes back the last commit, to be composed again, and goes on with `then`.
bool Session::undoCommit(std::function<void()> then) {
    if (!canUndo()) {
        return false;
    }
    auto undone = [this, then = std::move(then)] {
        if (!undo_) {
            return;
        }
        Undo undo = std::move(*undo_);
        undo_.reset();
        restoreUndone(std::move(undo));
        if (then) {
            then();
        }
    };
    if (const size_t behind = undo_->behind.size(); behind != 0) {
        const std::string left = undo_->shown.substr(0, undo_->shown.size() - behind);
        host_.deleteAround(left, undo_->behind);
        noteDeleted(toU32(left));
        undone();
    } else {
        takeBack(undo_->shown, std::move(undone));
    }
    return true;
}

// Composes what was committed as it was before that.
void Session::restoreUndone(Undo undo) {
    if (undo.kana.empty()) { // a selected text that was changed, or one put in again
        clear();
        if (!undo.replaced.empty()) {
            host_.commit(undo.replaced);
            noteAdded(toU32(undo.replaced));
        }
        updateUI();
        return;
    }
    unnoteRecent(undo.text, undo.shown);
    if (!pieces_.empty() && pieces_.back().shown == undo.shown) {
        pieces_.pop_back(); // those before it are looked at with what follows
    }
    for (const auto &item : undo.learned) {
        backend_.forget(item.reading, item.text);
    }
    clear();
    ownBracket_ = closedLast_; // (the one it went over was taken back with it)
    joined_ = formerOf(undo);
    composer_.insertLiteral(undo.kana);
    englishWords_ = std::move(undo.english);
    if (undo.pieces) {
        startConversion(undo.kana.size());
        return;
    }
    run_ = undo.run;
    lead_ = undo.lead;
    leadWritten_ = std::move(undo.leadWritten);
    typed_ = std::move(undo.typed);
    chords_ = std::move(undo.chords);
    typedEdited_ = undo.typedEdited;
    keyShiftTyped_ = std::move(undo.keyShift);
    reconverted_ = std::move(undo.reconverted);
    if (undo.converting) {
        templates_ = std::move(undo.templates);
        carets_ = std::move(undo.carets);
        restoreConverting(std::move(undo.state));
    } else if (!isLive()) {
        // As it was committed: more words are looked for once more is typed.
        live_ = std::move(undo.live);
        live_.typed = composer_.displayText(); // (n at its end is ん now)
        live_.asked = liveKeys().request();
        // (The words in it are in what is composed: composeLive.)
        const bool read = !live_.words.empty() && live_.word.empty();
        live_.kana = live_.typed.substr(0, (read ? live_.reading : live_.kana).size());
    }
    if (undo.shortcode) {
        for (; undo.right > 0; --undo.right) {
            composer_.moveLeft();
        }
        shortcodeMode_ = true;
        alphaBeforeShortcode_ = false;
        composer_.setAlphaMode(true);
    }
    updateUI();
}

// Whether what was committed has a phrase with marks in it (today's date). Those that were only
// offered on the way are there as well.
bool Session::hasPhrase(const Undo &undo) {
    return std::any_of(undo.templates.begin(), undo.templates.end(), [&undo](const auto &phrase) {
        return undo.text.find(phrase.first) != std::string::npos;
    });
}

Session::Former Session::formerOf(const Undo &undo) {
    Former former;
    former.text = undo.text;
    former.shown = undo.shown;
    former.kana = undo.kana;
    former.learned = undo.learned;
    former.english = undo.english;
    former.predicted = undo.predicted;
    former.computed = undo.computed || hasPhrase(undo);
    if (undo.converting && !undo.state.corrected.empty() && undo.text == undo.state.corrected) {
        former.kana = toU32(undo.state.correctedReading); // (not the slip)
    } else if (!undo.word.empty() && isPlainAscii(undo.text)) {
        former.kana = toU32(undo.word); // (hello, and not へっぉ)
    }
    return former;
}

bool Session::commitLost() {
    undo_.reset();
    former_.clear();
    return checkOffer();
}

// The last commit is one of those before the next from now on.
void Session::keepFormer() {
    if (!undo_) {
        return;
    }
    if (undo_->kana.empty() || !undo_->behind.empty()) { // (there is no reading of it, or the
                                                         // caret is within it)
        former_.clear();
    } else {
        former_.push_back(formerOf(*undo_));
        former_.back().closed = closedLast_;
        if (former_.size() > kMaxFormer) {
            former_.erase(former_.begin());
        }
    }
    undo_.reset();
}

// The key again, right after the last commit was taken back: the one before it
// comes back as well, and both are converted as one. False: there is none.
bool Session::undoFormer() {
    if (!joined_ || former_.empty()) {
        return false;
    }
    const Former &former = former_.back();
    if (former.kana.size() + joined_->kana.size() > kMaxJoined) {
        return false;
    }
    for (const Former *part : {std::as_const(joined_).operator->(), &former}) {
        if (part->predicted) { // (きょ → 今日: how all of it reads)
            ConversionRequest request;
            request.id = newRequestId();
            request.kind = RequestKind::Reading;
            request.kana = toU32(part->text);
            request.length = request.kana.size();
            request.useHistory = false; // (learned as typed: きょ)
            formerId_ = pendingId_ = request.id;
            submit(std::move(request));
            return true;
        }
    }
    if (!host_.terminal()) {
        // Nothing is composed while the text around it changes. (In Windows it is a
        // part of that.)
        host_.update(SessionView());
        host_.flush();
    }
    if (!canTakeBack(former.shown)) {
        former_.clear();
        updateUI();
        return false;
    }
    takeBack(former.shown, [this] { joinFormer(); });
    return true;
}

void Session::onFormerReading(const ConversionResult &result) {
    formerId_ = pendingId_ = 0;
    if (joined_ && (joined_->predicted || !former_.empty())) {
        Former &part = joined_->predicted ? *joined_ : former_.back();
        part.predicted = false;
        if (result.kind == RequestKind::Reading && !result.candidates.empty()) {
            if (std::u32string reading = toU32(result.candidates.front());
                reading.starts_with(part.kana)) {
                part.kana = std::move(reading);
            }
        }
        undoFormer();
    }
    replayQueuedKeys();
}

void Session::joinFormer() {
    if (!joined_ || former_.empty()) {
        return;
    }
    Former whole = std::move(former_.back());
    former_.pop_back();
    if (!pieces_.empty() && pieces_.back().shown == whole.shown) {
        pieces_.pop_back();
    }
    for (const auto &item : whole.learned) {
        backend_.forget(item.reading, item.text);
    }
    unnoteRecent(whole.text, whole.shown);
    Former &last = *joined_;
    whole.text += last.text;
    whole.shown += last.shown;
    whole.kana += last.kana;
    whole.learned.insert(whole.learned.end(), last.learned.begin(), last.learned.end());
    whole.english.insert(whole.english.end(), last.english.begin(), last.english.end());
    whole.computed = whole.computed || last.computed;
    const bool own = ownBracket_ || whole.closed;
    clear();
    ownBracket_ = own;
    composer_.insertLiteral(whole.kana);
    englishWords_ = whole.english;
    joined_ = std::move(whole);
    startConversion(composer_.kana().size());
}

// All of what was taken back is converted again: as it was it is the second
// candidate, since often only a part of it was wrong.
void Session::offerCommitted() {
    if (!joined_ || candidates_.empty()) {
        return;
    }
    // (As it was, whatever the settings make of its text.)
    const bool usual = !joined_->computed && shown(joined_->text) == joined_->shown;
    const std::string text = usual ? joined_->text : joined_->shown;
    const auto found = std::find(candidates_.begin(), candidates_.end(), text);
    if (found == candidates_.begin()) {
        return;
    }
    if (found != candidates_.end()) {
        std::rotate(candidates_.begin() + 1, found, found + 1);
    } else {
        candidates_.insert(candidates_.begin() + 1, text);
        if (!usual) {
            computed_.insert(text); // (it is not learned)
        }
    }
    candidateComments_.try_emplace(text, "元のまま");
}

// It goes elsewhere before that is done: puts it back as it was.
bool Session::putBackJoined() {
    if (!joined_ || pendingId_ == 0 || formerId_ != 0 || mode_ != Mode::Conversion) {
        return false;
    }
    const Former whole = std::move(*joined_);
    clear();
    host_.commit(whole.shown);
    noteAdded(toU32(whole.shown));
    noteRecent(whole.text, whole.shown);
    for (const auto &item : whole.learned) {
        backend_.record(item.reading, item.text);
    }
    return true;
}

} // namespace aster
