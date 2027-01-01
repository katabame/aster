// The part of the session for when text was just committed and nothing is typed
// yet: what may come next (設定 PredictNext), a word in the wrong kanji
// among what was committed (設定 CheckHomophones), and a sentence written in
// pieces, to be learned as a whole (設定 PredictPhrases).

#include "session.h"

#include "segments.h"
#include "utf8.h"

#include <algorithm>

namespace aster {

namespace {

constexpr size_t kPieces = 3;        // commits looked at together
constexpr size_t kMaxReviewed = 40;  // kana of them
constexpr size_t kNextWords = 3;
constexpr size_t kPhrasePieces = 8;  // commits of a sentence to be learned as a whole
constexpr size_t kMinPhrase = 4, kMaxPhrase = 40; // its characters

bool endsWith(const std::string &text, const std::string &end) {
    return text.size() >= end.size() && text.compare(text.size() - end.size(), end.size(), end) == 0;
}

// Whether a sentence ends there.
bool endsSentence(const std::string &text) {
    const std::u32string chars = toU32(text);
    return !chars.empty() && std::u32string_view(U"。．！？!?\n").find(chars.back()) !=
                                 std::u32string_view::npos;
}

bool isPlainTab(const Key &key) {
    return key.sym == Key::Sym::Tab && !key.shift && !hasModifier(key);
}

} // namespace

// Called before the text goes into the application.
void Session::noteCommit(const std::string &shown) {
    if (!config_.predictNext && !config_.checkHomophones && !config_.suggestWords &&
        !config_.predictPhrases) {
        return;
    }
    if (host_.sensitive()) {
        pieces_.clear();
        sentence_.clear();
        afterCommit_ = false;
        return;
    }
    // (The application tells what was committed only after a while: two
    // commits by one key follow each other.)
    beforeCommit_ = afterCommit_ ? beforeCommit_ + shownCommit_ : leftContext();
    shownCommit_ = shown;
    afterCommit_ = true;
}

// Nothing is composed (any more).
void Session::startAfterCommit() {
    if (!afterCommit_ || !composer_.empty() || mode_ != Mode::Input || pendingId_ != 0) {
        return;
    }
    afterCommit_ = false;
    keepPiece();
    if (config_.correctEnglish && run_.spaced) {
        return; // (English goes on)
    }
    if (!config_.useContext || host_.sensitive() || host_.learningDisabled() ||
        host_.learningPaused()) {
        return;
    }
    requestSuggestion();
    if (config_.predictNext) {
        ConversionRequest request;
        request.id = newRequestId();
        request.kind = RequestKind::Next;
        request.kana = std::u32string(1, kSegmentsSeparator); // (there is no reading)
        request.length = request.kana.size();
        request.numCandidates = static_cast<int>(kNextWords);
        request.condition = condition();
        request.condition.leftContext = beforeCommit_ + shownCommit_;
        request.useHistory = canLearn();
        nextId_ = request.id;
        submit(std::move(request));
    } else {
        requestReview();
    }
}

// Keeps what was just committed, to look at it again with what follows.
void Session::keepPiece() {
    if (!config_.checkHomophones && !config_.suggestWords && !config_.predictPhrases) {
        return;
    }
    std::optional<Piece> piece;
    if (undo_ && undo_->shown == shownCommit_ && !undo_->pieces && !undo_->computed &&
        !undo_->predicted && !hasPhrase(*undo_) && !undo_->kana.empty()) {
        piece = Piece{undo_->kana, undo_->text, undo_->shown, beforeCommit_, undo_->known,
                      undo_->learned};
        if (undo_->converting) {
            // What the user chose, now or before, is what is meant.
            const Converting &state = undo_->state;
            piece->chosen = state.selected != 0 ||
                            std::find(state.learned.begin(), state.learned.end(), piece->text) !=
                                state.learned.end() ||
                            std::any_of(state.segments.begin(), state.segments.end(),
                                        [](const Segment &segment) { return segment.chosen; });
        }
    }
    keepSentence(piece ? &*piece : nullptr);
    if (!config_.checkHomophones && !config_.suggestWords) {
        return;
    }
    // (All of them: a short one alone, 」, may be there by chance. Of the text
    // before the caret only the end is known.)
    std::string kept;
    for (const auto &p : pieces_) {
        kept += p.shown;
    }
    if (!pieces_.empty() &&
        (endsSentence(pieces_.back().shown) || beforeCommit_.size() < pieces_.back().shown.size() ||
         !(endsWith(beforeCommit_, kept) || endsWith(kept, beforeCommit_)))) {
        pieces_.clear(); // another sentence, or place
    }
    if (!piece) {
        pieces_.clear();
        return;
    }
    pieces_.push_back(std::move(*piece));
    if (pieces_.size() > kPieces) {
        pieces_.erase(pieces_.begin());
    }
}

// Keeps the pieces of a sentence from its beginning; one that ends it is
// learned as a whole, once it was written again.
void Session::keepSentence(const Piece *piece) {
    if (!config_.predictPhrases) {
        sentence_.clear();
        return;
    }
    std::string kept;
    for (const auto &p : sentence_) {
        kept += p.shown;
    }
    if (!sentence_.empty() &&
        (endsSentence(sentence_.back().shown) ||
         beforeCommit_.size() < sentence_.back().shown.size() ||
         !(endsWith(beforeCommit_, kept) || endsWith(kept, beforeCommit_)))) {
        sentence_.clear(); // another sentence, or place
    }
    if (!piece) {
        sentence_.clear(); // (it has more than is known)
        return;
    }
    // (Of a sentence begun before, the rest is no sentence.)
    const std::u32string before = toU32(piece->before);
    if (sentence_.empty() && !before.empty() &&
        std::u32string_view(U"。．！？!?\n「『（( 　").find(before.back()) == std::u32string_view::npos) {
        return;
    }
    sentence_.push_back(*piece);
    if (sentence_.size() > kPhrasePieces) {
        sentence_.clear(); // too long to be one that is written again
        return;
    }
    if (endsSentence(piece->shown)) {
        requestPhrase();
    }
}

// Enter went to the application (a message is sent): the sentence ends there.
void Session::endSentence() {
    if (config_.predictPhrases && !sentence_.empty() && !endsSentence(sentence_.back().shown)) {
        std::string kept;
        for (const auto &p : sentence_) {
            kept += p.shown;
        }
        const auto before = host_.textBeforeCaret(toU32(kept).size());
        if (!before || *before == kept) {
            requestPhrase();
        }
    }
    sentence_.clear();
}

// Has the sentence counted: what is written again is learned as a whole.
void Session::requestPhrase() {
    if (sentence_.size() < 2 || !canLearn()) {
        return;
    }
    std::u32string reading, text;
    for (const auto &p : sentence_) {
        reading += p.reading;
        text += toU32(p.text);
    }
    if (text.size() < kMinPhrase || text.size() > kMaxPhrase) {
        return;
    }
    ConversionRequest request;
    request.id = newRequestId();
    request.kind = RequestKind::Phrase;
    request.kana = reading + kSegmentsSeparator + text;
    request.length = request.kana.size();
    request.condition.leftContext = config_.useContext ? sentence_.front().before : std::string();
    request.useHistory = false;
    submit(std::move(request));
}

// Has the last two commits counted: what is often written so may be a word.
void Session::requestSuggestion() {
    if (!config_.suggestWords || pieces_.size() < 2 || !canLearn()) {
        return;
    }
    const Piece &first = pieces_[pieces_.size() - 2], &second = pieces_.back();
    ConversionRequest request;
    request.id = newRequestId();
    request.kind = RequestKind::Suggest;
    request.kana = first.reading + kSegmentsSeparator + toU32(first.text) + kSegmentsSeparator +
                   second.reading + kSegmentsSeparator + toU32(second.text);
    request.length = request.kana.size();
    suggestId_ = request.id;
    submit(std::move(request));
}

void Session::onSuggestion(const ConversionResult &result) {
    suggestId_ = 0;
    if (result.kind != RequestKind::Suggest || result.candidates.empty() ||
        result.learned.empty() || composing() || nextSelected_ >= 0 || !stillAfterCommit()) {
        return;
    }
    std::vector<std::string> text = {result.candidates[0]};
    removeBlocked(text, result.learned[0], false);
    if (!text.empty()) {
        suggested_ = {result.learned[0], text[0]};
        updateUI();
    }
}

void Session::requestReview() {
    if (!config_.checkHomophones || pieces_.size() < 2 ||
        std::all_of(pieces_.begin(), pieces_.end(), [](const Piece &p) { return p.chosen; })) {
        return;
    }
    std::u32string reading, kept;
    std::string text;
    for (const auto &piece : pieces_) {
        reading += piece.reading;
        text += piece.text;
        kept += std::u32string(piece.reading.size(), piece.chosen ? U'1' : U'0');
    }
    if (reading.size() > kMaxReviewed) {
        return;
    }
    ConversionRequest request;
    request.id = newRequestId();
    request.kind = RequestKind::Review;
    request.kana = reading + kSegmentsSeparator + toU32(text) + kSegmentsSeparator + kept;
    request.length = request.kana.size();
    request.numCandidates = config_.numCandidates;
    request.condition = condition();
    request.condition.leftContext = pieces_.front().before;
    request.condition.rightContext.clear();
    request.useHistory = false;
    reviewId_ = request.id;
    submit(std::move(request));
}

// Once nothing else is asked for, and so while the user pauses.
void Session::requestRival() {
    if (!config_.hintHomophones || !config_.liveConversion || mode_ != Mode::Input ||
        liveId_ != 0 || predictionId_ != 0 || pendingId_ != 0 || rivalId_ != 0 || meantId_ != 0 ||
        host_.sensitive()) {
        return;
    }
    const Live *live = liveShown();
    if (!live || live->plain || live->guessed || !live->words.empty() || !live->word.empty() ||
        live->kana != composer_.displayText() || !hasKanji(toU32(live->text)) ||
        // (What was chosen for this before is what is meant.)
        std::find(live->learned.begin(), live->learned.end(), live->text) != live->learned.end() ||
        (rivalAsked_.kana == live->kana && rivalAsked_.text == live->text) ||
        (rival_.kana == live->kana && (rival_.text == live->text || rival_.other == live->text))) {
        return;
    }
    rival_ = {};
    rivalAsked_ = {live->kana, live->text, {}, {}, {}};
    ConversionRequest request;
    request.id = newRequestId();
    request.kind = RequestKind::Review;
    // (The last part says what is asked. Servers before 0.30 look for what is likelier than
    // the text, and find nothing: it is their own.)
    request.kana = live->reading + kSegmentsSeparator + toU32(live->text) + kSegmentsSeparator +
                   std::u32string(live->reading.size(), U'0') + kSegmentsSeparator + U"rival";
    request.length = request.kana.size();
    request.numCandidates = config_.numCandidates;
    request.condition = condition();
    request.useHistory = false;
    rivalId_ = request.id;
    submit(std::move(request));
}

void Session::onRival(const ConversionResult &result) {
    rivalId_ = 0;
    if (result.kind == RequestKind::Review && result.candidates.size() == 1 &&
        result.learned.size() == 2) {
        rival_ = rivalAsked_;
        rival_.other = result.candidates[0];
        rival_.mine = result.learned[0];
        rival_.word = result.learned[1];
    }
    updateUI(); // (and asks for that of what was typed meanwhile)
}

const Session::Rival *Session::rivalShown() const {
    const Live *live = rival_.other.empty() || !config_.hintHomophones ? nullptr : liveShown();
    return live && mode_ == Mode::Input && live->kana == rival_.kana && live->text == rival_.text &&
                   live->kana == composer_.displayText()
               ? &rival_
               : nullptr;
}

// Shows the other in its place, and that one as the other.
bool Session::takeRival() {
    if (!rivalShown() || !liveShown() || liveShown() != &live_) {
        return false;
    }
    live_.text = rival_.other;
    std::swap(rival_.text, rival_.other);
    std::swap(rival_.mine, rival_.word);
    return true;
}

void Session::onNext(const ConversionResult &result) {
    nextId_ = 0;
    if (!stillAfterCommit()) {
        return; // the caret was moved meanwhile
    }
    if (result.kind == RequestKind::Next && result.candidates.size() == result.learned.size()) {
        for (size_t i = 0; i < result.candidates.size() && next_.size() < kNextWords; ++i) {
            std::vector<std::string> text = {result.candidates[i]};
            removeBlocked(text, result.learned[i], false);
            if (!text.empty() && !text[0].empty() && !result.learned[i].empty()) {
                next_.push_back({result.learned[i], text[0]});
            }
        }
    }
    if (!next_.empty()) {
        updateUI();
    }
    requestReview();
}

void Session::onReview(const ConversionResult &result) {
    reviewId_ = 0;
    if (result.kind != RequestKind::Review || result.candidates.empty() || pieces_.empty() ||
        !stillAfterCommit()) {
        return;
    }
    std::u32string reading;
    std::string text, now;
    for (const auto &piece : pieces_) {
        reading += piece.reading;
        text += piece.text;
        now += piece.shown;
    }
    if (const auto before = host_.textBeforeCaret(toU32(now).size()); before && *before != now) {
        return; // it could not be put right
    }
    // It is written as it was (，．, spaces ...), or left alone.
    const std::string plain = shown(text, reading);
    if (plain.empty() || !endsWith(now, plain) || result.candidates[0] == text) {
        return;
    }
    fix_ = Fix{now, now.substr(0, now.size() - plain.size()) + shown(result.candidates[0], reading),
               result.candidates[0]};
    updateUI();
}

// Takes away what is offered. False: there was nothing to be seen.
bool Session::dismissAfterCommit() {
    const bool seen = !next_.empty() || fix_ || suggested_ || proof_ || menu_ || assist_ ||
                      sendWarning_;
    menu_.reset();
    stopAssistant();
    if (proofId_ != 0) {
        proofId_ = 0;
        backend_.cancel();
    }
    proof_.reset();
    nextId_ = reviewId_ = suggestId_ = sendId_ = 0;
    suggested_.reset();
    next_.clear();
    nextSelected_ = -1;
    fix_.reset();
    sendWarning_.reset();
    return seen;
}

// Whether the caret is still after what was committed, as far as one can tell.
bool Session::stillAfterCommit() {
    if (proof_ && proof_->left) {
        return host_.textBeforeCaret(proof_->text.size()) == proof_->shown;
    }
    if (proof_) { // (nothing else is offered then)
        return host_.selectedText() == proof_->shown;
    }
    if (menu_) {
        return changing() == menu_->text;
    }
    if (assist_) {
        return changing() == assist_->text;
    }
    if (sendWarning_) {
        return host_.textBeforeCaret(toU32(sendWarning_->text).size()) == sendWarning_->text;
    }
    std::string text = fix_ ? fix_->shown : shownCommit_; // (the former ends with the latter)
    auto before = host_.textBeforeCaret(toU32(text).size());
    if (!before) {
        return true;
    }
    std::string told = std::move(*before);
    for (std::string *s : {&told, &text}) { // (RichEdit may show ⏎ for a line break)
        for (size_t at = 0; (at = s->find('\n', at)) != std::string::npos;) {
            s->replace(at, 1, "⏎");
        }
    }
    return told == text;
}

bool Session::wantsAfterCommit(const Key &key) const {
    if (proof_) {
        return proofKey(key).has_value();
    }
    if (menu_) {
        return menuKey(key).has_value();
    }
    if (assist_) {
        return assistKey(key).has_value();
    }
    if (!next_.empty() && isPlainTab(key)) {
        // (Asking the application what is in it changes nothing here.)
        return const_cast<Session *>(this)->stillAfterCommit();
    }
    const auto action = config_.keymap.lookup(key, KeyState::Idle);
    if (sendWarning_ && action == KeyAction::FixCommit) {
        return true;
    }
    if (suggested_ && action == KeyAction::AddWord) {
        return true;
    }
    return fix_ && action == KeyAction::FixCommit &&
           canTakeBack(fix_->shown);
}

bool Session::keyPassed(const Key &key) {
    notePassed(key);
    if (!key.modifier) {
        forgetRow();
    }
    if (key.sym == Key::Sym::Other || !idle()) {
        return false;
    }
    if (key.sym == Key::Sym::Return) {
        endSentence();
    }
    undo_.reset(); // (as after any other key: see dispatchKey)
    added_.reset();
    if (!dismissAfterCommit()) {
        return false;
    }
    updateUI();
    return true;
}

bool Session::dismissOffer() {
    if (!offering()) {
        return false;
    }
    dismissAfterCommit();
    updateUI();
    return true;
}

bool Session::checkOffer() { return offering() && !stillAfterCommit() && dismissOffer(); }

// The first of the words that may come next is chosen.
void Session::selectNext(int index) {
    fix_.reset();
    suggested_.reset();
    nextSelected_ = index;
    composer_.clear();
    typed_.clear();
    composer_.insertLiteral(toU32(next_[static_cast<size_t>(index)].reading));
    updateUI();
}

void Session::commitNext(int index) {
    const Learned word = next_[static_cast<size_t>(index)];
    composer_.clear();
    composer_.insertLiteral(toU32(word.reading));
    if (canLearn()) {
        backend_.record(word.reading, asStored(word.text));
    }
    const std::string display = afterCaret(shown(word.text, composer_.kana()));
    auto undo = undoFor(word.text, display);
    if (undo) {
        undo->pieces = true; // (converted, when it is taken back)
    }
    if (startFill(display, undo)) {
        return;
    }
    clear();
    commitText(display, true);
    keepUndo(std::move(undo));
    updateUI();
}

bool Session::handleNextSelectKey(const Key &key) {
    const bool kana = kanaOf(key) != 0;
    if (key.sym == Key::Sym::Other && !kana) {
        return true;
    }
    const int total = static_cast<int>(next_.size());
    // (In kana input the digits of the main keyboard type kana.)
    if (key.sym == Key::Sym::Char && !kana && !hasModifier(key) && key.ch >= '1' && key.ch < '1' + total) {
        commitNext(key.ch - '1');
        return true;
    }
    using A = KeyAction;
    switch (config_.keymap.lookup(key, KeyState::Conversion).value_or(A::Convert)) {
    case A::NextCandidate: selectNext((nextSelected_ + 1) % total); return true;
    case A::PrevCandidate: selectNext((nextSelected_ + total - 1) % total); return true;
    case A::Commit: commitNext(nextSelected_); return true;
    case A::Cancel:
    case A::Backspace:
        clear();
        updateUI();
        return true;
    case A::Forget:
    case A::Block:
    case A::Furigana: return true;
    default: break;
    }
    // Anything else takes the word and then does what it does.
    commitNext(nextSelected_);
    if (!waits(key) && !dispatchKey(key)) {
        giveBack(key); // (it was taken from the application already)
    }
    return true;
}

// Puts the other kanji in the place of what was committed.
bool Session::fixCommit() {
    if (fixBeforeSending()) {
        return true;
    }
    if (!fix_ || !canTakeBack(fix_->shown)) {
        return false;
    }
    takeBack(fix_->shown, [this, fix = *fix_] { putFixed(fix); });
    return true;
}

void Session::putFixed(const Fix &fix) {
    host_.commit(fix.instead);
    noteAdded(toU32(fix.instead));
    // What was learned of the piece that changed was the wrong word (one alone:
    // else it is not known which is which).
    size_t first = 0, last = pieces_.size(), begin = 0, end = fix.text.size();
    while (first < last && fix.text.compare(begin, pieces_[first].text.size(),
                                            pieces_[first].text) == 0) {
        begin += pieces_[first++].text.size();
    }
    while (last > first && end - begin >= pieces_[last - 1].text.size() &&
           fix.text.compare(end - pieces_[last - 1].text.size(), pieces_[last - 1].text.size(),
                            pieces_[last - 1].text) == 0) {
        end -= pieces_[--last].text.size();
    }
    std::u32string reading;
    for (size_t i = first; i < last; ++i) {
        for (const auto &item : pieces_[i].learned) {
            backend_.forget(item.reading, item.text);
        }
        unnoteRecent(pieces_[i].text, pieces_[i].shown);
        reading += pieces_[i].reading;
    }
    if (last > first && end > begin) {
        const std::string text = fix.text.substr(begin, end - begin);
        if (last == first + 1 && canLearn()) {
            backend_.record(toU8(reading), text);
        }
        noteRecent(text, shown(text, reading));
    }
    pieces_.clear();
    undo_.reset();
    former_.clear();
    dismissAfterCommit();
    updateUI();
}

std::string Session::hint(KeyAction action, const char *after, const char *before) const {
    const auto &keys = config_.keymap.keys(action);
    return keys.empty() ? std::string() : before + nameOf(keys.front()) + after;
}

// Shows it, where nothing is composed.
void Session::viewAfterCommit(SessionView &view) const {
    if (menu_) {
        viewMenu(view);
        return;
    }
    if (proof_) {
        viewProof(view);
        return;
    }
    if (assist_) {
        viewAssist(view);
        return;
    }
    if (sendWarning_) {
        viewSendWarning(view);
        return;
    }
    if (!next_.empty()) {
        view.pageSize = static_cast<int>(kNextWords);
        for (const auto &word : next_) {
            view.candidates.push_back({shown(word.text, toU32(word.reading)), ""});
        }
        if (nextSelected_ >= 0) {
            view.conversion = true;
            view.selected = nextSelected_;
            view.preedit.push_back({view.candidates[static_cast<size_t>(nextSelected_)].text, true});
            view.cursor = view.preeditText().size();
            view.aux = "続き  [" + std::to_string(nextSelected_ + 1) + "/" +
                       std::to_string(next_.size()) + "]";
            return;
        }
        view.aux = "Tab で続きを選択";
    }
    if (suggested_) {
        view.aux = "登録しますか: " + suggested_->text + hint(KeyAction::AddWord, "）", "（") +
                   (view.aux.empty() ? "" : "  ") + view.aux;
    }
    if (fix_) {
        const bool fixes = host_.terminal() ? canTakeBack(fix_->shown) : host_.canReplace();
        view.aux = "もしかして: " + fix_->instead +
                   (fixes ? hint(KeyAction::FixCommit, " で直す）", "（") : "") +
                   (view.aux.empty() ? "" : "  ") + view.aux;
    }
}

} // namespace aster
