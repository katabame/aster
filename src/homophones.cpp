#include "homophones.h"

#include "furigana.h"
#include "utf8.h"

#include <algorithm>

namespace aster {

namespace {

// Whether one has all the kanji of the other: 結び付く and 結びつく are the same
// word, written in two ways.
bool sameWord(std::u32string_view a, std::u32string_view b) {
    auto kanjiOf = [](std::u32string_view text) {
        std::u32string out;
        for (const char32_t c : text) {
            if (hasKanji({&c, 1})) {
                out += c;
            }
        }
        return out;
    };
    const std::u32string x = kanjiOf(a), y = kanjiOf(b);
    auto within = [](const std::u32string &few, const std::u32string &many) {
        size_t at = 0;
        for (const char32_t c : many) {
            at += at < few.size() && few[at] == c ? 1 : 0;
        }
        return at == few.size();
    };
    return within(x, y) || within(y, x);
}

} // namespace

std::string withHomophonesOf(std::u32string_view text, std::u32string_view other,
                             std::u32string_view reading, const SegmentData &data,
                             std::u32string_view kept) {
    const auto mine = alignWords(text, reading, data), theirs = alignWords(other, reading, data);
    std::u32string out;
    bool found = false;
    // Words need not begin and end alike (以外|と, 意外と): compared are the
    // shortest pieces that do, of two words at most.
    constexpr size_t kMaxWords = 2;
    auto isPlain = [](const AlignedWord &w) { return w.known && !w.user; };
    for (size_t i = 0, j = 0; i < mine.size();) {
        const size_t firstMine = i, firstTheirs = j;
        size_t end = mine[i++].end;
        while (j < theirs.size() && theirs[j].end <= end) {
            ++j;
        }
        while (j < theirs.size() && (j == firstTheirs || theirs[j - 1].end != end)) {
            if (j == firstTheirs || theirs[j - 1].end < end) {
                ++j;
            } else if (i < mine.size()) {
                end = mine[i++].end;
            } else {
                break;
            }
        }
        const size_t begin = mine[firstMine].begin;
        const auto part =
            text.substr(mine[firstMine].textBegin, mine[i - 1].textEnd - mine[firstMine].textBegin);
        if (j > firstTheirs && theirs[j - 1].end == end && theirs[firstTheirs].begin == begin &&
            i - firstMine <= kMaxWords && j - firstTheirs <= kMaxWords &&
            std::all_of(mine.begin() + firstMine, mine.begin() + i, isPlain) &&
            std::all_of(theirs.begin() + firstTheirs, theirs.begin() + j, isPlain) &&
            (kept.empty() ||
             kept.substr(begin, end - begin).find(U'1') == std::u32string_view::npos)) {
            const auto instead = other.substr(theirs[firstTheirs].textBegin,
                                              theirs[j - 1].textEnd - theirs[firstTheirs].textBegin);
            if (hasKanji(part) && hasKanji(instead) && !sameWord(part, instead)) {
                out += instead;
                found = true;
                continue;
            }
        }
        out += part;
    }
    return found ? toU8(out) : std::string();
}

} // namespace aster
