#include "latinnames.h"

#include "dictionary.h"
#include "kana.h"
#include "learnedwords.h"
#include "letters.h"
#include "userdictionary.h"
#include "utf8.h"

#include <algorithm>
#include <iterator>
#include <limits>

namespace aster {

namespace {

// How the letters are called. (Of one that begins like another the longer comes first.)
constexpr struct {
    std::u32string_view reading;
    char letter;
} kLetters[] = {
    {U"えいち", 'H'},   {U"えっち", 'H'},   {U"えっくす", 'X'}, {U"えくす", 'X'},
    {U"えー", 'A'},     {U"えい", 'A'},     {U"びー", 'B'},     {U"しー", 'C'},
    {U"でぃー", 'D'},   {U"でー", 'D'},     {U"いー", 'E'},     {U"えふ", 'F'},
    {U"じー", 'G'},     {U"あい", 'I'},     {U"じぇい", 'J'},   {U"じぇー", 'J'},
    {U"けい", 'K'},     {U"けー", 'K'},     {U"える", 'L'},     {U"えむ", 'M'},
    {U"えぬ", 'N'},     {U"おー", 'O'},     {U"ぴー", 'P'},     {U"きゅー", 'Q'},
    {U"きゅう", 'Q'},   {U"あーる", 'R'},   {U"えす", 'S'},     {U"てぃー", 'T'},
    {U"ゆー", 'U'},     {U"ぶい", 'V'},     {U"ゔぃー", 'V'},   {U"だぶりゅー", 'W'},
    {U"だぶる", 'W'},   {U"わい", 'Y'},     {U"ぜっと", 'Z'},   {U"ずぃー", 'Z'},
};

bool isKana(char32_t c) { return (c >= 0x3041 && c <= 0x3096) || (c >= 0x30A1 && c <= 0x30FC); }

bool isAllKana(std::u32string_view text) { return std::all_of(text.begin(), text.end(), isKana); }

// The word itself, whatever the size of its letters.
bool isSpelled(std::string_view word, std::string_view letters) {
    return std::equal(word.begin(), word.end(), letters.begin(), letters.end(), [](char a, char b) {
        return (a >= 'a' && a <= 'z' ? static_cast<char>(a - 'a' + 'A') : a) == b;
    });
}

// The word with these letters that one of the texts has, with no other letter next to it.
std::optional<std::string> wordIn(const std::vector<std::string> &texts, std::string_view letters) {
    constexpr size_t kLookedAt = 6;
    const auto isLetter = [](char c) { return isAsciiLetter(static_cast<unsigned char>(c)); };
    for (size_t i = 0; i < std::min(texts.size(), kLookedAt); ++i) {
        const std::string &text = texts[i];
        for (size_t begin = 0; begin < text.size();) {
            if (!isLetter(text[begin])) {
                ++begin;
                continue;
            }
            size_t end = begin;
            while (end < text.size() && isLetter(text[end])) {
                ++end;
            }
            const std::string_view word = std::string_view(text).substr(begin, end - begin);
            if (isSpelled(word, letters) && word.front() >= 'A' && word.front() <= 'Z') {
                return std::string(word);
            }
            begin = end;
        }
    }
    return std::nullopt;
}

// The abbreviation that `reading` is, where a conversion has `text` for it.
std::optional<std::string> abbreviation(std::u32string_view reading, std::u32string_view text,
                                        const SegmentData &data,
                                        const std::vector<std::string> &others) {
    const std::string letters = lettersRead(reading);
    if (letters.empty()) {
        return std::nullopt;
    }
    // Mozc's dictionary has many of them, and words that only sound so (アイビー, オージー).
    constexpr size_t kMost = 64;
    constexpr int kUsual = 6000; // (a word that many write)
    const std::string kata = toU8(hiraganaToKatakana(reading));
    int latin = std::numeric_limits<int>::max(), word = latin;
    std::optional<std::string> found;
    for (const auto &entry : data.dictionary->lookup(toU8(reading), kMost)) {
        if (!found && isSpelled(entry.word, letters)) {
            found = entry.word;
            latin = entry.cost;
        } else if (entry.word == kata) {
            word = std::min(word, entry.cost);
        }
    }
    if (word < latin && (found || word < kUsual)) {
        return std::nullopt;
    }
    // (叡智ティーエムエル for えいちてぃーえむえる: no one means that. 叡智ティーティーピー neither,
    // though the dictionary has no HTTP.)
    constexpr std::u32string_view kWisdom[] = {U"叡智", U"英知", U"英智", U"叡知"};
    if (!found && letters.size() >= 4 && letters.front() == 'H' &&
        std::any_of(std::begin(kWisdom), std::end(kWisdom), [&](std::u32string_view word) {
            return text.starts_with(word) && std::all_of(text.begin() + static_cast<std::ptrdiff_t>(word.size()),
                                                         text.end(), [](char32_t c) {
                                                             return (c >= 0x30A1 && c <= 0x30FC) || (c >= U'A' && c <= U'Z');
                                                         });
        })) {
        return letters;
    }
    if (!isAllKana(text) &&
        !(found && letters.size() >= 4 && std::any_of(text.begin(), text.end(), isKana))) {
        return std::nullopt;
    }
    if (found) {
        return found;
    }
    // (えいえいおー is AAO to the model, too.)
    const bool katakana = std::all_of(text.begin(), text.end(), [](char32_t c) { return c >= 0x30A1; });
    return katakana ? wordIn(others, letters) : std::nullopt;
}

} // namespace

LatinStyle parseLatinStyle(std::string_view value) {
    return value == "all"             ? LatinStyle::All
           : value == "abbreviations" ? LatinStyle::Abbreviations
                                      : LatinStyle::Keep;
}

std::string lettersRead(std::u32string_view reading) {
    std::string letters;
    while (!reading.empty()) {
        const auto *const found =
            std::find_if(std::begin(kLetters), std::end(kLetters),
                         [&](const auto &one) { return reading.starts_with(one.reading); });
        if (found == std::end(kLetters)) {
            return {};
        }
        letters += found->letter;
        reading.remove_prefix(found->reading.size());
    }
    return letters.size() < 2 ? std::string() : letters;
}

bool LatinNames::load(const std::string &path) {
    const auto text = fileContents(pathFromUtf8(path));
    if (!text) {
        return false;
    }
    assign(*text);
    return true;
}

void LatinNames::assign(std::string_view text) {
    names_.clear();
    while (!text.empty()) {
        std::string_view line = text.substr(0, text.find('\n'));
        text.remove_prefix(std::min(text.size(), line.size() + 1));
        if (line.ends_with('\r')) {
            line.remove_suffix(1);
        }
        const size_t tab = line.find('\t');
        if (!line.starts_with('#') && tab != 0 && tab < line.size() - 1) {
            names_.emplace(line.substr(0, tab), line.substr(tab + 1));
        }
    }
}

std::string LatinNames::apply(const std::string &text, std::u32string_view reading,
                              const SegmentData &data, const LearnedWords *learned,
                              const std::vector<std::string> &others) const {
    if (style_ == LatinStyle::Keep || !data.dictionary) {
        return text;
    }
    const std::u32string text32 = toU32(text);
    const std::u32string_view whole = text32;
    const auto words = alignWords(text32, reading, data);
    std::u32string out;
    for (size_t i = 0; i < words.size();) {
        constexpr size_t kMostWords = 12; // (one that is not known is a word for each kana)
        size_t taken = 0;
        for (size_t count = std::min(words.size() - i, kMostWords); count > 0 && taken == 0;
             --count) {
            const AlignedWord &first = words[i], &last = words[i + count - 1];
            const std::u32string read =
                katakanaToHiragana(reading.substr(first.begin, last.end - first.begin));
            const auto shown = whole.substr(first.textBegin, last.textEnd - first.textBegin);
            if (read.size() < 3 || std::any_of(words.begin() + static_cast<std::ptrdiff_t>(i),
                                               words.begin() + static_cast<std::ptrdiff_t>(i + count),
                                               [](const auto &word) { return word.user; })) {
                continue;
            }
            auto latin = abbreviation(read, shown, data, others);
            if (!latin && style_ == LatinStyle::All && isAllKana(shown) &&
                // (クロード・モネ is somebody.)
                !out.ends_with(U'・') && !whole.substr(last.textEnd).starts_with(U'・')) {
                if (const auto name = names_.find(toU8(read)); name != names_.end()) {
                    latin = name->second;
                }
            }
            if (!latin) {
                continue;
            }
            if (learned && learned->chose(toU8(read), toU8(shown))) {
                continue;
            }
            out += toU32(*latin);
            taken = count;
        }
        if (taken == 0) {
            out += whole.substr(words[i].textBegin, words[i].textEnd - words[i].textBegin);
            taken = 1;
        }
        i += taken;
    }
    return out.empty() ? text : toU8(out);
}

void LatinNames::applyTo(std::vector<std::string> &candidates, std::u32string_view reading,
                         const SegmentData &data, const LearnedWords *learned) const {
    if (style_ == LatinStyle::Keep || candidates.empty()) {
        return;
    }
    std::string first = apply(candidates.front(), reading, data, learned, candidates);
    if (first != candidates.front()) {
        std::erase(candidates, first);
        candidates.insert(candidates.begin(), std::move(first));
    }
}

} // namespace aster
