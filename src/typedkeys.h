#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace aster {

class RomajiTable;

// A chord (chord.h) among the keys that were typed.
struct TypedChord {
    size_t begin = 0;    // of its romaji among them
    std::string romaji;  // what it typed
    std::string pressed; // its letters, in the order they were pressed
    // The longest time between two of them, in milliseconds (0: not known): the
    // letters of English come one after the other.
    unsigned gap = 0;
    // Its letters went into the composition, not the romaji: within an address.
    bool kept = false;
    friend bool operator==(const TypedChord &, const TypedChord &) = default;
};

// The keys that made a composition.
struct TypedKeys {
    TypedKeys() = default;
    TypedKeys(std::string_view typed) : keys(typed) {}
    TypedKeys(const std::string &typed) : keys(typed) {}
    TypedKeys(const char *typed) : keys(typed) {}

    std::string keys; // the romaji
    // Typed in chords: those of more than one key, and those of one that typed
    // another (n: nn), in their order.
    bool chorded = false;
    std::vector<TypedChord> chords;
    // While more is being typed: how many of the keys make whole kana. Those
    // after them are the beginning of one.
    std::optional<size_t> complete;
    // The romaji table they were typed with (0: the standard one), and the one itself where they
    // are read again (null: the standard one).
    std::uint32_t tableId = 0;
    std::shared_ptr<const RomajiTable> table;

    // As a request has them (RequestKind::English and Correction).
    std::u32string request() const;
    static TypedKeys ofRequest(std::u32string_view text);
};

// Whether the keys of a chord went down at once, or one after the other. (Neither:
// that is not known.)
inline bool isAtOnce(const TypedChord &chord) { return chord.gap > 0 && chord.gap <= 30; }
inline bool isApart(const TypedChord &chord) { return chord.gap >= 50; }

// N by itself right after a ん that was typed with it (n, kan) is that ん again, as nn is
// key by key: the second n of the romaji is a key of its own then, and nothing more is
// typed. (Two more are another ん.) False: it is not so.
bool joinsN(std::string_view keys, std::vector<TypedChord> &chords, std::string_view pressed);
// Whether it is so for the chord at `index`.
bool hasN(std::string_view keys, const std::vector<TypedChord> &chords, size_t index);

// Chords that the keys have still, in order.
std::vector<TypedChord> chordsIn(std::string_view keys, const std::vector<TypedChord> &chords);

// The same keys as they were pressed. The letters of English words are pressed
// one after the other, but the keys of one may go down before the one before it
// is released: github is typed with a chord (ub) whose romaji is bu.
class PressedKeys {
public:
    // A chord whose romaji is not what was pressed.
    struct Chord {
        size_t begin = 0; // among the keys pressed
        size_t end = 0;
        size_t romajiBegin = 0;
        size_t romajiEnd = 0;
        bool apart = false; // its keys were pressed one after the other
    };

    PressedKeys(std::string_view keys, const std::vector<TypedChord> &chords);

    const std::string &keys() const { return pressed_; }
    const std::vector<Chord> &chords() const { return chords_; }
    // The romaji that the keys [begin, end) make. A chord that this cuts is
    // read again without the letters left out.
    std::string romaji(size_t begin, size_t end) const;
    std::string romajiFrom(size_t begin) const { return romaji(begin, pressed_.size()); }
    // Where a place among the pressed keys is in the romaji, and the other way
    // round. nullopt: within one of the chords.
    std::optional<size_t> romajiAt(size_t pressed) const;
    std::optional<size_t> pressedAt(size_t romaji) const;

private:
    std::string romaji_;
    std::string pressed_;
    std::vector<Chord> chords_;
};

} // namespace aster
