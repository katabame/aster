#include "chord.h"

#include "romaji.h"

#include <algorithm>
#include <utility>

namespace aster {

namespace {

bool isVowel(char c) { return c == 'a' || c == 'i' || c == 'u' || c == 'e' || c == 'o'; }

// The romaji, if it makes kana with nothing left over (a lone n becomes nn).
bool makesKana(std::string &romaji) {
    std::string pending;
    std::u32string kana;
    for (char c : romaji) {
        kana += RomajiTable::standard().feed(pending, c);
    }
    if (pending == "n") {
        kana += RomajiTable::standard().feed(pending, 'n');
        romaji += 'n';
    }
    if (!pending.empty() || kana.empty()) {
        return false;
    }
    return std::none_of(kana.begin(), kana.end(), [](char32_t c) { return c < 0x80; });
}

} // namespace

std::string chordRomaji(std::string_view keys) {
    std::string consonants, vowels;
    for (char c : keys) {
        (isVowel(c) ? vowels : consonants) += c;
    }
    // No syllable takes more than three consonants (xtsu); a hand on the
    // keyboard would make millions of orders to try.
    if (consonants.size() > 4) {
        return std::string(keys);
    }
    std::sort(consonants.begin(), consonants.end());
    do {
        std::string romaji = consonants + vowels;
        if (makesKana(romaji)) {
            return romaji;
        }
    } while (std::next_permutation(consonants.begin(), consonants.end()));
    return std::string(keys);
}

void Chord::press(char letter) {
    if (holds(letter)) {
        return; // the key repeats
    }
    down_ += letter;
    chord_ += letter;
}

std::string Chord::release(char letter) {
    const size_t at = down_.find(letter);
    if (at == std::string::npos) {
        return {};
    }
    down_.erase(at, 1);
    if (chord_.find(letter) == std::string::npos) {
        return {}; // typed already (keys still held when the chord went out)
    }
    return take();
}

std::string Chord::take() {
    if (chord_.empty()) {
        return {};
    }
    std::string romaji = chordRomaji(chord_);
    chord_.clear();
    return romaji;
}

std::string Chord::takeKeys() { return std::exchange(chord_, {}); }

bool Chord::holds(char letter) const { return down_.find(letter) != std::string::npos; }

void Chord::clear() {
    down_.clear();
    chord_.clear();
}

} // namespace aster
