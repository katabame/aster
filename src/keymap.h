#pragma once

#include "key.h"

#include <array>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace aster {

// What a key does while composing. Some actions do something in both states
// (Commit commits the hiragana while typing and the candidate while
// converting).
enum class KeyAction {
    Convert,       // typing: convert
    Predict,       // typing: choose a prediction or completion
    Commit,        // commit (typing: as hiragana; converting: the candidate)
    Cancel,        // typing: drop the input; converting: back to typing
    Backspace,     // typing: delete left; converting: back to typing
    Delete,        // typing: delete right
    PrevSegment,   // converting: choose for the segment (文節) before
    NextSegment,   // and after
    Left,          // typing: caret left; converting: back to typing
    Right,         // typing: caret right; converting: back to typing
    Home,          // typing: caret to the start
    End,           // typing: caret to the end
    NextCandidate, // converting: next candidate
    PrevCandidate, // converting: previous candidate
    NextPage,      // converting: next page of candidates
    PrevPage,      // converting: previous page
    Shrink,        // converting: one character less
    Expand,        // converting: one character more
    Hiragana,      // ひらがな
    Katakana,      // カタカナ
    HalfKatakana,  // 半角カナ
    FullAlpha,     // 全角英数: the keys as typed
    HalfAlpha,     // 半角英数
    Forget,        // converting: forget that the candidate was learned
    PauseLearning, // any time: stop learning, or learn again
    UndoCommit,    // nothing composed: take back what was just committed
    Reconvert,     // nothing composed: convert the selected text again, or
                   // what is left of the caret
    AddWord,       // converting, or just committed: add it to the user's dictionary
    Block,         // converting: never show the candidate again for the reading
    Furigana,      // converting: the candidate with its reading, in one way or another
    FixCommit,     // nothing composed: put the other kanji offered where they belong
    Restyle,       // text selected: its sentences in the other style (です・ます, だ・である)
    Respell,       // text selected: its marks and words as the settings have them
    Rephrase,      // word selected: choose another one for it
    Rewrite,       // date or number selected: choose another way to write it
    LookUp,        // word selected: show how it is read and what it means
    Assist,        // text selected: choose what a language model is to make of it
    EditSelection, // text selected: choose what to make of it (kana, width, furigana, style);
                   // nothing selected: Reconvert
    RecentCommits, // nothing composed: choose one of the last commits, to put it in again
    ToggleLive,        // any time: turn the live conversion on, or off
    TogglePunctuation, // any time: write ，．, or 、。
    WordLeft,      // typing: caret to the word (文節) before,
    WordRight,     // and after
    DeleteWord,    // typing: delete the word left of the caret
    Operations,    // converting, or nothing composed: choose what else is to be done
    OpenSettings,  // the same: open the window of the settings
    PasteAs,       // nothing composed: put in what is on the clipboard, in one way or another
    Honorific,     // text selected: choose how to say it out of respect (敬語)
    Translate,     // text selected, or a candidate: in English
    Handwriting,   // nothing composed: open the window to find a kanji by writing it
    Phrases,       // nothing composed: put in a phrase of the user's dictionary, from a list
    GoOn,          // nothing composed: have a language model write what comes next
    Reply,         // have it write an answer to what is on the clipboard
    OneCharacter,  // take only one kanji of the candidate
    TranslateTo,   // put it into another language, to be chosen
    HiraganaMode,  // what typed kana are without being converted
    KatakanaMode,
    HalfKatakanaMode,
};

enum class KeyState { Idle, Input, Conversion }; // Idle: nothing composed

struct KeyActionInfo {
    KeyAction action;
    const char *name;        // the setting is "Key" + name (KeyConvert)
    const char *defaults;    // default keys (Fcitx key names)
    const char *description; // in the settings, on both systems
    bool input;              // used while typing
    bool conversion;         // used while converting (and choosing completions)
    bool idle;               // used with nothing composed
};

constexpr size_t kKeyActionCount = 58;

// All actions, in the order they are looked up.
const std::array<KeyActionInfo, kKeyActionCount> &keyActions();

// One key with its modifiers.
struct KeyBinding {
    Key::Sym sym = Key::Sym::Other;
    char ch = 0; // for Sym::Char: lower case for letters
    bool shift = false;
    bool ctrl = false;
    bool alt = false;
    bool super = false; // the Windows key

    bool operator==(const KeyBinding &) const = default;
};

// The binding a key press matches.
KeyBinding bindingOf(const Key &key);

// Parses a key such as "Control+j", "Shift+Tab", "space" or "F7" (the names
// Fcitx uses; case does not matter, and Ctrl, Enter, Esc and PageUp are
// accepted too). nullopt for a key the input method does not know.
std::optional<KeyBinding> parseKeyBinding(std::string_view text);

// A key as it is called in a message: Ctrl+Shift+H, Alt+↑, 変換.
std::string nameOf(const KeyBinding &key);
// A key as the settings have it, on both systems: Control+Shift+h, Alt+Up, Henkan.
std::string settingOf(const KeyBinding &key);

// Parses keys separated by spaces or commas ("none" is no key). Unknown keys
// are left out and returned in `unknown`.
std::vector<KeyBinding> parseKeyBindings(std::string_view text,
                                         std::vector<std::string> *unknown = nullptr);

// Which key does what.
class Keymap {
public:
    Keymap(); // the default keys

    void set(KeyAction action, std::vector<KeyBinding> keys);
    const std::vector<KeyBinding> &keys(KeyAction action) const;

    // The action of a key in a state. A key with Shift that is not bound
    // does what the key without Shift does (Shift+Return commits), except for
    // characters.
    std::optional<KeyAction> lookup(const Key &key, KeyState state) const;

private:
    std::array<std::vector<KeyBinding>, kKeyActionCount> keys_;
};

} // namespace aster
