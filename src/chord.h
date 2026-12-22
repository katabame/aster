#pragma once

#include <string>
#include <string_view>

namespace aster {

// Chorded romaji: the keys of a syllable are pressed together (K and O for
// こ, K, Y and O for きょ) and the syllable is typed when one of them is
// released.

// The romaji to type for the letters pressed together (`keys`, in the order
// they went down): the consonants before the vowels, in the order that makes
// kana ({s, h, a} → "sha", {t, s, u} → "tsu"; a lone n is "nn" → ん). When no
// order makes kana, the keys as pressed.
std::string chordRomaji(std::string_view keys);

// The keys held down and the chord being collected, for one session.
class Chord {
public:
    // A letter key went down (a repeat of a held key is ignored).
    void press(char letter);
    // A key went up. Returns the romaji to type: the chord, when the key was
    // part of it (empty: nothing to type).
    std::string release(char letter);
    // Ends the chord before another key is handled. Returns its romaji.
    std::string take();
    // The same, but returns the letters as they were pressed.
    std::string takeKeys();
    // Whether the key is held down as part of a chord (its release is ours).
    bool holds(char letter) const;
    // Whether a chord is being pressed, not yet typed.
    bool pending() const { return !chord_.empty(); }
    // Whether any key is held down.
    bool active() const { return !down_.empty(); }
    // Forgets the keys (focus moved away).
    void clear();

private:
    std::string down_;  // letters held down
    std::string chord_; // letters of the chord not yet typed, in press order
};

} // namespace aster
