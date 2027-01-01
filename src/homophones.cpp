#include "homophones.h"

#include "dictionary.h"
#include "furigana.h"
#include "lattice.h"
#include "utf8.h"

#include <algorithm>
#include <cstdlib>

namespace aster {

namespace {

// A part of two conversions of a reading, between places where words of both
// begin and end.
struct Part {
    std::u32string_view mine, theirs, reading;
    size_t mineBegin = 0; // in the text
    size_t begin = 0, end = 0; // in the reading
    bool comparable = false; // of plain words of the dictionary, two at most
};

// Words need not begin and end alike (以外|と, 意外と): the shortest parts that do.
std::vector<Part> partsOf(std::u32string_view text, std::u32string_view other,
                          std::u32string_view reading, const SegmentData &data) {
    const auto mine = alignWords(text, reading, data), theirs = alignWords(other, reading, data);
    std::vector<Part> parts;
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
        Part part;
        part.mineBegin = mine[firstMine].textBegin;
        part.mine = text.substr(part.mineBegin, mine[i - 1].textEnd - part.mineBegin);
        part.begin = mine[firstMine].begin;
        part.end = end;
        part.reading = reading.substr(part.begin, end - part.begin);
        if (j > firstTheirs && theirs[j - 1].end == end && theirs[firstTheirs].begin == part.begin &&
            i - firstMine <= kMaxWords && j - firstTheirs <= kMaxWords &&
            std::all_of(mine.begin() + firstMine, mine.begin() + i, isPlain) &&
            std::all_of(theirs.begin() + firstTheirs, theirs.begin() + j, isPlain)) {
            part.theirs = other.substr(theirs[firstTheirs].textBegin,
                                       theirs[j - 1].textEnd - theirs[firstTheirs].textBegin);
            part.comparable = hasKanji(part.mine) && hasKanji(part.theirs) &&
                              !sameWord(part.mine, part.theirs);
        }
        parts.push_back(part);
    }
    return parts;
}

} // namespace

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

std::string withHomophonesOf(std::u32string_view text, std::u32string_view other,
                             std::u32string_view reading, const SegmentData &data,
                             std::u32string_view kept) {
    std::u32string out;
    bool found = false;
    for (const auto &part : partsOf(text, other, reading, data)) {
        const bool replaces =
            part.comparable &&
            (kept.empty() || kept.substr(part.begin, part.end - part.begin).find(U'1') ==
                                 std::u32string_view::npos);
        out += replaces ? part.theirs : part.mine;
        found = found || replaces;
    }
    return found ? toU8(out) : std::string();
}

std::vector<Homophone> homophonesOf(std::u32string_view text, std::u32string_view other,
                                    std::u32string_view reading, const SegmentData &data) {
    // Rare words (精煉, 刳舟) are beyond the model: what it has there is a guess. So are names:
    // only the writer knows whether it is 伊東 or 伊藤.
    constexpr int kCommon = 7000;
    auto isCommon = [&](std::u32string_view word, std::u32string_view read) {
        const std::string text = toU8(word);
        const auto entries = data.dictionary->lookup(toU8(read), 2000);
        return std::any_of(entries.begin(), entries.end(), [&](const auto &entry) {
            return entry.word == text && entry.cost < kCommon &&
                   !(data.connection && data.connection->posName(std::atoi(entry.extra.data()))
                                            .starts_with("名詞,固有名詞"));
        });
    };
    std::vector<Homophone> found;
    for (const auto &part : partsOf(text, other, reading, data)) {
        if (!part.comparable) {
            continue;
        }
        // One word for one word, with the particle after it or without.
        std::u32string_view mine = part.mine, theirs = part.theirs, read = part.reading;
        bool common = isCommon(mine, read) && isCommon(theirs, read);
        while (!common && mine.size() > 1 && theirs.size() > 1 && read.size() > 1 &&
               mine.back() == theirs.back() && mine.back() == read.back()) {
            mine.remove_suffix(1);
            theirs.remove_suffix(1);
            read.remove_suffix(1);
            common = isCommon(mine, read) && isCommon(theirs, read);
        }
        if (common) {
            found.push_back({part.mineBegin, mine.size(), std::u32string(theirs)});
        }
    }
    return found;
}

} // namespace aster
