#pragma once

#include "assistanttext.h"
#include "blocklist.h"
#include "chord.h"
#include "composer.h"
#include "computed.h"
#include "emojiuse.h"
#include "extras.h"
#include "forms.h"
#include "furigana.h"
#include "key.h"
#include "kanjiparts.h"
#include "kanachords.h"
#include "keymap.h"
#include "recentcommits.h"
#include "thumbshift.h"
#include "rephrase.h"
#include "request.h"
#include "slips.h"
#include "symbols.h"
#include "towns.h"
#include "typedkeys.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <ctime>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace aster {

struct SessionConfig {
    std::string profile;       // zenz-v3 profile condition
    bool useContext = true;    // use the text left of the cursor as context
    int numCandidates = 6;     // zenz candidates per conversion
    int pageSize = 9;          // candidates per page
    bool enablePrediction = true;
    int numPredictions = 4;
    bool enableLearning = true;
    bool enableEmoji = true;
    bool enableEnglishCompletion = true; // complete words in English word mode
    bool enableEmojiShortcodes = true;   // :+1: → 👍
    bool showMeanings = true;            // meaning of the selected candidate
    bool showMeaningList = true;         // and of each, when several have one
    bool enableSymbols = true;           // symbols and emoticons (ひだり → ←)
    bool enableSingleKanji = true;       // single kanji and old forms (あい → 藍)
    bool enableDateTime = true;          // きょう → 2026/12/16
    bool enableCalculator = true;        // 12*3= → 36, 1234 → 1,234
    bool enablePostalCode = true;        // 1000001 → 東京都千代田区千代田
    bool predictNext = false;            // what may come next, after a commit
    bool suggestWords = false;           // 山田, 花子 often: 登録しますか: 山田花子
    bool checkHomophones = false;        // 以外と簡単 → もしかして: 意外と簡単
    bool hintHomophones = false;         // while typing: 以外 may be 意外 (live conversion)
    bool predictPhrases = false;         // learn a sentence written in pieces, to predict it
    bool enableRomaji = true;            // とうきょう → Tokyo
    bool enableTranslations = true;      // りんご → apple
    bool enableKanjiParts = true;        // さんずいあお → 清
    bool correctKeyShift = true;         // typed one key off: lupijs → きょうは
    bool correctTypos = true;            // a slip of the fingers: arigatuo → ありがとう
    bool correctEnglish = true;          // English typed with kana on: hello (へっぉ)
    bool keepTyped = true;               // addresses, file names and 3.14 as they are typed
    bool chordInput = false;             // romaji keys pressed together: K+O → こ
    ChordTiming chordTiming;             // how quickly these are pressed
    std::shared_ptr<const ChordTable> chordTable; // and whole words: D+S → です
    // Another romaji table (null: the standard one).
    std::shared_ptr<const RomajiTable> romajiTable;
    bool keepRepeats = false;            // wwww stays so, and is not っっっw
    bool kanaInput = false;              // type kana by the JIS kana keyboard, or by
    std::shared_ptr<const KanaLayout> kanaLayout; // this (setKanaLayout)
    bool thumbShift = false;             // type kana by thumb-shift (NICOLA)
    KeyBinding thumbLeft{Key::Sym::Muhenkan};
    KeyBinding thumbRight{Key::Sym::Henkan};
    int thumbShiftTime = 100;            // ms within which two keys go together
    bool liveConversion = false;         // show the conversion while typing
    bool commitOnPeriod = false;         // and 。, ！ or ？ commits it
    bool fullWidthSpace = true;
    // How 、 and 。 are shown and committed (、。, ，．, ，。 or 、．): the reading
    // and what is learned keep 、。.
    char32_t comma = U'、';
    char32_t period = U'。';
    // Digits and Latin letters in conversions: as they are, or all alike.
    enum class AlnumWidth { Keep, Half, Full };
    AlnumWidth alnumWidth = AlnumWidth::Keep;
    FuriganaStyle furiganaStyle = FuriganaStyle::Paren; // the first one offered
    bool autoCloseBrackets = false;      // 「 → 「」 with the caret between
    bool spaceAroundAlnum = false;       // 日本語とLinux → 日本語と Linux
    // How symbols are shown and committed (setSymbols): the reading and what is
    // learned keep them as they are.
    SymbolForms symbols;
    std::shared_ptr<const RomajiTable> symbolTable; // null: needs no other table
    bool notation = false;               // there are words to write in one way: 下さい as ください
    // What a language model on this computer may be asked to make of a text that is
    // selected (none: there is no such model).
    std::vector<AssistantCommand> assistantCommands;
    Keymap keymap;                       // which key does what while composing
};

// What was switched with a key (ToggleLive, TogglePunctuation), over what the settings have, in
// every application, until they change.
struct Switched {
    std::optional<bool> live;
    std::optional<bool> western; // ，．

    void apply(SessionConfig &config) const;
    // As a number below 16, and back.
    unsigned code() const;
    static Switched from(unsigned code);
    bool operator==(const Switched &) const = default;
};

// Sets config.comma and config.period from a setting (、。, ，．, ，。 or 、．):
// false if it is none of them.
bool parsePunctuation(std::string_view value, SessionConfig &config);
// Types kana by a layout of the user's (null: not), which needs neither romaji nor another way
// to type kana.
void setKanaLayout(std::shared_ptr<const KanaLayout> layout, SessionConfig &config);
// Sets how symbols are written from the settings Symbols (（）：!?),
// HalfWidthSymbols (as !?~) and WaveDash (as 〜): what is listed goes before
// these. Goes after config.romajiTable and keepRepeats, as / and [ ] are other
// keys of the table then.
void setSymbols(std::string_view listed, bool halfWidth, bool waveDash, SessionConfig &config);
// "keep", "half" or "full"; anything else is "keep".
SessionConfig::AlnumWidth parseAlnumWidth(std::string_view value);

// What typed kana are, and become if they are not converted: the input modes of other input methods.
enum class KanaMode { Hiragana, Katakana, HalfKatakana };

// The one that a key is for.
inline KanaMode modeOf(KeyAction action) {
    return action == KeyAction::KatakanaMode       ? KanaMode::Katakana
           : action == KeyAction::HalfKatakanaMode ? KanaMode::HalfKatakana
                                                   : KanaMode::Hiragana;
}

// What the input method shows: the composition and the candidate list.
struct SessionView {
    struct Segment {
        std::string text;
        bool highlighted = false; // the segment being converted
    };
    struct Candidate {
        std::string text;
        std::string comment;
    };

    std::vector<Segment> preedit; // empty: no composition
    size_t cursor = 0;            // caret, in bytes of the concatenated preedit
    std::string aux;              // status line above the candidates
    std::vector<Candidate> candidates;
    // true: conversion candidates (labelled 1-9, `selected` is highlighted);
    // false: predictions (no labels: digits type text, nothing is selected).
    bool conversion = false;
    int selected = -1;
    int pageSize = 9;
    // The meaning of the selected candidate, in Japanese (empty: none).
    std::string description;

    std::string preeditText() const;
    bool operator==(const SessionView &) const;
};

// Whether that is one of the brackets that go into the application at once
// (AutoCloseBrackets), if nothing else is composed.
bool isBracket(const std::string &text);

// Whether an arrow key or BackSpace goes over each character of it, where a line is edited:
// none belongs to the one before it (or is an emoji, which may be made of several or be two
// units of UTF-16), and it is all in one line.
bool takesOneKeyEach(const std::u32string &text);

// The most characters of a selected text that anything is done with.
inline constexpr size_t kMaxSelection = 1000;

// The platform side of a session (one per input context).
class SessionHost {
public:
    virtual ~SessionHost() = default;
    // Inserts committed text into the application.
    virtual void commit(const std::string &text) = 0;
    // Inserts both, and leaves the caret between them.
    virtual void commitAround(const std::string &left, const std::string &right) {
        commit(left + right);
    }
    // How many of the brackets that were to be right of the caret (commitAround) were
    // left out after all, the last ones asked for, since it was asked last.
    virtual size_t leftOut() { return 0; }
    // Moves the caret over the character right of it.
    virtual void moveRight() {}
    // Whether those two can move it (else brackets are typed as they are).
    virtual bool movesCaret() const { return true; }
    // The same for a text that is to be right of the caret (a phrase with {cursor}).
    virtual bool placesCaret(const std::string & /*right*/) const { return movesCaret(); }
    // Shows the composition and the candidates.
    virtual void update(const SessionView &view) = 0;
    // Gives a key back to the application (a key that was queued while a
    // conversion was running, and turned out not to be for the input method).
    // Session::keyPassed is called for it, as for any key that goes there.
    virtual void forwardKey(const Key &key) = 0;
    // Whether a key that the host pressed (one given back, or an arrow that moves
    // the caret) has yet to get to the application, where what is committed or
    // composed now may be before it. Session::keyArrived is called once it did.
    virtual bool pressing() const { return false; }
    // Whether what was committed has yet to get there, so that its text cannot be
    // looked at yet (an old field on Windows). Session::keyArrived is called then, too.
    virtual bool arriving() const { return false; }
    // Puts what was done so far into the text, where that waits until a key is
    // done with (Windows): the next one is about to be handled.
    virtual void flush() {}
    // Whether Escape turns the input method off here when it goes to the
    // application (the user's setting).
    virtual bool escapeTurnsOff() const { return false; }
    // Whether a / at the beginning of a message begins a command here, as it is typed (the
    // user's setting).
    virtual bool takesCommands() const { return false; }
    // Whether what was written is looked at before Return sends it (the user's setting).
    virtual bool checksBeforeSend() const { return false; }
    // Tells the user something while nothing is composed.
    virtual void notify(const std::string & /*text*/) {}
    // Opens a window to change a word of the user's dictionary that was just
    // added (`stored`: as it is there). False: it cannot be opened.
    virtual bool editWord(const std::string & /*reading*/, const std::string & /*stored*/) {
        return false;
    }
    // The text on the clipboard (empty: there is none, or it cannot be read).
    virtual std::string clipboardText() { return {}; }
    // Whether there is a model that translates (RequestKind::Assist with kToEnglish).
    virtual bool canTranslate() { return false; }
    // Whether that model knows other languages as well (kLanguages).
    virtual bool knowsLanguages() { return false; }
    // Opens the window of the settings. False: there is none.
    virtual bool openSettings() { return false; }
    // Opens the window to find kanji by writing them.
    virtual bool openHandwriting() { return false; }
    // Whether these two are of use now.
    virtual bool opensWindows() const { return true; }
    // Whether it is a field to try the settings in (trial.h), where nothing is kept.
    virtual bool trying() const { return false; }
    // Whether it is a blank of a phrase (fill.h), which holds no other phrase.
    virtual bool withinPhrase() const { return false; }
    // The zenz-v3 profile for this application, if it has its own.
    virtual std::optional<std::string> profile() const { return std::nullopt; }
    // The application, by its name or path (empty: not known).
    virtual std::string program() const { return {}; }
    // Whether the key is one that turns the input method on (which is on): it
    // may be pressed without a look at whether that is needed.
    virtual bool turnsOn(const Key & /*key*/) const { return false; }
    // Text left of the caret, if the application tells.
    virtual std::optional<std::string> surroundingText() { return std::nullopt; }
    // Text right of the caret (of what is selected), if the application tells.
    virtual std::string textAfterCaret() { return {}; }
    // Password or other sensitive field: nothing is learned.
    virtual bool sensitive() const { return false; }
    // An application where nothing is to be learned (the user's setting).
    virtual bool learningDisabled() const { return false; }
    // The text left of the caret as it is now, up to `length` characters, if
    // the application tells and nothing is selected; and deletes it.
    virtual std::optional<std::string> textBeforeCaret(size_t /*length*/) { return std::nullopt; }
    // Whether it told of its text when something was committed last, and does not any more
    // (Firefox may, at the end of a text, until that is edited).
    virtual bool tellsNoMore() { return false; }
    virtual void deleteBeforeCaret(const std::string & /*text*/) {}
    // Whether it is a terminal, where neither of them works, but what was just
    // committed goes with as many BackSpaces; and presses so many (see pressing;
    // false: it cannot). They would be other keys with a modifier key that is
    // held: settle waits.
    virtual bool terminal() const { return false; }
    virtual bool backspace(size_t /*count*/) { return false; }
    // Whether `text`, left of the caret, goes only that way: in a terminal, or where the application
    // would not delete all of it (LibreOffice: no more than of the sentence that the caret is in).
    virtual bool erasesWithKeys(const std::string & /*text*/) { return terminal(); }
    // Calls it once no modifier key is held (false: it is not to be done any more).
    virtual void whenReleased(std::function<void(bool)> then) { settle({}, std::move(then)); }
    // Whether a line break in what is pasted is Enter in the end: it would run a command.
    virtual bool runsLines() const { return terminal(); }
    // Whether these two work in this field, as far as is known.
    virtual bool canReplace() { return true; }
    // Before `selected` (selectedText), or what is left of the caret (if it is
    // empty), is replaced: some applications do not tell that something (more)
    // is selected, and all of that would go. Calls `then`, now or later, with
    // whether the text is what was told. After that it is replaced, or left
    // alone (unsettle).
    virtual void settle(const std::string & /*selected*/, std::function<void(bool)> then) {
        then(true);
    }
    virtual void unsettle() {}
    // Whether that is known at a key only: soon, while the one that was pressed just
    // now has yet to go up, but maybe not once an answer is there.
    virtual bool settlesAtKeys() { return false; }
    // Deletes `left` and `right`, which are on the two sides of the caret.
    virtual void deleteAround(const std::string & /*left*/, const std::string & /*right*/) {}
    // The text selected in the application (empty: none, or it does not
    // tell), and deletes it: what is composed next takes its place. A long one
    // may be cut, but to more than kMaxSelection characters: the part must not
    // pass for the whole, which it would take the place of.
    virtual std::string selectedText() { return {}; }
    virtual void deleteSelection() {}
    // Whether the user stopped learning for now (nothing is learned, and what
    // was learned is not shown), and stopping it or going on.
    virtual bool learningPaused() const { return false; }
    virtual void setLearningPaused(bool /*paused*/) {}
    // Switches what is set in it: the session's config has it when this returns.
    virtual void switchSettings(const Switched & /*what*/) {}
    // The input mode is another one now (to show a sign of it).
    virtual void kanaModeChanged(KanaMode /*mode*/) {}
    // Emoji for the given words (candidates of the reading).
    virtual std::vector<std::string> lookupEmoji(const std::vector<std::string> &) { return {}; }
    // Corrections, symbols, emoticons and single kanji for a reading, or the
    // variants of a kanji (Mozc's data), best first.
    virtual std::vector<Extra> lookupExtras(const std::string & /*key*/) { return {}; }
    // A word in a reading that is often remembered wrongly.
    virtual std::optional<Slips::Found> findSlip(const std::u32string & /*reading*/) {
        return std::nullopt;
    }
    // Emoji whose reading starts with `prefix` (Extras::emojiStartingWith).
    virtual std::vector<std::pair<std::string, std::string>>
    lookupEmojiStartingWith(const std::string & /*prefix*/, size_t /*limit*/) {
        return {};
    }
    // Addresses with this postal code (seven digits).
    virtual std::vector<std::string> lookupPostalCode(const std::string & /*code*/) { return {}; }
    // The address in a text, and its postal code.
    virtual std::optional<Towns::Address> addressIn(const std::u32string & /*text*/) {
        return std::nullopt;
    }
    // Kanji made of the parts that the reading names.
    virtual std::vector<KanjiParts::Found> lookupKanjiParts(const std::u32string & /*reading*/) {
        return {};
    }
    // English words for a Japanese one, best first, each with its cost
    // (translations.tsv).
    virtual std::vector<std::pair<std::string, int>> lookupTranslations(const std::string & /*word*/) {
        return {};
    }
    // What else can be said for a Japanese word, the closest first
    // (synonyms.tsv).
    virtual std::vector<Synonym> lookupSynonyms(const std::string & /*word*/) { return {}; }
    // The local time.
    virtual std::tm now() { return localTime(); }
    // The meaning of a word in Japanese, in one line (empty: unknown).
    virtual std::string describe(const std::string & /*text*/) { return {}; }
    // The same, short, to tell it from other words of the same reading.
    virtual std::string compare(const std::string &text) { return describe(text); }
    // Every meaning, one by one.
    virtual std::vector<std::string> senses(const std::string &text, size_t /*limit*/) {
        const std::string one = describe(text);
        return one.empty() ? std::vector<std::string>{} : std::vector{one};
    }
    // Emoji shortcodes starting with `prefix` (code without colons, emoji):
    // an exact match first.
    virtual std::vector<std::pair<std::string, std::string>>
    lookupShortcodes(const std::string & /*prefix*/, size_t /*limit*/) {
        return {};
    }
    // The first code of an emoji that starts with `prefix` (empty: it has none).
    virtual std::string shortcodeOf(const std::string & /*emoji*/, const std::string & /*prefix*/) {
        return {};
    }
    // English words starting with `prefix` (lower case, most frequent first).
    virtual std::vector<std::string> completeEnglish(const std::string & /*prefix*/,
                                                     size_t /*limit*/) {
        return {};
    }
    // The candidates the user does not want to see, read again if changed
    // (null: none are left out).
    virtual BlockList *blockList() { return nullptr; }
    // How dates and numbers were written before (as it is now).
    virtual Forms *forms() { return nullptr; }
    // Which emoji were put in before (as it is now).
    virtual EmojiUse *emojiUse() { return nullptr; }
    // What was committed lately, here or in other applications (null: it is not kept).
    virtual RecentCommits *recentCommits() { return nullptr; }
    // How frequent an English word is (0: the most), if it is one.
    virtual std::optional<size_t> englishRank(const std::string & /*word*/) { return std::nullopt; }
    // Whether the text is one of the symbols and emoticons lookupExtras gives
    // (for any reading): punctuation in it stays as it is.
    virtual bool isSymbol(const std::string & /*text*/) { return false; }
};

class Fill;

// The input method's state machine for one input context: romaji composition,
// conversion, predictions and learning. Platform independent; the Fcitx5
// addon and the Windows text service translate keys and draw the view.
class Session {
public:
    Session(Backend &backend, SessionHost &host, const SessionConfig &config);
    ~Session();
    Session(const Session &) = delete;
    Session &operator=(const Session &) = delete;

    // Handles a key press. Returns false when the key is not for the input
    // method (the application should get it).
    bool processKey(const Key &key);
    // Whether processKey would handle the key, without side effects.
    bool wantsKey(const Key &key) const;
    // Handles a key release (chorded input types a chord when one of its keys
    // goes up). Returns false when the release is not for the input method.
    bool releaseKey(const Key &key);
    // Whether releaseKey would handle the release, without side effects.
    bool wantsRelease(const Key &key) const;
    // A candidate was clicked (index into the view's candidates).
    void selectCandidate(int index);
    // Commits what is being composed (e.g. focus moves away).
    void reset();
    // Drops what is being composed without committing it (the application
    // already took the composition text).
    void abandon();
    // Until it is another one: with the input method turned on, or as an application wants it.
    KanaMode kanaMode() const;
    void setKanaMode(KanaMode mode);
    // The caret went elsewhere (focus moved): the last commit cannot be taken
    // back any more, and the thumb keys held may go up unseen.
    void forgetCommit() {
        thumbs_.clear();
        clearLayoutKeys();
        forgetText();
    }
    // The same where the keys that are down stay so: from one blank of a phrase to another.
    void forgetText() {
        undo_.reset();
        forgetRow();
        added_.reset();
        afterCommit_ = false;
        pieces_.clear();
        direct_ = Direct::No;
        line_ = {};
        run_ = {};
        pressedLast_.reset();
        passage_ = {};
        dismissAfterCommit();
    }
    // The application did not take what was committed last: that cannot be taken back,
    // even where the same text was there before. True when there is something to redraw.
    bool commitLost();
    // A key that wantsKey did not want went to the application: what is offered
    // after a commit goes. True when there is something to redraw.
    bool keyPassed(const Key &key);
    // The application has got the key that the host pressed (pressing) or what was
    // committed (arriving), or never will: the keys typed since go on. True: there is
    // something to redraw.
    bool keyArrived();
    // The host turns the input method off because of an Escape: what was typed
    // after that, ahead of a conversion, is for the application as well.
    void giveBackQueued();
    // What was typed after a key that ended what this session is for (a blank of a phrase).
    std::deque<Key> takeQueuedKeys() { return std::exchange(queuedKeys_, {}); }
    // A key that another session has made of what was pressed (a chord, a kana of a thumb key),
    // as if it had been typed ahead.
    void takeOver(const Key &key);
    // The keys that are down there and have yet to type something, and its input mode.
    void takeOver(Session &other);
    // Whether something is offered after a commit (nothing is composed), which goes when the
    // caret does.
    bool offering() const {
        return nextSelected_ < 0 && mode_ != Mode::Conversion &&
               (!next_.empty() || fix_ || suggested_ || proof_ || menu_ || assist_ ||
                sendWarning_);
    }
    // The application asks to convert the text that is selected in it again (a menu
    // of it has that), as the key does. False: that is nothing to convert, or
    // something is composed already.
    bool reconvert();
    bool canReconvert(const std::string &text) const { return !reconvertible(text).empty(); }
    // Takes it away, e.g. because the caret moved. True: there was something.
    bool dismissOffer();
    // The same, if the application tells that the caret is elsewhere by now.
    bool checkOffer();
    // Delivers a backend result. Returns true if it was for this session.
    bool onResult(ConversionResult &result);

    // Whether there is input not committed yet (or keys of a chord are down).
    bool composing() const {
        return !isEmpty() || mode_ == Mode::Conversion || chord_.active() ||
               layoutKeys_.pending() || fill_;
    }
    bool busy() const;
    // Whether keys are down that have yet to type something.
    bool pressesKeys() const { return chord_.pending() || layoutKeys_.pending(); }
    // Whether there is nothing that a key could be for: nothing is typed, chosen or waited for.
    bool isIdle() const {
        return !composing() && !menu_ && !proof_ && !assist_ && queuedKeys_.empty() && !busy();
    }

private:
    enum class Mode { Input, Conversion };
    struct Live;

    void notePressed(const Key &key);
    bool takeKey(const Key &key); // processKey, but for the end of a sentence
    bool feedKey(const Key &key);
    bool dispatchKey(const Key &key);
    // Whether nothing is typed. (Of a segment being changed nothing may be left.)
    bool isEmpty() const { return composer_.empty() && !edited_; }
    // (A key of a chord that was typed may still be down.)
    bool idle() const {
        return isEmpty() && mode_ != Mode::Conversion && !chord_.pending() &&
               !layoutKeys_.pending();
    }
    bool isChordKey(const Key &key) const;
    void typeChords(const std::vector<ChordKeys> &chords);
    void pressInstead(const KeyBinding &binding);
    unsigned layoutKeyOf(const Key &key) const;
    std::vector<Key> keysOf(const Key &key); // what the keys of a layout are now
    void typeLayout(const std::vector<LayoutKeys::Typed> &typed);
    void clearLayoutKeys() {
        layoutKeys_.clear();
        layoutDown_.clear();
    }
    void forgetKeysDown() {
        chord_.clear();
        thumbs_.clear();
        clearLayoutKeys();
    }
    size_t closedBrackets(const std::string &text);
    size_t closedWithin(const std::string &text);
    // What is composed was in the application with its closing bracket: that
    // right of the caret is another.
    bool ownBracket_ = false;
    // Those that were put right of the caret by keys typed ahead: an application
    // may not tell of them yet.
    std::u32string closing_;
    // All that were put there, as long as nothing but Aster changed the text or moved the
    // caret.
    std::u32string closers_;
    std::u32string rightOfCaret();
    void passBrackets(const std::u32string &passed);
    bool closedLast_ = false; // what was committed last went over a bracket
    void closeBracket();
    void takeBackBrackets();
    // How to do something: `before`, the name of its key and `after` it. Empty
    // when the user has no key for it.
    std::string hint(KeyAction action, const char *after, const char *before = "") const;
    void replayQueuedKeys();
    void giveBack(const Key &key);
    void waitForKey();
    bool waits(const Key &key);
    bool mustWait(const Key &key) const;
    bool commitQueued() const;
    void cancelPending();
    void requestPrediction();
    void submit(ConversionRequest request);
    bool requestLive();
    TypedKeys liveKeys() const;
    void guessLive();
    void convertLive();
    void onLive(ConversionResult &result);
    void cancelLive();
    void clearLive();
    bool looksWhileTyping() const;
    bool startsEnglish(const Key &key) const;
    bool startsShortcode() const;
    bool isColonOfWord(const Key &key) const;
    bool waitsForWordsOnly(const Key &key) const;
    bool waitForWords(const Key &key);
    const Live *wordsTyped() const;
    const Live *endsInWord() const;
    bool eraseKeyOfWord();
    void settleWords(bool english = false);
    const Live *liveShown() const;
    Live composeLive();
    bool waitForLive(const Key &key);
    void keepForLive(const Key &key);
    // The end of a sentence commits it (autocommit.cpp).
    enum class TypedAfter { Nothing, Commit, Candidate }; // (right after it)
    void commitTyped(TypedAfter after);
    void commitTypedByThumb();
    void commitSentence(const Key &end);
    void onPeriod(const ConversionResult &result);
    bool endedSentence() const;
    void clearPrediction();
    void selectSuggestions();
    void updateCompletions();
    bool handleCompletionSelectKey(const Key &key);
    void acceptCompletion(int index);
    size_t shortcodeLength() const;
    void endShortcode();
    void beginTyping();
    void insertChar(char ch);
    void insertChord(const Key &key);
    ThumbFace thumbOf(const Key &key) const;
    bool isHeldThumb(const Key &key) const;
    // Whether a letter belongs to an English word or a shortcode, whatever makes
    // kana otherwise. (A key typed while converting begins anew.)
    bool typesLetters() const {
        return mode_ == Mode::Input &&
               (composer_.alphaMode() || shortcodeMode_ || completionSelected_ >= 0);
    }
    bool thumbShiftActive(const Key &key) const;
    bool processThumbShift(const Key &key);
    void pressedAlone(const Key &key);
    void retypeLast(char32_t kana);
    char32_t kanaOf(const Key &key) const;
    bool typeKey(const Key &key);
    // Replaces the composition with what it was meant to be when the keys
    // were typed one key off to the side (before converting all of it).
    void tryCorrectKeyShift();
    // Converts all that was typed, or what was meant by it.
    void convertTyped();
    // The words that stay as they are typed: English ones, and tokens
    // (tokens.h).
    // Whether English is looked for among the keys. (Not with a table like AZIK, in which most
    // words are kana that Japanese has as well.)
    bool findsEnglish() const {
        return config_.correctEnglish &&
               !(config_.romajiTable && config_.romajiTable->standsAlone());
    }
    bool mayTypeWords() const;
    bool mayHaveWords(std::u32string_view kana, bool typing = false) const;
    bool requestEnglish();
    void onEnglish(ConversionResult &result);
    std::u32string readingWithWords(const ConversionResult &result, std::string_view keys) const;
    std::vector<std::string> romajiAround(const std::vector<std::string> &words,
                                          std::string_view keys) const;
    std::string typedWithWords(const std::vector<std::pair<std::string, std::string>> &words) const;
    TypedKeys typedKeys() const;
    std::string pressedKeys() const;
    std::string withEnglishWritten(const std::string &text) const;
    std::string withKanaMarks(const std::string &text) const;
    // Whether what is composed is an address or the like and nothing else.
    bool isOnlyToken() const;
    // Undoes in `styled` what a setting changed in the tokens of `text`.
    void keepTokens(const std::u32string &text, std::u32string &styled) const;
    std::shared_ptr<const RomajiTable> romajiTable() const; // null: the standard one
    std::u32string kanaOfKeys(std::string_view keys) const; // as they are typed here
    std::string composedKeys(size_t end = std::string::npos) const;
    std::u32string kanaTyped() const;
    void dropLastKey(bool pressed);
    bool typedMakes(const std::u32string &kana) const;
    bool hasRepeats() const;
    bool closeShortcode(const std::string &code, size_t length);
    bool handleInputKey(const Key &key);
    bool handleConversionKey(const Key &key);

    // `seen`: what the live conversion showed before that (null: it is there still).
    void startConversion(size_t length, bool useModel = true, const Live *seen = nullptr);
    void selectVariant(int variant);
    void selectAlpha(bool fullWidth);
    void forgetSelected();
    void blockSelected();

    using Form = std::pair<std::string_view, std::string_view>; // of a Computed: kind, form
    // Segment by segment (文節): the conversion of the whole taken apart.
    struct Segment {
        std::u32string reading;
        std::string text;    // as a candidate
        std::string shown;   // as shown
        std::string initial; // the text it had in the whole (empty: cut anew)
        bool fresh = false;  // not converted yet
        bool chosen = false; // learned on its own
        bool computed = false; // a date and so on: not learned
        Form form = {};        // how it is written, if it is one
        bool known = false;    // learned before
        bool symbol = false;   // an emoji and so on: without furigana
        bool emoji = false;    // one of those
        bool asIs = false;     // not in the width that is set (distinct_)
    };
    // A conversion and its candidates, to go back to.
    struct Converting {
        std::vector<std::string> candidates;
        std::unordered_map<std::string, std::string> comments;
        std::unordered_set<std::string> noMeaning;
        std::unordered_set<std::string> verbatim;
        std::unordered_set<std::string> computed;
        std::unordered_map<std::string, Form> forms;
        std::vector<std::string> learned;
        std::vector<std::string> unlearned;
        std::unordered_set<std::string> elsewhere;
        std::string corrected;
        std::string correctedReading;
        std::string english; // englishTyped_
        bool predicted = false;
        int selected = 0;
        size_t begin = 0;
        size_t length = 0;
        std::vector<Segment> segments;
        size_t active = 0;
        std::shared_ptr<const Converting> whole;
    };
    // The candidate with the readings of its kanji (学校（がっこう）).
    void nextFurigana();
    void requestFurigana(const std::u32string &reading);
    void onFurigana(const ConversionResult &result);
    bool hasFurigana() const;
    void clearFurigana();
    std::string withFurigana(const std::string &text, const std::u32string &reading,
                             bool asIs) const;
    // The selected candidate as it is committed.
    std::string shownSelected() const;
    std::string shownSegment(const Segment &segment) const;
    Converting saveConverting() const;
    void restoreConverting(Converting state);
    // The reading of what is being converted: all of it, the start of it, or
    // a segment.
    std::u32string converted() const;
    void beginCandidates(const std::u32string &reading, bool whole);
    bool requestSegments(bool last);
    void goOnToRest();
    void onSegments(const ConversionResult &result);
    void stopConverting(bool left);
    void clearSegments();
    void leaveSegments();
    void activateSegment(size_t index);
    void storeSegment();
    void selectAsShown(Segment &segment);
    void moveBoundary(bool expand);
    bool convertFresh();
    // Whether a key goes on from a segment whose candidates are on their way.
    bool passesSegment(const Key &key) const;
    void onFresh(ConversionResult &result);
    std::string firstOf(ConversionResult &result);
    void commitSegments(bool learned = true);
    std::vector<std::string> typedFor(size_t begin, size_t length) const;
    void trimTyped();
    // Leaves out what the user blocked for `reading` (as text or as stored).
    void removeBlocked(std::vector<std::string> &texts, const std::string &reading,
                       bool prediction);
    std::vector<std::string> learnedFirst() const;
    void expandTemplates(ConversionResult &result);
    const std::string &asStored(const std::string &text) const;
    void addMeanings(SessionView &view);
    void requestCorrection();
    bool requestSlip();
    void requestTypo();
    void offerCorrected(const std::string &text, const std::string &reading, const std::string &told);
    void onCorrection(ConversionResult &result);
    void insertComputed(std::vector<std::string> &candidates, const std::u32string &reading,
                        bool whole);
    void noteForm(const Form &form);
    void commitSelected(bool continueRest);
    void commitText(const std::string &text, bool converted = false);
    void notePhrase(size_t length, bool converted);
    void toggle(KeyAction action);
    void pauseLearning();
    // As the user's settings show punctuation (、 → ，): the reading and what
    // is learned keep 、。.
    std::string styled(const std::string &text) const;
    std::string styledAfter(const std::string &before, const std::string &text) const;
    std::u32string styledInput(const std::u32string &text) const;
    // A candidate, suggestion or live conversion for `reading` (by default,
    // what is converted): symbols and emoticons stay as they are.
    std::string shown(const std::string &candidate) const;
    std::string shown(const std::string &candidate, const std::u32string &reading) const;
    std::string shownLive(const Live &live, const std::string &rest) const;
    // `right` after `left`, with a space between if the settings want one.
    std::string joined(const std::string &left, const std::string &right) const;
    // `text` as it goes into the application, after what is there.
    std::string afterCaret(const std::string &text);
    bool isLive() const { return config_.liveConversion && kanaMode_ == KanaMode::Hiragana; }
    void switchKana(KanaMode mode);
    std::u32string inMode(const std::u32string &kana) const;
    std::u32string typedShown(const std::u32string &text) const;
    size_t caretShown(const std::u32string &text) const;
    KanaMode kanaMode_ = KanaMode::Hiragana;
    // Keeps two candidates from looking the same (！ as !, and !).
    void distinguishCandidates();
    std::string unstyled(const std::string &text) const;
    void commitAll();

    // What was typed, converted while typing.
    struct Live {
        std::u32string typed;   // all there was then
        std::u32string asked;   // the keys of it, if it may have words in it (liveKeys)
        std::u32string kana;    // the beginning of it the text stands for
        std::string keys;       // and the romaji, while its English words are asked for
        std::u32string reading; // how that was read: with its English words in it
        std::vector<std::pair<std::string, std::string>> words; // as englishWords_
        std::string word;       // it is this English word (`reading` is its kana)
        bool whole = true;      // of whole kana: what is typed next leaves it as it is
        bool plain = false;     // not converted: the reading, for the tokens in it
        std::string found;      // the keys that the words were found in
        bool guessed = false;   // the last word with what was typed since, not looked at yet
        std::string text;       // empty: there is none
        std::vector<std::string> learned; // the texts learned for the reading
    };

    // English that goes on from word to word (englishrun.cpp).
    struct Run {
        size_t words = 0;    // of English right before the caret (more than two are two)
        bool spaced = false; // and a space after them
        std::string last;    // the last of them
    };
    bool goesOn() const;
    bool takesCapitals() const;
    std::string keysBefore() const;
    TypedKeys afterWords(TypedKeys keys) const;
    ConversionResult ofTyped(ConversionResult result, std::string_view keys,
                             size_t complete) const;
    std::u32string readAnswer(ConversionResult &result, std::string_view keys,
                              size_t complete) const;
    std::u32string asWritten(const std::u32string &reading,
                             const std::vector<std::string> &words) const;
    void retype(Composer &composer) const;
    void dropSpace();
    void resumeTyping(std::string keys, std::string written);
    bool canLead(const std::string &keys) const;
    bool goOnInEnglish(const Key &key);
    bool goOnAfterCapital(const Key &key);
    void leaveLead();
    bool endWord();
    void onWord(ConversionResult &result);
    void commitWords(std::string text);
    void noteRun(const std::string &text);
    Run runBefore();
    bool followsEnglish();

    // The state to go back to when a commit is taken back.
    struct Learned {
        std::string reading;
        std::string text;
    };
    struct Undo {
        std::string text;    // committed (、。 as stored)
        std::string shown;   // as it went into the application (，．)
        std::u32string kana; // the reading of all of it
        std::vector<Learned> learned;
        // Phrases filled in, as they are in the dictionary.
        std::unordered_map<std::string, std::string> templates;
        std::unordered_map<std::string, size_t> carets;
        std::string behind;      // the end of `shown`, which is right of the caret
        bool converting = false; // `state` is set
        bool pieces = false;     // committed piece by piece: converted again
        bool predicted = false;  // a prediction (also one that was clicked)
        bool computed = false;   // it is, or has, a date or a result
        bool known = false;      // a live conversion that was learned before
        std::string replaced;    // the selected text it took the place of (then, and if it
                                 // was put in again, `kana` is empty)
        std::string typed;       // the keys (not if committed piece by piece)
        std::vector<TypedChord> chords;
        bool typedEdited = false;
        std::string keyShift;    // the same, if the reading was corrected
        std::string word;        // the English word that it is (englishTyped_)
        std::vector<std::pair<std::string, std::string>> english; // englishWords_
        std::string reconverted; // the text that was converted again
        Live live;               // the words shown as they were typed (Live::plain)
        bool shortcode = false;  // a shortcode was being typed, with
        size_t right = 0;        // so many characters right of the caret
        Run run;                 // what was before it,
        size_t lead = 0;         // and what it began with (lead_)
        std::string leadWritten;
        Converting state;
    };
    static bool hasPhrase(const Undo &undo);
    static uint64_t newRequestId();
    void keepUndo(std::optional<Undo> undo);
    void noteRecent(const std::string &text, const std::string &shown);
    void unnoteRecent(const std::string &text, const std::string &shown);

    // After a commit (aftercommit.cpp).
    void noteCommit(const std::string &shown);
    void startAfterCommit();
    void keepPiece();
    void endSentence();
    void requestPhrase();
    void requestSuggestion();
    void onSuggestion(const ConversionResult &result);
    void requestReview();
    void onNext(const ConversionResult &result);
    void onReview(const ConversionResult &result);
    // Another homophone in what the live conversion shows, nearly as likely as its own.
    struct Rival {
        std::u32string kana;     // what was typed
        std::string text, other; // all of it as it is shown, and with the other
        std::string word;        // the other
        std::string mine;        // that it is in place of
    };
    // What the keys of a live conversion may have been meant for, if one of them was a slip
    // (meant.cpp).
    struct Meant {
        std::u32string kana;    // what was typed
        std::u32string reading; // what was meant,
        std::string text;       // and what that is converted to
    };
    struct Unmeant { // what was typed, once the other is in its place
        Composer composer;
        std::string typed;
        std::vector<TypedChord> chords;
        Live live;
        std::u32string instead;
    };
    void requestMeant();
    void onMeant(ConversionResult &result);
    bool meantShown() const;
    std::string tellMeant() const;
    bool takeMeant();
    void requestRival();
    void onRival(const ConversionResult &result);
    const Rival *rivalShown() const;
    bool takeRival();
    bool dismissAfterCommit();
    bool stillAfterCommit();
    bool wantsAfterCommit(const Key &key) const;
    void selectNext(int index);
    void commitNext(int index);
    bool handleNextSelectKey(const Key &key);
    bool fixCommit();
    struct Fix;
    void putFixed(const Fix &fix);
    void viewAfterCommit(SessionView &view) const;

    // What is typed as it is, with the input method on (direct.cpp).
    enum class Place { Message, Line, Within }; // at the beginning of the one or the other
    enum class Direct { No, Word, Line };       // until a space, or until Enter
    Place place();
    bool typesOther(const Key &key) const;
    Direct commandOf(const Key &key);
    bool goesDirect(const Key &key, bool ahead = false) const;
    void notePassed(const Key &key);
    void noteLine(char key);
    bool commitLineMark();

    // Changing what is composed word by word, or in one of its segments (retyping.cpp).
    struct Edited;
    void goByWord(const Key &key, KeyAction action);
    void onWords(const ConversionResult &result);
    void editSegment();
    void editReading();
    std::optional<bool> handleEditingKey(const Key &key);
    void putBackEdited();
    void showEdited(std::optional<Segment> segment);
    void takeEdited(std::optional<Segment> segment);
    void restoreEdited();
    void commitEdited();
    void viewEdited(SessionView &view) const;

    // Phrases with parts to be typed (fill.h): 〔名前〕様. True: it is being filled in now,
    // and not committed. `undo`: what takes the commit back.
    static bool hasBlanks(const std::string &stored);
    bool startFill(const std::string &display, std::optional<Undo> &undo);
    void commitFilled(const std::string &text);
    void fillKey(const Key &key);
    void fillMade(const Key &key); // (see takeOver)
    // What a key or an answer made of it (as Fill::Done).
    void endFill(int done);

    // Looking at a selected text (proofread.cpp).
    enum class ProofKey { Change, Keep, Other, Stop, Nothing };
    std::string selectedText();
    bool startProofreading(const std::string &left);
    // The paragraph left of the caret, or what it ends with. `now`: only right after a commit.
    std::string leftToProofread(bool now);
    bool proofread(const std::string &text, bool left);
    std::string leftText();
    bool isLeft(const std::string &text) const;
    void replaceLeft(const std::string &before, const std::string &after, const std::string &told);
    void proofreadNext();
    void onProofread(const ConversionResult &result);
    bool finishProofreading();
    void chooseWord(bool instead);
    std::optional<ProofKey> proofKey(const Key &key) const;
    void handleProofKey(ProofKey key);
    void viewProof(SessionView &view) const;

    // Changing a selected text: its letters, or its readings (selection.cpp).
    std::string changing();
    bool mayChange() const;
    std::u32string afterChanging();
    std::string selectionFor(KeyAction action);
    std::string selectionFor(KeyAction action, const std::string &text) const;
    std::string restylable(const std::string &text) const;
    bool changeSelection(KeyAction action);
    void onSelectionChange(const ConversionResult &result);
    void whenSettled(const std::string &selected, std::function<void()> then);
    void askAbout(const std::string &selected, std::function<void()> ask);
    void leaveText(const std::string &told);
    void replaceSelection(const std::string &before, const std::string &after,
                          const std::string &told = {}, bool asIs = false);
    void offerChanged(const std::string &after, const std::string &told, bool asIs,
                      const char *comment = "書き換え");
    std::string hintToUndo() const;
    std::vector<KeyAction> changesOfText();
    bool openSelectionMenu();
    void openCandidateMenu();
    static std::string lengthOf(const std::u32string &text);
    std::vector<Rephrasing> charactersOf(const std::string &text) const;
    void openCharacters();
    bool takeLeft();
    bool openLeftChanges();
    bool translateLeft();
    bool openChanges();
    void closeMenu();
    // What else can be done (operations.cpp).
    std::string operationName(KeyAction action) const;
    std::vector<KeyAction> operationsNow(const std::string &typed);
    bool offersOperations();
    bool openOperations();
    void showOperations();
    void typeInOperations(char32_t c);
    std::u32string kanaOfTyped(const std::string &typed) const;
    // The phrases of the user's dictionary (phrases.cpp).
    bool openPhrases();
    void onPhrases(const ConversionResult &result);
    void typeInPhrases(char32_t c);
    void commitPhrase(size_t index);
    void viewPhrases(SessionView &view) const;
    void runOperation(KeyAction action);
    void openSettings();
    void openHandwriting();
    void viewOperations(SessionView &view) const;
    // Putting in what is on the clipboard (paste.cpp).
    bool openPaste();
    void choosePaste(size_t index);
    void pasteText(const std::string &pasted, const std::string &told);
    struct Recent {
        std::string text;
        bool passage = false; // it was written in more than one
    };
    std::vector<Recent> recentTexts();
    void notePlace();
    void writePassage(const std::u32string &text);
    void takeFromPassage(const std::u32string &text);
    void notePassage(const Key &key);
    struct {
        uint64_t id = 0;     // the text that is being written (RecentCommits::write; 0: none)
        std::string between; // what was typed since the last commit, which the application got
        bool fresh = false;  // the next commit begins another
    } passage_;
    bool openRecentCommits();
    void forgetRecent(size_t index);
    void commitRecent(const std::string &text);
    std::vector<Rephrasing> rephrasings(const std::string &text);
    bool openRephrasings();
    std::vector<Rephrasing> rewritable(const std::string &text) const;
    bool openRewritings();
    std::string honorable(const std::string &text) const;
    bool askHonorifics();
    void onHonorifics(const ConversionResult &result);
    // The words that a selected text may be, if anything can be told about it.
    std::vector<std::string> wordsToLookUp(const std::string &text);
    bool canLookUp(const std::string &text);
    bool openLookUp();
    void lookUp(); // the text of the menu
    void onLookedUp(const ConversionResult &result);
    enum class MenuKey {
        Choose, Next, Prev, NextPage, PrevPage, Forget, Back, Stop, Nothing,
        Type, // (what is typed looks for an operation)
    };
    std::optional<std::pair<MenuKey, size_t>> menuKey(const Key &key) const;
    void handleMenuKey(MenuKey key, size_t index);
    void chooseFromMenu(size_t index);
    void viewMenu(SessionView &view) const;
    bool restyleSelection();
    void restyle(const std::string &text, const ConversionResult &result);
    std::string respellable(const std::string &text) const;
    bool respellSelection();
    void respell(const std::string &text, std::u32string_view words, size_t changed);
    void requestRewriting(RequestKind kind, const std::string &text);
    void onRewritten(const ConversionResult &result);

    // Having a language model write a selected text in another way (assist.cpp).
    enum class AssistKey { Take, Next, Prev, Stop, Nothing };
    std::string assistable(const std::string &text) const;
    bool openAssistant();
    // `sent`: what the model gets, if that is not the text.
    void askAssistant(const std::string &text, const AssistantCommand &command,
                      const std::string &sent = {});
    bool mayWrite() const;
    std::string leftToGoOn();
    bool askToGoOn();
    bool askToReply();
    void stopAssistant();
    void onAssisted(const ConversionResult &result);
    std::optional<AssistKey> assistKey(const Key &key) const;
    void handleAssistKey(AssistKey key);
    void takeAssisted();
    void viewAssist(SessionView &view) const;
    // The same, with the model that only translates.
    std::string translatable(const std::string &text) const;
    std::string speakable(const std::string &text) const;
    std::vector<Rephrasing> languages() const;
    bool openLanguages();
    void selectLanguage();
    void translateTo(const std::string &text, const Rephrasing &language);
    bool translate();
    void translateCandidate(const Key &key);

    // A commit before the last one that goes on with it: to be taken back as well.
    struct Former {
        std::string text, shown; // as in Undo
        std::u32string kana;
        std::vector<Learned> learned;
        std::vector<std::pair<std::string, std::string>> english;
        bool predicted = false; // `kana` is only the beginning of its reading
        bool computed = false;  // it is not to be learned
        bool closed = false;    // it went over a closing bracket
    };
    std::optional<Undo> undoFor(const std::string &text, const std::string &shown);
    static Former formerOf(const Undo &undo);
    void keepFormer();
    void forgetRow();
    void noteAdded(const std::u32string &text);
    void noteDeleted(const std::u32string &text);
    bool canTakeBack(const std::string &shown) const;
    bool canErase(const std::string &shown) const;
    void takeBack(const std::string &shown, std::function<void()> then);
    void restoreUndone(Undo undo);
    bool undoFormer();
    void onFormerReading(const ConversionResult &result);
    void joinFormer();
    void offerCommitted();
    bool putBackJoined();
    bool canUndo();
    enum class Told { Nothing, End, All };
    Told toldOfCommit();
    bool undoCommit(std::function<void()> then = nullptr);
    bool addWord();
    bool addSelected(const std::string &text);
    void tellAddWord(const std::string &told);
    void saveWord(const std::string &reading);
    void onWordReading(const ConversionResult &result);
    std::string selectedWord();
    std::string wordIn(const std::string &text) const;
    std::u32string kanaOfLetters(const std::string &text) const;

    // Converting again what is in the application (reconvert.cpp).
    struct LeftText {
        std::string text;    // what is left of the caret
        std::u32string kana; // that its letters make (empty: it is to be read)
    };
    struct Reread {
        std::string text;       // as it is in the application
        bool left = false;      // left of the caret, not selected
        std::u32string reading; // of all of it, once its segments are asked for
    };
    std::optional<KeyAction> idleAction(const Key &key) const;
    bool reconvertsLeft(const Key &key, std::optional<KeyAction> action) const;
    std::string reconvertible();
    std::string reconvertible(const std::string &text) const;
    LeftText leftOfCaret();
    bool reconvertCommit();
    bool reconvertSelected();
    bool reconvertLeft();
    void requestReading(std::string text, bool left);
    void onReading(const ConversionResult &result);
    void convertLast(const Reread &text, const ConversionResult &result);
    void convertAgain(const std::string &text, const std::u32string &kana, bool left);
    void startAgain(const std::string &text, const std::u32string &kana);
    bool restoreReconverted();
    void clear();
    void updateUI();

    void insertPostalCodes(std::vector<std::string> &candidates, const std::u32string &reading);
    std::vector<std::string> translationsOf(const std::string &best, const std::string &reading);
    bool canLearn() const;
    void learn(size_t length, const std::string &text);
    void noteEmoji(const std::string &committed);
    bool isEmoji(const std::string &candidate) const;
    void forgetEmoji();
    std::string leftContext();
    ZenzCondition condition();
    ZenzCondition segmentCondition(size_t index);

    Backend &backend_;
    SessionHost &host_;
    const SessionConfig &config_;

    Composer composer_;
    Mode mode_ = Mode::Input;
    std::vector<std::string> candidates_;
    // Comments shown next to candidates (絵文字, 矢印 左, もしかして: ...).
    std::unordered_map<std::string, std::string> candidateComments_;
    std::unordered_set<std::string> noMeaning_; // emoji, symbols: no meaning shown
    std::unordered_set<std::string> verbatim_;  // emoji, symbols, emoticons: not styled
    std::unordered_set<std::string> distinct_;  // not styled: another one looks like that
    std::unordered_set<std::string> computed_;  // dates, results: never learned
    std::unordered_map<std::string, Form> forms_; // how the dates and numbers are written
    // The candidates learned, and the order of all without what was learned.
    std::vector<std::string> learned_;
    std::vector<std::string> unlearned_;
    // Of those learned, the ones chosen after other text: not put first.
    std::unordered_set<std::string> elsewhere_;
    // Phrases with the date and so on filled in, and as they are in the
    // dictionary (what is learned: a date would be wrong tomorrow).
    std::unordered_map<std::string, std::string> templates_;
    std::unordered_map<std::string, size_t> carets_; // of those, how much is behind the caret
    size_t placing_ = 0;  // the same, of what is being committed (undoFor)
    std::string placed_;  // and what went there (commitText)
    std::optional<Learned> added_; // to the user's dictionary, by the last key
    std::string notice_; // shown once, in the status line
    int furigana_ = -1;       // the FuriganaStyle the readings are shown in
    std::string furiganaOf_;  // the candidate they are for, and
    std::vector<std::pair<std::string, std::u32string>> furiganaParts_; // its segments
    uint64_t furiganaId_ = 0; // request for them
    int selected_ = 0;
    size_t convBegin_ = 0;   // kana characters before what is being converted
    size_t convLength_ = 0;  // and number of them being converted
    std::vector<Segment> segments_; // (none: the whole is converted)
    size_t active_ = 0;             // the one whose candidates are shown
    std::shared_ptr<const Converting> whole_; // what they were cut from
    // The conversion before one of its segments was changed, to go back to, and the
    // segments as they are now: what is composed is the reading of the active one.
    struct Edited {
        std::vector<Segment> segments;
        size_t active = 0;
        Converting state;
        Composer composer;
        std::string typed; // and so on, as in Undo
        std::vector<TypedChord> chords;
        bool typedEdited = false;
        std::string keyShift;
        std::string word;
        std::vector<std::pair<std::string, std::string>> english;
        std::optional<std::string> spaceTyped;
        Run run;
        size_t lead = 0;
        std::string leadWritten;
    };
    std::unique_ptr<Edited> edited_;
    std::unique_ptr<Fill> fill_;
    std::unique_ptr<Undo> filled_; // what was composed before
    uint64_t wordsId_ = 0; // request for the words of what is typed,
    KeyAction wordsFor_ = KeyAction::WordLeft; // to do this
    uint64_t segmentsId_ = 0; // request for the segments
    uint64_t activeId_ = 0;   // the last one for the candidates of one of them
    bool segmentsLast_ = false; // to start at the last of them
    uint64_t freshId_ = 0;    // request for a segment other than the active one
    size_t fresh_ = 0;        // which one
    std::string typed_;         // keys typed into the composition: the romaji
    // The chords among them. (Those that it does not have any more are dropped
    // when the next key is typed: chordsIn.)
    std::vector<TypedChord> chords_;
    bool afterChord_ = false;  // the last key was one of them: N may go on with it (joinsN)
    bool typedEdited_ = false; // some were deleted: looked at, so no slip
    Run run_; // what is composed comes after this,
    size_t lead_ = 0; // and begins with a word of English that is so many of the keys,
    std::string leadWritten_; // as it is usually written
    std::optional<std::string> spaceTyped_; // the keys, when a space converted them
    uint64_t wordId_ = 0; // request whether a space follows a word of English (endWord)
    std::string keyShiftTyped_; // the keys, when the reading was corrected
    std::string englishTyped_;  // the keys, when they were an English word
    std::string englishToo_;    // and when they are one, but rather kana (for the next conversion)
    uint64_t englishId_ = 0;    // request for the English words in what was typed
    // Those words, and how they are usually written (github: GitHub). When there
    // are any, it was for them that the reading was corrected.
    std::vector<std::pair<std::string, std::string>> englishWords_;
    uint64_t correctionId_ = 0;     // request for what was meant, if the keys were a slip
    std::optional<Slips::Found> slip_; // that is for this word, not for the keys
    std::string corrected_;         // the candidate for it
    std::string correctedReading_;  // and how it reads
    bool predicted_ = false;        // the candidates are predictions: the
                                    // reading may be only the start of theirs
    std::optional<Undo> undo_;      // the last commit, until another key
    std::vector<Former> former_;    // those before it, the last one at the end
    std::optional<Former> joined_;  // what was just taken back, until another key
    uint64_t formerId_ = 0;         // asked for the reading of one of them
    // What was committed up to the caret, as long as nothing else can have changed
    // the text: no key went to the application meanwhile.
    std::u32string row_;
    // What is known of the line of the caret without that: the characters since it began.
    struct Line {
        Place begins = Place::Message;
        size_t length = 0;
    };
    Line line_;
    Direct direct_ = Direct::No; // a command is typed,
    size_t directKeys_ = 0;      // with so many keys so far
    bool atLine_ = false;        // what is composed began with a line, maybe with a mark
    Pace pace_;                  // how it was typed since the last commit
    std::optional<std::chrono::steady_clock::time_point> pressedLast_; // the last key, if it was
                                 // for the session,
    uint32_t pressedAt_ = 0;     // and its time (Key::time)
    std::function<void()> afterKeys_; // once the BackSpaces are there (takeBack)
    Undo committed_;                // pieces committed of the current reading
    std::vector<Learned> learning_; // learned with the commit being made
    bool afterCommit_ = false;  // something was committed by this key
    std::string beforeCommit_;  // what was left of it, and
    std::string shownCommit_;   // the text
    uint64_t nextId_ = 0;       // request for what may come next
    std::vector<Learned> next_; // which is this
    int nextSelected_ = -1;     // the one chosen, not yet committed
    struct Piece {
        std::u32string reading;
        std::string text;
        std::string shown;
        std::string before;  // the text left of it
        bool chosen = false; // by the user, not only accepted
        std::vector<Learned> learned;
    };
    void keepSentence(const Piece *piece); // (nullptr: none that is kept)
    std::vector<Piece> pieces_; // the last commits of the sentence
    std::vector<Piece> sentence_; // all of them since it began (PredictPhrases)
    uint64_t meantId_ = 0;      // request for what was meant
    std::u32string meantAsked_; // by this
    Meant meant_;
    std::optional<Unmeant> unmeant_;
    uint64_t rivalId_ = 0;      // request for another homophone
    Rival rivalAsked_;          // of what (without `other`)
    Rival rival_;
    uint64_t reviewId_ = 0;     // request to look at them again
    struct Fix {
        std::string shown;   // what was committed
        std::string instead; // what to put there
        std::string text;    // the same, as it is stored
    };
    std::optional<Fix> fix_;
    uint64_t suggestId_ = 0;         // request for a word worth registering
    std::optional<Learned> suggested_; // which is this
    struct Proof {
        struct Word {
            size_t begin = 0; // in the text
            size_t length = 0;
            std::u32string instead;
            std::string reason = {}; // (empty: a homophone)
            bool take = false;
        };
        bool left = false;    // it is left of the caret, and not selected
        std::string shown;    // what is selected
        std::u32string text;  // the same
        std::vector<std::pair<size_t, size_t>> sentences;
        size_t next = 0;      // of them, being looked at
        ZenzCondition before; // what is left of the text
        std::vector<Word> words; // likely in the wrong kanji
        size_t at = 0;        // the one asked about
        bool keep = false;    // it is to stay (as far as chosen)
    };
    std::optional<Proof> proof_; // a selected text being looked at
    static std::optional<Proof::Word> proofWordOf(const std::string &instead,
                                                  const std::string &place);

    // A look at a message before it is sent (sendcheck.cpp).
    struct SendCheck {
        std::u32string sentence;
        std::vector<Proof::Word> words;
        bool told = false;
    };
    struct SendWarning {
        std::string text; // left of the caret
        std::vector<Proof::Word> words;
    };
    std::vector<std::u32string> sentencesToSend();
    const SendCheck *sendCheckOf(const std::u32string &sentence) const;
    void requestSendCheck();
    void onSendCheck(const ConversionResult &result);
    bool stopsSending(const Key &key);
    void tellBeforeSending();
    bool fixBeforeSending();
    void viewSendWarning(SessionView &view) const;
    std::deque<SendCheck> sendChecks_; // the latest first
    uint64_t sendId_ = 0;
    std::u32string sendAsked_;
    std::optional<SendWarning> sendWarning_;
    struct Menu {
        std::string text;                // selected
        std::vector<KeyAction> actions;  // what may be made of it
        std::string said;                // the first of the words for it
        KeyAction chosen = KeyAction::EditSelection; // the one that has a list of its own:
        std::vector<Rephrasing> words;   // to choose one (Rephrase, and Rewrite and Honorific:
                                         // with comments)
        struct Sense {
            std::string text;
            std::string word; // that has it, if it is not the text itself
        };
        std::vector<Sense> senses; // to be read (LookUp)
        std::string reading;       // the same
        bool asked = false;        // the reading is waited for
        std::vector<AssistantCommand> commands; // the same, for Assist
        std::vector<Recent> recent; // or a list of its own: the last commits
        std::vector<KeyAction> operations; // the same, for Operations
        std::string typed;                 // to find one
        struct Phrase {
            std::string reading;
            std::string stored; // as it is in the dictionary
            std::string shown;
        };
        std::vector<Phrase> phrases; // the same, for Phrases
        std::vector<size_t> found;   // which of them fit what was typed
        struct Paste {
            std::string name;
            std::string text; // what is put in, or
            KeyAction then = KeyAction::PasteAs; // what is to be made of it first
        };
        std::vector<Paste> pastes; // the same, for PasteAs
        size_t selected = 0;
        bool further() const {
            return !words.empty() || !commands.empty() || chosen == KeyAction::LookUp ||
                   chosen == KeyAction::Operations || chosen == KeyAction::Phrases;
        }
        size_t size() const {
            return chosen == KeyAction::LookUp ? std::max<size_t>(senses.size(), 1)
                   : chosen == KeyAction::Operations ? operations.size()
                   : chosen == KeyAction::Phrases    ? found.size()
                   : chosen == KeyAction::PasteAs    ? pastes.size()
                   : further() ? words.size() + commands.size()
                               : actions.size() + recent.size();
        }
    };
    std::string language_;      // chosen last (its code)
    std::optional<Menu> menu_; // what to do with a selected text (or what to put in), being chosen
    // What text that is, or that a language model or the backend was asked about:
    enum class From {
        Selection, // what is selected in the application, or
        Candidate, // the candidate that is chosen (or that of the active segment), or
        Clipboard, // what is there, to be put in, or
        Left,      // what is left of the caret (in a terminal, in its line):
    };
    From from_ = From::Selection;
    std::string clip_; // of the last two
    struct Assist {
        std::string text;    // selected
        std::string name;    // of what is made of it
        std::string written; // by the language model (none: it is waited for)
        std::vector<std::string> lines; // the same, to be shown
        std::string changes; // what differs, if that can be told
        size_t page = 0;     // of the lines
        std::string into;    // the language that it is put into, by the model for that (none: it is
                             // asked of a language model)
        enum class Writes { Nothing, More, Reply };
        Writes writes = Writes::Nothing; // a text of its own: what comes next, or an answer
        std::string received;            // that it is an answer to
    };
    std::optional<Assist> assist_;
    uint64_t assistId_ = 0; // request for it
    uint64_t proofId_ = 0;       // request for a sentence of it
    struct SelectionChange {
        KeyAction action;       // what is done to it
        std::string text;       // as it was selected
        std::u32string reading; // once it is known
    };
    std::optional<SelectionChange> selectionChange_;
    uint64_t selectionId_ = 0;      // request for its reading, or its segments
    uint64_t lookUpId_ = 0;         // request for the reading of a text that is looked up
    struct Rewriting {
        RequestKind kind = RequestKind::Restyle; // or Respell
        std::string text;                        // as it was selected
    };
    Rewriting rewriting_;
    uint64_t rewriteId_ = 0; // the request for it
    uint64_t honorificId_ = 0; // request for the ways to say a text out of respect
    uint64_t phrasesId_ = 0;   // request for the phrases
    std::string honored_;      // which is this
    uint64_t settlingId_ = 0; // waiting for the host (whenSettled)
    uint64_t arrivingId_ = 0; // waiting for a key to get to the application (waitForKey)
    Reread reread_;                 // the text whose reading was asked for
    uint64_t readingId_ = 0;        // the request (or that for its segments)
    // A predicted or a selected word being added to the user's dictionary, once
    // its whole reading is found.
    struct NewWord {
        std::string text;   // as shown
        std::string stored; // as it goes into the dictionary
        std::string typed;  // the reading, as far as typed (empty: selected)
    };
    NewWord newWord_;
    uint64_t newWordId_ = 0;        // the request
    std::string reconverted_;       // the text being converted again, as it was
    std::optional<Undo> takenBack_; // and the commit of it, if that was the last
    static constexpr size_t kHistoryLength = 40;
    std::u32string history_; // recently committed text (fallback context)
    bool historyPrivate_ = false; // some of it is from where nothing is to be learned
    void forgetPrivate();
    uint64_t pendingId_ = 0; // id of the conversion running in the background
    std::deque<Key> queuedKeys_; // keys typed while waiting for it
    ThumbShift thumbs_;          // keys held down in thumb-shift input
    Key thumbKey_;               // the thumb key pressed last
    Key thumbTyped_;             // the key typed last, and
    Composer beforeThumbTyped_;  // the composition before it
    std::optional<TypedAfter> typedAfter_; // it may become another kana (commitTyped)
    Chord chord_;                // keys held down in chorded input
    LayoutKeys layoutKeys_;      // the same by the user's own layout,
    std::vector<std::pair<Key, unsigned>> layoutDown_; // and which they are there
    std::map<unsigned, char> layoutLetters_; // what these keys are where a word is typed

    // Live conversion: the composition converted while typing.
    uint64_t liveId_ = 0; // running request for it (the English words come first)
    Live liveNext_;       // what that is for
    std::string liveBeforeConversion_; // what it showed when Space was pressed
    uint64_t liveBeforeId_ = 0;        // the conversion that this is for
    Live live_;           // the latest
    Live liveWords_;      // the words of what was typed last (it may not be converted yet)
    Live liveBefore_;     // that of less, for when the end of the latest becomes other kana
    bool liveEnds_ = false; // Enter was pressed: nothing is typed after it
    uint64_t sentenceId_ = 0; // request whether its period ends a sentence
    // Predictions shown while typing.
    uint64_t predictionId_ = 0;    // running prediction request
    std::u32string requestedKana_; // reading of the latest prediction request
    std::vector<std::string> suggestions_;
    std::vector<std::string> suggestionsLearned_;   // those learned
    std::vector<std::string> suggestionsUnlearned_; // without learning
    std::u32string suggestionKana_; // reading the suggestions were made for

    // Completions of what is left of the caret: the English word (English
    // word mode) or an emoji shortcode (":thu" → 👍).
    struct Completion {
        std::string text;    // replaces what was typed
        std::string comment; // shown next to it (the shortcode)
    };
    std::vector<Completion> completions_;
    size_t completionLength_ = 0; // characters replaced by a completion
    int completionSelected_ = -1; // >= 0 while choosing a completion (Tab)
    bool completionIsShortcode_ = false;
    // Put into what is composed by a shortcode: noted once it is committed.
    std::vector<std::string> emoji_;

    // A shortcode is being typed (":" started it); letters go in as typed.
    bool shortcodeMode_ = false;
    bool alphaBeforeShortcode_ = false; // English word mode before the ":"
};

} // namespace aster
