#pragma once

#include <cstdint>
#include <memory>
#include <string>

namespace aster {

struct LayoutOutput; // (kanachords.h)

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
        Henkan,   // 変換
        Muhenkan, // 無変換
        F6,
        F7,
        F8,
        F9,
        F10,
        Sentence, // no key: 。 or the like ended a sentence (Session::commitTyped)
    };

    Sym sym = Sym::Other;
    char ch = 0; // for Sym::Char; with Ctrl, the letter (e.g. 'h' for Ctrl+H)
    // Which key it is, whatever the layout makes of it: the key codes of
    // Linux (evdev; 2 is the 1 key). 0: not known. Kana input goes by it.
    unsigned code = 0;
    uint32_t time = 0;  // when, in milliseconds from some point (0: not known)
    char32_t kana = 0;  // what it types in thumb-shift input, once that is known
    // A chord (chord.h) is one key: its letters as they were pressed, the romaji
    // that they make, whose first letter is `ch`, and the longest time between
    // two of them.
    std::string pressed;
    std::string romaji;
    unsigned gap = 0;
    // Keys of the user's own layout that were typed ahead are one, too: what they make, and
    // `pressed`, the letters that they are where it turns out that a word is typed.
    std::shared_ptr<const LayoutOutput> output;
    bool shift = false;
    bool ctrl = false;
    bool alt = false;
    bool super = false; // Super (the Windows key) or Hyper
    bool modifier = false; // it is one of those itself (`sym` is Other)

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

// Whether a key is held that makes it do something else than type (not Shift).
inline bool hasModifier(const Key &key) { return key.ctrl || key.alt || key.super; }

// Escape, or Ctrl+[, which is the same key to a terminal.
inline bool isEscape(const Key &key) {
    return !key.alt && !key.super && !key.shift &&
           (key.ctrl ? key.sym == Key::Sym::Char && key.ch == '[' : key.sym == Key::Sym::Escape);
}

} // namespace aster
