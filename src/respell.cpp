#include "respell.h"

#include "lattice.h"
#include "letters.h"
#include "notation.h"
#include "reading.h"
#include "session.h"
#include "userdictionary.h"
#include "utf8.h"

#include <algorithm>

namespace aster {

namespace {

using Width = SessionConfig::AlnumWidth;

constexpr char32_t kWide = U'！' - U'!'; // from ASCII to its full-width form

bool isDigit(char32_t c) { return isAsciiDigit(c) || (c >= U'０' && c <= U'９'); }
bool isOneOf(char32_t c, std::u32string_view chars) {
    return chars.find(c) != std::u32string_view::npos;
}

// Letters, and the marks that go with them (、「）).
bool isJapanese(char32_t c) {
    return isJapaneseLetter(c) || (c >= U'、' && c <= U'〟') || (c >= U'！' && c <= U'～') ||
           (c >= U'｡' && c <= U'ﾟ') || c == U'・' || c == U'…';
}

// 良い reads いい as well as よい, whichever was found. Empty: there is none.
std::string otherReading(std::string_view word, std::string reading) {
    constexpr std::string_view kReadings[] = {"いい", "よい"};
    for (size_t i = 0; word.find("良い") != std::string_view::npos && i < 2; ++i) {
        if (const size_t at = reading.rfind(kReadings[i]); at != std::string::npos) {
            return reading.replace(at, kReadings[i].size(), kReadings[1 - i]);
        }
    }
    return {};
}

// The digits and letters in half width, and with them the marks within a number
// (１，０００, １２：３０, ２０２６／１２／２２).
void narrow(std::u32string &line) {
    for (size_t i = 0; i < line.size(); ++i) {
        const bool inNumber =
            i > 0 && i + 1 < line.size() && isDigit(line[i - 1]) && isDigit(line[i + 1]);
        if (isWideAlnum(line[i]) || (inNumber && isOneOf(line[i], U"，．：／－"))) {
            line[i] -= kWide;
        }
    }
}

// In full width: words and numbers alone, not those that are part of something
// else (12:30, a@b.jp, foo_bar, C++, New York).
void widen(std::u32string &line) {
    constexpr std::u32string_view kBeside = U"()[]{}\"'.,!?:;%"; // a word, and not of it
    auto isVisible = [](char32_t c) { return c > U' ' && c < 0x7F; };
    bool after = false; // the one before it, with a space between
    for (size_t begin = 0; begin < line.size(); ++begin) {
        size_t end = begin;
        while (end < line.size() && isVisible(line[end])) {
            ++end;
        }
        if (end == begin) {
            after = after && line[begin] == U' ';
            continue;
        }
        const size_t next = line.find_first_not_of(U' ', end);
        const bool before = next != std::u32string::npos && next > end && isVisible(line[next]);
        const bool alone = !after && !before;
        after = true;
        size_t from = begin, to = end;
        while (from < to && isOneOf(line[from], kBeside)) {
            ++from;
        }
        while (from < to && isOneOf(line[to - 1], kBeside)) {
            --to;
        }
        if (alone && std::all_of(line.begin() + static_cast<std::ptrdiff_t>(from),
                                 line.begin() + static_cast<std::ptrdiff_t>(to), isAlnum)) {
            for (size_t i = from; i < to; ++i) {
                line[i] += kWide;
            }
        }
        begin = end - 1;
    }
}

// Whether the ． there ends a sentence: not that of ３．１４, １．はじめに,
// 図２．構成 or ．．．.
bool endsSentence(std::u32string_view line, size_t at) {
    const char32_t left = at > 0 ? line[at - 1] : U'\0';
    const char32_t right = at + 1 < line.size() ? line[at + 1] : U'\0';
    if (left == U'\0' || isOneOf(left, U" 　．") || right == U'．') {
        return false;
    }
    if (!isAlnum(left) || isAlnum(right)) {
        return !isAlnum(left);
    }
    size_t word = at; // where the word or the number before it begins
    while (word > 0 && isAlnum(line[word - 1])) {
        --word;
    }
    const auto before = line.substr(0, word);
    if (std::all_of(before.begin(), before.end(), [](char32_t c) { return isOneOf(c, U" 　(（"); })) {
        return false; // the number of a heading
    }
    return isDigit(left) ? right == U'\0' || isOneOf(right, U"」』）)】") : at - word > 1;
}

void punctuate(std::u32string &line, char32_t comma, char32_t period) {
    const std::u32string before = line;
    for (size_t i = 0; i < before.size(); ++i) {
        const bool inNumber =
            i > 0 && i + 1 < before.size() && isDigit(before[i - 1]) && isDigit(before[i + 1]);
        if (before[i] == U'、' || (before[i] == U'，' && !inNumber)) {
            line[i] = comma;
        } else if (before[i] == U'。' || (before[i] == U'．' && endsSentence(before, i))) {
            line[i] = period;
        }
    }
}

} // namespace

Respelled respellMarks(std::u32string_view text, const SessionConfig &config) {
    Respelled out;
    for (size_t begin = 0; begin <= text.size();) {
        const size_t end = std::min(text.find(U'\n', begin), text.size());
        const std::u32string_view before = text.substr(begin, end - begin);
        std::u32string line(before);
        if (config.alnumWidth == Width::Half) {
            narrow(line);
        } else if (config.alnumWidth == Width::Full &&
                   std::any_of(line.begin(), line.end(), isJapaneseLetter)) {
            widen(line);
        }
        punctuate(line, config.comma, config.period);
        config.symbols.applyWritten(line, isJapanese);
        for (size_t i = 0; i < line.size(); ++i) {
            // (Those beside each other are one place.)
            out.changed += line[i] != before[i] && (i == 0 || line[i - 1] == before[i - 1]);
            if (config.spaceAroundAlnum && i > 0 && wantSpace(line[i - 1], line[i])) {
                out.text += U' ';
                ++out.changed;
            }
            out.text += line[i];
        }
        if (end < text.size()) {
            out.text += U'\n';
        }
        begin = end + 1;
    }
    return out;
}

Respelled respellWords(std::u32string_view text, const Notation &notation,
                       const ReadingData &data) {
    Respelled out{std::u32string(text), 0};
    if (!notation.active()) {
        return out;
    }
    const auto words = data.dictionary && data.connection && data.connection->loaded()
                           ? findWords(text, data)
                           : std::nullopt;
    if (!words) {
        out.text = notation.own().apply(text, {}, &out.changed);
        return out;
    }
    out.text.clear();
    OwnNotation::Words places;
    for (const auto &word : *words) {
        const std::string written = toU8(text.substr(word.begin, word.end - word.begin));
        const std::string reading = toU8(word.reading);
        auto isOfUser = [&] {
            const auto theirs =
                data.user ? data.user->inSentence(reading) : std::vector<const UserWord *>();
            return std::any_of(theirs.begin(), theirs.end(),
                               [&](const UserWord *w) { return w->text == written; });
        };
        std::string now = written;
        if (word.known && word.lid >= 0) {
            for (const auto &said : {reading, otherReading(written, reading)}) {
                if (now == written && !said.empty()) {
                    now = notation.applyToWord(
                        written, said, word.lid, word.rid, text.substr(0, word.begin),
                        text.substr(word.end),
                        {data.dictionary, data.connection, nullptr, data.user});
                }
            }
        }
        if (now != written && isOfUser()) {
            now = written;
        }
        out.changed += now != written;
        const size_t begin = out.text.size();
        out.text += toU32(now);
        places.push_back({begin, out.text.size(), word.reading});
    }
    out.text = inNumberStyle(out.text, places, notation.numbers(), &out.changed, true);
    out.text = notation.own().apply(out.text, places, &out.changed);
    return out;
}

} // namespace aster
