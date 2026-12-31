#pragma once

#include "chordtiming.h"
#include "keymap.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace aster {

// Chorded romaji: the keys of a syllable are pressed together (K and O for
// こ, K, Y and O for きょ) and the syllable is typed when one of them is
// released.

// The letters of a chord, as they were pressed, and the romaji that they make.
struct ChordKeys {
    std::string pressed;
    std::string romaji;
    unsigned gap = 0; // the longest time between two of them, in milliseconds
                      // (0: not known)
    std::optional<KeyBinding> key; // the key they stand for instead (ChordTable)
    friend bool operator==(const ChordKeys &, const ChordKeys &) = default;
};

// Chords for whole words (the setting ChordTable): letters that make no syllable
// together, and the kana that they type (ds: です), or the key that they stand for
// (fj: {Space}).
class ChordTable {
public:
    struct Meaning {
        std::string romaji; // of the kana
        std::optional<KeyBinding> key;
    };
    // A chord a line: its letters, a tab (or spaces) and the kana, or the name of a key
    // as in the settings, in braces ({Control+BackSpace}). Lines that begin with # are
    // comments. nullptr if it cannot be read or has none.
    static std::shared_ptr<const ChordTable> load(const std::string &path);
    static std::shared_ptr<const ChordTable> parse(std::string_view text);
    // What to type for the letters, in whatever order they were pressed.
    const Meaning *find(std::string_view letters) const;
    size_t size() const { return meanings_.size(); }
    // The letters of the lines that cannot be used (ky), as they are there.
    const std::vector<std::string> &unusable() const { return unusable_; }

private:
    std::unordered_map<std::string, Meaning> meanings_; // by the letters, sorted
    std::vector<std::string> unusable_;
};

// In the setting: the table that comes with Aster, and the user's own, a file
// next to the user dictionary (.txt: it is changed in a text editor).
inline constexpr const char *kStandardChordTable = "standard";
inline constexpr const char *kOwnChordTable = "chords.txt";

// What the settings windows say about a table: how many chords it has, and
// which of its lines cannot be used.
std::string describeChords(const ChordTable &table);

// Why a chord cannot be in a table (Taken: only while it is changed, see ChordEditor).
enum class ChordProblem {
    None,
    Letters, // fewer than two, more than a hand has, one of them twice, or no letters
    Romaji,  // see isChordOfRomaji
    Kana,    // no romaji makes it
    Key,     // there is no such key ({foo}), or it types a letter
    Taken,
};
// `meant`: what is in the table for it, kana or a key in braces.
ChordProblem chordProblem(std::string_view letters, const std::string &meant);

// The key that is meant by its name in braces (nullopt: that is none).
std::optional<KeyBinding> chordKey(std::string_view meant);
// Those to choose from, as they are in a table.
std::span<const char *const> chordKeyNames();

// Whether romaji needs the letters itself: they make a syllable (ka, kan), or
// begin one (ky), in some order.
bool isChordOfRomaji(std::string_view letters);

// What the letters type that were down together, in the order they went down:
// the consonants before the vowels, in the order that makes kana ({s, h, a} →
// "sha"), and a ん after them ({k, a, n} → "kann"; {n}, then {k, a} → んか).
// There is more than one chord if one began before the other was released.
// Letters that make no kana stay as they were pressed.
//
// `times`: when each went down, in milliseconds (none, or 0: not known).
std::vector<ChordKeys> readChord(std::string_view letters, const std::vector<uint32_t> &times = {},
                                 const ChordTable *table = nullptr,
                                 const ChordTiming &timing = {});
// The romaji of the same.
std::string chordRomaji(std::string_view letters, const ChordTable *table = nullptr);

// The keys held down and the chord being collected, for one session.
class Chord {
public:
    ChordTiming timing;
    // A letter key went down (a repeat of a held key is ignored).
    void press(char letter, uint32_t time = 0);
    // A key went up. Returns what to type: the chord, when the key was part of
    // it (empty: nothing). The keys of the next chord may have begun to go down
    // by then: they wait for the rest of it.
    std::vector<ChordKeys> release(char letter, uint32_t time = 0,
                                   const ChordTable *table = nullptr);
    // Ends the chord before another key is handled. Returns what to type.
    std::vector<ChordKeys> take(const ChordTable *table = nullptr);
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
    std::vector<uint32_t> times_; // when each of those went down
};

} // namespace aster
