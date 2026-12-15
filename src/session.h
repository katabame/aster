#pragma once

#include "composer.h"
#include "extras.h"
#include "request.h"

#include <cstdint>
#include <deque>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace aster {

// A key press, translated from the platform's key event.
struct Key {
    enum class Sym {
        Other, // a key the input method does not use
        Char,  // printable ASCII in `ch` (as produced by the keyboard layout)
        Space,
        Return,
        BackSpace,
        Delete,
        Left,
        Right,
        Up,
        Down,
        Home,
        End,
        PageUp,
        PageDown,
        Tab,
        Escape,
        Henkan, // 変換
        F6,
        F7,
        F8,
        F9,
    };

    Sym sym = Sym::Other;
    char ch = 0; // for Sym::Char; with Ctrl, the letter (e.g. 'h' for Ctrl+H)
    bool shift = false;
    bool ctrl = false;
    bool alt = false; // Alt or another modifier (Super, ...)

    // The platform's own key, so that a key can be handed back to the
    // application (SessionHost::forwardKey).
    uint64_t native = 0;
    uint64_t nativeState = 0;

    static Key character(char c, bool shift = false) {
        Key key;
        key.sym = Sym::Char;
        key.ch = c;
        key.shift = shift;
        return key;
    }
    static Key special(Sym sym, bool shift = false) {
        Key key;
        key.sym = sym;
        key.shift = shift;
        return key;
    }
};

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
    bool enableSymbols = true;           // symbols and emoticons (ひだり → ←)
    bool enableSingleKanji = true;       // single kanji and old forms (あい → 藍)
    bool correctKeyShift = true;         // typed one key off: lupijs → きょうは
    bool fullWidthSpace = true;
};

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

// The platform side of a session (one per input context).
class SessionHost {
public:
    virtual ~SessionHost() = default;
    // Inserts committed text into the application.
    virtual void commit(const std::string &text) = 0;
    // Shows the composition and the candidates.
    virtual void update(const SessionView &view) = 0;
    // Gives a key back to the application (a key that was queued while a
    // conversion was running, and turned out not to be for the input method).
    virtual void forwardKey(const Key &key) = 0;
    // Text left of the caret, if the application tells.
    virtual std::optional<std::string> surroundingText() { return std::nullopt; }
    // Password or other sensitive field: nothing is learned.
    virtual bool sensitive() const { return false; }
    // Emoji for the given words (candidates of the reading).
    virtual std::vector<std::string> lookupEmoji(const std::vector<std::string> &) { return {}; }
    // Corrections, symbols, emoticons and single kanji for a reading, or the
    // variants of a kanji (Mozc's data), best first.
    virtual std::vector<Extra> lookupExtras(const std::string & /*key*/) { return {}; }
    // The meaning of a word in Japanese, in one line (empty: unknown).
    virtual std::string describe(const std::string & /*text*/) { return {}; }
    // Emoji shortcodes starting with `prefix` (code without colons, emoji):
    // an exact match first.
    virtual std::vector<std::pair<std::string, std::string>>
    lookupShortcodes(const std::string & /*prefix*/, size_t /*limit*/) {
        return {};
    }
    // English words starting with `prefix` (lower case, most frequent first).
    virtual std::vector<std::string> completeEnglish(const std::string & /*prefix*/,
                                                     size_t /*limit*/) {
        return {};
    }
};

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
    // A candidate was clicked (index into the view's candidates).
    void selectCandidate(int index);
    // Commits what is being composed (e.g. focus moves away).
    void reset();
    // Drops what is being composed without committing it (the application
    // already took the composition text).
    void abandon();
    // Delivers a backend result. Returns true if it was for this session.
    bool onResult(ConversionResult &result);

    bool composing() const { return !composer_.empty() || mode_ == Mode::Conversion; }
    bool busy() const { return pendingId_ != 0; }

private:
    enum class Mode { Input, Conversion };

    bool dispatchKey(const Key &key);
    void replayQueuedKeys();
    void cancelPending();
    void requestPrediction();
    void clearPrediction();
    void selectSuggestions();
    void updateCompletions();
    bool handleCompletionSelectKey(const Key &key);
    void acceptCompletion(int index);
    size_t shortcodeLength() const;
    void endShortcode();
    void insertChar(char ch);
    // Replaces the composition with what it was meant to be when the keys
    // were typed one key off to the side (before converting all of it).
    void tryCorrectKeyShift();
    bool handleInputKey(const Key &key);
    bool handleConversionKey(const Key &key);

    void startConversion(size_t length, bool useModel = true);
    void selectVariant(int variant);
    void commitSelected(bool continueRest);
    void commitText(const std::string &text);
    void commitAll();
    void clear();
    void updateUI();

    bool canLearn() const;
    void learn(size_t length, const std::string &text);
    std::string leftContext();
    ZenzCondition condition();

    Backend &backend_;
    SessionHost &host_;
    const SessionConfig &config_;

    Composer composer_;
    Mode mode_ = Mode::Input;
    std::vector<std::string> candidates_;
    // Comments shown next to candidates (絵文字, 矢印 左, もしかして: ...).
    std::unordered_map<std::string, std::string> candidateComments_;
    std::unordered_set<std::string> noMeaning_; // emoji, symbols: no meaning shown
    int selected_ = 0;
    size_t convLength_ = 0;  // number of kana characters being converted
    std::string typed_;         // keys typed into the composition, as typed
    std::string keyShiftTyped_; // the keys, when the reading was corrected
    std::u32string history_; // recently committed text (fallback context)
    uint64_t pendingId_ = 0; // id of the conversion running in the background
    std::deque<Key> queuedKeys_; // keys typed while waiting for it

    // Predictions shown while typing.
    uint64_t predictionId_ = 0;    // running prediction request
    std::u32string requestedKana_; // reading of the latest prediction request
    std::vector<std::string> suggestions_;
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

    // A shortcode is being typed (":" started it); letters go in as typed.
    bool shortcodeMode_ = false;
    bool alphaBeforeShortcode_ = false; // English word mode before the ":"
};

} // namespace aster
