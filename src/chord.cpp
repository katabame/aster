#include "chord.h"

#include "romaji.h"
#include "utf8.h"

#include <algorithm>
#include <fstream>
#include <iterator>
#include <numeric>
#include <sstream>
#include <utility>

namespace aster {

namespace {

constexpr uint32_t kTogether = 25; // milliseconds: which of two keys was first tells nothing
constexpr uint32_t kApart = 50;    // the second is of the next chord,
constexpr uint32_t kFarApart = 90; // even if they make a syllable
constexpr uint32_t kOverlap = 60;  // and the first is released so soon after it
constexpr size_t kMaxLetters = 8;  // more of them are a hand on the keyboard
constexpr size_t kMaxConsonants = 4; // (xtsu)

bool isVowel(char c) { return c == 'a' || c == 'i' || c == 'u' || c == 'e' || c == 'o'; }

// Whether the romaji makes kana with nothing left over.
bool makesKana(std::string_view romaji) {
    std::string pending;
    std::u32string kana;
    for (const char c : romaji) {
        kana += RomajiTable::standard().feed(pending, c);
    }
    return pending.empty() && !kana.empty() &&
           std::none_of(kana.begin(), kana.end(), [](char32_t c) { return c < 0x80; });
}

// The same for the letters as they were pressed: not with keys that few type for
// their kana (ca), nor with ぁ and the like.
bool makesUsualKana(std::string_view keys) {
    if (keys.find_first_of("lxqv") != std::string_view::npos || !makesKana(keys)) {
        return false;
    }
    for (size_t c = keys.find('c'); c != std::string_view::npos; c = keys.find('c', c + 1)) {
        if (keys.substr(c + 1, 1) != "h") {
            return false;
        }
    }
    return true;
}

// Whether it is the beginning of a syllable (ky).
bool beginsKana(std::string_view romaji) {
    std::string pending;
    for (const char c : romaji) {
        if ((!pending.empty() && !RomajiTable::standard().continues(pending, c)) ||
            !RomajiTable::standard().feed(pending, c).empty()) {
            return false;
        }
    }
    return true;
}

// The first order of the consonants that `is` holds for.
template <typename Is> std::optional<std::string> ordered(std::string consonants, Is &&is) {
    if (consonants.size() > kMaxConsonants) {
        return std::nullopt;
    }
    std::sort(consonants.begin(), consonants.end());
    do {
        if (is(consonants)) {
            return consonants;
        }
    } while (std::next_permutation(consonants.begin(), consonants.end()));
    return std::nullopt;
}

// The consonants before the vowels, as one syllable (and a vowel that follows
// it): no ん is made of them.
std::optional<std::string> syllableOf(const std::string &consonants, const std::string &vowels) {
    const auto order = ordered(consonants, [&vowels](const std::string &before) {
        const bool n = before.size() > 1 && before[0] == 'n' && before[1] != 'y';
        return !n && makesKana(before + vowels);
    });
    return order && !vowels.empty() ? std::optional(*order + vowels) : std::nullopt;
}

bool hasSmallVowel(std::string_view romaji) {
    std::string pending;
    std::u32string kana;
    for (const char c : romaji) {
        kana += RomajiTable::standard().feed(pending, c);
    }
    return kana.find_first_of(U"ぁぃぅぇぉ") != std::u32string::npos;
}

// Two vowels after a consonant: きょう, せい. In the sentences of the evaluation
// data, 94% or more of the pairs with these vowels are in this order.
bool isUsual(std::string_view vowels) {
    return vowels == "ou" || vowels == "ei" || vowels == "ai" || vowels == "ui";
}

// Letters that were down together, and when they were pressed.
struct Letters {
    std::string keys;
    std::vector<uint32_t> times; // none: not known

    Letters part(size_t begin, size_t end) const {
        const auto at = [this](size_t i) { return times.begin() + static_cast<std::ptrdiff_t>(i); };
        return {keys.substr(begin, end - begin),
                times.empty() ? times : std::vector<uint32_t>(at(begin), at(end))};
    }
    // How long after the one before it a key was pressed.
    std::optional<uint32_t> gap(size_t i) const {
        return times.empty() ? std::nullopt : std::optional(times[i] - times[i - 1]);
    }
    unsigned longestGap() const {
        unsigned longest = 0;
        for (size_t i = 1; i < keys.size(); ++i) {
            longest = std::max(longest, static_cast<unsigned>(gap(i).value_or(0)));
        }
        return times.size() < 2 ? 0 : std::max(longest, 1u);
    }
    bool atOnce() const { return times.size() > 1 && longestGap() <= kTogether; }
    bool together(size_t i, size_t j) const {
        return !times.empty() && times[std::max(i, j)] - times[std::min(i, j)] <= kTogether;
    }
};

// The romaji of one chord: a syllable, one with a long vowel (きょう) or with a ん
// after it (かん), or ん.
std::optional<std::string> oneChord(const Letters &letters) {
    const std::string &keys = letters.keys;
    if (keys == "n") {
        return "nn";
    }
    std::string consonants, vowels;
    size_t at[2] = {0, 0}; // of the vowels
    for (size_t i = 0; i < keys.size(); ++i) {
        if (isVowel(keys[i])) {
            at[vowels.size() % 2] = i;
        }
        (isVowel(keys[i]) ? vowels : consonants) += keys[i];
    }
    // (ほす may be two chords as well as しょう one. きょう is likelier than こゆ.)
    if (vowels.size() > 2 || (vowels.size() == 2 && consonants.size() != 1 &&
                              consonants.find('y') == std::string::npos && !letters.atOnce())) {
        return std::nullopt;
    }
    if (vowels.size() == 2 && !isUsual(vowels)) {
        const std::string turned{vowels[1], vowels[0]};
        if (isUsual(turned) && letters.together(at[0], at[1])) {
            vowels = turned;
        } else if (vowels != "oi") {
            return std::nullopt;
        }
    }
    auto romaji = syllableOf(consonants, vowels);
    if (romaji && (vowels.size() < 2 || consonants.size() < 2 || !hasSmallVowel(*romaji))) {
        return romaji; // (そつ, とし: not つぉう)
    }
    const size_t n = keys.find('n');
    if (vowels.size() != 1 || n == std::string::npos || (n == 0 && !letters.together(0, 1))) {
        return std::nullopt;
    }
    consonants.erase(consonants.find('n'), 1);
    romaji = syllableOf(consonants, vowels);
    return romaji ? std::optional(*romaji + "nn") : std::nullopt;
}

// A chord of the user's table: only of keys pressed together (ん and か, typed
// fast one after the other, are not この).
const ChordTable::Meaning *ofTable(const Letters &letters, const ChordTable *table) {
    return table && letters.longestGap() < kApart ? table->find(letters.keys) : nullptr;
}

std::optional<std::vector<ChordKeys>> chordsOf(const std::vector<Letters> &parts,
                                               const ChordTable *table = nullptr) {
    std::vector<ChordKeys> out;
    for (const auto &part : parts) {
        if (const auto *own = ofTable(part, table)) {
            out.push_back({part.keys, own->romaji, part.longestGap(), own->key});
            continue;
        }
        auto romaji = oneChord(part);
        if (!romaji) {
            return std::nullopt;
        }
        out.push_back({part.keys, std::move(*romaji), part.longestGap(), {}});
    }
    return out;
}

} // namespace

std::vector<ChordKeys> readChord(std::string_view letters, const std::vector<uint32_t> &times,
                                 const ChordTable *table) {
    if (letters.empty()) {
        return {};
    }
    Letters all{std::string(letters), {}};
    const std::string &keys = all.keys;
    auto whole = [&all](const std::string &romaji) {
        return std::vector<ChordKeys>(1, ChordKeys{all.keys, romaji, all.longestGap(), {}});
    };
    if (times.size() == keys.size() && std::find(times.begin(), times.end(), 0u) == times.end()) {
        all.times = times;
    }
    if (const auto *own = ofTable(all, table)) {
        return {ChordKeys{all.keys, own->romaji, all.longestGap(), own->key}};
    }
    if (keys.size() > kMaxLetters) {
        return whole(keys);
    }
    std::string consonants, vowels;
    for (const char c : keys) {
        (isVowel(c) ? vowels : consonants) += c;
    }
    if (vowels.empty() && keys != "n") {
        // (The vowel may come with the next chord: K and Y, and O after them.)
        const bool begins = beginsKana(keys);
        const auto order = begins ? std::nullopt : ordered(consonants, beginsKana);
        return whole(order.value_or(keys));
    }
    if (vowels.size() == 1) { // one syllable, however long it took
        if (auto romaji = syllableOf(consonants, vowels)) {
            return whole(*romaji);
        }
    }
    // Keys that were pressed long after the one before them are of another chord.
    std::vector<Letters> parts;
    for (size_t i = 1, begin = 0; i <= keys.size(); ++i) {
        if (i == keys.size() || all.gap(i).value_or(0) >= kApart) {
            parts.push_back(all.part(begin, i));
            begin = i;
        }
    }
    if (parts.size() > 1) {
        if (auto chords = chordsOf(parts, table)) {
            return *chords;
        }
    }
    if (auto romaji = oneChord(all)) {
        return whole(*romaji);
    }
    if (makesUsualKana(keys)) {
        return whole(keys);
    }
    // Two chords, the likelier where the time between two keys was the longest.
    std::vector<size_t> cuts(keys.size() - 1);
    std::iota(cuts.begin(), cuts.end(), size_t{1});
    std::stable_sort(cuts.begin(), cuts.end(), [&all](size_t a, size_t b) {
        return all.gap(a).value_or(0) > all.gap(b).value_or(0);
    });
    for (const size_t cut : cuts) {
        auto chords = chordsOf({all.part(0, cut), all.part(cut, keys.size())});
        if (chords && makesUsualKana((*chords)[0].romaji) && makesUsualKana((*chords)[1].romaji)) {
            return *chords;
        }
    }
    if (vowels.size() == 2) {
        if (auto romaji = syllableOf(consonants, vowels)) {
            return whole(*romaji);
        }
    }
    // A letter of an English word, and a chord before or after it.
    if (parts.size() < 2) {
        if (all.times.empty()) {
            return whole(keys);
        }
        const auto cut = std::find_if(cuts.begin(), cuts.end(), [&](size_t at) {
            return oneChord(all.part(0, at)) || oneChord(all.part(at, keys.size()));
        });
        if (cut == cuts.end()) {
            return whole(keys);
        }
        parts = {all.part(0, *cut), all.part(*cut, keys.size())};
    }
    std::vector<ChordKeys> out;
    for (const auto &part : parts) {
        for (auto &chord : readChord(part.keys, part.times, table)) {
            out.push_back(std::move(chord));
        }
    }
    return out;
}

std::string chordRomaji(std::string_view letters, const ChordTable *table) {
    std::string out;
    for (const auto &chord : readChord(letters, {}, table)) {
        out += chord.romaji;
    }
    return out;
}

bool isChordOfRomaji(std::string_view letters) {
    std::string consonants, vowels;
    for (const char c : letters) {
        (isVowel(c) ? vowels : consonants) += c;
    }
    if (vowels.empty()) {
        return letters.size() < 2 || ordered(consonants, beginsKana).has_value();
    }
    const size_t n = consonants.find('n');
    const std::string others = n == std::string::npos ? consonants : std::string(consonants).erase(n, 1);
    for (const std::string &order : {vowels, std::string(vowels.rbegin(), vowels.rend())}) {
        if (vowels.size() <= 2 &&
            (syllableOf(consonants, order) || (n != std::string::npos && syllableOf(others, order)))) {
            return true;
        }
    }
    return false;
}

std::optional<KeyBinding> chordKey(std::string_view meant) {
    if (meant.size() < 3 || !meant.starts_with('{') || !meant.ends_with('}')) {
        return std::nullopt;
    }
    const auto key = parseKeyBinding(meant.substr(1, meant.size() - 2));
    const bool letter = key && key->sym == Key::Sym::Char && key->ch >= 'a' && key->ch <= 'z' &&
                        !key->ctrl && !key->alt && !key->super;
    return letter ? std::nullopt : key;
}

std::span<const char *const> chordKeyNames() {
    static constexpr const char *kNames[] = {
        "{Space}", "{Enter}", "{Esc}",   "{BackSpace}", "{Tab}",  "{Left}",
        "{Right}", "{Up}",    "{Down}",  "{Home}",      "{End}",  "{F7}",
        "{Control+BackSpace}"};
    return kNames;
}

ChordProblem chordProblem(std::string_view keys, const std::string &meant) {
    std::string letters(keys);
    std::sort(letters.begin(), letters.end());
    const bool pressable =
        letters.size() >= 2 && letters.size() <= kMaxLetters &&
        std::all_of(letters.begin(), letters.end(), [](char c) { return c >= 'a' && c <= 'z'; }) &&
        std::adjacent_find(letters.begin(), letters.end()) == letters.end();
    return !pressable                 ? ChordProblem::Letters
           : isChordOfRomaji(letters) ? ChordProblem::Romaji
           : meant.starts_with('{')
               ? (chordKey(meant) ? ChordProblem::None : ChordProblem::Key)
           : RomajiTable::standard().keysForText(toU32(meant)).empty() ? ChordProblem::Kana
                                                                       : ChordProblem::None;
}

std::shared_ptr<const ChordTable> ChordTable::load(const std::string &path) {
    std::ifstream in(pathFromUtf8(path), std::ios::binary);
    if (!in) {
        return nullptr;
    }
    std::ostringstream text;
    text << in.rdbuf();
    return parse(text.str());
}

std::shared_ptr<const ChordTable> ChordTable::parse(std::string_view text) {
    auto table = std::make_shared<ChordTable>();
    if (text.starts_with("\xEF\xBB\xBF")) { // (Notepad)
        text.remove_prefix(3);
    }
    std::istringstream lines{std::string(text)};
    std::string line;
    while (std::getline(lines, line)) {
        std::istringstream fields(line);
        std::string keys, meant;
        fields >> keys >> meant;
        if (keys.empty() || keys.front() == '#') {
            continue;
        }
        if (chordProblem(keys, meant) == ChordProblem::None) {
            std::string letters = keys;
            std::sort(letters.begin(), letters.end());
            const auto key = chordKey(meant);
            table->meanings_[letters] = {
                key ? "" : RomajiTable::standard().keysForText(toU32(meant)), key};
        } else {
            table->unusable_.push_back(keys);
        }
    }
    return table->meanings_.empty() ? nullptr : table;
}

const ChordTable::Meaning *ChordTable::find(std::string_view letters) const {
    std::string sorted(letters);
    std::sort(sorted.begin(), sorted.end());
    const auto it = meanings_.find(sorted);
    return it == meanings_.end() ? nullptr : &it->second;
}

std::string describeChords(const ChordTable &table) {
    constexpr size_t kShown = 8;
    std::string out = std::to_string(table.size()) + " 組を使えます。";
    const auto &unusable = table.unusable();
    for (size_t i = 0; i < std::min(unusable.size(), kShown); ++i) {
        out += (i == 0 ? "使えない組: " : "、") + unusable[i];
    }
    if (unusable.size() > kShown) {
        out += " など " + std::to_string(unusable.size()) + " 組";
    }
    return unusable.empty() ? out : out + "（ローマ字の音と重なるか、かなにもキーにもできないもの）";
}

void Chord::press(char letter, uint32_t time) {
    if (holds(letter)) {
        return; // the key repeats
    }
    down_ += letter;
    chord_ += letter;
    times_.push_back(time);
}

std::vector<ChordKeys> Chord::release(char letter, uint32_t time, const ChordTable *table) {
    const size_t held = down_.find(letter);
    if (held == std::string::npos) {
        return {};
    }
    down_.erase(held, 1);
    const size_t at = chord_.find(letter);
    if (at == std::string::npos) {
        return {}; // typed already (keys still held when the chord went out)
    }
    // The next chord, if it has only just begun to go down.
    size_t next = chord_.size();
    if (time != 0 && std::find(times_.begin(), times_.end(), 0u) == times_.end() &&
        time - times_.back() <= kOverlap) {
        // (ぁ and the like are rare, and li and le in English are not.)
        const auto chords = readChord(chord_, times_, table);
        const bool syllable = chords.size() == 1 && makesKana(chords.front().romaji) &&
                              chord_.find_first_of("lx") == std::string::npos;
        for (size_t i = chord_.size() - 1; i > at; --i) {
            if (times_[i] - times_[i - 1] >= (syllable ? kFarApart : kApart)) {
                next = i;
                break;
            }
        }
    }
    const std::string rest = chord_.substr(next);
    const auto from = times_.begin() + static_cast<std::ptrdiff_t>(next);
    const std::vector<uint32_t> restTimes(from, times_.end());
    chord_.resize(next);
    times_.resize(next);
    auto out = take(table);
    chord_ = rest;
    times_ = restTimes;
    return out;
}

std::vector<ChordKeys> Chord::take(const ChordTable *table) {
    const auto times = std::exchange(times_, {});
    return readChord(std::exchange(chord_, {}), times, table);
}

std::string Chord::takeKeys() {
    times_.clear();
    return std::exchange(chord_, {});
}

bool Chord::holds(char letter) const { return down_.find(letter) != std::string::npos; }

void Chord::clear() {
    down_.clear();
    chord_.clear();
    times_.clear();
}

} // namespace aster
