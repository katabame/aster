#include "typedkeys.h"

#include "chord.h"
#include "segments.h"
#include "utf8.h"

#include <algorithm>

namespace aster {

namespace {

constexpr char32_t kChordsSeparator = 0xEE08; // before the chords of a request
constexpr char32_t kTableSeparator = 0xEE09;  // at the beginning: which table, in three numbers
constexpr char32_t kFirstNumber = 0xE000;     // a number, in them
constexpr char32_t kLastNumber = 0xE7FF;
constexpr unsigned kNumberBits = 11;

bool isNumber(char32_t c) { return c >= kFirstNumber && c <= kLastNumber; }

} // namespace

std::u32string TypedKeys::request() const {
    std::u32string out = toU32(keys);
    if (complete) {
        out.insert(std::min(*complete, out.size()), 1, kSegmentsSeparator);
    }
    if (chorded) {
        out += kChordsSeparator;
        constexpr size_t kMost = kLastNumber - kFirstNumber;
        for (const auto &chord : chords) {
            if (chord.begin <= kMost && chord.romaji.size() <= kMost) {
                out += kFirstNumber + static_cast<char32_t>(chord.begin);
                out += kFirstNumber + static_cast<char32_t>(chord.romaji.size());
                out += kFirstNumber + static_cast<char32_t>(std::min<size_t>(chord.gap, kMost));
                out += toU32(chord.pressed);
            }
        }
    }
    if (tableId != 0) { // (servers before 0.31 know no other: they make nothing of this)
        std::u32string which(1, kTableSeparator);
        for (unsigned bits = 0; bits < 32; bits += kNumberBits) {
            which += kFirstNumber + ((tableId >> bits) & (kLastNumber - kFirstNumber));
        }
        out.insert(0, which);
    }
    return out;
}

TypedKeys TypedKeys::ofRequest(std::u32string_view text) {
    TypedKeys out;
    if (text.starts_with(kTableSeparator)) {
        text.remove_prefix(1);
        for (unsigned bits = 0; bits < 32 && !text.empty() && isNumber(text.front());
             bits += kNumberBits) {
            out.tableId |= static_cast<std::uint32_t>(text.front() - kFirstNumber) << bits;
            text.remove_prefix(1);
        }
    }
    const size_t end = std::min(text.find(kChordsSeparator), text.size());
    std::u32string keys(text.substr(0, end));
    if (const size_t at = keys.find(kSegmentsSeparator); at != std::u32string::npos) {
        keys.erase(at, 1);
        out.complete = at;
    }
    out.keys = toU8(keys);
    out.chorded = end < text.size();
    std::vector<TypedChord> chords;
    for (size_t i = end + 1; i + 2 < text.size() && isNumber(text[i]) && isNumber(text[i + 1]) &&
                             isNumber(text[i + 2]);) {
        TypedChord chord;
        chord.begin = text[i] - kFirstNumber;
        const size_t length = text[i + 1] - kFirstNumber;
        chord.gap = text[i + 2] - kFirstNumber;
        for (i += 3; i < text.size() && !isNumber(text[i]); ++i) {
            chord.pressed += static_cast<char>(text[i] < 0x80 ? text[i] : U'?');
        }
        if (chord.begin <= out.keys.size()) {
            chord.romaji = out.keys.substr(chord.begin, length);
            chords.push_back(std::move(chord));
        }
    }
    out.chords = chordsIn(out.keys, chords);
    return out;
}

bool joinsN(std::string_view keys, std::vector<TypedChord> &chords, std::string_view pressed) {
    if (pressed != "n" || chords.empty()) {
        return false;
    }
    TypedChord &last = chords.back();
    if (last.kept || last.begin + last.romaji.size() != keys.size() ||
        !last.romaji.ends_with("nn")) {
        return false;
    }
    // (What was pressed, but for one n. A word of the table has other letters.)
    const std::string once = last.romaji.substr(0, last.romaji.size() - 1);
    if (!std::is_permutation(once.begin(), once.end(), last.pressed.begin(), last.pressed.end())) {
        return false;
    }
    last.romaji = once;
    return true;
}

bool hasN(std::string_view keys, const std::vector<TypedChord> &chords, size_t index) {
    const TypedChord &chord = chords[index];
    const size_t end = chord.begin + chord.romaji.size();
    // (Keys that make no kana may end with n as well, and a chord with n follow: jn, ni.)
    return !chord.kept && chord.romaji.ends_with('n') && end < keys.size() && keys[end] == 'n' &&
           chord.romaji.size() == chord.pressed.size() &&
           (index + 1 == chords.size() || chords[index + 1].begin > end);
}

std::vector<TypedChord> chordsIn(std::string_view keys, const std::vector<TypedChord> &chords) {
    std::vector<TypedChord> out;
    size_t from = 0;
    for (const auto &chord : chords) {
        if (chord.begin >= from && chord.begin <= keys.size() && !chord.romaji.empty() &&
            !chord.pressed.empty() && keys.substr(chord.begin).starts_with(chord.romaji)) {
            out.push_back(chord);
            from = chord.begin + chord.romaji.size();
        }
    }
    return out;
}

PressedKeys::PressedKeys(std::string_view keys, const std::vector<TypedChord> &chords)
    : romaji_(keys) {
    size_t at = 0;
    for (const auto &chord : chordsIn(keys, chords)) {
        if (chord.pressed == chord.romaji) {
            continue;
        }
        pressed_ += keys.substr(at, chord.begin - at);
        const size_t begin = pressed_.size();
        pressed_ += chord.pressed;
        at = chord.begin + chord.romaji.size();
        chords_.push_back({begin, pressed_.size(), chord.begin, at, isApart(chord)});
    }
    pressed_ += keys.substr(at);
}

std::string PressedKeys::romaji(size_t begin, size_t end) const {
    std::string out;
    size_t at = begin;
    for (const auto &chord : chords_) {
        if (chord.end <= at || chord.begin >= end) {
            continue;
        }
        if (chord.begin > at) {
            out += pressed_.substr(at, chord.begin - at);
            at = chord.begin;
        }
        const size_t last = std::min(chord.end, end);
        out += at == chord.begin && last == chord.end
                   ? romaji_.substr(chord.romajiBegin, chord.romajiEnd - chord.romajiBegin)
                   : chordRomaji(std::string_view(pressed_).substr(at, last - at));
        at = last;
    }
    return at < end ? out + pressed_.substr(at, end - at) : out;
}

std::optional<size_t> PressedKeys::romajiAt(size_t pressed) const {
    size_t more = 0; // keys of the chords before, that the romaji has more
    size_t less = 0;
    for (const auto &chord : chords_) {
        if (pressed <= chord.begin) {
            break;
        }
        if (pressed < chord.end) {
            return std::nullopt;
        }
        more += chord.romajiEnd - chord.romajiBegin;
        less += chord.end - chord.begin;
    }
    return pressed + more - less;
}

std::optional<size_t> PressedKeys::pressedAt(size_t romaji) const {
    size_t more = 0;
    size_t less = 0;
    for (const auto &chord : chords_) {
        if (romaji <= chord.romajiBegin) {
            break;
        }
        if (romaji < chord.romajiEnd) {
            return std::nullopt;
        }
        more += chord.end - chord.begin;
        less += chord.romajiEnd - chord.romajiBegin;
    }
    return romaji + more - less;
}

} // namespace aster
