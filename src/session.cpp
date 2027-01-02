#include "session.h"

#include "pastetext.h"

#include "fill.h"

#include "apps.h"
#include "hepburn.h"
#include "kana.h"
#include "kanalayout.h"
#include "keyshift.h"
#include "letters.h"
#include "mixed.h"
#include "segments.h"
#include "tokens.h"
#include "utf8.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <iterator>

namespace aster {

namespace {

constexpr size_t kMaxRomaji = 16; // kana: a name or a word, not a sentence
constexpr const char *kEmoji = "絵文字"; // the comment of an emoji among the candidates

// Request ids are unique within the process: sessions share the backend.
uint64_t nextId() {
    static std::atomic<uint64_t> next{1};
    return next++;
}

bool isAsciiAlnum(char32_t c) { return isAsciiLetter(c) || isAsciiDigit(c); }

// Printable ASCII typed without Ctrl/Alt (Shift allowed).
char printableAscii(const Key &key) {
    if (hasModifier(key) || key.sym != Key::Sym::Char) {
        return 0;
    }
    return key.ch;
}

} // namespace

std::string SessionView::preeditText() const {
    std::string text;
    for (const auto &segment : preedit) {
        text += segment.text;
    }
    return text;
}

bool SessionView::operator==(const SessionView &other) const {
    auto sameSegments = std::equal(
        preedit.begin(), preedit.end(), other.preedit.begin(), other.preedit.end(),
        [](const Segment &a, const Segment &b) {
            return a.text == b.text && a.highlighted == b.highlighted;
        });
    auto sameCandidates = std::equal(
        candidates.begin(), candidates.end(), other.candidates.begin(), other.candidates.end(),
        [](const Candidate &a, const Candidate &b) {
            return a.text == b.text && a.comment == b.comment;
        });
    return sameSegments && sameCandidates && cursor == other.cursor && aux == other.aux &&
           conversion == other.conversion && selected == other.selected &&
           pageSize == other.pageSize && description == other.description;
}

uint64_t Session::newRequestId() { return nextId(); }

Session::Session(Backend &backend, SessionHost &host, const SessionConfig &config)
    : backend_(backend), host_(host), config_(config) {}

Session::~Session() {
    if (pendingId_ != 0 || predictionId_ != 0 || liveId_ != 0 || nextId_ != 0 || reviewId_ != 0 ||
        rivalId_ != 0 || meantId_ != 0 || sendId_ != 0 || proofId_ != 0) {
        backend_.cancel();
    }
    stopAssistant();
}

void Switched::apply(SessionConfig &config) const {
    config.liveConversion = live.value_or(config.liveConversion);
    if (western) {
        config.comma = *western ? U'，' : U'、';
        config.period = *western ? U'．' : U'。';
    }
}

unsigned Switched::code() const {
    const auto bits = [](const std::optional<bool> &one) { return !one ? 0u : *one ? 3u : 2u; };
    return bits(live) | bits(western) << 2;
}

Switched Switched::from(unsigned code) {
    const auto one = [](unsigned bits) {
        return (bits & 2) != 0 ? std::optional<bool>((bits & 1) != 0) : std::nullopt;
    };
    return {one(code), one(code >> 2)};
}

bool parsePunctuation(std::string_view value, SessionConfig &config) {
    const std::u32string chars = toU32(std::string(value));
    if (chars.size() != 2 || (chars[0] != U'、' && chars[0] != U'，') ||
        (chars[1] != U'。' && chars[1] != U'．')) {
        return false;
    }
    config.comma = chars[0];
    config.period = chars[1];
    return true;
}

void setKanaLayout(std::shared_ptr<const KanaLayout> layout, SessionConfig &config) {
    config.kanaLayout = std::move(layout);
    if (config.kanaLayout) {
        config.kanaInput = true;
        config.thumbShift = config.chordInput = false;
        config.romajiTable = nullptr;
    }
}

void setSymbols(std::string_view listed, bool halfWidth, bool waveDash, SessionConfig &config) {
    config.symbols = SymbolForms::parse(std::string(listed) + (halfWidth ? "!?~" : "") +
                                        (waveDash ? "〜" : ""));
    config.symbolTable = nullptr;
    std::vector<std::pair<char, char32_t>> keys;
    for (const char key : {'/', '[', ']'}) {
        if (const char32_t form = config.symbols.of(key)) {
            keys.emplace_back(key, form);
        }
    }
    if (!keys.empty()) {
        const RomajiTable &table = config.romajiTable   ? *config.romajiTable
                                   : config.keepRepeats ? *RomajiTable::standardKeepingRepeats()
                                                        : RomajiTable::standard();
        config.symbolTable = table.withSymbols(keys);
    }
}

SessionConfig::AlnumWidth parseAlnumWidth(std::string_view value) {
    return value == "half"   ? SessionConfig::AlnumWidth::Half
           : value == "full" ? SessionConfig::AlnumWidth::Full
                             : SessionConfig::AlnumWidth::Keep;
}

namespace {

// Hiragana, katakana and ー (what an input method's ":" may come after).
bool isKana(char32_t c) { return (c >= U'ぁ' && c <= U'ゟ') || (c >= U'゠' && c <= U'ヿ'); }

} // namespace

bool Session::busy() const { return pendingId_ != 0 || (fill_ && fill_->busy()); }

bool Session::wantsKey(const Key &key) const {
    if (fill_) {
        return true;
    }
    if (pendingId_ != 0 || mode_ == Mode::Conversion || !isEmpty() || chord_.pending() ||
        layoutKeys_.pending() || host_.pressing()) {
        return true; // everything goes to the input method while composing
    }
    if (goesDirect(key)) {
        return false;
    }
    if (layoutKeyOf(key) != 0) {
        return true;
    }
    if (thumbs_.aloneSoFar() && key.sym != Key::Sym::Other) {
        return true; // what the thumb key does goes before this key
    }
    // (Asking the application what is in it changes nothing in the session.)
    auto &self = const_cast<Session &>(*this);
    const auto action = idleAction(key);
    if (wantsAfterCommit(key) || self.stopsSending(key) || action == KeyAction::PauseLearning ||
        action == KeyAction::ToggleLive || action == KeyAction::TogglePunctuation ||
        (action == KeyAction::UndoCommit && self.toldOfCommit() != Told::Nothing) ||
        (action == KeyAction::AddWord && (undo_ || added_ || !self.selectedWord().empty())) ||
        (action == KeyAction::Reconvert && !self.reconvertible().empty()) ||
        (action == KeyAction::FixCommit &&
         (!self.selectedText().empty() || !self.leftToProofread(true).empty())) ||
        (action == KeyAction::Restyle && !self.restylable(self.host_.selectedText()).empty()) ||
        (action == KeyAction::Respell && !self.respellable(self.host_.selectedText()).empty()) ||
        (action == KeyAction::Rephrase && !self.rephrasings(self.host_.selectedText()).empty()) ||
        (action == KeyAction::Rewrite && !self.rewritable(self.host_.selectedText()).empty()) ||
        (action == KeyAction::LookUp && self.canLookUp(self.host_.selectedText())) ||
        (action == KeyAction::Honorific && !self.honorable(self.host_.selectedText()).empty()) ||
        (action == KeyAction::Assist && !self.assistable(self.host_.selectedText()).empty()) ||
        (action == KeyAction::Translate && (!self.translatable(self.host_.selectedText()).empty() ||
                                            !self.translatable(self.leftText()).empty())) ||
        (action == KeyAction::HiraganaMode && kanaMode_ != KanaMode::Hiragana) ||
        action == KeyAction::KatakanaMode || action == KeyAction::HalfKatakanaMode ||
        (action == KeyAction::TranslateTo && !self.speakable(self.host_.selectedText()).empty()) ||
        (action == KeyAction::EditSelection && !self.changesOfText().empty()) ||
        (reconvertsLeft(key, action) &&
         ((self.canUndo() && !undo_->kana.empty()) || !self.leftOfCaret().text.empty() ||
          (action == KeyAction::EditSelection && self.offersOperations()))) ||
        action == KeyAction::Operations || action == KeyAction::OpenSettings ||
        action == KeyAction::Handwriting ||
        (action == KeyAction::Phrases && !host_.sensitive() && !host_.withinPhrase()) ||
        (action == KeyAction::GoOn && !self.leftToGoOn().empty()) ||
        (action == KeyAction::Reply && mayWrite()) ||
        (action == KeyAction::PasteAs && !host_.sensitive()) ||
        (action == KeyAction::RecentCommits && !self.recentTexts().empty())) {
        return true;
    }
    if (hasModifier(key)) {
        return false;
    }
    if (thumbShiftActive(key)) {
        return true;
    }
    if (key.sym == Key::Sym::Space) {
        return !key.shift && config_.fullWidthSpace && kanaMode_ != KanaMode::HalfKatakana;
    }
    return key.sym == Key::Sym::Char || kanaOf(key) != 0;
}

// The kana the key types in kana input (0: none).
char32_t Session::kanaOf(const Key &key) const {
    if (key.kana != 0) { // thumb-shift input
        // (Typed ahead, it may turn out to be a letter of a word, or to be for a list.)
        const bool plain = typesLetters() || proof_ || menu_ || assist_;
        return plain && key.ch != 0 ? 0 : key.kana;
    }
    // (A key may type a kana where the layout has no character: Shift+0.)
    if (!config_.kanaInput || config_.kanaLayout || config_.thumbShift || hasModifier(key) ||
        typesLetters() ||
        (key.sym != Key::Sym::Char && key.sym != Key::Sym::Other)) {
        return 0;
    }
    return key.code != 0 ? kanaOfKey(key.code, key.shift) : kanaOfCharacter(key.ch);
}

// Types the character or the kana of a key. False: it has none.
bool Session::typeKey(const Key &key) {
    if (fill_) { // (a phrase with blanks was committed for it)
        fillMade(key);
        return true;
    }
    if (config_.thumbShift) {
        beforeThumbTyped_ = composer_;
    }
    if (!key.pressed.empty()) {
        insertChord(key);
        return true;
    }
    if (const char32_t kana = kanaOf(key)) {
        typed_.clear();
        composer_.insertKana(kana);
        updateUI();
        return true;
    }
    if (const char ch = printableAscii(key)) {
        insertChar(ch);
        return true;
    }
    return false;
}

bool Session::isChordKey(const Key &key) const {
    // Letters that make romaji. (While something is waited for, it is not known
    // whether they will: insertChord.)
    // (The table has the syllables that chords make only if it goes on from the standard one.)
    return config_.chordInput && !config_.thumbShift && !config_.kanaInput &&
           (!config_.romajiTable || !config_.romajiTable->standsAlone()) &&
           key.sym == Key::Sym::Char && !key.shift && !hasModifier(key) && key.ch >= 'a' &&
           key.ch <= 'z' && (pendingId_ != 0 || !typesLetters());
}

namespace {

// The letter of a released key (Shift may have gone down since it was pressed).
char releasedLetter(const Key &key) {
    if (key.sym != Key::Sym::Char || !std::isalpha(static_cast<unsigned char>(key.ch))) {
        return 0;
    }
    return static_cast<char>(std::tolower(static_cast<unsigned char>(key.ch)));
}

} // namespace

// Which thumb key it is (Plain: none).
ThumbFace Session::thumbOf(const Key &key) const {
    if (!config_.thumbShift || key.sym == Key::Sym::Other) {
        return ThumbFace::Plain;
    }
    const KeyBinding pressed = bindingOf(key);
    return pressed == config_.thumbLeft    ? ThumbFace::Left
           : pressed == config_.thumbRight ? ThumbFace::Right
                                           : ThumbFace::Plain;
}

// Whether the key is for thumb-shift input: a thumb key or a key with kana.
// Shift+letter starts an English word, where the keys are what they are.
bool Session::thumbShiftActive(const Key &key) const {
    // (While something is waited for, only kanaOf can tell, once it is done.)
    if (!config_.thumbShift || hasModifier(key) || (pendingId_ == 0 && typesLetters())) {
        return false;
    }
    return thumbOf(key) != ThumbFace::Plain ||
           (!key.shift && (key.sym == Key::Sym::Char || key.sym == Key::Sym::Other) &&
            thumbKana(key.code, ThumbFace::Left) + thumbKana(key.code, ThumbFace::Right) != 0);
}

namespace {

uint32_t timeOf(const Key &key) {
    if (key.time != 0) {
        return key.time;
    }
    return static_cast<uint32_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
                                     std::chrono::steady_clock::now().time_since_epoch())
                                     .count());
}

} // namespace

bool Session::processThumbShift(const Key &key) {
    const auto limit = static_cast<uint32_t>(std::max(config_.thumbShiftTime, 0));
    if (!thumbShiftActive(key)) {
        if (key.sym != Key::Sym::Other) {
            const bool alone = thumbs_.interrupt().has_value();
            commitTypedByThumb();
            if (alone) {
                pressedAlone(thumbKey_);
            }
        }
        return feedKey(key);
    }
    if (const ThumbFace face = thumbOf(key); face != ThumbFace::Plain) {
        if (!thumbs_.holds(face) && thumbs_.interruptOther(face)) {
            pressedAlone(thumbKey_);
        }
        if (thumbs_.pressThumb(face, timeOf(key), limit)) {
            retypeLast(thumbKana(thumbTyped_.code, face));
        }
        thumbKey_ = key;
        return true;
    }
    const auto typed = thumbs_.pressKey(key.code, timeOf(key), limit);
    if (typed.takeBack) {
        retypeLast(thumbKana(thumbTyped_.code, ThumbFace::Plain));
    }
    commitTypedByThumb();
    Key meant = key;
    meant.kana = thumbKana(key.code, typed.face);
    thumbTyped_ = meant; // (first: it may begin a phrase with blanks, which goes on with this)
    if (meant.kana == 0 && (mode_ == Mode::Conversion || pendingId_ != 0)) {
        thumbs_.forgetKey(); // a digit that selects a candidate types nothing
    }
    const bool handled = feedKey(meant);
    if (!handled) {
        thumbs_.forgetKey();
    }
    return handled;
}

// Types the last key again as another kana (0: the digit it is).
void Session::retypeLast(char32_t kana) {
    if (!queuedKeys_.empty() && queuedKeys_.back().code == thumbTyped_.code) {
        queuedKeys_.back().kana = kana; // it waits for a conversion
    } else if (mode_ == Mode::Input && pendingId_ == 0) {
        composer_ = beforeThumbTyped_;
        if (kana != 0) {
            composer_.insertKana(kana);
            if (config_.autoCloseBrackets && beforeThumbTyped_.empty()) {
                closeBracket();
            }
            updateUI();
        } else if (thumbTyped_.ch != 0) {
            insertChar(thumbTyped_.ch);
        }
    }
}

// A thumb key pressed alone does what it does otherwise.
void Session::pressedAlone(const Key &key) {
    if (!feedKey(key) && key.sym == Key::Sym::Space) {
        commitText(" "); // it was kept from the application
        updateUI();
    }
}

// Whether it is the thumb key being held, whatever modifiers went down since.
bool Session::isHeldThumb(const Key &key) const {
    if (thumbs_.held() == ThumbFace::Plain) {
        return false;
    }
    if (key.code != 0 && thumbKey_.code != 0) {
        return key.code == thumbKey_.code;
    }
    return key.sym == thumbKey_.sym && releasedLetter(key) == releasedLetter(thumbKey_);
}

// The key as the user's layout has it (0: it is none of its keys, or types a letter now).
unsigned Session::layoutKeyOf(const Key &key) const {
    const KanaLayout *layout = config_.kanaLayout.get();
    if (!layout || key.modifier || hasModifier(key)) {
        return 0;
    }
    const KeyBinding pressed = bindingOf(key);
    for (const auto &[thumb, code] : {std::pair{&config_.thumbLeft, KanaLayout::kLeftThumb},
                                      {&config_.thumbRight, KanaLayout::kRightThumb}}) {
        if (pressed == *thumb && layout->has(code)) {
            return code;
        }
    }
    if (key.sym == Key::Sym::Space) {
        return !key.shift && layout->has(KanaLayout::kSpaceBar) ? KanaLayout::kSpaceBar : 0;
    }
    if ((key.sym != Key::Sym::Char && key.sym != Key::Sym::Other) || key.code == 0 ||
        (pendingId_ == 0 && typesLetters())) {
        return 0;
    }
    // (Shift+letter begins an English word where the layout has nothing for it.)
    return (key.shift ? layout->shifted(key.code) != nullptr : layout->has(key.code)) ? key.code : 0;
}

void Session::typeLayout(const std::vector<LayoutKeys::Typed> &typed) {
    for (const auto &one : typed) {
        if (one.alone != 0) { // a thumb key, for what it does otherwise
            for (const auto &[key, code] : std::vector(layoutDown_)) {
                if (code == one.alone) {
                    pressedAlone(key);
                    break;
                }
            }
            continue;
        }
        Key key;
        if (one.output) { // (which stays as long as the layout does)
            key.output = std::shared_ptr<const LayoutOutput>(config_.kanaLayout, one.output);
        }
        for (const unsigned code : one.keys) {
            if (const auto letter = layoutLetters_.find(code); letter != layoutLetters_.end()) {
                key.pressed += letter->second;
            }
        }
        const bool escapes = one.output && one.output->steps.size() == 1 &&
                             one.output->steps[0].sym == Key::Sym::Escape;
        if (pendingId_ != 0 && !escapes) {
            feedKey(key); // (it waits: a word may have begun before it)
            continue;
        }
        for (const Key &made : keysOf(key)) {
            if (!feedKey(made) && (made.sym != Key::Sym::Char || made.ch != 0)) {
                giveBack(made);
            }
        }
    }
}

std::vector<Key> Session::keysOf(const Key &key) {
    std::vector<Key> keys;
    // (Nothing is typed in these lists, either, and a command goes to the application as it is.)
    const bool commands = direct_ != Direct::No && isEmpty() && mode_ == Mode::Input;
    if (typesLetters() || proof_ || menu_ || assist_ || commands) {
        if (key.output && key.output->plane != 0) {
            layoutKeys_.leavePlane(); // (a letter leads to none)
        }
        for (const char letter : key.pressed) {
            keys.push_back(letter == ' ' ? Key::special(Key::Sym::Space)
                                         : Key::character(letter, isCapital(letter)));
        }
        return keys;
    }
    if (!key.output) {
        return keys;
    }
    const auto &steps = key.output->steps;
    // 「」, Enter and ←: the last two are not needed where brackets close themselves.
    const bool closes = config_.autoCloseBrackets && isEmpty() && mode_ == Mode::Input &&
                        steps.size() == 4 && steps[2].sym == Key::Sym::Return &&
                        steps[3].sym == Key::Sym::Left;
    for (size_t i = 0; i < (closes ? 1 : steps.size()); ++i) {
        const LayoutStep &step = steps[i];
        keys.push_back(step.sym != Key::Sym::Other ? Key::special(step.sym)
                                                   : Key::character(step.ch, isCapital(step.ch)));
        keys.back().kana = step.kana;
    }
    return keys;
}

bool Session::wantsRelease(const Key &key) const {
    if (fill_ && fill_->wantsRelease(key)) {
        return true;
    }
    if (config_.kanaLayout &&
        std::any_of(layoutDown_.begin(), layoutDown_.end(), [&](const auto &down) {
            return key.code != 0 ? down.first.code == key.code : down.first.sym == key.sym;
        })) {
        return true;
    }
    if (config_.thumbShift && (isHeldThumb(key) || thumbs_.holdsKey(key.code))) {
        return true;
    }
    const char letter = releasedLetter(key);
    return letter != 0 && chord_.holds(letter);
}

bool Session::releaseKey(const Key &key) {
    if (!wantsRelease(key)) {
        return false;
    }
    if (fill_ && fill_->wantsRelease(key)) {
        endFill(static_cast<int>(fill_->releaseKey(key)));
        return true;
    }
    waitForKey();
    if (config_.kanaLayout) {
        const auto down = std::find_if(layoutDown_.begin(), layoutDown_.end(), [&](const auto &one) {
            return key.code != 0 ? one.first.code == key.code : one.first.sym == key.sym;
        });
        if (down != layoutDown_.end()) {
            typeLayout(layoutKeys_.release(*config_.kanaLayout, down->second, key.time));
            std::erase_if(layoutDown_, [&](const auto &one) {
                return key.code != 0 ? one.first.code == key.code : one.first.sym == key.sym;
            });
            return true;
        }
    }
    if (config_.thumbShift) {
        thumbs_.releaseKey(key.code);
        if (thumbTyped_.code == key.code) {
            commitTypedByThumb();
        }
        if (isHeldThumb(key) && thumbs_.releaseThumb(thumbs_.held())) {
            pressedAlone(thumbKey_);
        }
        return true;
    }
    typeChords(chord_.release(releasedLetter(key), key.time, config_.chordTable.get()));
    return true;
}

void Session::typeChords(const std::vector<ChordKeys> &chords) {
    for (const auto &chord : chords) {
        if (chord.key) {
            pressInstead(*chord.key);
            continue;
        }
        Key key = Key::character(chord.romaji.front());
        key.pressed = chord.pressed;
        key.romaji = chord.romaji;
        key.gap = chord.gap;
        if (!feedKey(key)) {
            giveBack(key); // (of a command, which began while they were down)
        }
    }
}

// A chord that stands for another key (fj: Space) does what that one does, also in the
// application. One with a modifier key does so only here: on Wayland the application would
// get it without that.
void Session::pressInstead(const KeyBinding &binding) {
    Key key = binding.sym == Key::Sym::Char ? Key::character(binding.ch) : Key::special(binding.sym);
    key.shift = binding.shift;
    key.ctrl = binding.ctrl;
    key.alt = binding.alt;
    key.super = binding.super;
    if (!feedKey(key) && !hasModifier(key) && !key.shift) {
        giveBack(key);
    }
}

bool Session::processKey(const Key &key) {
    if (fill_) {
        fillKey(key);
        return true;
    }
    const bool nothing = idle();
    const Pace before = pace_;
    notePressed(key);
    const bool taken = !goesDirect(key) && takeKey(key);
    if (!taken) {
        if (pace_.keys > 0) { // (else a commit has told it already)
            pace_ = before;
        }
        notePassed(key);
    }
    if (!taken && nothing && key.sym == Key::Sym::Return) {
        endSentence(); // (it went to the application)
    }
    if (!taken && !key.modifier) {
        forgetRow();
    }
    return taken;
}

// Counts the key, and the time since the last one if there was no pause.
void Session::notePressed(const Key &key) {
    if (key.modifier || host_.sensitive()) {
        return;
    }
    constexpr int64_t kPause = 3000; // milliseconds: from there on something is read or thought of
    const auto now = std::chrono::steady_clock::now();
    if (pressedLast_) {
        // (By the times of the keys, whatever else the application had to do.)
        const int64_t passed =
            key.time != 0 && pressedAt_ != 0 && key.time >= pressedAt_
                ? static_cast<int64_t>(key.time - pressedAt_)
                : std::chrono::duration_cast<std::chrono::milliseconds>(now - *pressedLast_).count();
        pace_.milliseconds += static_cast<uint64_t>(passed <= kPause ? passed : 0);
    }
    pressedLast_ = now;
    pressedAt_ = key.time;
    ++pace_.keys;
    pace_.erased += key.sym == Key::Sym::BackSpace && !hasModifier(key) && !idle();
}

bool Session::takeKey(const Key &key) {
    chord_.timing = layoutKeys_.timing = config_.chordTiming;
    if ((proof_ || menu_ || assist_) && pendingId_ == 0 && !key.modifier) {
        // (What was pressed before such a list came goes first, and may end it.)
        typeChords(chord_.take(config_.chordTable.get()));
        if (config_.kanaLayout) {
            typeLayout(layoutKeys_.take(*config_.kanaLayout));
        }
    }
    if ((proof_ || menu_ || assist_) && pendingId_ == 0) {
        // (Nothing is typed then: no chords, no thumb keys.)
        thumbs_.forgetKey();
        return dispatchKey(key);
    }
    waitForKey();
    if (pendingId_ == 0) { // (nothing is typed ahead)
        closing_.clear();
    }
    if (config_.kanaLayout) {
        unsigned code = layoutKeyOf(key);
        if (!key.modifier && layoutKeys_.pending() && (code == 0 || key.shift)) {
            typeLayout(layoutKeys_.take(*config_.kanaLayout)); // (what is pressed is all there will be)
            code = layoutKeyOf(key);
        }
        if (code != 0) {
            layoutLetters_[code] = key.sym == Key::Sym::Space ? ' ' : key.ch;
            if (key.sym != Key::Sym::Space && key.sym != Key::Sym::Char) {
                layoutLetters_.erase(code);
            }
        }
        if (code == 0 || key.shift) {
            if (code != 0) {
                typeLayout({{config_.kanaLayout->shifted(code), 0, {code}}});
                return true;
            }
            if (!key.modifier && isEscape(key) && layoutKeys_.leavePlane()) {
                return true;
            }
            return feedKey(key);
        }
        if (std::none_of(layoutDown_.begin(), layoutDown_.end(),
                         [code](const auto &down) { return down.second == code; })) {
            layoutDown_.emplace_back(key, code);
        }
        typeLayout(layoutKeys_.press(*config_.kanaLayout, code, key.time));
        return true;
    }
    if (isChordKey(key)) {
        chord_.press(key.ch, key.time);
        return true;
    }
    // Another key ends the chord being pressed: the chord goes first.
    typeChords(chord_.take(config_.chordTable.get()));
    if (config_.thumbShift) {
        return processThumbShift(key);
    }
    return feedKey(key);
}

bool Session::feedKey(const Key &key) {
    if (fill_) { // (typed ahead)
        fillMade(key);
        return true;
    }
    if (pendingId_ != 0) {
        // A conversion is running in the background.
        const bool atOnce = pendingId_ == wordsId_ &&
                            std::none_of(queuedKeys_.begin(), queuedKeys_.end(), isEscape);
        // (What is made of the candidate that is shown, which stays there without it.)
        const bool made = pendingId_ == rewriteId_ || pendingId_ == honorificId_ || pendingId_ == assistId_;
        if (pendingId_ == arrivingId_ || atOnce ||
            (isEscape(key) && host_.escapeTurnsOff() && commitQueued())) {
            // (Nothing to cancel, or nothing that takes any time; or it leaves, once that is
            // committed.)
            queuedKeys_.push_back(key);
        } else if (key.sym == Key::Sym::Escape && !made && (segmentsId_ != 0 || !segments_.empty())) {
            // Back to the conversion of the whole.
            backend_.cancel();
            pendingId_ = segmentsId_ = freshId_ = newWordId_ = 0;
            newWord_ = {};
            queuedKeys_.clear();
            if (!segments_.empty()) {
                leaveSegments();
            } else {
                updateUI();
            }
        } else if (key.sym == Key::Sym::Escape && joined_ && (formerId_ != 0 || settlingId_ != 0)) {
            // (What was taken back so far goes on being composed.)
            backend_.cancel();
            pendingId_ = formerId_ = settlingId_ = 0;
            queuedKeys_.clear();
            updateUI();
        } else if (key.sym == Key::Sym::Escape &&
                   ((rewriteId_ != 0 && from_ == From::Candidate) || honorificId_ != 0)) {
            backend_.cancel(); // (it stays as it is)
            pendingId_ = rewriteId_ = honorificId_ = 0;
            if (!menu_) {
                from_ = From::Selection;
            }
            queuedKeys_.clear();
            updateUI();
        } else if (key.sym == Key::Sym::Escape && pendingId_ == assistId_) {
            stopAssistant(); // (the same)
            queuedKeys_.clear();
            updateUI();
        } else if (key.sym == Key::Sym::Escape && furiganaId_ != 0) {
            backend_.cancel();
            pendingId_ = 0;
            clearFurigana();
            queuedKeys_.clear();
            updateUI();
        } else if (key.sym == Key::Sym::Escape) {
            cancelPending();
            host_.unsettle();
            queuedKeys_.clear();
            if (!edited_) {
                restoreReconverted();
            }
            updateUI();
        } else if (passesSegment(key)) {
            // The segment is converted already: only its other candidates are
            // missing, and not needed any more.
            backend_.cancel();
            pendingId_ = 0;
            candidates_.clear();
            return dispatchKey(key);
        } else {
            // Replay the key once the result arrives, so typing ahead behaves
            // exactly as if the conversion had been instantaneous.
            queuedKeys_.push_back(key);
        }
        return true;
    }
    // (What was committed may have yet to get into the text that the key looks at.)
    return (!host_.pressing() && waits(key)) || dispatchKey(key);
}

// Whether what is composed is committed as soon as it is converted.
bool Session::commitQueued() const {
    return std::any_of(queuedKeys_.begin(), queuedKeys_.end(), [this](const Key &key) {
        return key.sym == Key::Sym::Sentence ||
               config_.keymap.lookup(key, KeyState::Conversion) == KeyAction::Commit;
    });
}

bool Session::passesSegment(const Key &key) const {
    if (segments_.empty() || segments_[active_].fresh || pendingId_ != activeId_ || !queuedKeys_.empty()) {
        return false;
    }
    const auto action = config_.keymap.lookup(key, KeyState::Conversion);
    return action == KeyAction::Commit || action == KeyAction::Backspace ||
           (segments_.size() > 1 &&
            (action == KeyAction::PrevSegment || action == KeyAction::NextSegment));
}

bool Session::dispatchKey(const Key &key) {
    if (fill_) { // (typed ahead)
        fillMade(key);
        return true;
    }
    if (key.sym == Key::Sym::Sentence) {
        commitSentence(key);
        return true;
    }
    const KeyState state = mode_ == Mode::Conversion ? KeyState::Conversion
                           : isEmpty()               ? KeyState::Idle
                                                     : KeyState::Input;
    if (state == KeyState::Idle && goesDirect(key, true)) {
        dismissAfterCommit();
        return false;
    }
    const auto action =
        state == KeyState::Idle ? idleAction(key) : config_.keymap.lookup(key, state);
    // (Shift going down, say. A key without a character may type a kana: を.)
    const bool silent = key.sym == Key::Sym::Other && kanaOf(key) == 0;
    if (state != KeyState::Idle && joined_ &&
        config_.keymap.lookup(key, KeyState::Idle) == KeyAction::UndoCommit) {
        undoFormer(); // (again, right after the last commit was taken back)
        return true;
    }
    if (!silent) {
        joined_.reset();
        afterChord_ = afterChord_ && !key.pressed.empty();
    }
    if (state == KeyState::Idle && !menu_ && !proof_ && !assist_ && stopsSending(key)) {
        dismissAfterCommit();
        tellBeforeSending();
        return true;
    }
    if (nextSelected_ < 0 && !silent) {
        if (const auto doing = menuKey(key); doing && state != KeyState::Input) {
            handleMenuKey(doing->first, doing->second);
            return true;
        }
        if (const auto doing = proofKey(key); doing && state == KeyState::Idle) {
            handleProofKey(*doing);
            return true;
        }
        if (const auto doing = assistKey(key); doing && state != KeyState::Input) {
            handleAssistKey(*doing);
            return true;
        }
        if (state == KeyState::Idle && wantsAfterCommit(key)) {
            if (action == KeyAction::AddWord && suggested_) {
                const Learned word = std::move(*suggested_);
                dismissAfterCommit();
                updateUI(); // (before the notice, which it would take away)
                newWord_ = {word.text, word.text, word.reading};
                saveWord(word.reading);
                return true;
            }
            if (action != KeyAction::FixCommit) {
                keepFormer();
                added_.reset();
                selectNext(0);
                return true;
            }
            if (fixCommit()) {
                return true;
            }
        }
        if (dismissAfterCommit() && state != KeyState::Input) {
            updateUI();
        }
    }
    if (action == KeyAction::ToggleLive || action == KeyAction::TogglePunctuation) {
        toggle(*action);
        return true;
    }
    if (action == KeyAction::HiraganaMode || action == KeyAction::KatakanaMode || action == KeyAction::HalfKatakanaMode) {
        switchKana(modeOf(*action));
        return true;
    }
    if (action == KeyAction::PauseLearning) {
        pauseLearning();
        return true;
    }
    if (action == KeyAction::Handwriting) {
        openHandwriting();
        return true;
    }
    if (action == KeyAction::OpenSettings) {
        openSettings();
        return true;
    }
    const bool left = state == KeyState::Idle && reconvertsLeft(key, action);
    if ((action == KeyAction::UndoCommit && undoCommit()) || (left && reconvertCommit())) {
        added_.reset();
        return true;
    }
    if (action == KeyAction::UndoCommit && toldOfCommit() == Told::End) {
        // (The application would delete the last word of it.)
        host_.notify("ここでは戻せません。アプリの「元に戻す」（Ctrl+Z など）を使ってください");
        undo_.reset();
        added_.reset();
        return true;
    }
    const std::string chosen = action == KeyAction::AddWord ? unstyled(selectedWord()) : "";
    if (action == KeyAction::AddWord && added_ && (chosen.empty() || chosen == added_->text)) {
        // Asked again: to change it.
        const Learned word = std::move(*added_);
        added_.reset();
        if (!host_.editWord(word.reading, word.text)) {
            tellAddWord("登録した語を直す画面を開けません（登録は済んでいます）");
        }
        return true;
    }
    if (action == KeyAction::AddWord && (addSelected(chosen) || addWord())) {
        return true;
    }
    const std::string written = action == KeyAction::FixCommit && state == KeyState::Idle
                                    ? leftToProofread(true)
                                    : std::string();
    auto after = undo_ ? TypedAfter::Commit : TypedAfter::Nothing;
    if (!silent) {
        keepFormer(); // (Control going down is not yet another key)
        added_.reset();
    }
    if ((action == KeyAction::Reconvert && reconvertSelected()) ||
        (action == KeyAction::FixCommit && startProofreading(written)) ||
        (action == KeyAction::Restyle && restyleSelection()) ||
        (action == KeyAction::Respell && respellSelection()) ||
        (action == KeyAction::Rephrase && openRephrasings()) ||
        (action == KeyAction::Rewrite && openRewritings()) ||
        (action == KeyAction::LookUp && openLookUp()) ||
        (action == KeyAction::Honorific && askHonorifics()) ||
        (action == KeyAction::Assist && openAssistant()) ||
        (action == KeyAction::TranslateTo && state == KeyState::Idle && openLanguages()) ||
        (action == KeyAction::Translate && state == KeyState::Idle &&
         (translate() || translateLeft())) ||
        (action == KeyAction::EditSelection && state == KeyState::Idle && openSelectionMenu()) ||
        (action == KeyAction::RecentCommits && openRecentCommits()) || (left && reconvertLeft()) ||
        (left && action == KeyAction::EditSelection && offersOperations() && openOperations()) ||
        (action == KeyAction::Operations && openOperations()) ||
        (action == KeyAction::Phrases && openPhrases()) ||
        (action == KeyAction::GoOn && askToGoOn()) || (action == KeyAction::Reply && askToReply()) ||
        (action == KeyAction::PasteAs && openPaste())) {
        return true;
    }
    // (『 is typed z[: there may be a letter already. A bracket that comes back
    // from being converted was not typed.)
    const bool types = printableAscii(key) != 0 || kanaOf(key) != 0;
    const bool first = types && (mode_ == Mode::Conversion || composer_.fixedKana().empty());
    after = mode_ == Mode::Conversion ? TypedAfter::Candidate : after;
    const bool handled =
        mode_ == Mode::Conversion ? handleConversionKey(key) : handleInputKey(key);
    if (config_.autoCloseBrackets && first) {
        closeBracket();
    }
    if (types && thumbs_.mayChange(key.code)) {
        typedAfter_ = after;
    } else if (types) {
        commitTyped(after);
    }
    return handled;
}

namespace {

constexpr std::pair<char32_t, char32_t> kPairs[] = {
    {U'「', U'」'}, {U'『', U'』'}, {U'（', U'）'}, {U'【', U'】'}, {U'［', U'］'}, {U'｛', U'｝'},
    {U'(', U')'}, {U'[', U']'}}; // (as romaji input types them)

// The brackets of a text whose other half is not in it.
struct Unpaired {
    std::vector<size_t> closing; // where those are that close one left of the text
    size_t atEnd = 0;            // how many of them nothing follows
    std::u32string open;         // what would close the ones left open, the last one first
};

Unpaired unpairedIn(std::u32string_view text) {
    Unpaired out;
    for (size_t i = 0; i < text.size(); ++i) {
        const char32_t c = text[i];
        bool closes = false;
        for (const auto &[left, right] : kPairs) {
            if (c == left) {
                out.open.insert(0, 1, right);
            } else if (c == right) {
                closes = out.open.empty() || out.open.front() != c;
                if (!closes) {
                    out.open.erase(0, 1);
                }
            }
        }
        out.atEnd = closes ? out.atEnd + 1 : 0;
        if (closes) {
            out.closing.push_back(i);
        }
    }
    return out;
}

// Those of `closing` that do not close any of `open` (what would close the brackets that are
// open), one after the other.
std::u32string notClosing(std::u32string closing, const std::u32string &open) {
    for (const char32_t c : open) {
        if (closing.starts_with(c)) {
            closing.erase(0, 1);
        }
    }
    return closing;
}

} // namespace

bool isBracket(const std::string &text) {
    const std::u32string chars = toU32(text);
    return chars.size() == 1 &&
           std::any_of(std::begin(kPairs), std::end(kPairs), [&chars](const auto &pair) {
               return chars[0] == pair.first || chars[0] == pair.second;
           });
}

// How many closing brackets at the end of a text to be committed are there
// already, right of the caret (「 went first, then きょう」 was typed).
size_t Session::closedBrackets(const std::string &text) {
    if (!config_.autoCloseBrackets || text.empty() || host_.sensitive() || !host_.movesCaret()) {
        return 0;
    }
    const std::u32string chars = toU32(text);
    size_t closing = unpairedIn(chars).atEnd;
    if (closing == 0) {
        return 0;
    }
    const std::u32string after = rightOfCaret();
    while (closing > 0 && after.substr(0, closing) != chars.substr(chars.size() - closing)) {
        --closing;
    }
    return closing;
}

// How many of those that were put right of the caret (closers_) have to go because the text
// closes itself what they are for and goes on (きょう」は was typed): the caret cannot go over
// them.
size_t Session::closedWithin(const std::string &text) {
    if (closers_.empty() || !config_.autoCloseBrackets || host_.sensitive()) {
        return 0;
    }
    rightOfCaret(); // (those that were left out are none)
    const std::u32string chars = toU32(text);
    const Unpaired unpaired = unpairedIn(chars);
    // What is open then, the last one first. Some were committed with other text (東京「の) and
    // were not completed; some are too far away to be told of.
    std::u32string open = unpairedIn(toU32(host_.surroundingText().value_or(std::string()))).open;
    open += notClosing(closers_, open);
    for (const size_t at : unpaired.closing) {
        if (const size_t closed = open.find(chars[at]); closed != std::u32string::npos) {
            open.erase(closed, 1);
        }
    }
    open.insert(0, unpaired.open);
    size_t count = 0;
    while (!notClosing(closers_.substr(count), open).empty()) {
        ++count;
    }
    const std::u32string gone = closers_.substr(0, count);
    const bool over = count <= unpaired.atEnd && chars.ends_with(gone);
    return over || !toU32(host_.textAfterCaret()).starts_with(gone) ? 0 : count;
}

std::u32string Session::rightOfCaret() {
    const size_t leftOut = host_.leftOut();
    closing_.erase(0, leftOut);
    closers_.erase(0, leftOut);
    return closing_.empty() ? toU32(host_.textAfterCaret()) : closing_;
}

// The caret is right of these now, or they are gone.
void Session::passBrackets(const std::u32string &passed) {
    closing_.erase(0, passed.size());
    closers_ = closers_.starts_with(passed) ? closers_.substr(passed.size()) : std::u32string();
}

// A bracket typed with nothing before it goes into the application at once:
// an opening one with its other half, and the latter over the one that is
// there already.
void Session::closeBracket() {
    const std::string text = styled(toU8(composer_.kana()));
    const std::u32string typed = toU32(text);
    // (It is not in the composition any more, to be typed again.)
    auto leave = [this] {
        thumbs_.forgetKey();
        clear();
        updateUI();
    };
    if (mode_ != Mode::Input || pendingId_ != 0 || edited_ || !isBracket(text)) {
        return;
    }
    const std::u32string after = rightOfCaret();
    if (host_.sensitive() || !host_.movesCaret()) { // (known once the application was read)
        return;
    }
    for (const auto &[open, close] : kPairs) {
        if (typed[0] == open) {
            leave();
            const std::string left = toU8(typed);
            host_.commitAround(left, toU8(std::u32string(1, close)));
            closing_.insert(0, 1, close);
            closers_.insert(0, 1, close);
            noteAdded(typed);
            return;
        }
        if (typed[0] == close) {
            // (It takes the place of what is selected.)
            if (after.substr(0, 1) == typed && host_.selectedText().empty()) {
                leave();
                host_.moveRight();
                passBrackets(typed);
                noteAdded(typed);
            }
            return;
        }
    }
}

// A formula that starts with a bracket ((1+2)/4=): its "(" went into the
// application with a ")", and is needed once "=" is typed.
void Session::takeBackBrackets() {
    const size_t missing =
        config_.autoCloseBrackets && mode_ == Mode::Input && pendingId_ == 0 && !edited_ &&
                !host_.sensitive()
            ? missingBrackets(composer_.kana())
            : 0;
    if (missing == 0) {
        return;
    }
    // (The application may not tell, or have other text there.)
    const std::u32string before = toU32(host_.surroundingText().value_or(std::string()));
    const std::u32string after = toU32(host_.textAfterCaret());
    if (before.size() < missing || after.size() < missing) {
        return;
    }
    const std::u32string left = before.substr(before.size() - missing);
    const std::u32string right = after.substr(0, missing);
    std::u32string typed = left; // as it was before it was committed
    for (size_t i = 0; i < missing; ++i) {
        const char32_t open = left[missing - 1 - i];
        if (!(open == U'(' && right[i] == U')') && !(open == U'（' && right[i] == U'）')) {
            return;
        }
        if (config_.symbols.of('(') == open) {
            typed[missing - 1 - i] = U'(';
        }
    }
    host_.update(SessionView()); // nothing is composed while the text around it changes
    host_.deleteAround(toU8(left), toU8(right));
    passBrackets(right);
    closing_.clear();
    noteDeleted(left);
    composer_.insertFront(typed);
    typed_.insert(0, missing, '(');
    for (auto &chord : chords_) {
        chord.begin += missing;
    }
}

void Session::replayQueuedKeys() {
    while (!queuedKeys_.empty()) {
        waitForKey();
        if (pendingId_ != 0) {
            return;
        }
        host_.flush(); // (the key may ask for the text around the caret)
        if (queuedKeys_.empty()) {
            return; // (the application ended the composition)
        }
        const Key key = queuedKeys_.front();
        queuedKeys_.pop_front();
        if (fill_) {
            fillMade(key);
            continue;
        }
        const bool chosen = proof_ || menu_ || assist_; // (a chord is its letters there)
        if (key.output || (!key.pressed.empty() && (key.sym == Key::Sym::Other || chosen))) {
            const std::vector<Key> made = keysOf(key);
            queuedKeys_.insert(queuedKeys_.begin(), made.begin(), made.end());
            continue;
        }
        if (!dispatchKey(key)) {
            // Not for us (e.g. Return after everything was committed).
            giveBack(key);
        }
    }
}

// Gives a key that was taken to the application after all.
void Session::giveBack(const Key &key) {
    if (key.sym == Key::Sym::Sentence) {
        return;
    }
    closing_.clear();
    forgetRow();
    if (key.pressed.empty()) {
        host_.forwardKey(key);
    }
    for (const char letter : key.pressed) {
        host_.forwardKey(Key::character(letter));
    }
}

void Session::giveBackQueued() {
    for (const Key &key : std::exchange(queuedKeys_, {})) {
        giveBack(key);
    }
    for (const char letter : chord_.takeKeys()) {
        host_.forwardKey(Key::character(letter));
    }
}

// The keys after one that the host pressed wait until that got to the
// application: what they type could be there first, and a Return commit that.
void Session::waitForKey() {
    if (pendingId_ == 0 &&
        (queuedKeys_.empty() ? host_.pressing() : mustWait(queuedKeys_.front()))) {
        arrivingId_ = pendingId_ = newRequestId();
    }
}

// Whether the next key does. One that looks at the text of the application (nothing is
// composed) waits for what was committed as well.
bool Session::mustWait(const Key &key) const {
    return host_.pressing() || (mode_ == Mode::Input && isEmpty() && idleAction(key) &&
                                host_.arriving());
}

// The same for a key that committed something and goes on from there: whether the
// caret has yet to get over a bracket, say. It is done once it did.
bool Session::waits(const Key &key) {
    if (!mustWait(key)) {
        return false;
    }
    queuedKeys_.push_front(key);
    waitForKey();
    return true;
}

bool Session::keyArrived() {
    const uint64_t id = std::exchange(arrivingId_, 0);
    if (id == 0 || id != pendingId_) {
        return false;
    }
    pendingId_ = 0;
    if (const auto then = std::exchange(afterKeys_, nullptr)) {
        then();
    }
    replayQueuedKeys();
    return true;
}

void Session::reset() {
    forgetKeysDown();
    closing_.clear();
    if (const auto then = std::exchange(afterKeys_, nullptr)) { // (the text is gone already)
        arrivingId_ = pendingId_ = 0;
        then();
    }
    dismissOffer();
    if (fill_) {
        fill_->takeKeysLeft(); // (as those that wait here)
        endFill(1);
    } else {
        commitAll();
        if (fill_) { // (nobody is there to fill it in)
            endFill(1);
        }
    }
    forgetKeysDown(); // (those of a blank)
    queuedKeys_.clear();
    closers_.clear();
    row_.clear(); // (an application that tells no text may have moved the caret)
}

void Session::abandon() {
    forgetKeysDown();
    kanaMode_ = kanaMode();
    fill_.reset();
    filled_.reset();
    clear();
    queuedKeys_.clear();
    forgetRow();
    updateUI();
}

void Session::cancelPending() {
    if (pendingId_ == 0) {
        return;
    }
    backend_.cancel();
    if (pendingId_ == predictionId_) {
        predictionId_ = 0;
        requestedKana_.clear();
    }
    if (pendingId_ == liveId_) {
        liveId_ = 0;
        liveNext_ = {};
    }
    readingId_ = 0;
    reread_ = {};
    englishId_ = 0;
    wordId_ = 0;
    wordsId_ = 0;
    selectionId_ = 0;
    selectionChange_.reset();
    rewriteId_ = 0;
    rewriting_ = {};
    honorificId_ = 0;
    phrasesId_ = 0;
    settlingId_ = 0;
    arrivingId_ = 0;
    afterKeys_ = nullptr;
    sentenceId_ = 0;
    formerId_ = 0;
    newWordId_ = 0;
    newWord_ = {};
    clearFurigana();
    pendingId_ = 0;
    mode_ = Mode::Input;
    candidates_.clear();
    clearSegments();
}

namespace {

// The learned texts of a conversion that do not come first (listed twice, see
// ConversionResult); leaves each in the list once.
std::unordered_set<std::string> learnedElsewhere(ConversionResult &result) {
    std::unordered_set<std::string> seen, twice;
    std::vector<std::string> once;
    for (auto &text : result.candidates) {
        if (seen.insert(text).second) {
            once.push_back(std::move(text));
        } else if (std::find(result.learned.begin(), result.learned.end(), text) !=
                   result.learned.end()) {
            twice.insert(std::move(text));
        }
    }
    result.candidates = std::move(once);
    return twice;
}

} // namespace

bool Session::onResult(ConversionResult &result) {
    if (fill_) {
        bool taken = false;
        const auto done = fill_->onResult(result, taken);
        endFill(static_cast<int>(done));
        if (taken) {
            return true;
        }
    }
    if (config_.romajiTable && result.kind == RequestKind::English &&
        std::any_of(result.kana.begin(), result.kana.end(),
                    [](char32_t c) { return c >= 0x80 && c < 0x100; })) {
        // A server before 0.31 reads the keys by the standard table (and the mark for another one
        // as letters): there are no words that it could tell of.
        result.candidates.clear();
        result.learned.clear();
    }
    if (readingId_ != 0 && result.id == readingId_) {
        onReading(result);
        return true;
    }
    if (englishId_ != 0 && result.id == englishId_) {
        onEnglish(result);
        return true;
    }
    if (wordId_ != 0 && result.id == wordId_) {
        onWord(result);
        return true;
    }
    if (wordsId_ != 0 && result.id == wordsId_) {
        onWords(result);
        return true;
    }
    if (lookUpId_ != 0 && result.id == lookUpId_) {
        onLookedUp(result);
        return true;
    }
    if (selectionId_ != 0 && result.id == selectionId_) {
        onSelectionChange(result);
        return true;
    }
    if (rewriteId_ != 0 && result.id == rewriteId_) {
        onRewritten(result);
        return true;
    }
    if (phrasesId_ != 0 && result.id == phrasesId_) {
        onPhrases(result);
        return true;
    }
    if (honorificId_ != 0 && result.id == honorificId_) {
        onHonorifics(result);
        return true;
    }
    if (newWordId_ != 0 && result.id == newWordId_) {
        onWordReading(result);
        return true;
    }
    if (formerId_ != 0 && result.id == formerId_) {
        onFormerReading(result);
        return true;
    }
    if (sentenceId_ != 0 && result.id == sentenceId_) {
        onPeriod(result);
        return true;
    }
    if (correctionId_ != 0 && result.id == correctionId_) {
        onCorrection(result);
        return true;
    }
    if (nextId_ != 0 && result.id == nextId_) {
        expandTemplates(result); // (of the phrases that were chosen there before)
        onNext(result);
        requestSendCheck();
        return true;
    }
    if (rivalId_ != 0 && result.id == rivalId_) {
        onRival(result);
        return true;
    }
    if (meantId_ != 0 && result.id == meantId_) {
        onMeant(result);
        return true;
    }
    if (reviewId_ != 0 && result.id == reviewId_) {
        onReview(result);
        requestSendCheck();
        return true;
    }
    if (sendId_ != 0 && result.id == sendId_) {
        onSendCheck(result);
        return true;
    }
    if (proofId_ != 0 && result.id == proofId_) {
        onProofread(result);
        return true;
    }
    if (assistId_ != 0 && result.id == assistId_) {
        onAssisted(result);
        return true;
    }
    if (suggestId_ != 0 && result.id == suggestId_) {
        onSuggestion(result);
        return true;
    }
    if (furiganaId_ != 0 && result.id == furiganaId_) {
        onFurigana(result);
        return true;
    }
    if (segmentsId_ != 0 && result.id == segmentsId_) {
        onSegments(result);
        return true;
    }
    if ((liveId_ != 0 && result.id == liveId_) ||
        (predictionId_ != 0 && result.id == predictionId_) ||
        (pendingId_ != 0 && result.id == pendingId_)) {
        expandTemplates(result);
    }
    if (freshId_ != 0 && result.id == freshId_) {
        onFresh(result);
        return true;
    }
    if (liveId_ != 0 && result.id == liveId_) {
        onLive(result);
        return true;
    }
    if (result.kind == RequestKind::Prediction) {
        if (predictionId_ != result.id) {
            return false;
        }
        predictionId_ = 0;
        removeBlocked(result.candidates, toU8(result.kana), true);
        removeBlocked(result.learned, toU8(result.kana), true);
        // Texts learned for readings starting with this one come first.
        std::vector<std::string> suggestions, looks; // (as they are shown)
        suggestionsLearned_ = result.learned;
        suggestionsUnlearned_ = result.candidates;
        const size_t limit = static_cast<size_t>(std::max(config_.numPredictions, 0));
        for (auto *list : {&result.learned, &result.candidates}) {
            for (auto &cand : *list) {
                if (suggestions.size() == limit) {
                    break;
                }
                std::string look = shown(cand);
                if (std::find(looks.begin(), looks.end(), look) == looks.end()) {
                    suggestions.push_back(std::move(cand));
                    looks.push_back(std::move(look));
                }
            }
        }
        suggestions_ = std::move(suggestions);
        suggestionKana_ = std::move(result.kana);
        if (pendingId_ == result.id) {
            // Tab was pressed before the predictions arrived.
            pendingId_ = 0;
            if (suggestions_.empty()) {
                convertTyped(); // (as it does where there are none)
            } else {
                selectSuggestions();
            }
            replayQueuedKeys();
        } else {
            updateUI();
        }
        return true;
    }
    if (pendingId_ != result.id) {
        return false;
    }
    pendingId_ = 0;
    // Model candidates first (a correction of a misread reading after the
    // first), then emoji, symbols and emoticons, the kana variants already
    // listed, the old form of the first candidate, and single kanji.
    elsewhere_ = learnedElsewhere(result);
    std::vector<std::string> merged = std::move(result.candidates);
    if (std::string shown = std::exchange(liveBeforeConversion_, {});
        !shown.empty() && result.id == liveBeforeId_ && !merged.empty()) {
        std::erase(merged, shown);
        merged.insert(merged.begin(), std::move(shown)); // what was seen comes first
    }
    auto listed = [&merged](const std::string &text) {
        return std::find(merged.begin(), merged.end(), text) != merged.end();
    };
    auto add = [&](std::string text, const std::string &comment, bool meaning) {
        if (text.empty() || listed(text)) {
            return;
        }
        if (!comment.empty()) {
            candidateComments_[text] = comment;
        }
        if (!meaning) {
            noMeaning_.insert(text);
            verbatim_.insert(text); // (emoji, symbols and emoticons)
        }
        merged.push_back(std::move(text));
    };
    const std::vector<Extra> extras = host_.lookupExtras(toU8(result.kana.substr(0, result.length)));
    size_t at = std::min<size_t>(1, merged.size());
    for (const auto &extra : extras) {
        if (extra.kind == Extra::Kind::Correction) {
            candidateComments_[extra.text] = "もしかして: " + extra.comment;
            if (!listed(extra.text)) {
                merged.insert(merged.begin() + static_cast<std::ptrdiff_t>(at++), extra.text);
            }
        }
    }
    for (const auto &text : merged) {
        if (templates_.count(text)) {
            candidateComments_[text] = "定型文";
            noMeaning_.insert(text);
        }
    }
    if (const std::string word = std::exchange(englishToo_, {});
        !word.empty() && result.length == result.kana.size() && englishTyped_.empty() && !listed(word)) {
        // What makes kana as well (rain, らいん): after the likeliest of these. Where they are rather
        // a word of Japanese (kai, かい), which may be one of many, after all of them.
        const std::u32string first = merged.empty() ? std::u32string() : toU32(merged.front());
        const bool foreign = std::all_of(first.begin(), first.end(), [](char32_t c) {
            return (c >= U'ァ' && c <= U'ヺ') || c == U'ー';
        });
        merged.insert(foreign ? merged.begin() + static_cast<std::ptrdiff_t>(std::min<size_t>(3, merged.size()))
                              : merged.end(), word);
        candidateComments_[word] = "英単語";
        verbatim_.insert(word);
    }
    insertComputed(merged, result.kana.substr(0, result.length),
                   result.length == result.kana.size());
    if (config_.enablePostalCode && result.length == result.kana.size()) {
        insertPostalCodes(merged, result.kana);
    }
    if (config_.enableEmoji) {
        // Those of the reading (Mozc's), then what the platform finds for the
        // candidates (Fcitx5's, by CLDR keywords such as 猫).
        constexpr size_t kMaxEmoji = 40; // (はーと: 39)
        const size_t before = merged.size();
        for (const auto &extra : extras) {
            if (extra.kind == Extra::Kind::Emoji && merged.size() - before < kMaxEmoji) {
                add(extra.text, kEmoji, false);
            }
        }
        std::vector<std::string> keys(merged.begin(), merged.begin() + static_cast<std::ptrdiff_t>(before));
        keys.insert(keys.end(), candidates_.begin(), candidates_.end());
        for (auto &emoji : host_.lookupEmoji(keys)) {
            if (merged.size() - before >= kMaxEmoji) {
                break;
            }
            add(std::move(emoji), kEmoji, false);
        }
    }
    if (config_.enableSymbols) {
        constexpr int kMaxEach = 16;
        int symbols = 0, emoticons = 0;
        for (const auto &extra : extras) {
            if ((extra.kind == Extra::Kind::Symbol && symbols++ < kMaxEach) ||
                (extra.kind == Extra::Kind::Emoticon && emoticons++ < kMaxEach)) {
                add(extra.text, extra.comment, false);
            }
        }
    }
    for (auto &variant : candidates_) {
        add(std::move(variant), "", true);
    }
    if (config_.keepTyped && !merged.empty() && !computed_.count(merged[0])) {
        add(withKanaMarks(merged[0]), "", true); // 3・11, after 3/11
    }
    if (config_.enableTranslations && result.length == result.kana.size() && segments_.empty() &&
        !merged.empty() && !templates_.count(merged[0]) && !computed_.count(merged[0])) {
        for (auto &english : translationsOf(merged[0], toU8(result.kana))) {
            verbatim_.insert(english); // (also when it was learned)
            add(std::move(english), "英訳", true);
        }
    }
    if (config_.enableRomaji && result.length == result.kana.size() && segments_.empty() &&
        result.kana.size() >= 2 && result.kana.size() <= kMaxRomaji) {
        for (auto &text : hepburn(result.kana)) {
            if (!listed(text)) {
                computed_.insert(text);
                add(std::move(text), "ローマ字", false);
            }
        }
    }
    if (config_.enableSingleKanji) {
        // (Not of a phrase with today's date, which would be learned with it.)
        if (!merged.empty() && !templates_.count(merged[0]) && !computed_.count(merged[0])) {
            // 学校 → 學校
            std::string old;
            bool changed = false;
            for (const char32_t c : toU32(merged[0])) {
                std::string ch = toU8(std::u32string(1, c));
                for (const auto &extra : host_.lookupExtras(ch)) {
                    if (extra.kind == Extra::Kind::Variant && extra.comment == "旧字体") {
                        ch = extra.text;
                        changed = true;
                        break;
                    }
                }
                old += ch;
            }
            if (changed) {
                add(old, "旧字体", true);
            }
        }
        for (const auto &extra : extras) {
            if (extra.kind == Extra::Kind::Kanji) {
                add(extra.text, extra.comment, true);
            }
        }
    }
    std::string misspelled; // as these words should be
    for (const auto &[typed, written] : englishWords_) {
        if (isMisspelled(typed, written)) {
            misspelled += (misspelled.empty() ? "もしかして: " : ", ") + written;
        }
    }
    if (!englishWords_.empty() && !merged.empty()) { // GitHub, after github
        if (std::string written = withEnglishWritten(merged.front()); !listed(written)) {
            if (!misspelled.empty()) {
                candidateComments_[written] = misspelled;
            }
            merged.insert(merged.begin() + 1, std::move(written));
        }
    }
    learned_ = result.learned;
    unlearned_ = merged;
    candidates_ = learnedFirst();
    for (auto &cand : merged) {
        if (std::find(candidates_.begin(), candidates_.end(), cand) == candidates_.end()) {
            candidates_.push_back(std::move(cand));
        }
    }
    {
        const std::string reading = toU8(result.kana.substr(0, result.length));
        removeBlocked(candidates_, reading, false);
        removeBlocked(learned_, reading, false);
        removeBlocked(unlearned_, reading, false);
    }
    if (const auto english = std::find(candidates_.begin(), candidates_.end(), englishTyped_);
        !englishTyped_.empty() && english != candidates_.end()) {
        // The English word first, but after what the user chose before (java:
        // ジャヴァ), unless that was only the kana as they are.
        const std::string reading = toU8(result.kana.substr(0, result.length));
        const auto first = std::find_if(candidates_.begin(), english, [&](const std::string &text) {
            return text == reading || elsewhere_.count(text) ||
                   std::find(learned_.begin(), learned_.end(), text) == learned_.end();
        });
        const size_t at = static_cast<size_t>(first - candidates_.begin()) + 1;
        std::rotate(first, english, english + 1);
        if (std::string written = withEnglishWritten(englishTyped_);
            std::find(candidates_.begin(), candidates_.end(), written) == candidates_.end()) {
            verbatim_.insert(written);
            if (!misspelled.empty()) {
                candidateComments_[written] = misspelled;
            }
            candidates_.insert(candidates_.begin() + static_cast<std::ptrdiff_t>(at),
                               std::move(written));
        }
    }
    if (!segments_.empty() && !segments_[active_].fresh) {
        // What the segment was goes on being chosen.
        const std::string &text = segments_[active_].text;
        if (std::find(candidates_.begin(), candidates_.end(), text) == candidates_.end()) {
            candidates_.insert(candidates_.begin(), text);
            if (segments_[active_].computed) { // (something was made of a candidate)
                computed_.insert(text);
            }
            if (segments_[active_].symbol) {
                verbatim_.insert(text);
            }
        }
    }
    if (segments_.empty() && result.length == result.kana.size()) {
        offerCommitted();
    }
    distinguishCandidates();
    selected_ = 0;
    if (!segments_.empty()) {
        if (!segments_[active_].fresh) {
            selectAsShown(segments_[active_]);
        }
        segments_[active_].fresh = false;
        storeSegment();
        if (convertFresh()) {
            return true; // and the queued keys after that
        }
    }
    updateUI();
    replayQueuedKeys();
    requestCorrection();
    return true;
}

// Selects what the segment was, so that it goes on looking as it did: 3個 may be
// another candidate than ３個, which the setting shows like that.
void Session::selectAsShown(Segment &segment) {
    auto it = std::find_if(candidates_.begin(), candidates_.end(), [&](const std::string &text) {
        return shown(text) == segment.shown;
    });
    if (it == candidates_.end()) {
        it = std::find(candidates_.begin(), candidates_.end(), segment.text);
        if (segment.shown == segment.text) {
            distinct_.insert(segment.text); // (it was chosen as it is)
        }
    } else if (segment.text == segment.initial) {
        segment.initial = *it; // (not something else that the user chose)
    }
    selected_ = static_cast<int>(it - candidates_.begin());
}

// Looks for what may be meant instead, once the conversion of what was typed is there.
void Session::requestCorrection() {
    if (!requestSlip()) {
        requestTypo();
    }
}

// A word that is often remembered wrongly (しゅみれーしょん): asks how the reading is converted as
// it should be.
bool Session::requestSlip() {
    const std::u32string kana = composer_.kana();
    if (!config_.correctTypos || mode_ != Mode::Conversion || pendingId_ != 0 || correctionId_ != 0 ||
        !corrected_.empty() || !learned_.empty() || !segments_.empty() || predicted_ ||
        convLength_ != kana.size()) {
        return false; // (what was learned for the reading is what is meant)
    }
    slip_ = host_.findSlip(kana);
    if (!slip_) {
        return false;
    }
    ConversionRequest request;
    request.id = newRequestId();
    request.kana = slip_->reading;
    request.length = request.kana.size();
    request.numCandidates = config_.numCandidates;
    request.condition = condition();
    request.useHistory = canLearn();
    correctionId_ = request.id;
    submit(std::move(request));
    return true;
}

// Asks whether the keys typed were a slip (arigatuo).
void Session::requestTypo() {
    if (!config_.correctTypos || config_.kanaInput ||
        mode_ != Mode::Conversion || pendingId_ != 0 || correctionId_ != 0 || typed_.empty() ||
        !corrected_.empty() || !keyShiftTyped_.empty() || !englishTyped_.empty() ||
        !learned_.empty() || !segments_.empty() || goesOn()) {
        return; // (what was learned for the reading is what is meant)
    }
    slip_.reset();
    const std::u32string kana = composer_.kana();
    if (hasRepeats() || convLength_ != kana.size() || typedEdited_ || !typedMakes(kana)) {
        return;
    }
    ConversionRequest request;
    request.id = newRequestId();
    request.kind = RequestKind::Correction;
    request.kana = typedKeys().request();
    request.length = request.kana.size();
    request.numCandidates = config_.numCandidates;
    request.condition = condition();
    request.useHistory = canLearn();
    correctionId_ = request.id;
    submit(std::move(request));
}

void Session::onCorrection(ConversionResult &result) {
    correctionId_ = 0;
    const auto slip = std::exchange(slip_, std::nullopt);
    if (mode_ != Mode::Conversion || pendingId_ != 0 || convLength_ != composer_.kana().size()) {
        return;
    }
    expandTemplates(result);
    if (slip) {
        // The first one that has the word as it is written.
        const std::string typed = toU8(composer_.kana()), reading = toU8(slip->reading);
        auto isRight = [&slip](const std::string &text) {
            return std::any_of(slip->texts.begin(), slip->texts.end(), [&](const std::string &right) {
                return text.find(right) != std::string::npos;
            });
        };
        auto found = result.kind == RequestKind::Conversion ? std::move(result.candidates)
                                                            : std::vector<std::string>();
        std::erase_if(found, [&](const std::string &text) { return !isRight(text); });
        if (slip->whole) {
            found.push_back(slip->texts.front());
        }
        removeBlocked(found, typed, false);
        removeBlocked(found, reading, false);
        constexpr size_t kShown = 14; // kana of a sentence, in the comment
        if (found.empty() || (!candidates_.empty() && isRight(candidates_.front()))) {
            requestTypo();
        } else {
            offerCorrected(found.front(), reading,
                           slip->reading.size() <= kShown ? reading : toU8(slip->right));
        }
        return;
    }
    if (result.kind != RequestKind::Correction || result.candidates.empty()) {
        return;
    }
    // (Blocked for what was typed, or for what may be meant.)
    removeBlocked(result.candidates, toU8(composer_.kana()), false);
    removeBlocked(result.candidates, toU8(result.kana), false);
    if (result.candidates.empty()) {
        return;
    }
    const std::string reading = toU8(result.kana);
    offerCorrected(result.candidates.front(), reading, reading);
}

// Puts a text that may be meant, which reads so, after the first candidate. `told`: of its
// reading.
void Session::offerCorrected(const std::string &text, const std::string &reading,
                             const std::string &told) {
    const auto it = std::find(candidates_.begin(), candidates_.end(), text);
    if (it != candidates_.end() && it - candidates_.begin() <= 1) {
        return; // it is there anyway
    }
    corrected_ = text;
    correctedReading_ = reading;
    candidateComments_[text] = "もしかして: " + told;
    if (selected_ == 0) {
        if (it != candidates_.end()) {
            candidates_.erase(it);
        }
        candidates_.insert(candidates_.begin() + (candidates_.empty() ? 0 : 1), text);
    } else if (it == candidates_.end()) {
        candidates_.push_back(text); // the user is choosing: the numbers stay
    }
    updateUI();
}

// Fills in the date and so on in phrases of the user's dictionary.
void Session::expandTemplates(ConversionResult &result) {
    for (auto *list : {&result.learned, &result.candidates}) {
        for (auto &text : *list) {
            size_t behind = 0;
            if (auto expanded = expandTemplate(text, host_.now(), &behind);
                expanded && !expanded->empty()) {
                if (behind != 0) {
                    carets_[*expanded] = behind;
                }
                templates_[*expanded] = text;
                text = std::move(*expanded);
            }
        }
    }
}

// A candidate as it is in the dictionary and in what was learned.
const std::string &Session::asStored(const std::string &text) const {
    const auto it = templates_.find(text);
    return it == templates_.end() ? text : it->second;
}

// The candidates learned that come before all others.
std::vector<std::string> Session::learnedFirst() const {
    std::vector<std::string> out;
    std::copy_if(learned_.begin(), learned_.end(), std::back_inserter(out),
                 [this](const std::string &text) { return !elsewhere_.count(text); });
    return out;
}

// Dates, results and addresses for the reading, near the top: a common
// reading has too many candidates to find them after.
void Session::insertComputed(std::vector<std::string> &candidates, const std::u32string &reading,
                             bool whole) {
    if (!whole) {
        return; // the start of a longer reading: きょう in きょうと
    }
    const Forms *forms = canLearn() ? host_.forms() : nullptr;
    auto insert = [&](size_t at, std::vector<Computed> list) {
        if (forms) {
            forms->sort(list); // (as the user writes them)
        }
        at = std::min(at, candidates.size());
        for (const auto &item : list) {
            const auto place = [&] {
                return candidates.begin() + static_cast<std::ptrdiff_t>(at);
            };
            forms_[item.text] = {item.kind, item.form};
            const auto found = std::find(candidates.begin(), candidates.end(), item.text);
            if (found != candidates.end()) {
                if (forms && found >= place() && forms->wasChosen(item.kind, item.form)) {
                    std::rotate(place(), found, found + 1);
                    ++at;
                }
                continue;
            }
            candidates.insert(place(), item.text);
            ++at;
            candidateComments_[item.text] = item.comment;
            noMeaning_.insert(item.text);
            computed_.insert(item.text);
        }
        return at;
    };
    // Units and names are typed in letters that romaji may take for kana (5mi).
    const bool typed = !typed_.empty() && kanaTyped() == reading;
    auto fromKeys = [&](const auto &candidatesFor) {
        auto found = candidatesFor(typed ? typed_ : toU8(reading));
        return found.empty() && typed ? candidatesFor(pressedKeys()) : found; // (5in in chords: 5ni)
    };
    if (config_.enableDateTime) {
        const std::tm now = host_.now();
        insert(3, dateCandidates(reading, now));
        insert(1, relativeDateCandidates(reading, now));
        insert(1, typedDateCandidates(reading, now));
        insert(1, timeCandidates(reading, now));
        insert(1, momentCandidates(reading, now, isDiscord(host_.program())));
        insert(1, worldTimeCandidates(reading, now));
        insert(1, ageCandidates(reading, now));
        insert(1, fromKeys([&](const std::string &keys) { return unixTimeCandidates(keys, now); }));
    }
    size_t at = 1;
    if (config_.enableKanjiParts) {
        std::vector<Computed> kanji;
        for (auto &found : host_.lookupKanjiParts(reading)) {
            kanji.push_back({std::move(found.text), std::move(found.readings)});
        }
        at = insert(at, kanji);
    }
    if (config_.enablePostalCode) {
        if (const std::string code = postalCode(reading); !code.empty()) {
            std::vector<Computed> addresses;
            for (auto &address : host_.lookupPostalCode(code)) {
                addresses.push_back({std::move(address),
                                     "〒" + code.substr(0, 3) + "-" + code.substr(3)});
            }
            at = insert(at, addresses);
        }
    }
    if (config_.enableCalculator) {
        auto results = calculatorCandidates(reading);
        if (results.empty() && config_.autoCloseBrackets) {
            // The "(" is in the application, which did not let us take it
            // back (takeBackBrackets): the value goes between the brackets.
            if (const size_t missing = missingBrackets(reading)) {
                results = calculatorCandidates(std::u32string(missing, U'(') + reading);
                results.pop_back(); // (the formula has these brackets itself)
            }
        }
        at = insert(at, results);
        at = insert(at, clockCandidates(reading));
        // (2026/12/31-2026/12/16 is no number that anyone wants.)
        const auto days = dayFormulaCandidates(reading, host_.now());
        at = insert(days.empty() || results.empty() || reading.size() < 15 ? at : size_t{1}, days);
        at = insert(at, fromKeys(baseCandidates));
        at = insert(at, priceCandidates(reading));
        at = insert(at, fromKeys(unitCandidates));
        at = insert(at, fromKeys(uuidCandidates));
        insert(at, numberCandidates(reading));
    }
}

// Tells the postal code of the address that a candidate is, and has the first one with it, and
// the prefecture, too (〒854-0004 長崎県諫早市金谷町).
void Session::insertPostalCodes(std::vector<std::string> &candidates, const std::u32string &reading) {
    constexpr size_t kLooked = 4, kLeast = 5; // candidates, and kana of an address
    if (reading.size() < kLeast) {
        return;
    }
    for (size_t i = 0; i < std::min(kLooked, candidates.size()); ++i) {
        const std::u32string text = toU32(candidates[i]);
        const auto found = computed_.count(candidates[i]) > 0 ? std::nullopt : host_.addressIn(text);
        if (!found) {
            continue;
        }
        const std::string code = "〒" + found->code.substr(0, 3) + "-" + found->code.substr(3);
        if (candidateComments_.count(candidates[i]) == 0) {
            candidateComments_[candidates[i]] = code;
        }
        // (There are cities of one name in several prefectures: only that of the text, if it has
        // one.)
        const std::string address = toU8(text.substr(found->begin, found->end - found->begin));
        const auto whole = host_.lookupPostalCode(found->code);
        const auto same = std::find_if(whole.begin(), whole.end(), [&](const std::string &one) {
            return one.ends_with(address);
        });
        const std::u32string_view behind = std::u32string_view(text).substr(found->end);
        const bool only = found->begin == 0 && std::none_of(behind.begin(), behind.end(), [](char32_t c) {
            return c >= U'ぁ' && c <= U'ゖ'; // (に住む, not 1丁目2番)
        });
        if (i == 0 && only && same != whole.end()) {
            const std::string full = code + " " + *same + toU8(std::u32string(behind));
            candidates.insert(candidates.begin() + 1, full);
            candidateComments_[full] = "郵便番号と住所";
            noMeaning_.insert(full);
            computed_.insert(full);
        }
        return;
    }
}

// What a word is in English: as it is converted first (橋) and as it reads
// (dictionaries write りんご as リンゴ), the likeliest first.
std::vector<std::string> Session::translationsOf(const std::string &best,
                                                 const std::string &reading) {
    constexpr size_t kMax = 3;
    std::vector<std::pair<std::string, int>> found;
    for (const std::string &key : {best, reading, toU8(hiraganaToKatakana(toU32(reading)))}) {
        for (auto &item : host_.lookupTranslations(key)) {
            const auto known = std::find_if(found.begin(), found.end(), [&](const auto &other) {
                return other.first == item.first;
            });
            if (known == found.end()) {
                found.push_back(std::move(item));
            } else {
                known->second = std::min(known->second, item.second);
            }
        }
    }
    std::stable_sort(found.begin(), found.end(),
                     [](const auto &a, const auto &b) { return a.second < b.second; });
    std::vector<std::string> out;
    for (size_t i = 0; i < std::min(kMax, found.size()); ++i) {
        out.push_back(std::move(found[i].first));
    }
    return out;
}

bool Session::canLearn() const {
    return config_.enableLearning && !host_.sensitive() && !host_.learningDisabled() &&
           !host_.learningPaused();
}

// The user chose to write a date or a number like this.
void Session::noteForm(const Form &form) {
    if (!form.first.empty() && canLearn()) {
        if (Forms *forms = host_.forms()) {
            forms->note(form.first, form.second);
        }
    }
}

void Session::learn(size_t length, const std::string &text) {
    if (const auto form = forms_.find(text);
        form != forms_.end() && mode_ == Mode::Conversion && pendingId_ == 0) {
        noteForm(form->second);
    }
    // (A date would be wrong tomorrow.)
    if (!canLearn() || pendingId_ != 0 || computed_.count(text) ||
        (!englishTyped_.empty() && text == englishTyped_ && learned_.empty())) {
        return; // (nor an English word: it comes first, unless another was learned)
    }
    const bool converting = mode_ == Mode::Conversion;
    const std::string reading = converting && !corrected_.empty() && text == corrected_
                                    ? correctedReading_
                                    : toU8(composer_.kana().substr(0, length));
    backend_.record(reading, asStored(text));
    // (Without a conversion it is a prediction that was clicked, or the live
    // conversion.)
    const auto in = [&text](const std::vector<std::string> &list) {
        return std::find(list.begin(), list.end(), text) != list.end();
    };
    if (converting ? !in(learned_)
                   : !in(suggestionsLearned_) && !in(live_.learned) && !in(liveBefore_.learned)) {
        learning_.push_back({reading, asStored(text)}); // new: forgotten if taken back
    }
}

// Notes the emoji in what is about to be committed: those typed as shortcodes, and that
// chosen for its reading.
void Session::noteEmoji(const std::string &committed) {
    if (mode_ == Mode::Conversion && pendingId_ == 0 && !candidates_.empty()) {
        if (segments_.empty() && isEmoji(candidates_[selected_])) {
            emoji_.push_back(candidates_[selected_]);
        }
        for (const Segment &segment : segments_) {
            if (segment.emoji) {
                emoji_.push_back(segment.text);
            }
        }
    }
    EmojiUse *used = !emoji_.empty() && canLearn() ? host_.emojiUse() : nullptr;
    std::erase_if(emoji_, [&](const std::string &emoji) {
        const bool there = committed.find(emoji) != std::string::npos;
        if (there && used) {
            used->note(emoji);
        }
        return there;
    });
}

// Whether a candidate is there as an emoji.
bool Session::isEmoji(const std::string &candidate) const {
    const auto it = candidateComments_.find(candidate);
    return it != candidateComments_.end() && it->second == kEmoji;
}

void Session::clearPrediction() {
    if (predictionId_ != 0 && pendingId_ != predictionId_) {
        backend_.cancel();
    }
    predictionId_ = 0;
    requestedKana_.clear();
    suggestions_.clear();
    suggestionsLearned_.clear();
    suggestionsUnlearned_.clear();
    suggestionKana_.clear();
}

// The first candidate, as a conversion would list them (learned first).
std::string Session::firstOf(ConversionResult &result) {
    const std::string reading = toU8(result.kana.substr(0, result.length));
    removeBlocked(result.candidates, reading, false);
    removeBlocked(result.learned, reading, false);
    const auto elsewhere = learnedElsewhere(result);
    const auto learned =
        std::find_if(result.learned.begin(), result.learned.end(),
                     [&](const std::string &text) { return !elsewhere.count(text); });
    return learned != result.learned.end()   ? *learned
           : !result.candidates.empty() ? result.candidates.front()
                                        : std::string();
}

// For a segment: with the others around it.
ZenzCondition Session::segmentCondition(size_t index) {
    ZenzCondition around = condition();
    std::u32string left = toU32(around.leftContext), right;
    for (size_t i = 0; i < segments_.size(); ++i) {
        if (i != index) {
            (i < index ? left : right) += toU32(segments_[i].text);
        }
    }
    right += toU32(around.rightContext);
    around.leftContext =
        toU8(left.substr(left.size() - std::min(left.size(), kHistoryLength)));
    around.rightContext = toU8(right.substr(0, kHistoryLength));
    return around;
}

ZenzCondition Session::condition() {
    ZenzCondition condition;
    condition.profile = host_.profile().value_or(config_.profile);
    if (config_.useContext) {
        condition.leftContext = leftContext();
        // (Typing in the middle of a sentence: what follows tells too.)
        condition.rightContext = host_.textAfterCaret();
    }
    return condition;
}

void Session::cancelLive() {
    if (liveId_ != 0 && pendingId_ != liveId_) {
        backend_.cancel();
        liveId_ = 0;
        liveNext_ = {};
    }
}

void Session::clearLive() {
    cancelLive();
    live_ = {};
    liveBefore_ = {};
    liveWords_ = {};
}

// Whether what is typed is looked at key by key: to show it converted or, without
// live conversion, with its tokens (main.cpp, and not まいん。cっp).
bool Session::looksWhileTyping() const {
    return isLive() || (config_.keepTyped && mayHaveToken(pressedKeys())) || goesOn();
}

bool Session::requestLive() {
    if (mode_ == Mode::Input && pendingId_ == 0 && typed_.empty() && live_.plain &&
        !live_.text.empty() && live_.typed == composer_.displayText()) {
        return false; // taken back: it stays as it was committed until more is typed
    }
    if (!looksWhileTyping()) {
        clearLive();
        return false;
    }
    const std::u32string &kana = composer_.fixedKana();
    const size_t least = goesOn() ? 1 : 2;
    if (mode_ != Mode::Input || pendingId_ != 0 || kana.size() < least || shortcodeMode_ ||
        !completions_.empty()) {
        if (mode_ == Mode::Input && pendingId_ == 0 && kana.size() < least) {
            clearLive();
        }
        return false;
    }
    if (isOnlyToken() && !mayTypeWords()) {
        clearLive(); // (what follows it is not found: there is nothing to convert)
        return false;
    }
    // There may be English words in it: the letters after the kana may be the
    // end of one (githu: ぎてゅ, and b). (っ is judged with what follows.)
    const std::string &pending = composer_.pending();
    const bool doubled = !pending.empty() && kana.back() == U'っ';
    const bool english =
        mayHaveWords(std::u32string_view(kana).substr(0, kana.size() - (doubled ? 1 : 0)), true) &&
        mayTypeWords() && typed_.ends_with(pending);
    if (!english && !isLive()) {
        clearLive();
        return false;
    }
    const std::u32string typed = english ? composer_.displayText() : kana;
    const std::u32string asked = english ? liveKeys().request() : std::u32string();
    const auto isOf = [&](const Live &live) {
        return typed == live.typed && (!english || asked == live.asked);
    };
    if (isOf(live_) && !live_.guessed) {
        // Back to a reading converted already: a conversion of other kana is
        // of no use, and once the predictions supersede it, would never
        // arrive (Enter must not wait for it).
        cancelLive();
        if (!live_.words.empty()) {
            clearPrediction(); // (there are none for the kana of English words)
            return true;
        }
        return false; // up to date: the predictions may run
    }
    if (liveId_ != 0 && isOf(liveNext_)) {
        return true;
    }
    // The backend runs the latest request only: the live conversion goes
    // first and the predictions are asked for once it has arrived.
    predictionId_ = 0;
    requestedKana_.clear();
    liveNext_ = {};
    liveNext_.typed = typed;
    liveNext_.asked = asked;
    liveNext_.kana = kana;
    if (!english) {
        liveNext_.reading = kana;
        convertLive();
        return true;
    }
    ConversionRequest request;
    request.id = newRequestId();
    request.kind = RequestKind::English;
    TypedKeys keys = liveKeys();
    if (liveEnds_) {
        keys.complete.reset();
    }
    request.kana = keys.request();
    request.length = request.kana.size();
    request.useHistory = canLearn();
    liveNext_.keys = typed_;
    liveId_ = request.id;
    submit(std::move(request));
    guessLive();
    return true;
}

// What is typed, as its words are asked for: the letters after its kana are the
// beginning of one.
TypedKeys Session::liveKeys() const {
    TypedKeys keys = typedKeys();
    keys.complete = typed_.size() - std::min(typed_.size(), composer_.pending().size());
    return afterWords(std::move(keys));
}

// The word at the end goes on, and its kana became others (main.cpp: まいん。cp
// and then まいん。cっp): it is shown so until it is looked at.
void Session::guessLive() {
    const std::u32string text = composer_.displayText();
    if (live_.words.empty() || live_.text.empty() || !typed_.starts_with(live_.found) ||
        composer_.displayCursor() < text.size() ||
        text.compare(0, live_.kana.size(), live_.kana) == 0) {
        return;
    }
    const std::string &last = live_.words.back().first;
    if (!live_.text.ends_with(last) || (live_.word.empty() && !toU8(live_.reading).ends_with(last))) {
        return;
    }
    const PressedKeys pressed(typed_, chords_);
    const auto found = pressed.pressedAt(live_.found.size());
    if (!found) {
        return;
    }
    const std::string rest = pressed.keys().substr(*found);
    Live guess = live_;
    guess.typed = guess.kana = text;
    guess.found = typed_;
    guess.text += rest;
    guess.words.back().first += rest;
    guess.words.back().second = guess.words.back().first;
    guess.reading = live_.word.empty() ? live_.reading + toU32(rest) : text;
    guess.word += live_.word.empty() ? "" : rest;
    guess.whole = false;
    guess.guessed = true;
    guess.learned.clear();
    if (live_.whole) {
        liveBefore_ = std::move(live_);
    }
    live_ = std::move(guess);
}

// Asks for the conversion of what is read already.
void Session::convertLive() {
    ConversionRequest request;
    request.id = newRequestId();
    request.kana = liveNext_.reading;
    request.length = request.kana.size();
    request.numCandidates = 1; // (only what comes first is looked for: with each key)
    request.condition = condition();
    request.useHistory = canLearn();
    liveId_ = request.id;
    submit(std::move(request));
}

void Session::onLive(ConversionResult &result) {
    const bool waiting = pendingId_ == liveId_; // Enter was pressed before it arrived
    liveId_ = 0;
    bool changed = true;
    if (!liveNext_.keys.empty()) {
        // The words in it: now what they are in is converted. (More may have
        // been typed since, which asked for nothing: a capital letter.)
        const std::string typed = std::exchange(liveNext_.keys, {});
        const size_t pending = liveNext_.typed.size() - liveNext_.kana.size();
        std::u32string reading =
            readAnswer(result, typed, typed.size() - std::min(typed.size(), pending));
        const auto &words = result.candidates;
        if (!reading.empty()) {
            for (size_t i = 0; i < words.size(); ++i) {
                liveNext_.words.emplace_back(words[i], result.learned[i]);
            }
            // (Each of the letters after it is one in what is shown.)
            const size_t rest = typed.size() - result.length;
            liveNext_.found = typed.substr(0, result.length);
            liveNext_.whole = liveNext_.kana.size() + rest >= liveNext_.typed.size();
            liveNext_.kana = liveNext_.typed.substr(
                0, liveNext_.typed.size() - std::min(rest, liveNext_.typed.size()));
            if (words.size() == 1 && reading == toU32(words.front()) && !goesOn()) {
                // The kana may be what is meant, if a text was learned for them.
                liveNext_.word = words.front();
                reading = liveNext_.kana;
            }
            liveNext_.reading = std::move(reading);
        } else {
            liveNext_.reading = asWritten(liveNext_.kana, {});
        }
        const bool english = goesOn() && !liveNext_.words.empty();
        const bool ascii = goesOn() && isAsciiText(liveNext_.reading);
        liveNext_.plain = ascii; // (there is nothing to convert)
        if (!isLive()) {
            liveNext_.plain = true;
            if (!english && std::none_of(liveNext_.words.begin(), liveNext_.words.end(),
                                         [](const auto &word) { return isToken(word.first); })) {
                // (An English word may be kana just as well, until it is converted.)
                liveNext_.words.clear();
                liveNext_.word.clear();
                live_ = {};
                liveBefore_ = {};
            }
        }
        const bool same = liveNext_.kana == live_.kana && liveNext_.reading == live_.reading &&
                          liveNext_.word == live_.word;
        const bool otherwise = live_.guessed && !same; // it did not go on like that
        if (otherwise) {
            live_ = {};
        }
        liveWords_ = liveNext_;
        if (waiting && waitsForWordsOnly(queuedKeys_.front())) {
            liveNext_ = {}; // (it changes what there is to convert)
            pendingId_ = 0;
            replayQueuedKeys();
            return;
        }
        changed = live_.text.empty() || !same || live_.guessed;
        // (An address is no kana: there is nothing to convert.)
        if (changed && !liveNext_.plain &&
            (liveNext_.word.empty() || toU32(liveNext_.word) != liveNext_.kana)) {
            convertLive();
            pendingId_ = waiting ? liveId_ : pendingId_;
            if (otherwise) {
                updateUI();
            }
            return;
        }
        result = {};
    }
    if (changed) {
        if (live_.whole) {
            liveBefore_ = std::move(live_);
        }
        live_ = std::move(liveNext_);
        live_.text = !live_.plain ? firstOf(result)
                     : live_.words.empty() && !(goesOn() && isAsciiText(live_.reading))
                         ? std::string()
                         : toU8(live_.reading);
        live_.learned = std::move(result.learned);
        if (!live_.word.empty() && live_.learned.empty()) {
            live_.text = live_.word;
        }
    } else {
        live_.typed = std::move(liveNext_.typed); // what was typed since is not of it
        live_.asked = std::move(liveNext_.asked);
        live_.words = std::move(liveNext_.words); // (12/25 may be one no more)
        live_.found = std::move(liveNext_.found);
    }
    liveNext_ = {};
    if (waiting) {
        pendingId_ = 0;
        updateUI();
        replayQueuedKeys();
    } else {
        updateUI(); // and the predictions follow
    }
}

// What the live conversion shows for the composition: a conversion, and what
// was typed since (none: show the kana).
const Session::Live *Session::liveShown() const {
    if ((!isLive() && !live_.plain) || mode_ != Mode::Input || shortcodeMode_ ||
        !completions_.empty()) {
        return nullptr;
    }
    const std::u32string text = composer_.displayText();
    if (composer_.displayCursor() < text.size()) {
        return nullptr; // editing inside
    }
    for (const Live *live : {&live_, &liveBefore_}) {
        if (!live->text.empty() && text.compare(0, live->kana.size(), live->kana) == 0) {
            return live;
        }
    }
    return nullptr; // the conversion is for other kana
}

// Makes the composition what the live conversion shown read, with its English
// words in it.
Session::Live Session::composeLive() {
    const Live live = *liveShown();
    composer_.flush();
    learned_ = live.learned;
    if (live.words.empty()) {
        if (!live.reading.starts_with(U' ')) {
            dropSpace();
        }
        return live;
    }
    englishWords_ = live.words;
    englishTyped_ = live.word;
    if (live.word.empty()) {
        const std::u32string rest = composer_.kana().substr(live.kana.size());
        composer_.clear();
        composer_.insertLiteral(live.reading + rest);
        if (!typed_.empty()) { // (they are not known if this was taken back)
            keyShiftTyped_ = typedWithWords(live.words);
        }
        typed_.clear();
    }
    return live;
}

// Whether the key edits what is typed, or begins English after it: what is done
// depends on which words in it are shown as they were typed.
bool Session::waitsForWordsOnly(const Key &key) const {
    const auto action = config_.keymap.lookup(key, KeyState::Input);
    return action == KeyAction::Backspace || action == KeyAction::Left ||
           action == KeyAction::Home || startsEnglish(key) || isColonOfWord(key);
}

// ":" starts a shortcode at the start or after a space, kana or a symbol (not in
// 12:30), but not after a word that is shown as it was typed (title:).
bool Session::startsShortcode() const {
    Composer before = composer_;
    before.flush();
    const std::u32string text = before.displayText();
    const size_t cursor = std::min(before.displayCursor(), text.size());
    return cursor == 0 || (!isAsciiAlnum(text[cursor - 1]) && composer_.token().empty());
}

bool Session::isColonOfWord(const Key &key) const {
    return config_.enableEmojiShortcodes && !shortcodeMode_ && printableAscii(key) == ':' &&
           kanaOf(key) == 0 && !config_.keymap.lookup(key, KeyState::Input) && startsShortcode();
}

// A capital letter: what follows stays as it is typed.
bool Session::startsEnglish(const Key &key) const {
    return isCapital(printableAscii(key)) && kanaOf(key) == 0 && !composer_.alphaMode() &&
           !takesCapitals() && !config_.keymap.lookup(key, KeyState::Input);
}

// Such a key waits until these are known.
bool Session::waitForWords(const Key &key) {
    if (liveId_ == 0 || liveNext_.keys.empty()) {
        return false;
    }
    keepForLive(key);
    return true;
}

// The words of all that is typed now (null: there are none, or the caret is
// inside, where kana are shown).
const Session::Live *Session::wordsTyped() const {
    const std::u32string typed = composer_.displayText();
    if (composer_.displayCursor() < typed.size()) {
        return nullptr;
    }
    // (し may be shi or si.)
    for (const Live *live : {&liveWords_, &live_}) {
        if (!live->words.empty() && !live->guessed && live->typed == typed && mayTypeWords() &&
            live->asked == liveKeys().request()) {
            return live;
        }
    }
    return nullptr;
}

// The same, if one of them is at the end of it.
const Session::Live *Session::endsInWord() const {
    const Live *words = wordsTyped();
    return words && words->kana.size() >= composer_.displayText().size() &&
                   (words->word.empty() ? toU8(words->reading) : words->word)
                       .ends_with(words->words.back().first)
               ? words
               : nullptr;
}

// BackSpace after a word that is shown as it was typed (hello, and not へっぉ):
// takes away the last of its keys. False: it is after kana.
bool Session::eraseKeyOfWord() {
    if (!endsInWord()) {
        return false;
    }
    dropLastKey(true);
    typedEdited_ = true;
    retype(composer_);
    return true;
}

// The caret moves into what is typed, or a capital letter comes after it: its
// words are text from now on. (docs/ is one before README.)
void Session::settleWords(bool english) {
    const Live *words = wordsTyped();
    if (!words) {
        const PressedKeys pressed(typed_, chords_);
        const auto name = english && config_.keepTyped && mayTypeWords()
                              ? directoryAtEnd(pressed.keys())
                              : std::nullopt;
        if (const auto begin = name ? pressed.romajiAt(*name) : std::nullopt) {
            const std::u32string text =
                kanaOfKeys(composedKeys(*begin)) + toU32(pressed.keys().substr(*name));
            composer_.clear();
            composer_.insertLiteral(text);
            typed_.clear();
        }
        if (!live_.words.empty()) {
            live_.typed.clear(); // (of fewer keys: that text may read otherwise now, too)
        }
        return;
    }
    const std::u32string reading = words->word.empty() ? words->reading : toU32(words->word);
    const size_t length = words->kana.size();
    englishWords_ = words->words;
    composer_.flush();
    const std::u32string rest = composer_.kana().substr(length);
    composer_.clear();
    composer_.insertLiteral(reading + rest);
    typed_.clear();
    live_.typed.clear(); // (the same text may read otherwise now)
}

// Enter with live conversion: once the conversion of all that was typed is
// there, it is committed; until then the key waits for it.
bool Session::waitForLive(const Key &key) {
    if (!looksWhileTyping()) {
        return false;
    }
    if (isLive() || goesOn()) { // (else what is shown is committed)
        // The letters at the end begin no kana now: they may end a word (push).
        liveEnds_ = !composer_.pending().empty();
        if (liveEnds_) {
            cancelLive();
            live_.typed.clear();
        }
        composer_.flush();
        updateUI(); // asks for the conversion of the flushed kana
        liveEnds_ = false;
    }
    if (liveId_ == 0) {
        return false;
    }
    keepForLive(key);
    return true;
}

// The key is for what comes with the live conversion, or after it. (Those that
// were typed after the key may be waiting already.)
void Session::keepForLive(const Key &key) {
    pendingId_ = liveId_;
    queuedKeys_.push_front(key);
    updateUI();
}

void Session::submit(ConversionRequest request) {
    // (The backend only answers the latest of these.)
    if (request.kind != RequestKind::Suggest && request.kind != RequestKind::Phrase &&
        request.kind != RequestKind::Pace && request.kind != RequestKind::Assist) {
        if (rivalId_ != 0 && request.id != rivalId_) {
            rivalId_ = 0;
            rivalAsked_ = {};
        }
        if (meantId_ != 0 && request.id != meantId_) {
            meantId_ = 0;
            meantAsked_.clear();
        }
        sendId_ = request.id == sendId_ ? sendId_ : 0;
    }
    request.program = host_.program();
    backend_.submit(std::move(request));
}

void Session::requestPrediction() {
    if (requestLive()) {
        return;
    }
    const std::u32string &kana = composer_.fixedKana();
    if (!config_.enablePrediction || kanaMode_ != KanaMode::Hiragana || mode_ != Mode::Input || pendingId_ != 0 ||
        kana.size() < 2 || !composer_.token().empty() || !englishWords_.empty() || isOnlyToken()) {
        if (mode_ == Mode::Input && pendingId_ == 0) {
            clearPrediction();
        }
        return;
    }
    if (kana == requestedKana_) {
        return;
    }
    // Keep showing the previous suggestions while typing forward; drop them
    // once they no longer fit what is being typed.
    if (kana.compare(0, suggestionKana_.size(), suggestionKana_) != 0) {
        suggestions_.clear();
        suggestionKana_.clear();
    }
    ConversionRequest request;
    request.id = newRequestId();
    request.kind = RequestKind::Prediction;
    request.kana = kana;
    request.length = kana.size();
    request.numCandidates = config_.numPredictions;
    request.condition = condition();
    request.useHistory = canLearn();
    predictionId_ = request.id;
    requestedKana_ = kana;
    submit(std::move(request));
}

void Session::selectSuggestions() {
    // Choosing a suggestion replaces the whole composition.
    keyShiftTyped_.clear(); // of a conversion before
    englishTyped_.clear();
    composer_.flush();
    const std::u32string kana = composer_.kana();
    std::vector<std::string> candidates = std::move(suggestions_);
    const std::string hiragana = toU8(kana);
    for (auto *list : {&candidates, &suggestionsUnlearned_}) {
        if (std::find(list->begin(), list->end(), hiragana) == list->end()) {
            list->push_back(hiragana);
        }
    }
    learned_ = std::move(suggestionsLearned_);
    unlearned_ = std::move(suggestionsUnlearned_);
    elsewhere_.clear();
    clearPrediction();
    mode_ = Mode::Conversion;
    correctionId_ = 0;
    slip_.reset();
    corrected_.clear();
    candidates_ = std::move(candidates);
    candidateComments_.clear();
    noMeaning_.clear();
    verbatim_.clear();
    computed_.clear();
    forms_.clear();
    predicted_ = true;
    selected_ = 0;
    clearSegments();
    convLength_ = kana.size();
    distinguishCandidates();
    updateUI();
}

namespace {

bool isWordChar(char32_t c) {
    return (c >= U'a' && c <= U'z') || (c >= U'A' && c <= U'Z') || c == U'\'';
}

bool isShortcodeChar(char32_t c) {
    return (c >= U'a' && c <= U'z') || (c >= U'A' && c <= U'Z') || (c >= U'0' && c <= U'9') ||
           c == U'_' || c == U'+' || c == U'-';
}

} // namespace

// Characters of the shortcode left of the caret (":" included), or 0.
size_t Session::shortcodeLength() const {
    const std::u32string text = composer_.displayText();
    const size_t cursor = std::min(composer_.displayCursor(), text.size());
    size_t begin = cursor;
    while (begin > 0 && isShortcodeChar(text[begin - 1])) {
        --begin;
    }
    if (begin == 0 || text[begin - 1] != U':') {
        return 0;
    }
    return cursor - begin + 1;
}

// Puts the emoji of a shortcode (the `length` characters left of the caret,
// ":" and the code) in its place. False: it is no code.
bool Session::closeShortcode(const std::string &code, size_t length) {
    const std::u32string text = composer_.displayText();
    const size_t start = std::min(composer_.displayCursor(), text.size()) - length;
    // A skin tone, as Slack takes it after an emoji (:+1::skin-tone-3:): the
    // emoji in that tone, if there is one (🧑‍💻 → 🧑🏼‍💻, not 🧑‍💻🏼).
    if (code.size() == 11 && code.compare(0, 10, "skin-tone-") == 0) {
        constexpr size_t kLongest = 10; // characters of an emoji (🧑‍🤝‍🧑 is 5)
        for (size_t n = std::min(start, kLongest); n > 0; --n) {
            std::u32string emoji = text.substr(start - n, n);
            emoji.erase(std::remove(emoji.begin(), emoji.end(), U'\uFE0F'), emoji.end());
            const std::string key = toU8(emoji) + ":" + code;
            if (auto found = host_.lookupShortcodes(key, 1); !found.empty() && found[0].first == key) {
                std::erase(emoji_, toU8(text.substr(start - n, n)));
                emoji_.push_back(found[0].second);
                composer_.replaceBeforeCursor(length + n, toU32(found[0].second));
                return true;
            }
        }
    }
    if (auto found = host_.lookupShortcodes(code, 1); !found.empty() && found[0].first == code) {
        emoji_.push_back(found[0].second);
        composer_.replaceBeforeCursor(length, toU32(found[0].second));
        return true;
    }
    // The first emoji of the reading (:neko: → 🐈).
    if (const std::u32string kana = kanaOfLetters(code); kana.size() >= 2) {
        for (const auto &extra : host_.lookupExtras(toU8(kana))) {
            if (extra.kind == Extra::Kind::Emoji) {
                emoji_.push_back(extra.text);
                composer_.replaceBeforeCursor(length, toU32(extra.text));
                return true;
            }
        }
    }
    return false;
}

void Session::endShortcode() {
    if (shortcodeMode_) {
        shortcodeMode_ = false;
        composer_.setAlphaMode(alphaBeforeShortcode_);
    }
}

void Session::updateCompletions() {
    if (completionSelected_ >= 0) {
        return; // keep the list while choosing from it
    }
    completions_.clear();
    completionLength_ = 0;
    completionIsShortcode_ = false;
    if (shortcodeMode_ && shortcodeLength() == 0) {
        endShortcode(); // the ":" was deleted, or something else was typed
    }
    if (mode_ != Mode::Input || pendingId_ != 0 || edited_) {
        return;
    }
    const size_t limit = static_cast<size_t>(std::max(config_.numPredictions, 1));
    const std::u32string text = composer_.displayText();
    const size_t cursor = std::min(composer_.displayCursor(), text.size());

    if (shortcodeMode_) {
        const size_t length = shortcodeLength();
        const std::string code = toU8(text.substr(cursor - length + 1, length - 1));
        auto add = [this](const std::string &emoji, const std::string &name) {
            if (std::none_of(completions_.begin(), completions_.end(),
                             [&](const Completion &c) { return c.text == emoji; })) {
                completions_.push_back({emoji, name.empty() ? "" : ":" + name + ":"});
            }
        };
        const EmojiUse *used = canLearn() ? host_.emojiUse() : nullptr;
        // (":" and one character: too many match, but for those that were used before.)
        const bool all = length >= 3;
        const auto found = all ? host_.lookupShortcodes(code, limit)
                               : std::vector<std::pair<std::string, std::string>>();
        if (!found.empty() && found[0].first == code) {
            add(found[0].second, code);
        }
        if (used && length == 1) { // the last ones, on a page of the candidates
            for (const auto &emoji : used->latest()) {
                if (completions_.size() < static_cast<size_t>(std::max(config_.pageSize, 1))) {
                    add(emoji, host_.shortcodeOf(emoji, {}));
                }
            }
        } else if (used) {
            for (const auto &emoji : used->favorites()) {
                if (const std::string name = host_.shortcodeOf(emoji, code);
                    !name.empty() && completions_.size() < limit) {
                    add(emoji, name);
                }
            }
        }
        for (const auto &[name, emoji] : found) {
            if (completions_.size() < limit) {
                add(emoji, name);
            }
        }
        // Then emoji by a reading that starts so (:neko → 🐈 :ねこ:), of the
        // letters that make kana so far (nek: ね).
        for (size_t n = all ? code.size() : 0; n > 0 && completions_.size() < limit; --n) {
            const std::u32string kana = kanaOfLetters(code.substr(0, n));
            if (kana.empty()) {
                continue;
            }
            if (kana.size() >= 2) {
                for (auto &[reading, emoji] :
                     host_.lookupEmojiStartingWith(toU8(kana), limit + completions_.size())) {
                    const bool listed =
                        std::any_of(completions_.begin(), completions_.end(),
                                    [&emoji = emoji](const Completion &c) { return c.text == emoji; });
                    if (!listed && completions_.size() < limit) {
                        completions_.push_back({std::move(emoji), ":" + reading + ":"});
                    }
                }
            }
            break;
        }
        if (!completions_.empty()) {
            completionLength_ = length;
            completionIsShortcode_ = true;
        }
        return;
    }

    if (!config_.enableEnglishCompletion || !composer_.alphaMode()) {
        return;
    }
    // The word left of the caret, if the caret is at its end.
    if (cursor < text.size() && isWordChar(text[cursor])) {
        return;
    }
    size_t begin = cursor;
    while (begin > 0 && isWordChar(text[begin - 1])) {
        --begin;
    }
    const std::u32string word = text.substr(begin, cursor - begin);
    if (word.size() < 2) {
        return;
    }
    const std::string typed = toU8(word);
    // Typed letters stay as typed; the rest follows them (HEL → HELLO).
    const bool allUpper = std::none_of(typed.begin(), typed.end(), [](char c) {
        return c >= 'a' && c <= 'z';
    });
    for (const auto &completion : host_.completeEnglish(typed, limit)) {
        if (completion.size() <= typed.size()) {
            continue;
        }
        std::string rest = completion.substr(typed.size());
        if (allUpper) {
            for (char &c : rest) {
                c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
            }
        }
        completions_.push_back({typed + rest, ""});
    }
    if (!completions_.empty()) {
        completionLength_ = word.size();
    }
}

void Session::acceptCompletion(int index) {
    if (index >= 0 && index < static_cast<int>(completions_.size())) {
        composer_.replaceBeforeCursor(completionLength_, toU32(completions_[index].text));
        if (completionIsShortcode_) {
            emoji_.push_back(completions_[index].text);
            endShortcode();
        }
    }
    completionSelected_ = -1;
    updateUI();
}

bool Session::handleCompletionSelectKey(const Key &key) {
    if (key.sym == Key::Sym::Other) {
        return true; // Shift going down for Shift+Tab, say
    }
    const int total = static_cast<int>(completions_.size());
    if (const char ch = printableAscii(key); ch >= '1' && ch <= '9') {
        if (ch - '1' < total) {
            acceptCompletion(ch - '1');
            return true;
        }
    }
    using A = KeyAction;
    switch (config_.keymap.lookup(key, KeyState::Conversion).value_or(A::Convert)) {
    case A::NextCandidate:
        completionSelected_ = (completionSelected_ + 1) % total;
        updateUI();
        return true;
    case A::PrevCandidate:
        completionSelected_ = (completionSelected_ + total - 1) % total;
        updateUI();
        return true;
    case A::Commit:
        acceptCompletion(completionSelected_);
        return true;
    case A::Forget:
        if (completionIsShortcode_) {
            forgetEmoji();
        }
        return true; // (the others are not learned)
    case A::Block: return true;
    case A::Cancel:
    case A::Backspace:
        completionSelected_ = -1; // back to what was typed
        updateUI();
        return true;
    default:
        break;
    }
    // Anything else takes the completion and then does what it does.
    acceptCompletion(completionSelected_);
    return dispatchKey(key);
}

// Not to offer the emoji that is selected before the others any more.
void Session::forgetEmoji() {
    EmojiUse *used = canLearn() ? host_.emojiUse() : nullptr;
    if (!used) {
        return;
    }
    const auto selected = completions_.begin() + completionSelected_;
    used->forget(selected->text);
    if (completionLength_ == 1) { // (it is only there because it was used)
        completions_.erase(selected);
        const int last = static_cast<int>(completions_.size()) - 1;
        completionSelected_ = std::min(completionSelected_, last); // (none: -1)
    }
    updateUI();
}

void Session::beginTyping() {
    if (isEmpty()) {
        if (run_.words == 0 && findsEnglish()) {
            run_ = runBefore();
        }
        typed_.clear();
        typedEdited_ = false;
        composer_.setTable(romajiTable());
        composer_.setKeepTyped(config_.keepTyped);
    }
    if (lead_ > 0 && typed_.size() <= lead_) { // (the word is text by now, or is not there any more)
        lead_ = 0;
        leadWritten_.clear();
    }
    chords_ = chordsIn(typed_, chords_);
}

// Types a chord: its romaji, or its letters where they stay as they are typed.
void Session::insertChord(const Key &key) {
    const std::string &keys = typesLetters() ? key.pressed : key.romaji;
    const bool next = std::exchange(afterChord_, true);
    beginTyping();
    // (What follows an address may be kana again: https://github.com/wo.)
    const bool kept = !composer_.token().empty();
    if (next && !kept && keys != key.pressed && joinsN(typed_, chords_, key.pressed)) {
        updateUI(); // (the words are looked for by what was pressed)
        return;
    }
    if (keys.size() > 1 || keys != key.pressed) {
        chords_.push_back({typed_.size(), keys, key.pressed, key.gap, kept});
    }
    typed_ += keys;
    for (const char c : kept ? key.pressed : keys) {
        composer_.insert(c);
    }
    updateUI();
}

// The keys typed (up to one of them) as they went into the composition.
std::string Session::composedKeys(size_t end) const {
    const std::string keys = typed_.substr(0, end);
    std::string out;
    size_t at = 0;
    for (const auto &chord : chordsIn(keys, chords_)) {
        if (chord.kept) {
            out += keys.substr(at, chord.begin - at) + chord.pressed;
            at = chord.begin + chord.romaji.size();
        }
    }
    return out + keys.substr(at);
}

// Takes away the last of the keys typed. `pressed`: of a chord, too, the last that
// was pressed; else that is done only where its letters are shown.
void Session::dropLastKey(bool pressed) {
    chords_ = chordsIn(typed_, chords_);
    if (pressed && !chords_.empty() && hasN(typed_, chords_, chords_.size() - 1) &&
        chords_.back().begin + chords_.back().romaji.size() + 1 == typed_.size()) {
        chords_.back().romaji += 'n'; // (one of the two that were pressed for a ん)
        return;
    }
    if (chords_.empty() || chords_.back().begin + chords_.back().romaji.size() < typed_.size() ||
        (!pressed && !chords_.back().kept)) {
        typed_.pop_back();
        return;
    }
    TypedChord last = std::move(chords_.back());
    chords_.pop_back();
    typed_.resize(last.begin);
    last.pressed.pop_back();
    if (!last.pressed.empty()) {
        last.romaji = chordRomaji(last.pressed, config_.chordTable.get());
        typed_ += last.romaji;
        chords_.push_back(std::move(last));
    }
}

void Session::insertChar(char ch) {
    if (isEmpty()) {
        noteLine(ch);
    }
    beginTyping();
    // (In a table of the user's ":" may be a kana, such as ー in AZIK, which
    // comes after another, or after keys still to make one.)
    const bool colonIsKana = [&] {
        if (!config_.romajiTable || !config_.romajiTable->accepts(':') || composer_.alphaMode()) {
            return false;
        }
        const std::u32string text = composer_.displayText();
        const size_t cursor = std::min(composer_.displayCursor(), text.size());
        return cursor > 0 && (isKana(text[cursor - 1]) || isAsciiLetter(text[cursor - 1]));
    }();
    if (ch == ':' && config_.enableEmojiShortcodes && !colonIsKana && !edited_) {
        if (shortcodeMode_) {
            // The closing ":": an exact code becomes its emoji.
            const size_t length = shortcodeLength();
            const std::u32string text = composer_.displayText();
            const size_t cursor = std::min(composer_.displayCursor(), text.size());
            if (length >= 2) {
                const std::string code = toU8(text.substr(cursor - length + 1, length - 1));
                if (closeShortcode(code, length)) {
                    endShortcode();
                    updateUI();
                    return;
                }
            }
            // No code: the ":" as it is (not ー of the romaji table).
            typed_ += ch;
            composer_.insert(ch);
            endShortcode();
            updateUI();
            return;
        } else {
            if (startsShortcode() && !endsInWord()) {
                settleWords(); // (what is typed of a code is not looked at)
                alphaBeforeShortcode_ = composer_.alphaMode();
                composer_.setAlphaMode(true);
                composer_.insert(ch);
                shortcodeMode_ = true;
                updateUI();
                return;
            }
        }
    }
    // Shift+letter (an upper-case letter) starts an English word: letters are
    // kept as typed until Space ends it.
    if (isCapital(ch) && !takesCapitals()) {
        composer_.setAlphaMode(true);
    }
    typed_ += ch;
    composer_.insert(ch);
    if (ch == '=') {
        takeBackBrackets();
    }
    updateUI();
}

std::shared_ptr<const RomajiTable> Session::romajiTable() const {
    return config_.symbolTable   ? config_.symbolTable
           : config_.romajiTable ? config_.romajiTable
           : config_.keepRepeats ? RomajiTable::standardKeepingRepeats()
                                 : nullptr;
}

// Whether the keys typed make the reading, with the table as it is in its file, too (what
// corrects them knows no other): not with ／ for the key of ・.
bool Session::typedMakes(const std::u32string &kana) const {
    return kanaTyped() == kana &&
           (!config_.symbolTable ||
            readingOf(composedKeys(), config_.romajiTable, config_.keepTyped) == kana);
}

std::u32string Session::kanaOfKeys(std::string_view keys) const {
    return readingOf(keys, romajiTable(), config_.keepTyped);
}

// Letters left as they were typed for being repeated (wwww): no slip.
bool Session::hasRepeats() const {
    if (!config_.keepRepeats) {
        return false;
    }
    const std::u32string kana = composer_.kana();
    return std::adjacent_find(kana.begin(), kana.end(), [](char32_t a, char32_t b) {
               return a == b && isAsciiLetter(a);
           }) != kana.end();
}

void Session::tryCorrectKeyShift() {
    keyShiftTyped_.clear();
    englishTyped_.clear();
    englishToo_.clear();
    // An English word typed with kana on (hello: へっぉ): offered as typed.
    constexpr size_t kMaxEnglishRank = 20000;
    const std::string pressed = pressedKeys();
    const bool letters =
        pressed.size() >= 2 && std::all_of(pressed.begin(), pressed.end(), [](char c) {
            return c >= 'a' && c <= 'z';
        });
    if (goesOn()) {
        return; // (the keys are looked at as those of English)
    }
    if (findsEnglish() && letters && !typedEdited_ && !config_.kanaInput &&
        !config_.thumbShift && !composer_.alphaMode() &&
        kanaTyped() == composer_.kana() && !isNaturalReading(composer_.kana())) {
        if (const auto rank = host_.englishRank(pressed); rank && *rank < kMaxEnglishRank) {
            englishTyped_ = pressed;
            return; // (not a key shift)
        } else if (rank) {
            return; // (a rare one, neither: it is looked for with the others)
        }
    } else if (findsEnglish() && letters && pressed.size() >= 3 && !typedEdited_ && !config_.kanaInput &&
               !config_.thumbShift && !composer_.alphaMode() && kanaTyped() == composer_.kana()) {
        constexpr size_t kMaxKanaRank = 20000;
        if (const auto rank = host_.englishRank(pressed); rank && *rank < kMaxKanaRank) {
            englishToo_ = pressed;
        }
    }
    // (In a table like AZIK most keys make kana, whatever they are.)
    if (!config_.correctKeyShift || config_.chordInput || config_.kanaInput ||
        (config_.romajiTable && config_.romajiTable->standsAlone()) ||
        typed_.empty() || composer_.alphaMode() || hasRepeats() ||
        (findsEnglish() && isShortEnglish(pressed))) {
        return;
    }
    // The keys typed must still make the whole composition (no editing since).
    if (typedEdited_ || !typedMakes(composer_.kana())) {
        return;
    }
    if (config_.keepTyped &&
        isWholeToken(typed_, [this](const std::string &word) { return host_.englishRank(word); })) {
        return; // npmjs.com
    }
    if (auto corrected = correctKeyShift(typed_, config_.romajiTable)) {
        composer_.clear();
        composer_.insertLiteral(*corrected);
        keyShiftTyped_ = typed_;
        typed_.clear();
        englishWords_.clear();
    }
}

void Session::convertTyped() {
    composer_.flush();
    tryCorrectKeyShift();
    if (!requestEnglish()) {
        startConversion(composer_.kana().size(), !isOnlyToken());
    }
}

// Whether the keys that made the composition are known, for the English words
// and the tokens among them.
bool Session::mayTypeWords() const {
    return (findsEnglish() || config_.keepTyped) && !config_.kanaInput &&
           !config_.thumbShift && !typed_.empty() &&
           !composer_.alphaMode() &&
           (goesOn() || std::none_of(typed_.begin(), typed_.end(), isCapital)) &&
           kanaTyped() == composer_.kana();
}

// Whether there may be some, for the kana that the keys make.
bool Session::mayHaveWords(std::u32string_view kana, bool typing) const {
    if (goesOn()) {
        return true;
    }
    const PressedKeys pressed(typed_, chords_);
    if (config_.romajiTable && config_.romajiTable->standsAlone()) {
        return config_.keepTyped && mayHaveToken(pressed.keys()); // (.cpp is kana in AZIK)
    }
    return (findsEnglish() || mayHaveToken(pressed.keys())) &&
           (mayHaveEnglish(kana) || (config_.keepTyped && showsToken(pressed)) ||
            (findsEnglish() && mayHideWord(pressed.keys(), typing, [this](const std::string &word) {
                 return host_.englishRank(word);
             })));
}

TypedKeys Session::typedKeys() const {
    TypedKeys out = typed_;
    out.tableId = config_.romajiTable ? config_.romajiTable->id() : 0;
    out.chorded = config_.chordInput;
    out.chords = chordsIn(typed_, chords_);
    return out;
}

// The keys as they were pressed: those of chords, too.
std::string Session::pressedKeys() const { return PressedKeys(typed_, chords_).keys(); }

bool Session::isOnlyToken() const {
    const std::u32string token = composer_.token(), &kana = composer_.kana();
    if (!token.empty() && token == kana) {
        return true;
    }
    // (It is text once the caret was in it.)
    return config_.keepTyped && std::all_of(kana.begin(), kana.end(), isVisibleAscii) &&
           tokenWithin(toU8(kana), true) == size_t{0};
}

// The reading of the keys with the words that were found among them. (With
// another symbol for a key, as it is here. Empty: they are other keys.)
std::u32string Session::readingWithWords(const ConversionResult &result,
                                         std::string_view keys) const {
    if (!config_.symbolTable) {
        return result.kana;
    }
    std::u32string plain, own;
    const auto around = romajiAround(result.candidates, keys.substr(0, result.length));
    for (size_t i = 0; i < around.size(); ++i) {
        const std::u32string word = i > 0 ? toU32(result.candidates[i - 1]) : std::u32string();
        plain += word + readingOf(around[i], nullptr, config_.keepTyped);
        own += word + kanaOfKeys(around[i]);
    }
    return !around.empty() && plain == result.kana ? own : std::u32string();
}

// The romaji before, between and after the words that were found among the keys
// (the first of those typed). Empty: they are not there.
std::vector<std::string> Session::romajiAround(const std::vector<std::string> &words,
                                               std::string_view keys) const {
    const PressedKeys pressed(keys, chords_);
    std::vector<std::string> out;
    size_t from = 0;
    for (const auto &word : words) {
        const size_t at = pressed.keys().find(word, from);
        if (at == std::string::npos) {
            return {};
        }
        out.push_back(pressed.romaji(from, at));
        from = at + word.size();
    }
    out.push_back(pressed.romajiFrom(from));
    return out;
}

// All that was typed, with the words in it as they were pressed.
std::string
Session::typedWithWords(const std::vector<std::pair<std::string, std::string>> &words) const {
    std::vector<std::string> typed;
    for (const auto &word : words) {
        typed.push_back(word.first);
    }
    std::string out;
    const auto around = romajiAround(typed, typed_);
    for (size_t i = 0; i < around.size(); ++i) {
        out += (i > 0 ? typed[i - 1] : std::string()) + around[i];
    }
    return around.empty() ? pressedKeys() : out;
}

// Asks for the English words among the romaji (kyouhagithubnipushsuru), and for
// tokens, when there may be some. The conversion follows.
bool Session::requestEnglish() {
    if (!mayHaveWords(composer_.kana()) || !mayTypeWords()) {
        return false;
    }
    clearPrediction();
    cancelLive();
    ConversionRequest request;
    request.id = newRequestId();
    request.kind = RequestKind::English;
    request.kana = afterWords(typedKeys()).request();
    request.length = request.kana.size();
    request.useHistory = canLearn();
    englishId_ = pendingId_ = request.id; // keys typed meanwhile wait
    submit(std::move(request));
    updateUI();
    return true;
}

void Session::onEnglish(ConversionResult &result) {
    englishId_ = 0;
    pendingId_ = 0;
    // (With the words in it what is typed is another text than it was shown for.)
    const Live *live = liveShown();
    const std::optional<Live> seen = live ? std::optional(*live) : std::nullopt;
    // (A server that does not know chords takes them for more keys.)
    const std::u32string reading = readAnswer(result, typed_, typed_.size());
    const auto &words = result.candidates;
    if (reading.empty()) {
        dropSpace(); // (what follows GitHub is Japanese)
    }
    if (!reading.empty()) {
        std::vector<std::pair<std::string, std::string>> found;
        for (size_t i = 0; i < words.size(); ++i) {
            found.emplace_back(words[i], result.learned[i]);
        }
        const std::string pressed = pressedKeys();
        const bool alone = words.size() == 1 && words.front() == pressed;
        if (alone) {
            englishTyped_ = pressed; // its kana may be what was meant all the same
        } else if (englishTyped_.empty()) {
            composer_.clear();
            composer_.insertLiteral(reading);
            keyShiftTyped_ = typedWithWords(found);
            typed_.clear();
        }
        if (alone || !keyShiftTyped_.empty()) {
            englishWords_ = std::move(found);
        }
    }
    const bool only = !englishTyped_.empty() && toU32(englishTyped_) == composer_.kana();
    startConversion(composer_.kana().size(), !only && !isOnlyToken(), seen ? &*seen : nullptr);
    if (pendingId_ == 0) {
        replayQueuedKeys(); // (an address: there is nothing to convert)
    }
}

// The text with the symbols of its numbers as they are typed elsewhere: 3・11 for
// 3/11. (Those of tokens stay.)
std::string Session::withKanaMarks(const std::string &text) const {
    const std::u32string plain = toU32(text);
    std::u32string out = plain;
    for (size_t i = 1; i + 1 < plain.size(); ++i) {
        if (plain[i] < 0x80 && isNumberKey(static_cast<char>(plain[i])) &&
            !isAsciiDigit(plain[i]) && isAsciiDigit(plain[i - 1]) && isAsciiDigit(plain[i + 1])) {
            const auto mark = readingOf(std::string(1, static_cast<char>(plain[i])), romajiTable());
            out[i] = mark.size() == 1 ? mark.front() : plain[i];
        }
    }
    keepTokens(plain, out);
    return toU8(out);
}

// The text with the English words in it as they are usually written.
std::string Session::withEnglishWritten(const std::string &text) const {
    std::string out;
    for (size_t i = 0; i < text.size();) {
        size_t end = i;
        for (const auto &[typed, written] : englishWords_) { // (github.com is no GitHub)
            if (isToken(typed) && text.compare(i, typed.size(), typed) == 0) {
                end = std::max(end, i + typed.size());
            }
        }
        if (end > i) {
            out += text.substr(i, end - i);
            i = end;
            continue;
        }
        while (end < text.size() && isAsciiLetter(static_cast<unsigned char>(text[end]))) {
            ++end;
        }
        if (end == i) {
            out += text[i++];
            continue;
        }
        const std::string word = text.substr(i, end - i);
        const auto it = std::find_if(englishWords_.begin(), englishWords_.end(),
                                     [&word](const auto &known) { return known.first == word; });
        out += it == englishWords_.end() ? word : it->second;
        i = end;
    }
    return out;
}

bool Session::handleInputKey(const Key &key) {
    auto &c = composer_;
    using S = Key::Sym;

    if (nextSelected_ >= 0) {
        return handleNextSelectKey(key);
    }
    if (completionSelected_ >= 0) {
        return handleCompletionSelectKey(key);
    }
    if (const auto done = edited_ ? handleEditingKey(key) : std::nullopt) {
        return *done;
    }

    if (isEmpty()) {
        ownBracket_ = false;
        if (hasModifier(key)) {
            return false;
        }
        if (key.sym == S::Space && !key.shift && config_.fullWidthSpace && kanaMode_ != KanaMode::HalfKatakana) {
            commitText(followsEnglish() ? " " : "　", false);
            updateUI();
            return true;
        }
        return typeKey(key);
    }

    if (c.alphaMode() && key.sym == S::Space && !hasModifier(key)) {
        if (key.shift) {
            c.insertLiteral(U" "); // Shift+Space: a space inside English text
        } else {
            c.setAlphaMode(false); // Space ends the English word
            shortcodeMode_ = false;
        }
        updateUI();
        return true;
    }

    using A = KeyAction;
    const auto action = config_.keymap.lookup(key, KeyState::Input);
    if (!action) {
        const bool english = startsEnglish(key);
        if ((english || isColonOfWord(key)) && waitForWords(key)) {
            return true;
        }
        if (english) {
            settleWords(true); // helloWorld
        }
        if (edited_ || !goOnAfterCapital(key)) {
            typeKey(key);
        }
        return true; // swallow other keys while composing
    }
    switch (*action) {
    case A::Backspace:
        if (waitForWords(key)) {
            return true;
        }
        if (!eraseKeyOfWord()) {
            c.backspace();
            trimTyped();
        }
        leaveLead();
        break;
    case A::Delete: c.del(); break;
    case A::Left:
    case A::Home:
        if (waitForWords(key)) {
            return true;
        }
        settleWords();
        *action == A::Left ? c.moveLeft() : c.moveHome();
        break;
    case A::Right: c.moveRight(); break;
    case A::End: c.moveEnd(); break;
    case A::WordLeft:
    case A::WordRight:
    case A::DeleteWord: goByWord(key, *action); return true;
    case A::EditSelection: // of what it is converted to
        convertTyped();
        if (pendingId_ != 0) {
            queuedKeys_.push_front(key);
        } else if (mode_ == Mode::Conversion) {
            openCandidateMenu();
        }
        return true;
    case A::Translate: // the same
        if (!host_.canTranslate()) {
            translateCandidate(key); // (which tells)
            return true;
        }
        convertTyped();
        if (pendingId_ != 0) {
            queuedKeys_.push_front(key);
        } else if (mode_ == Mode::Conversion) {
            translateCandidate(key);
        }
        return true;
    case A::Cancel:
        if (!restoreReconverted()) {
            clear();
        }
        break;
    case A::Commit:
        if (!waitForLive(key)) {
            commitAll();
        }
        return true;
    case A::Predict:
        if (!completions_.empty()) {
            completionSelected_ = 0;
            updateUI();
            return true;
        }
        if (config_.enablePrediction) {
            const bool words = liveId_ != 0 && !liveNext_.keys.empty(); // (githu, and b)
            if (!words && !suggestions_.empty() && suggestionKana_ == c.fixedKana()) {
                selectSuggestions();
                return true;
            }
            if (liveId_ != 0) { // (the predictions are asked for after it)
                keepForLive(key);
                return true;
            }
            if (predictionId_ != 0 && requestedKana_ == c.fixedKana()) {
                // Wait for the running prediction; keys typed meanwhile are queued.
                pendingId_ = predictionId_;
                updateUI();
                return true;
            }
        }
        convertTyped();
        return true;
    case A::Convert:
        if (key.sym == S::Space && (commitLineMark() || endWord())) {
            return true;
        }
        if (key.sym == S::Space && mayTypeWords()) {
            const std::string pressed = pressedKeys();
            convertTyped();
            spaceTyped_ = pressed;
        } else {
            convertTyped();
        }
        return true;
    case A::FixCommit:
        if (takeMeant() || takeRival()) {
            updateUI();
        }
        return true;
    case A::Hiragana: selectVariant(0); return true;
    case A::Katakana: selectVariant(1); return true;
    case A::HalfKatakana: selectVariant(2); return true;
    case A::FullAlpha: selectAlpha(true); return true;
    case A::HalfAlpha: selectAlpha(false); return true;
    default: return true;
    }
    if (isEmpty()) {
        clear();
    }
    updateUI();
    return true;
}

bool Session::handleConversionKey(const Key &key) {
    const int total = static_cast<int>(candidates_.size());
    const int pageSize = std::max(config_.pageSize, 1);
    const size_t kanaLength = composer_.kana().size();

    // (In kana input the digits of the main keyboard type kana.)
    // 0 is the tenth, on pages that have so many.
    if (const char ch = printableAscii(key); ch >= '0' && ch <= '9' && kanaOf(key) == 0) {
        const int digit = ch == '0' ? 9 : ch - '1';
        const int index = (selected_ / pageSize) * pageSize + digit;
        if (index < total && digit < pageSize) {
            selectCandidate(index);
            return true;
        }
    }

    using A = KeyAction;
    const auto action = config_.keymap.lookup(key, KeyState::Conversion);
    if (!action) {
        if (printableAscii(key) != 0 || kanaOf(key) != 0) {
            if (goOnInEnglish(key)) {
                return true;
            }
            // Typing during conversion: commit everything, then start new input.
            commitAll();
            if (!waits(key)) {
                typeKey(key);
            }
        }
        return true;
    }
    switch (*action) {
    case A::PrevSegment:
    case A::NextSegment: {
        const bool next = *action == A::NextSegment;
        if (segments_.empty()) {
            if (!requestSegments(!next)) {
                stopConverting(!next);
            }
            return true;
        }
        const size_t count = segments_.size();
        if (count > 1) {
            storeSegment();
            activateSegment((active_ + (next ? 1 : count - 1)) % count);
        }
        return true;
    }
    case A::Shrink:
    case A::Expand: {
        if (!segments_.empty()) {
            moveBoundary(*action == A::Expand);
            return true;
        }
        size_t length = convLength_;
        if (*action == A::Shrink && length > 1) {
            --length;
        } else if (*action == A::Expand && length < kanaLength) {
            ++length;
        }
        if (length != convLength_) {
            startConversion(length);
        }
        return true;
    }
    case A::NextCandidate:
        if (total > 0) {
            selected_ = (selected_ + 1) % total;
        }
        updateUI();
        return true;
    case A::PrevCandidate:
        if (total > 0) {
            selected_ = (selected_ + total - 1) % total;
        }
        updateUI();
        return true;
    case A::NextPage:
        if (total > 0) {
            selected_ = std::min(total - 1, (selected_ / pageSize + 1) * pageSize);
        }
        updateUI();
        return true;
    case A::PrevPage:
        if (total > 0) {
            selected_ = std::max(0, (selected_ / pageSize - 1) * pageSize);
        }
        updateUI();
        return true;
    case A::Commit:
        commitSelected(true);
        return true;
    case A::Forget: forgetSelected(); return true;
    case A::Block: blockSelected(); return true;
    case A::Furigana: nextFurigana(); return true;
    case A::EditSelection: openCandidateMenu(); return true;
    case A::OneCharacter: openCharacters(); return true;
    case A::TranslateTo:
        from_ = From::Candidate;
        if (!openLanguages()) {
            from_ = From::Selection;
            host_.notify("ほかの言語にするには、PLaMo 3 Translate が要ります。Aster の設定画面で取得してください");
        }
        return true;
    case A::Translate: translateCandidate(key); return true;
    case A::Cancel:
    case A::Backspace:
        if (*action == A::Cancel && hasFurigana()) {
            clearFurigana();
            updateUI();
            return true;
        }
        if (!segments_.empty()) {
            *action == A::Cancel ? leaveSegments() : editSegment();
            return true;
        }
        if (*action == A::Cancel && restoreReconverted()) {
            updateUI();
            return true;
        }
        mode_ = Mode::Input;
        candidates_.clear();
        updateUI();
        return true;
    case A::Left:
    case A::Right:
        stopConverting(*action == A::Left);
        return true;
    case A::Hiragana: selectVariant(0); return true;
    case A::Katakana: selectVariant(1); return true;
    case A::HalfKatakana: selectVariant(2); return true;
    case A::FullAlpha: selectAlpha(true); return true;
    case A::HalfAlpha: selectAlpha(false); return true;
    default: return true;
    }
}

void Session::startConversion(size_t length, bool useModel, const Live *seen) {
    const std::u32string kana = composer_.kana();
    if (kana.empty()) {
        clear();
        updateUI();
        return;
    }
    length = std::clamp<size_t>(length, 1, kana.size());
    // (The live conversion may be another one than the first of those that are looked for now. One
    // word of English alone comes first by itself.)
    const Live *live = length != kana.size() ? nullptr : seen ? seen : liveShown();
    liveBeforeConversion_ =
        live && !live->plain && !live->guessed && live->word.empty() && live->reading == kana
            ? live->text
            : std::string();
    composer_.setAlphaMode(false);
    shortcodeMode_ = false;
    clearPrediction();
    liveId_ = 0; // superseded by this conversion
    liveNext_ = {};
    clearSegments();
    clearFurigana();
    beginCandidates(kana.substr(0, length), length == kana.size());
    convLength_ = length;
    distinguishCandidates();

    if (useModel) {
        ConversionRequest request;
        request.id = newRequestId();
        request.kana = kana;
        request.length = length;
        request.numCandidates = config_.numCandidates;
        request.condition = condition();
        request.useHistory = canLearn();
        pendingId_ = request.id;
        liveBeforeId_ = request.id;
        submit(std::move(request));
    } else {
        liveBeforeConversion_.clear();
    }
    updateUI();
}

// The candidates there are without converting, for a conversion of `reading`
// (`whole`: all that was typed).
void Session::beginCandidates(const std::u32string &reading, bool whole) {
    std::vector<std::string> candidates;
    auto add = [&candidates](const std::string &text) {
        if (!text.empty() &&
            std::find(candidates.begin(), candidates.end(), text) == candidates.end()) {
            candidates.push_back(text);
        }
    };
    add(toU8(reading));
    add(toU8(hiraganaToKatakana(reading)));
    add(toU8(toHalfWidth(reading)));
    add(toU8(toFullWidthAscii(reading)));
    // The keys as typed, when the reading was corrected for a key shift.
    if (whole && !keyShiftTyped_.empty()) {
        add(keyShiftTyped_);
    }
    if (whole && !englishTyped_.empty()) {
        std::erase(candidates, englishTyped_); // (an address is its own reading)
        candidates.insert(candidates.begin(), englishTyped_);
    }

    mode_ = Mode::Conversion;
    candidates_ = std::move(candidates);
    correctionId_ = 0;
    slip_.reset();
    corrected_.clear();
    learned_.clear();
    unlearned_.clear();
    elsewhere_.clear();
    candidateComments_.clear();
    if (whole && !keyShiftTyped_.empty()) {
        candidateComments_[keyShiftTyped_] = "入力どおり";
    }
    if (whole && !englishTyped_.empty()) {
        candidateComments_[englishTyped_] = isToken(englishTyped_) ? "入力どおり" : "英単語";
    }
    noMeaning_.clear();
    verbatim_.clear();
    if (whole && !englishTyped_.empty()) {
        verbatim_.insert(englishTyped_); // (as it was typed, not ｈｅｌｌｏ)
    }
    computed_.clear();
    forms_.clear();
    predicted_ = false;
    selected_ = 0;
}

Session::Converting Session::saveConverting() const {
    Converting state;
    state.candidates = candidates_;
    state.comments = candidateComments_;
    state.noMeaning = noMeaning_;
    state.verbatim = verbatim_;
    state.computed = computed_;
    state.forms = forms_;
    state.learned = learned_;
    state.unlearned = unlearned_;
    state.elsewhere = elsewhere_;
    state.corrected = corrected_;
    state.correctedReading = correctedReading_;
    state.english = englishTyped_;
    state.predicted = predicted_;
    state.selected = selected_;
    state.begin = convBegin_;
    state.length = convLength_;
    state.segments = segments_;
    state.active = active_;
    state.whole = whole_;
    return state;
}

void Session::restoreConverting(Converting state) {
    mode_ = Mode::Conversion;
    candidates_ = std::move(state.candidates);
    candidateComments_ = std::move(state.comments);
    noMeaning_ = std::move(state.noMeaning);
    verbatim_ = std::move(state.verbatim);
    computed_ = std::move(state.computed);
    forms_ = std::move(state.forms);
    learned_ = std::move(state.learned);
    unlearned_ = std::move(state.unlearned);
    elsewhere_ = std::move(state.elsewhere);
    corrected_ = std::move(state.corrected);
    correctedReading_ = std::move(state.correctedReading);
    englishTyped_ = std::move(state.english);
    predicted_ = state.predicted;
    selected_ = state.selected;
    convBegin_ = state.begin;
    convLength_ = state.length;
    segments_ = std::move(state.segments);
    active_ = state.active;
    whole_ = std::move(state.whole);
    distinguishCandidates(); // (in order already: only what is shown)
}

std::u32string Session::converted() const {
    return composer_.kana().substr(convBegin_, convLength_);
}

// Back to typing, the caret at the end or one character before it.
void Session::stopConverting(bool left) {
    mode_ = Mode::Input;
    candidates_.clear();
    clearSegments();
    if (left) {
        composer_.moveEnd();
        composer_.moveLeft();
    }
    updateUI();
}

void Session::clearSegments() {
    segments_.clear();
    active_ = 0;
    whole_.reset();
    convBegin_ = 0;
    segmentsId_ = 0;
    freshId_ = 0;
}

// (Segments keep them while the candidates of the active one are missing.)
bool Session::hasFurigana() const {
    return furigana_ >= 0 && mode_ == Mode::Conversion &&
           (!segments_.empty() ||
            (!candidates_.empty() && furiganaOf_ == candidates_[selected_]));
}

void Session::clearFurigana() {
    furigana_ = -1;
    furiganaOf_.clear();
    furiganaParts_.clear();
    furiganaId_ = 0;
}

// Adds the readings to what is selected, or writes them in the next way; after
// the last one, without again.
void Session::nextFurigana() {
    const int first = static_cast<int>(config_.furiganaStyle);
    if (hasFurigana()) {
        furigana_ = (furigana_ + 1) % kFuriganaStyles;
        if (furigana_ == first) {
            clearFurigana();
        }
        updateUI();
        return;
    }
    clearFurigana();
    if (!segments_.empty()) {
        furigana_ = first; // (their readings are known)
        updateUI();
        return;
    }
    const std::string &text = candidates_[selected_];
    const std::u32string plain = toU32(text);
    if (computed_.count(text) || verbatim_.count(text) || templates_.count(text) ||
        !hasKanji(plain)) {
        return;
    }
    correctionId_ = 0; // superseded
    if (predicted_) {
        // What was typed may be only the start of how it reads.
        ConversionRequest request;
        request.id = newRequestId();
        request.kind = RequestKind::Reading;
        request.kana = plain;
        request.length = plain.size();
        request.useHistory = canLearn();
        furiganaId_ = pendingId_ = request.id; // keys typed meanwhile wait
        submit(std::move(request));
        updateUI();
        return;
    }
    requestFurigana(!corrected_.empty() && text == corrected_ ? toU32(correctedReading_)
                                                              : converted());
}

// Asks for the segments of the candidate, to tell which kanji read what.
void Session::requestFurigana(const std::u32string &reading) {
    const std::string &text = candidates_[selected_];
    furiganaParts_ = {{text, reading}}; // (if it cannot be taken apart)
    ConversionRequest request;
    request.id = newRequestId();
    request.kind = RequestKind::Segments;
    request.kana = reading + kSegmentsSeparator + toU32(text);
    request.length = request.kana.size();
    request.useHistory = false;
    furiganaId_ = pendingId_ = request.id;
    submit(std::move(request));
    updateUI();
}

void Session::onFurigana(const ConversionResult &result) {
    furiganaId_ = 0;
    pendingId_ = 0;
    const std::string text = candidates_[selected_];
    if (furiganaParts_.empty()) { // it was asked how a prediction reads
        if (result.kind == RequestKind::Reading && !result.candidates.empty() &&
            !result.candidates[0].empty()) {
            requestFurigana(toU32(result.candidates[0]));
            return;
        }
        notice_ = "読みが分かりません";
        updateUI();
        replayQueuedKeys();
        return;
    }
    if (result.kind == RequestKind::Segments &&
        result.candidates.size() == result.learned.size()) {
        std::string texts;
        std::u32string readings;
        std::vector<std::pair<std::string, std::u32string>> parts;
        for (size_t i = 0; i < result.candidates.size(); ++i) {
            texts += result.candidates[i];
            parts.emplace_back(result.candidates[i], toU32(result.learned[i]));
            readings += parts.back().second;
        }
        if (texts == text && readings == furiganaParts_[0].second) {
            furiganaParts_ = std::move(parts);
        }
    }
    furiganaOf_ = text;
    furigana_ = static_cast<int>(config_.furiganaStyle);
    updateUI();
    replayQueuedKeys();
}

// `asIs`: not in the width that is set.
std::string Session::withFurigana(const std::string &text, const std::u32string &reading,
                                  bool asIs) const {
    const auto style = static_cast<FuriganaStyle>(furigana_);
    std::string out;
    for (const auto &part : splitFurigana(toU32(text), reading)) {
        const std::string piece = asIs ? toU8(part.text) : shown(toU8(part.text), reading);
        out = joined(out, part.reading.empty()
                              ? writePlain(piece, style)
                              : writeFurigana(piece, toU8(part.reading), style));
    }
    return out;
}

std::string Session::shownSelected() const {
    const std::string &text = candidates_[selected_];
    if (!hasFurigana()) {
        return shown(text);
    }
    if (!segments_.empty()) {
        return computed_.count(text) || verbatim_.count(text) || templates_.count(text)
                   ? writePlain(shown(text), static_cast<FuriganaStyle>(furigana_))
                   : withFurigana(text, converted(), distinct_.count(text) > 0);
    }
    std::string out;
    for (const auto &[part, reading] : furiganaParts_) {
        out = joined(out, withFurigana(part, reading, distinct_.count(text) > 0));
    }
    return out;
}

std::string Session::shownSegment(const Segment &segment) const {
    if (!hasFurigana() || segment.fresh) {
        return segment.shown;
    }
    return segment.computed || segment.symbol || templates_.count(segment.text)
               ? writePlain(segment.shown, static_cast<FuriganaStyle>(furigana_))
               : withFurigana(segment.text, segment.reading, segment.asIs);
}

// Takes the selected candidate apart into segments. False: it is none of what
// was typed (a date, an emoji).
bool Session::requestSegments(bool last) {
    const std::string text = candidates_[selected_];
    const std::u32string kana = composer_.kana();
    if (computed_.count(text) || verbatim_.count(text) || templates_.count(text)) {
        return false;
    }
    if (!hasFurigana()) {
        clearFurigana(); // (another candidate has them)
    }
    correctionId_ = 0; // superseded
    if (convLength_ < kana.size()) {
        goOnToRest();
        return true;
    }
    const bool corrected = !corrected_.empty() && text == corrected_;
    ConversionRequest request;
    request.id = newRequestId();
    request.kind = RequestKind::Segments;
    request.kana = (corrected ? toU32(correctedReading_) : kana) + kSegmentsSeparator + toU32(text);
    request.length = request.kana.size();
    request.useHistory = false;
    segmentsId_ = pendingId_ = request.id; // keys typed meanwhile wait
    segmentsLast_ = last;
    submit(std::move(request));
    updateUI();
    return true;
}

// The start of what was typed was converted on its own: that is one segment, and the rest is next.
void Session::goOnToRest() {
    const std::string text = candidates_[selected_];
    const std::u32string kana = composer_.kana(), rest = kana.substr(convLength_);
    auto whole = std::make_shared<Converting>(saveConverting());
    Segment first{kana.substr(0, convLength_), text, shown(text), {}};
    first.chosen = true;
    first.known = std::find(learned_.begin(), learned_.end(), text) != learned_.end();
    segments_ = {std::move(first), {rest, toU8(rest), styledAfter(text, toU8(rest)), {}, true}};
    whole_ = std::move(whole);
    activateSegment(1);
}

void Session::onSegments(const ConversionResult &result) {
    segmentsId_ = 0;
    pendingId_ = 0;
    const std::string text = candidates_[selected_];
    const bool corrected = !corrected_.empty() && text == corrected_;
    const std::string reading = corrected ? correctedReading_ : toU8(composer_.kana());
    const bool asIs = distinct_.count(text) > 0; // ３個, chosen beside 3個
    std::string texts, readings;
    std::vector<Segment> segments;
    if (result.kind == RequestKind::Segments &&
        result.candidates.size() == result.learned.size()) {
        for (size_t i = 0; i < result.candidates.size(); ++i) {
            const std::string &part = result.candidates[i];
            const std::u32string kana = toU32(result.learned[i]);
            if (part.empty() || kana.empty()) {
                segments.clear();
                break;
            }
            texts += part;
            readings += result.learned[i];
            segments.push_back({kana, part, asIs ? part : shown(part, kana), part});
            segments.back().asIs = asIs;
        }
    }
    if (segments.size() < 2 || texts != text || readings != reading) {
        stopConverting(segmentsLast_); // one word, or an older server
        replayQueuedKeys();
        return;
    }
    std::shared_ptr<Converting> whole;
    if (corrected) {
        // What was meant takes the place of what was typed.
        composer_.clear();
        composer_.insertLiteral(toU32(reading));
        typed_.clear();
    } else {
        whole = std::make_shared<Converting>(saveConverting());
    }
    segments_ = std::move(segments);
    whole_ = std::move(whole);
    activateSegment(segmentsLast_ ? segments_.size() - 1 : 0);
}

// Back to the conversion of the whole.
void Session::leaveSegments() {
    const auto whole = whole_;
    clearSegments();
    if (whole) {
        restoreConverting(*whole);
        updateUI();
    } else {
        startConversion(composer_.kana().size());
    }
}

// Shows the candidates of a segment.
void Session::activateSegment(size_t index) {
    active_ = index;
    convBegin_ = 0;
    for (size_t i = 0; i < index; ++i) {
        convBegin_ += segments_[i].reading.size();
    }
    const std::u32string reading = segments_[index].reading;
    convLength_ = reading.size();
    beginCandidates(reading, reading.size() == composer_.kana().size());
    distinguishCandidates();
    ConversionRequest request;
    request.id = newRequestId();
    request.kana = reading;
    request.length = reading.size();
    request.numCandidates = config_.numCandidates;
    request.condition = segmentCondition(index);
    request.useHistory = canLearn();
    activeId_ = pendingId_ = request.id;
    submit(std::move(request));
    updateUI();
}

// Keeps what is selected for the active segment.
void Session::storeSegment() {
    if (segments_.empty() || pendingId_ != 0 || candidates_.empty()) {
        return;
    }
    Segment &segment = segments_[active_];
    segment.text = candidates_[selected_];
    segment.shown = shown(segment.text);
    segment.chosen = segment.text != segment.initial;
    segment.computed = computed_.count(segment.text) > 0;
    const auto form = forms_.find(segment.text);
    segment.form = form != forms_.end() ? form->second : Form();
    segment.symbol = verbatim_.count(segment.text) > 0;
    segment.emoji = isEmoji(segment.text);
    segment.asIs = distinct_.count(segment.text) > 0;
    segment.known =
        std::find(learned_.begin(), learned_.end(), segment.text) != learned_.end();
}

// Takes a character of the next segment, or gives it one.
void Session::moveBoundary(bool expand) {
    storeSegment();
    const size_t next = active_ + 1;
    if (expand ? next >= segments_.size() : segments_[active_].reading.size() < 2) {
        if (!convertFresh()) {
            updateUI();
        }
        return;
    }
    auto cutAnew = [this](Segment &segment, std::u32string reading) {
        const std::string text = toU8(reading);
        segment = {std::move(reading), text, styled(text), {}, true};
    };
    if (next >= segments_.size()) {
        segments_.emplace_back();
    }
    std::u32string reading = segments_[active_].reading, rest = segments_[next].reading;
    if (expand) {
        reading += rest.front();
        rest.erase(0, 1);
    } else {
        rest.insert(rest.begin(), reading.back());
        reading.pop_back();
    }
    cutAnew(segments_[active_], std::move(reading));
    if (rest.empty()) {
        segments_.erase(segments_.begin() + static_cast<std::ptrdiff_t>(next));
    } else {
        cutAnew(segments_[next], std::move(rest));
    }
    activateSegment(active_);
}

// Converts a segment that was cut anew, other than the active one. False:
// there is none, or the boundary is about to move again.
bool Session::convertFresh() {
    if (!queuedKeys_.empty()) {
        const auto next = config_.keymap.lookup(queuedKeys_.front(), KeyState::Conversion);
        if (next == KeyAction::Shrink || next == KeyAction::Expand) {
            return false;
        }
    }
    for (size_t i = 0; i < segments_.size(); ++i) {
        if (i == active_ || !segments_[i].fresh) {
            continue;
        }
        ConversionRequest request;
        request.id = newRequestId();
        request.kana = segments_[i].reading;
        request.length = request.kana.size();
        request.numCandidates = config_.numCandidates;
        request.condition = segmentCondition(i);
        request.useHistory = canLearn();
        fresh_ = i;
        freshId_ = pendingId_ = request.id; // keys typed meanwhile wait
        submit(std::move(request));
        updateUI();
        return true;
    }
    return false;
}

void Session::onFresh(ConversionResult &result) {
    freshId_ = 0;
    pendingId_ = 0;
    if (fresh_ < segments_.size()) {
        Segment &segment = segments_[fresh_];
        segment.fresh = false;
        if (const std::string first = firstOf(result); !first.empty()) {
            segment.text = first;
            segment.shown = shown(first, segment.reading);
        }
    }
    if (convertFresh()) {
        return;
    }
    updateUI();
    replayQueuedKeys();
}

// Commits all of them.
void Session::commitSegments(bool learned) {
    storeSegment();
    std::string text, display;
    bool computed = false, phrase = false;
    for (const auto &segment : segments_) {
        text += segment.text;
        display = joined(display, shownSegment(segment));
        computed = computed || segment.computed;
        phrase = phrase || templates_.count(segment.text) > 0;
    }
    if (learned && canLearn() && pendingId_ == 0) {
        auto record = [this](const std::string &reading, const std::string &stored, bool known) {
            backend_.record(reading, stored);
            if (!known) {
                learning_.push_back({reading, stored}); // forgotten if taken back
            }
        };
        for (const auto &segment : segments_) {
            if (segment.chosen) {
                noteForm(segment.form);
            }
            if (segment.chosen && !segment.computed) {
                record(toU8(segment.reading), asStored(segment.text), segment.known);
            }
        }
        if (!computed && !phrase && segments_.size() > 1) {
            const bool known = whole_ && std::find(whole_->learned.begin(), whole_->learned.end(),
                                                   text) != whole_->learned.end();
            record(toU8(composer_.kana()), text, known);
        }
    }
    display = afterCaret(display);
    noteEmoji(text);
    auto undo = undoFor(text, display);
    if (undo) {
        undo->computed = computed;
        undo->predicted = false;
        if (pendingId_ != 0 || undo->state.candidates.empty()) {
            undo->pieces = true; // (no candidates yet: converted again)
        }
    }
    if (startFill(display, undo)) {
        return;
    }
    clear();
    commitText(display, true);
    keepUndo(std::move(undo));
    updateUI();
}

// The keys that typed a part of the reading, if they are known: the likeliest
// first, if they are chords (の may be "on").
std::vector<std::string> Session::typedFor(size_t begin, size_t length) const {
    const std::u32string kana = composer_.kana();
    if (typed_.empty() || kanaTyped() != kana) {
        return {};
    }
    // (The keys are cut where both sides still read as their kana.)
    auto cut = [&](size_t at, size_t from) -> std::optional<size_t> {
        if (at == 0) {
            return 0;
        }
        if (at == kana.size()) {
            return typed_.size();
        }
        for (size_t i = from; i <= typed_.size(); ++i) {
            if (kanaOfKeys(typed_.substr(0, i)) == kana.substr(0, at) &&
                kanaOfKeys(typed_.substr(i)) == kana.substr(at)) {
                return i;
            }
        }
        return std::nullopt;
    };
    const auto first = cut(begin, 0);
    const auto last = first ? cut(begin + length, *first) : std::nullopt;
    if (!last) {
        return {};
    }
    std::vector<std::string> out{typed_.substr(*first, *last - *first)};
    const PressedKeys pressed(typed_, chords_);
    const auto from = pressed.pressedAt(*first);
    const auto to = pressed.pressedAt(*last);
    if (from && to && pressed.keys().substr(*from, *to - *from) != out.front()) {
        out.insert(isNaturalReading(kana.substr(begin, length)) ? out.end() : out.begin(),
                   pressed.keys().substr(*from, *to - *from));
    }
    return out;
}

// After a deletion: the keys that still make what is left, if those before
// some point do (kyoo, less the last: kyo).
void Session::trimTyped() {
    const std::u32string kana = composer_.kana();
    const std::string typed = typed_;
    const std::vector<TypedChord> chords = chords_;
    while (!typed_.empty() && kanaTyped() != kana) {
        dropLastKey(false);
    }
    if (kanaTyped() == kana) {
        typedEdited_ = true;
        // The letters before the one that was deleted go on with the keys that
        // follow (kz, BackSpace, a: か).
        Composer again = composer_;
        retype(again);
        if (!composer_.alphaMode() && again.displayText() == composer_.displayText() &&
            again.displayCursor() == composer_.displayCursor()) {
            composer_ = std::move(again);
        }
        return;
    }
    typed_ = typed;
    chords_ = chords;
    // A part of what the last keys made is left (ちょっと, きゃ): as if it had been
    // typed by itself. The words before it are found still, and the one that a space ended
    // stays as it is.
    const auto table = romajiTable();
    const size_t lead = std::min(lead_, typed_.size());
    const std::string before = typed_.substr(0, lead);
    if (!kana.starts_with(toU32(before))) {
        return;
    }
    const std::u32string rest = kana.substr(toU32(before).size());
    for (size_t length = typed_.size(); length-- > lead;) {
        std::string keys = typed_.substr(lead, length - lead);
        if (const std::u32string made = kanaOfKeys(keys); rest.compare(0, made.size(), made) == 0) {
            keys += (table ? *table : RomajiTable::standard()).keysFor(rest.substr(made.size()));
            if (kanaOfKeys(keys) == rest) {
                typed_ = before + keys;
                typedEdited_ = true;
            }
            return;
        }
    }
}

void Session::forgetSelected() {
    const std::string text = candidates_[selected_];
    const auto it = std::find(learned_.begin(), learned_.end(), text);
    if (it == learned_.end()) {
        return;
    }
    backend_.forget(toU8(converted()), asStored(text));
    learned_.erase(it);
    // The list as it would be had it never been learned.
    std::vector<std::string> candidates = learnedFirst();
    auto add = [&candidates](const std::string &cand) {
        if (std::find(candidates.begin(), candidates.end(), cand) == candidates.end()) {
            candidates.push_back(cand);
        }
    };
    std::for_each(unlearned_.begin(), unlearned_.end(), add);
    for (const auto &cand : candidates_) {
        if (cand != text) {
            add(cand);
        }
    }
    candidates_ = std::move(candidates);
    distinguishCandidates();
    selected_ = std::min(selected_, static_cast<int>(candidates_.size()) - 1);
    clearLive(); // it may have been what was shown
    notice_ = "学習を削除しました";
    updateUI();
}

void Session::removeBlocked(std::vector<std::string> &texts, const std::string &reading,
                            bool prediction) {
    BlockList *list = host_.blockList();
    if (!list || list->entries().empty()) {
        return;
    }
    std::erase_if(texts, [&](const std::string &text) {
        if (text == reading) {
            return false; // (the reading itself is always there)
        }
        for (const std::string *form : {&text, &asStored(text)}) {
            if (prediction ? list->blocksPrefix(reading, *form) : list->blocks(reading, *form)) {
                return true;
            }
        }
        return false;
    });
}

// Never shows the selected candidate again for this reading (the file is
// shared by every application, and edited by the user to take it back).
void Session::blockSelected() {
    const std::string text = candidates_[selected_];
    const std::string reading = toU8(converted());
    BlockList *list = host_.blockList();
    if (text == reading) {
        notice_ = "読みと同じ候補は消せません";
    } else if (!list || !list->add(reading, asStored(text))) {
        notice_ = "候補を消せませんでした";
    } else {
        if (const auto it = std::find(learned_.begin(), learned_.end(), text); it != learned_.end()) {
            backend_.forget(reading, asStored(text));
            learned_.erase(it);
        }
        std::erase(unlearned_, text);
        candidates_.erase(candidates_.begin() + selected_);
        selected_ = std::min(selected_, static_cast<int>(candidates_.size()) - 1);
        clearLive(); // it may have been what was shown
        notice_ = "この候補を今後出しません";
    }
    updateUI();
}

void Session::selectVariant(int variant) {
    if (mode_ != Mode::Conversion) {
        keyShiftTyped_.clear(); // of a conversion before
        englishTyped_.clear();
        composer_.flush();
        startConversion(composer_.kana().size(), false);
    }
    const std::u32string reading = converted();
    std::string target;
    switch (variant) {
    case 0: target = toU8(reading); break;
    case 1: target = toU8(hiraganaToKatakana(reading)); break;
    default: target = toU8(toHalfWidth(reading)); break;
    }
    auto it = std::find(candidates_.begin(), candidates_.end(), target);
    if (it == candidates_.end()) { // (？ that is shown as ? looks the same)
        it = std::find_if(candidates_.begin(), candidates_.end(),
                          [&](const std::string &text) { return shown(text) == shown(target); });
    }
    if (it == candidates_.end()) {
        candidates_.push_back(target);
        it = candidates_.end() - 1;
    }
    selected_ = static_cast<int>(it - candidates_.begin());
    updateUI();
}

// The keys as typed (きょう: kyou), in upper case and with a capital when
// asked again. When they are not known (edited since, or a part of what was
// typed), the letters in the reading.
void Session::selectAlpha(bool fullWidth) {
    const bool first = mode_ != Mode::Conversion;
    if (first) {
        keyShiftTyped_.clear(); // of a conversion before
        englishTyped_.clear();
        composer_.flush();
        startConversion(composer_.kana().size(), false);
    }
    const std::u32string reading = converted();
    const bool whole = reading.size() == composer_.kana().size();
    std::vector<std::string> keys = whole && !keyShiftTyped_.empty()
                                        ? std::vector<std::string>{keyShiftTyped_}
                                        : typedFor(convBegin_, convLength_);
    if (keys.empty()) {
        keys = {toU8(reading)};
    }
    std::vector<std::string> forms;
    for (size_t i = 0; i < 4 * keys.size(); ++i) {
        std::string text = keys[i / 4];
        const size_t form = i % 4; // as typed, UPPER, Capital, lower
        bool initial = true;
        for (char &c : text) {
            const auto u = static_cast<unsigned char>(c);
            if (u < 0x80 && std::isalpha(u)) {
                if (form != 0) {
                    const bool upper = form == 1 || (form == 2 && initial);
                    c = static_cast<char>(upper ? std::toupper(u) : std::tolower(u));
                }
                initial = false;
            }
        }
        if (fullWidth) {
            text = toU8(toFullWidthAscii(toU32(text)));
        }
        if (std::find(forms.begin(), forms.end(), text) == forms.end()) {
            forms.push_back(std::move(text));
        }
    }
    const auto at = first ? forms.end()
                          : std::find_if(forms.begin(), forms.end(), [this](const auto &form) {
                                const std::string &now = candidates_[selected_];
                                return form == now || form == shown(now);
                            });
    const std::string target =
        at == forms.end() || at + 1 == forms.end() ? forms.front() : *(at + 1);
    // (By how they look: with ． for 。 the latter is there already.)
    auto it = std::find_if(candidates_.begin(), candidates_.end(),
                           [&](const std::string &text) { return shown(text) == target; });
    if (it == candidates_.end()) {
        it = std::find(candidates_.begin(), candidates_.end(), target);
    }
    if (it == candidates_.end()) {
        candidates_.push_back(target);
        it = candidates_.end() - 1;
        verbatim_.insert(target); // (the width was asked for)
    }
    if (target != toU8(reading) && keys.front() != toU8(reading)) {
        computed_.insert(target); // learned, it would come before what きょう means
    }
    selected_ = static_cast<int>(it - candidates_.begin());
    updateUI();
}

void Session::selectCandidate(int index) {
    if (fill_) {
        endFill(static_cast<int>(fill_->selectCandidate(index)));
        return;
    }
    joined_.reset();
    thumbs_.forgetKey();
    added_.reset();
    if (menu_) {
        if (index >= 0 && static_cast<size_t>(index) < menu_->size()) {
            chooseFromMenu(static_cast<size_t>(index));
        }
        return;
    }
    if (proof_) {
        if (proof_->at < proof_->words.size() && (index == 0 || index == 1)) {
            chooseWord(index == 0);
        }
        return;
    }
    if (assist_) {
        if (!assist_->lines.empty()) {
            takeAssisted();
        }
        return;
    }
    if (index >= 0 && index < static_cast<int>(next_.size())) {
        commitNext(index);
        return;
    }
    if (mode_ == Mode::Input && pendingId_ == 0 && index >= 0 &&
        index < static_cast<int>(completions_.size())) {
        acceptCompletion(index);
        return;
    }
    if (mode_ == Mode::Input && pendingId_ == 0 && index >= 0 &&
        index < static_cast<int>(suggestions_.size())) {
        const std::string text = suggestions_[index];
        learn(composer_.kana().size(), text); // as when chosen with Tab
        const std::string display = afterCaret(shown(text));
        auto undo = undoFor(text, display);
        if (undo) {
            undo->predicted = true;
        }
        if (startFill(display, undo)) {
            return;
        }
        clear();
        commitText(display, true);
        keepUndo(std::move(undo));
        updateUI();
        return;
    }
    if (mode_ != Mode::Conversion || pendingId_ != 0 || index < 0 ||
        index >= static_cast<int>(candidates_.size())) {
        return;
    }
    selected_ = index;
    if (!segments_.empty()) {
        storeSegment();
        if (active_ + 1 < segments_.size()) {
            activateSegment(active_ + 1);
        } else {
            updateUI(); // the last one: Enter commits them all
        }
        return;
    }
    commitSelected(true);
}

void Session::commitSelected(bool continueRest) {
    if (mode_ != Mode::Conversion || candidates_.empty()) {
        commitAll();
        return;
    }
    if (!segments_.empty()) {
        commitSegments();
        return;
    }
    const std::string text = candidates_[selected_];
    const size_t length = convLength_;
    if (length < composer_.kana().size() && hasBlanks(asStored(text))) {
        goOnToRest(); // (the blanks are filled in when all of it goes in)
        return;
    }
    const std::string display = afterCaret(shownSelected());
    learn(length, text);
    noteEmoji(text);
    std::optional<Undo> undo;
    if (length >= composer_.kana().size()) {
        undo = undoFor(text, display);
    } else {
        committed_.text += text;
        committed_.shown += display;
        committed_.kana += composer_.kana().substr(0, length);
        committed_.learned.insert(committed_.learned.end(), learning_.begin(), learning_.end());
        learning_.clear();
    }
    if (startFill(display, undo)) {
        return;
    }
    keyShiftTyped_.clear();
    englishTyped_.clear();
    reconverted_.clear(); // part of it is committed
    takenBack_.reset();
    const bool own = ownBracket_;
    commitText(display, true);
    composer_.eraseFront(length);
    ownBracket_ = own && !composer_.empty(); // (the bracket may be in the rest)
    candidates_.clear();
    mode_ = Mode::Input;
    if (!composer_.empty() && continueRest) {
        // Convert the remaining reading right away.
        startConversion(composer_.kana().size());
        return;
    }
    if (composer_.empty()) {
        clear();
        keepUndo(std::move(undo));
    }
    updateUI();
}

// Puts the selected candidate, or else what was just committed as a whole
// (a name converted piece by piece), into the user's dictionary.
bool Session::addWord() {
    const bool converting = mode_ == Mode::Conversion && !candidates_.empty();
    if ((!converting && !undo_) || host_.sensitive()) {
        return converting;
    }
    if (host_.trying()) {
        tellAddWord("試し打ちの欄では登録できません");
        return true;
    }
    if (!converting && undo_->kana.empty()) {
        tellAddWord(undo_->replaced.empty() ? "一覧から入れた文字列は登録できません"
                                            : "置き換えた文字列は登録できません");
        return true;
    }
    const std::string text = converting ? candidates_[selected_] : undo_->text;
    const std::string &corrected = converting ? corrected_ : undo_->state.corrected;
    const std::string reading =
        !corrected.empty() && text == corrected
            ? (converting ? correctedReading_ : undo_->state.correctedReading)
            : toU8(converting ? converted() : undo_->kana);
    // (A phrase with its marks, not today's date.)
    const auto &templates = converting ? templates_ : undo_->templates;
    const auto phrase = templates.find(text);
    std::string told;
    if (converting ? computed_.count(text) > 0 : undo_->computed) {
        told = "日付や計算の結果は登録できません";
    } else if (text == reading) {
        told = "読みと同じなので登録しません";
    } else {
        // (A phrase that was only a part of it is not among the templates: its
        // line breaks, at least, are kept as marks.)
        std::string word = phrase == templates.end() ? text : phrase->second;
        for (size_t at = 0; (at = word.find('\n', at)) != std::string::npos;) {
            word.replace(at, 1, "{br}");
        }
        newWord_ = {text, std::move(word), reading};
        const bool predicted = converting ? predicted_ : undo_->predicted;
        if (!predicted || phrase != templates.end()) {
            saveWord(reading);
            return true;
        }
        // きょ → 今日: きょう is how it reads.
        ConversionRequest request;
        request.id = newRequestId();
        request.kind = RequestKind::Reading;
        request.kana = toU32(text);
        request.length = request.kana.size();
        request.useHistory = false; // (learned as typed: きょ)
        newWordId_ = pendingId_ = request.id; // keys typed meanwhile wait
        submit(std::move(request));
        return true;
    }
    tellAddWord(told);
    return true;
}

void Session::tellAddWord(const std::string &told) {
    if (mode_ == Mode::Conversion) {
        notice_ = told;
        updateUI();
    } else {
        host_.notify(told);
    }
}

// Adds newWord_ to the user's dictionary.
void Session::saveWord(const std::string &reading) {
    const NewWord word = std::move(newWord_);
    newWord_ = {};
    backend_.addWord(reading, word.stored);
    added_ = {reading, word.stored};
    clearLive(); // (what is shown while typing may be another word for it)
    std::string shown = word.text; // (in one line)
    for (size_t at = 0; (at = shown.find('\n', at)) != std::string::npos;) {
        shown.replace(at, 1, "⏎");
    }
    tellAddWord("ユーザー辞書に登録しました: " + reading + " → " + shown +
                "（もう一度押すと、読みや品詞を直せます）");
}

void Session::onWordReading(const ConversionResult &result) {
    newWordId_ = 0;
    pendingId_ = 0;
    // What was typed, unless a reading that starts with it was found (one
    // equal to the text, ありがとうございます, would be of no use).
    std::string reading = newWord_.typed;
    if (result.kind == RequestKind::Reading && !result.candidates.empty()) {
        const std::string &whole = result.candidates.front();
        if (reading.empty() && whole == newWord_.text) {
            newWord_ = {};
            tellAddWord("読みと同じなので登録しません");
            replayQueuedKeys();
            return;
        }
        if (whole.compare(0, reading.size(), reading) == 0 && whole != newWord_.text) {
            reading = whole;
        }
    }
    if (reading.empty()) { // of a selected text
        newWord_ = {};
        tellAddWord("読みが分からないので登録できません");
    } else {
        saveWord(reading);
    }
    replayQueuedKeys();
}

// Adds the selected text, once its reading is found. False: none is.
bool Session::addSelected(const std::string &text) {
    if (text.empty() || composing()) {
        return false;
    }
    newWord_ = {text, text, {}};
    ConversionRequest request;
    request.id = newRequestId();
    request.kind = RequestKind::Reading;
    request.kana = toU32(text);
    request.length = request.kana.size();
    request.useHistory = canLearn();
    newWordId_ = pendingId_ = request.id; // keys typed meanwhile wait
    submit(std::move(request));
    return true;
}

// The selected text, if it is Japanese: what has a reading to be found.
std::string Session::selectedWord() { return wordIn(host_.selectedText()); }

// The text, if it may be a word to register (empty: not).
std::string Session::wordIn(const std::string &text) const {
    constexpr size_t kMaxLength = 40;
    if (host_.sensitive()) { // (known once the application was read)
        return {};
    }
    const std::u32string chars = toU32(text);
    const bool japanese = std::any_of(chars.begin(), chars.end(), [](char32_t c) {
        return c >= 0x3005 && c != U'　' && !(c >= 0xFF00 && c <= 0xFF65); // not only symbols
    });
    const bool control =
        std::any_of(chars.begin(), chars.end(), [](char32_t c) { return c < 0x20; });
    return japanese && !control && chars.size() <= kMaxLength ? text : std::string();
}

void Session::commitAll() {
    if (nextSelected_ >= 0) {
        commitNext(nextSelected_);
        return;
    }
    if (edited_) {
        commitEdited();
        return;
    }
    if (!segments_.empty()) {
        commitSegments();
        return;
    }
    if (pendingId_ != 0 && segmentsId_ == 0 && furiganaId_ == 0 && restoreReconverted()) {
        updateUI();
        return; // no conversion yet: leave the text as it was
    }
    if (putBackJoined()) {
        updateUI();
        return;
    }
    if (mode_ == Mode::Input && goesOn() && typed_.size() > 1 && typed_.ends_with(' ')) {
        typed_.pop_back(); // (no other word follows)
        retype(composer_);
        live_ = liveBefore_ = {};
    }
    std::string text;
    std::string display;
    Live words;
    bool converted = true, known = false;
    if (mode_ == Mode::Conversion && !candidates_.empty()) {
        learn(convLength_, candidates_[selected_]);
        const std::string rest = toU8(composer_.kana().substr(convLength_));
        text = candidates_[selected_] + rest;
        display = joined(shownSelected(), styledAfter(candidates_[selected_], rest));
    } else if (liveShown()) {
        const Live live = composeLive();
        converted = !live.plain;
        if (converted) {
            learn(live.reading.size(), live.text);
            known = std::find(live.learned.begin(), live.learned.end(), live.text) !=
                    live.learned.end();
        }
        const std::string rest = toU8(composer_.kana().substr(live.reading.size()));
        text = live.text + rest;
        display = shownLive(live, rest);
        words = live.plain ? live : words;
    } else {
        std::u32string kana = composer_.kana();
        if (goesOn() && kanaTyped() == kana) { // (its words are not known yet)
            kana = asWritten(kana, lead_ > 0 ? std::vector<std::string>{typed_.substr(0, lead_)}
                                             : std::vector<std::string>());
        }
        text = toU8(inMode(kana));
        display = toU8(typedShown(kana));
        converted = false;
    }
    display = afterCaret(display);
    noteEmoji(text);
    auto undo = undoFor(text, display);
    if (undo) {
        undo->known = known;
        undo->live = std::move(words);
    }
    if (startFill(display, undo)) {
        return;
    }
    clear();
    if (!text.empty()) {
        commitText(display, converted);
        keepUndo(std::move(undo));
    }
    updateUI();
}

// Whether a phrase, as it is in the dictionary, has parts that are not known yet.
bool Session::hasBlanks(const std::string &stored) {
    return stored.find("{?") != std::string::npos || stored.find("{clipboard}") != std::string::npos;
}

bool Session::startFill(const std::string &display, std::optional<Undo> &undo) {
    if (!undo || host_.sensitive()) {
        return false;
    }
    // (Those that are in it, in the order they are in, and as the settings have them shown.)
    const Fill::Look look = [this](const std::string &text) { return shown(text); };
    std::vector<std::pair<size_t, std::string>> found;
    for (const auto &[text, stored] : templates_) {
        const size_t at = !hasBlanks(stored)
                              ? std::string::npos
                              : std::min(display.find(look(text)), display.find(styled(text)));
        if (at != std::string::npos) {
            found.emplace_back(at, stored);
        }
    }
    std::sort(found.begin(), found.end());
    std::vector<std::string> phrases;
    for (auto &[at, stored] : found) {
        phrases.push_back(std::move(stored));
    }
    std::string told;
    auto pieces = Fill::piecesOf(display, phrases, look, [&] {
        std::u32string text = plainPaste(toU32(host_.clipboardText()));
        if (host_.runsLines()) {
            text = joinLines(text, false);
        }
        if (text.empty() || text.size() > kMaxSelection) {
            told = host_.trying()  ? "試し打ちの欄では、クリップボードを読めません"
                   : text.empty() ? "クリップボードに文字がありません"
                                  : "クリップボードの文章が長すぎるので、入れませんでした（" +
                                        std::to_string(kMaxSelection) + " 文字まで）";
            text.clear();
        }
        return toU8(text);
    });
    if (pieces.empty()) {
        return false;
    }
    if (undo->pieces) { // (what went in before this stays there, whatever becomes of it)
        undo->text.erase(0, committed_.text.size());
        undo->shown.erase(0, committed_.shown.size());
        undo->kana.erase(0, committed_.kana.size());
        undo->learned.erase(undo->learned.begin(),
                            undo->learned.begin() + static_cast<std::ptrdiff_t>(committed_.learned.size()));
    }
    placing_ = 0;
    clear();
    if (std::none_of(pieces.begin(), pieces.end(), [](const auto &piece) { return piece.blank; })) {
        std::string text;
        for (const auto &piece : pieces) {
            text += piece.text;
        }
        commitFilled(text);
        if (!told.empty()) {
            host_.notify(told);
        }
        return true;
    }
    filled_ = std::make_unique<Undo>(std::move(*undo));
    fill_ = std::make_unique<Fill>(backend_, host_, config_, std::move(pieces), leftContext(),
                                   [this](const SessionView &view) { host_.update(view); });
    fill_->takeOver(*this); // (the next chord may have begun)
    updateUI();
    if (!told.empty()) {
        host_.notify(told);
    }
    return true;
}

// A phrase with all that is in it. Ctrl+BackSpace takes it away.
void Session::commitFilled(const std::string &text) {
    host_.update(SessionView());
    pieces_.clear();
    if (!text.empty()) {
        host_.commit(text); // (what was typed in it is counted already)
        noteAdded(toU32(text));
        Undo undo; // (it is not composed again: it goes)
        undo.text = undo.shown = text;
        keepUndo(std::move(undo));
    }
    updateUI();
}

void Session::fillKey(const Key &key) { endFill(static_cast<int>(fill_->processKey(key))); }

void Session::fillMade(const Key &key) { endFill(static_cast<int>(fill_->takeOver(key))); }

void Session::takeOver(Session &other) {
    kanaMode_ = other.kanaMode_;
    chord_ = std::exchange(other.chord_, Chord());
    thumbs_ = std::exchange(other.thumbs_, ThumbShift());
    thumbKey_ = other.thumbKey_;
    thumbTyped_ = other.thumbTyped_;
    layoutKeys_ = std::exchange(other.layoutKeys_, LayoutKeys());
    layoutDown_ = std::exchange(other.layoutDown_, {});
    layoutLetters_ = other.layoutLetters_;
}

void Session::takeOver(const Key &key) {
    queuedKeys_.push_back(key);
    if (pendingId_ == 0) {
        replayQueuedKeys();
    }
}

void Session::endFill(int done) {
    if (done == static_cast<int>(Fill::Done::No)) {
        return;
    }
    const auto before = std::exchange(filled_, nullptr);
    const std::vector<Key> rest = fill_->takeKeysLeft();
    fill_->giveBack(*this); // (the keys that are down)
    const std::string text = done == static_cast<int>(Fill::Done::Commit) ? fill_->finish() : "";
    fill_.reset();
    if (done == static_cast<int>(Fill::Done::Cancel)) {
        restoreUndone(std::move(*before));
    } else {
        commitFilled(text);
    }
    if (!rest.empty()) { // (typed ahead)
        queuedKeys_.insert(queuedKeys_.begin(), rest.begin(), rest.end());
        replayQueuedKeys();
    }
}

void Session::commitText(const std::string &text, bool converted) {
    placed_.clear();
    if (const size_t behind = std::exchange(placing_, 0); behind != 0) {
        const std::u32string all = toU32(text);
        const size_t length = all.size() - std::min(behind, all.size());
        const std::string left = toU8(all.substr(0, length)), right = toU8(all.substr(length));
        if (host_.placesCaret(right)) {
            // (Nothing is offered behind it: the text goes on already.)
            pieces_.clear();
            sentence_.clear();
            afterCommit_ = false;
            run_ = {};
            closers_.clear();
            closing_.clear();
            closedLast_ = ownBracket_ = false;
            host_.commitAround(left, right);
            placed_ = right;
            notePhrase(all.size(), converted);
            noteAdded(all.substr(0, length));
            return;
        }
    }
    noteCommit(text);
    const bool own = std::exchange(ownBracket_, false);
    const size_t within = own ? 0 : closedWithin(text);
    const size_t closed = own || within != 0 ? 0 : closedBrackets(text);
    closedLast_ = own || within + closed != 0;
    const std::u32string chars = toU32(text);
    if (within != 0) {
        host_.update(SessionView()); // nothing is composed while the text around it changes
        const std::u32string there = closers_.substr(0, within);
        host_.deleteAround({}, toU8(there));
        passBrackets(there);
    }
    if (closed < chars.size()) {
        host_.commit(toU8(chars.substr(0, chars.size() - closed)));
    }
    for (size_t i = 0; i < closed; ++i) {
        host_.moveRight();
    }
    passBrackets(chars.substr(chars.size() - closed));
    noteRun(text);
    notePhrase(chars.size(), converted);
    noteAdded(chars);
}

void Session::pauseLearning() {
    const bool paused = !host_.learningPaused();
    host_.setLearningPaused(paused);
    if (mode_ == Mode::Input && pendingId_ == 0) {
        clearPrediction(); // ask again, with or without what was learned
        clearLive();
    }
    added_.reset();
    if (composing()) {
        updateUI(); // (which tells that it is stopped)
    } else {
        host_.notify(paused ? "学習停止中" : "学習を再開しました");
    }
}

// Turns on what is off in this application, or off.
void Session::toggle(KeyAction action) {
    Switched what;
    const bool live = action == KeyAction::ToggleLive;
    const bool on = live ? !config_.liveConversion : config_.period != U'．';
    (live ? what.live : what.western) = on;
    host_.switchSettings(what);
    if (pendingId_ == 0) { // (what is shown is asked for again, or will be after the conversion)
        if (mode_ == Mode::Input) {
            clearPrediction();
        }
        clearLive();
    }
    if (composing()) {
        updateUI();
    }
    host_.notify(live ? std::string("ライブ変換: ") + (on ? "オン" : "オフ")
                      : std::string("句読点: ") + (on ? "，．" : "、。"));
}

// Counts what was committed.
void Session::notePhrase(size_t length, bool converted) {
    Pace pace = std::exchange(pace_, {});
    if (!host_.sensitive()) {
        backend_.noteUsage(length, converted ? 1 : 0);
        pace.characters = length;
        backend_.notePace(pace);
    }
}

std::string Session::joined(const std::string &left, const std::string &right) const {
    if (config_.spaceAroundAlnum && !left.empty() && !right.empty() && !host_.sensitive() &&
        wantSpace(toU32(left).back(), toU32(right).front())) {
        return left + " " + right;
    }
    return left + right;
}

std::string Session::afterCaret(const std::string &text) {
    if (!config_.spaceAroundAlnum || text.empty()) {
        return text;
    }
    // (What was just committed may not be there yet.)
    const std::string before =
        committed_.shown.empty() ? host_.surroundingText().value_or("") : committed_.shown;
    return before.empty() ? text : joined(before, text).substr(before.size());
}

std::string Session::styled(const std::string &text) const {
    const bool secret = host_.sensitive();
    const bool width = config_.alnumWidth != SessionConfig::AlnumWidth::Keep && !secret;
    if (config_.comma == U'、' && config_.period == U'。' && config_.symbols.empty() && !width) {
        return text;
    }
    const std::u32string plain = toU32(text);
    if (goesOn() && isAsciiText(plain)) {
        return text; // (its marks are those of English)
    }
    std::u32string out = plain;
    if (width) {
        auto at = [&plain](size_t i) { return i < plain.size() ? plain[i] : U'\0'; };
        bool word = false; // in a word in Latin letters (Mp3, v0.21), which stays as typed
        for (size_t i = 0; i < out.size(); ++i) {
            char32_t &c = out[i];
            const char32_t left = i > 0 ? plain[i - 1] : U'\0', right = at(i + 1);
            const bool joins = std::u32string_view(U".,-/_").find(c) != std::u32string_view::npos &&
                               isAsciiAlnum(right);
            if (config_.alnumWidth == SessionConfig::AlnumWidth::Half) {
                c = isWideAlnum(c) ? c - U'０' + U'0' : c;
            } else if (isAsciiDigit(c)) {
                c = word ? c : c - U'0' + U'０';
            } else if (!joins || !isAsciiAlnum(left)) {
                word = isAsciiLetter(c);
                if (c == U'-' && left == U'\0' && isAsciiDigit(right)) {
                    c = U'－'; // of -5
                }
            } else if (!word && c != U'_' && isAsciiDigit(left) && isAsciiDigit(right)) {
                c = c - U'!' + U'！'; // of 3.14: as wide as the digits
            }
        }
    }
    for (char32_t &c : out) {
        if (c == U'、') {
            c = config_.comma;
        } else if (c == U'。') {
            c = config_.period;
        }
    }
    config_.symbols.apply(out, secret);
    keepTokens(plain, out);
    return toU8(out);
}

void Session::keepTokens(const std::u32string &text, std::u32string &styled) const {
    if (!config_.keepTyped) {
        return;
    }
    auto keep = [&](const std::u32string &token) {
        for (size_t at = 0; !token.empty() && (at = text.find(token, at)) != std::u32string::npos;
             at += token.size()) {
            styled.replace(at, token.size(), token);
        }
    };
    // Those that are ones for sure, wherever the text is from (https://).
    for (size_t begin = 0; begin < text.size(); ++begin) {
        size_t end = begin;
        while (end < text.size() && isVisibleAscii(text[end])) {
            ++end;
        }
        const std::u32string run = text.substr(begin, end - begin);
        if (const auto at = tokenWithin(toU8(run), begin == 0)) {
            styled.replace(begin + *at, run.size() - *at, run.substr(*at));
        }
        begin = end;
    }
    // The one that a space ended: whatever follows it.
    if (isToken(leadWritten_)) {
        keep(toU32(leadWritten_));
    }
    // Those that were found: in what is shown or, where nothing is, so far.
    std::vector<const std::vector<std::pair<std::string, std::string>> *> found{&englishWords_};
    if (const Live *live = mode_ == Mode::Input ? liveShown() : nullptr) {
        found.push_back(&live->words);
    } else if (mode_ == Mode::Input) {
        found.push_back(&live_.words);
        found.push_back(&liveBefore_.words);
    }
    for (const auto *words : found) {
        for (const auto &[typed, written] : *words) {
            if (isToken(typed)) {
                keep(toU32(typed));
            }
        }
    }
}

// `text` as it is styled after `before`: 30 and the : of 12:30 belong together.
std::string Session::styledAfter(const std::string &before, const std::string &text) const {
    return toU8(toU32(styled(before + text)).substr(toU32(before).size()));
}

// What is typed (`text`: the composition), styled. The shortcode being typed
// stays as it is (:+1).
std::u32string Session::styledInput(const std::u32string &text) const {
    std::u32string out = toU32(styled(toU8(text)));
    const size_t code = shortcodeMode_ ? shortcodeLength() : 0;
    const size_t end = std::min(composer_.displayCursor(), text.size());
    if (end > 1 && text[end - 1] == U'n' && composer_.pending() == "n") {
        // (It is ん once it is committed, and what is between letters is not then.)
        std::u32string whole = text;
        whole[end - 1] = U'ん';
        out[end - 2] = toU32(styled(toU8(whole)))[end - 2];
    }
    if (code > 1 && code <= end) { // (":" alone may be no shortcode)
        out.replace(end - code, code, text, end - code, code);
    }
    return out;
}

// Typed kana in the input mode there is.
std::u32string Session::inMode(const std::u32string &kana) const {
    return kanaMode_ == KanaMode::Hiragana       ? kana
           : kanaMode_ == KanaMode::HalfKatakana ? toHalfWidth(kana)
                                                 : hiraganaToKatakana(kana);
}

// The same styled. (Kana of half width have marks of their own.)
std::u32string Session::typedShown(const std::u32string &text) const {
    return kanaMode_ == KanaMode::Hiragana       ? styledInput(text)
           : kanaMode_ == KanaMode::HalfKatakana ? inMode(text)
                                                 : toU32(styled(toU8(inMode(text))));
}

// Where the caret is in `text`, which is what is typed as it is shown.
size_t Session::caretShown(const std::u32string &text) const {
    const size_t cursor = std::min(composer_.displayCursor(), composer_.displayText().size());
    return std::min(kanaMode_ == KanaMode::HalfKatakana ? inMode(composer_.displayText().substr(0, cursor)).size() : cursor,
                    text.size());
}

KanaMode Session::kanaMode() const { return fill_ ? fill_->kanaMode() : kanaMode_; }

void Session::setKanaMode(KanaMode mode) {
    if (fill_) {
        fill_->setKanaMode(mode);
        return;
    }
    if (mode == kanaMode_) {
        return;
    }
    kanaMode_ = mode;
    host_.kanaModeChanged(mode);
    if (mode_ == Mode::Input && pendingId_ == 0 && !composer_.empty()) {
        clearPrediction();
        clearLive();
        requestPrediction(); // (or what it is converted to)
        updateUI();
    }
}

// With a key, or from the list of operations.
void Session::switchKana(KanaMode mode) {
    setKanaMode(mode == kanaMode_ ? KanaMode::Hiragana : mode);
    if (!composing()) {
        host_.notify(kanaMode_ == KanaMode::Hiragana   ? "ひらがな入力"
                     : kanaMode_ == KanaMode::Katakana ? "カタカナ入力"
                                                       : "半角カナ入力");
    }
}

std::string Session::shown(const std::string &candidate) const {
    return shown(candidate, mode_ == Mode::Conversion ? converted() : composer_.kana());
}

std::string Session::shown(const std::string &candidate, const std::u32string &reading) const {
    if (mode_ == Mode::Conversion && (verbatim_.count(candidate) || distinct_.count(candidate))) {
        return candidate;
    }
    if (mode_ == Mode::Conversion && computed_.count(candidate)) {
        return candidate; // (in the width it is offered in)
    }
    std::string out = styled(candidate);
    // (A learned emoticon comes as any other candidate. ！ typed as such is
    // punctuation, not the symbol for びっくりまーく.)
    if (out != candidate && candidate != toU8(reading) && host_.isSymbol(candidate)) {
        return candidate;
    }
    if (host_.sensitive() || (!config_.spaceAroundAlnum &&
                              config_.alnumWidth != SessionConfig::AlnumWidth::Full)) {
        return out;
    }
    std::u32string text = toU32(out), result;
    for (size_t i = 0; i < text.size(); ++i) {
        if (config_.spaceAroundAlnum && i > 0 && wantSpace(text[i - 1], text[i])) {
            result += U' ';
        }
        if (config_.alnumWidth == SessionConfig::AlnumWidth::Full && isAsciiLetter(text[i])) {
            // The words that were typed as such stay.
            size_t end = i;
            while (end < text.size() && (isAsciiLetter(text[end]) || isAsciiDigit(text[end]))) {
                ++end;
            }
            const std::u32string word = text.substr(i, end - i);
            result += reading.find(word) != std::u32string::npos ? word : toFullWidthAscii(word);
            i = end - 1;
            continue;
        }
        result += text[i];
    }
    if (config_.alnumWidth == SessionConfig::AlnumWidth::Full) {
        const std::u32string plain = result;
        config_.symbols.apply(result); // (not between letters of its width any more)
        keepTokens(plain, result);
    }
    return toU8(result);
}

std::string Session::shownLive(const Live &live, const std::string &rest) const {
    // (An English word is shown as it was typed, not ｈｅｌｌｏ.)
    return joined(shown(live.text, live.word.empty() ? live.reading : toU32(live.word)),
                  styledAfter(live.text, rest));
}

void Session::distinguishCandidates() {
    distinct_.clear();
    std::unordered_set<std::string> seen;
    for (auto it = candidates_.begin(); it != candidates_.end(); ++it) {
        const std::string display = shown(*it);
        if (display != *it) {
            const auto same = std::find(it + 1, candidates_.end(), display);
            const bool chosen = std::find(learned_.begin(), learned_.end(), *it) != learned_.end();
            if (same != candidates_.end() && !chosen) {
                std::iter_swap(it, same); // ! as the setting says, ！ in its place
            } else if (same != candidates_.end() || seen.count(display)) {
                distinct_.insert(*it);
            }
        }
        seen.insert(shown(*it));
    }
}

// A text as it would be stored: ，． back to 、。 (to look up its reading).
std::string Session::unstyled(const std::string &text) const {
    std::u32string out = toU32(text);
    for (size_t i = 1; config_.spaceAroundAlnum && i + 1 < out.size(); ++i) {
        if (out[i] == U' ' && wantSpace(out[i - 1], out[i + 1])) {
            out.erase(i, 1);
        }
    }
    for (char32_t &c : out) {
        if (c == config_.comma && c != U'。') {
            c = U'、';
        } else if (c == config_.period && c != U'、') {
            c = U'。';
        }
    }
    return toU8(out);
}

void Session::clear() {
    cancelPending();
    clearFurigana();
    dismissAfterCommit();
    committed_ = Undo();
    joined_.reset();
    learning_.clear();
    reconverted_.clear();
    takenBack_.reset();
    clearPrediction();
    completions_.clear();
    completionLength_ = 0;
    completionSelected_ = -1;
    completionIsShortcode_ = false;
    shortcodeMode_ = false;
    emoji_.clear();
    typed_.clear();
    englishToo_.clear();
    lead_ = 0;
    leadWritten_.clear();
    spaceTyped_.reset();
    wordId_ = 0;
    keyShiftTyped_.clear();
    englishTyped_.clear();
    englishWords_.clear();
    clearLive();
    candidateComments_.clear();
    noMeaning_.clear();
    verbatim_.clear();
    distinct_.clear();
    computed_.clear();
    forms_.clear();
    templates_.clear();
    carets_.clear();
    correctionId_ = 0;
    slip_.reset();
    corrected_.clear();
    liveBeforeConversion_.clear();
    meantId_ = 0;
    meantAsked_.clear();
    meant_ = {};
    unmeant_.reset();
    predicted_ = false;
    composer_.clear();
    candidates_.clear();
    learned_.clear();
    unlearned_.clear();
    elsewhere_.clear();
    selected_ = 0;
    clearSegments();
    edited_.reset();
    convLength_ = 0;
    mode_ = Mode::Input;
}

std::string Session::leftContext() {
    // (A terminal has a text, as Windows sees it, but one that stays empty.)
    if (auto text = host_.surroundingText(); text && !(text->empty() && host_.terminal())) {
        const auto u32 = toU32(*text);
        return toU8(u32.substr(u32.size() > kHistoryLength ? u32.size() - kHistoryLength : 0));
    }
    forgetPrivate();
    return toU8(history_);
}

// Short meanings next to the candidates on the page, to tell words of the same
// reading apart (意思, 意志): only when there is something to compare.
void Session::addMeanings(SessionView &view) {
    constexpr size_t kMaxLength = 16;
    if (!config_.showMeanings || !config_.showMeaningList || mode_ != Mode::Conversion || menu_ ||
        assist_ || !view.conversion || view.selected < 0) {
        return;
    }
    const size_t pageSize = static_cast<size_t>(view.pageSize);
    const size_t first = static_cast<size_t>(view.selected) / pageSize * pageSize;
    std::vector<std::pair<size_t, std::string>> meanings;
    for (size_t i = first; i < std::min(first + pageSize, view.candidates.size()); ++i) {
        if (noMeaning_.count(candidates_[i])) {
            continue;
        }
        if (auto meaning = host_.compare(candidates_[i]); !meaning.empty()) {
            meanings.emplace_back(i, std::move(meaning));
        }
    }
    if (meanings.size() < 2) {
        return;
    }
    for (auto &[i, meaning] : meanings) {
        if (!view.candidates[i].comment.empty()) {
            continue;
        }
        std::u32string text = toU32(meaning);
        if (text.size() > kMaxLength) {
            text.resize(kMaxLength - 1);
            text += U'…';
        }
        view.candidates[i].comment = toU8(text);
    }
}

void Session::updateUI() {
    if (fill_) {
        fill_->show();
        return;
    }
    // Every change of the composition passes through here: keep the
    // predictions in step with it.
    updateCompletions();
    if (nextSelected_ >= 0 || edited_) {
        // (Chosen already: nothing to predict. Nor is there in the middle of a sentence.)
    } else if (completions_.empty() && !shortcodeMode_) {
        requestPrediction();
        requestMeant(); // (after all that is shown first)
        requestRival();
    } else if (mode_ == Mode::Input && pendingId_ == 0) {
        clearPrediction(); // the completions take their place
    }

    SessionView view;
    view.pageSize = std::max(config_.pageSize, 1);
    if (nextSelected_ >= 0 || (isEmpty() && mode_ == Mode::Input)) {
        viewAfterCommit(view);
    } else if (edited_) {
        viewEdited(view);
    } else if (mode_ == Mode::Conversion && !candidates_.empty()) {
        const std::string &cand = candidates_[selected_];
        auto after = [&](const std::string &text) {
            const std::string before = view.preeditText();
            return joined(before, text).substr(before.size());
        };
        for (size_t i = 0; i < segments_.size(); ++i) {
            const bool active = i == active_;
            view.preedit.push_back(
                {after(active && pendingId_ == 0 ? shownSelected() : shownSegment(segments_[i])),
                 active});
            if (active) {
                view.cursor = view.preeditText().size();
            }
        }
        if (segments_.empty()) {
            view.preedit.push_back({shownSelected(), true});
            if (const std::string rest = toU8(composer_.kana().substr(convLength_));
                !rest.empty()) {
                view.preedit.push_back({after(styledAfter(cand, rest)), false});
            }
            view.cursor = view.preedit.front().text.size();
        }
        if (pendingId_ != 0 && pendingId_ != assistId_) {
            view.aux = "変換中…";
        } else if (menu_ || assist_) { // (what to make of it)
            viewAfterCommit(view);
        } else {
            view.conversion = true;
            view.selected = selected_;
            if (config_.showMeanings && !noMeaning_.count(cand)) {
                view.description = host_.describe(cand);
            }
            for (const auto &c : candidates_) {
                const auto it = candidateComments_.find(c);
                view.candidates.push_back(
                    {shown(c), it == candidateComments_.end() ? "" : it->second});
            }
            view.aux = styled(toU8(converted())) + "  [" +
                       std::to_string(selected_ + 1) + "/" +
                       std::to_string(candidates_.size()) + "]";
            if (!segments_.empty()) {
                view.aux += "  文節 " + std::to_string(active_ + 1) + "/" +
                            std::to_string(segments_.size());
            }
            if (!keyShiftTyped_.empty() && englishWords_.empty()) {
                view.aux += "  キーのずれを補正（入力: " + keyShiftTyped_ + "）";
            }
        }
    } else if (!composer_.empty() && !completions_.empty()) {
        const auto text = typedShown(composer_.displayText());
        const size_t cursor = caretShown(text);
        const size_t begin = cursor - completionLength_;
        if (completionSelected_ >= 0) {
            // The chosen completion in place of the word.
            const std::string &chosen = completions_[completionSelected_].text;
            if (begin > 0) {
                view.preedit.push_back({toU8(text.substr(0, begin)), false});
            }
            view.preedit.push_back({chosen, true});
            view.cursor = view.preeditText().size();
            if (cursor < text.size()) {
                view.preedit.push_back({toU8(text.substr(cursor)), false});
            }
            view.conversion = true;
            view.selected = completionSelected_;
            if (config_.showMeanings && !completionIsShortcode_) {
                view.description = host_.describe(chosen);
            }
            view.aux = std::string(completionIsShortcode_ ? "絵文字" : "英単語") + "  [" +
                       std::to_string(completionSelected_ + 1) + "/" +
                       std::to_string(completions_.size()) + "]";
        } else {
            view.preedit.push_back({toU8(text), false});
            view.cursor = toU8(text.substr(0, cursor)).size();
            view.aux = completionIsShortcode_ ? "絵文字" + hint(KeyAction::Predict, " で選択", "  ")
                                              : "英単語" + hint(KeyAction::Predict, " で補完", "  ");
        }
        view.pageSize = std::max({config_.numPredictions, 1,
                                  completionLength_ == 1 ? config_.pageSize : 1});
        for (const auto &c : completions_) {
            view.candidates.push_back({c.text, c.comment});
        }
    } else if (!composer_.empty()) {
        view.aux = shortcodeMode_ ? "絵文字" : composer_.alphaMode() ? "英単語" : "";
        if (pendingId_ != 0) {
            // Tab was pressed and the predictions are still being computed.
            view.aux = "変換中…";
        } else if (!suggestions_.empty()) {
            view.pageSize = std::max(config_.numPredictions, 1);
            for (const auto &s : suggestions_) {
                view.candidates.push_back({shown(s), ""});
            }
            view.aux += hint(KeyAction::Predict, " で予測を選択", view.aux.empty() ? "" : "  ");
        }
        if (const std::string meant = tellMeant(); !meant.empty()) {
            view.aux += (view.aux.empty() ? "" : "  ") + meant;
        } else if (const Rival *rival = rivalShown()) {
            view.aux += (view.aux.empty() ? "" : "  ") + rival->mine + " / " + rival->word +
                        hint(KeyAction::FixCommit, " で替える）", "（");
        }
        const Live *live = liveShown();
        if (englishId_ != 0 && !englishTyped_.empty()) { // (how it is written is asked for)
            view.preedit.push_back({styled(englishTyped_), false});
            view.cursor = view.preedit.back().text.size();
        } else if (live) {
            const std::string rest = toU8(composer_.displayText().substr(live->kana.size()));
            view.preedit.push_back({shownLive(*live, rest), false});
            view.cursor = view.preedit.back().text.size();
        } else {
            const auto text = typedShown(composer_.displayText());
            view.preedit.push_back({toU8(text), false});
            view.cursor = toU8(text.substr(0, caretShown(text))).size();
        }
    }
    addMeanings(view);
    // Line breaks of a phrase are shown as a sign.
    auto showBreaks = [](std::string &text) {
        for (size_t at = 0; (at = text.find('\n', at)) != std::string::npos;) {
            text.replace(at, 1, "⏎");
        }
    };
    const std::string before = view.preeditText().substr(0, view.cursor);
    view.cursor += (std::string_view("⏎").size() - 1) *
                   static_cast<size_t>(std::count(before.begin(), before.end(), '\n'));
    for (auto &segment : view.preedit) {
        showBreaks(segment.text);
    }
    for (auto &c : view.candidates) {
        showBreaks(c.text);
    }
    showBreaks(view.aux);
    if (!view.preedit.empty()) {
        auto tell = [&view](const std::string &text) {
            view.aux += (view.aux.empty() ? "" : "  ") + text;
        };
        if (!notice_.empty()) {
            tell(notice_);
        }
        if (config_.enableLearning && host_.learningPaused()) {
            tell("学習停止中");
        }
    }
    notice_.clear();
    host_.update(view);
    startAfterCommit();
    requestSendCheck();
}

} // namespace aster
