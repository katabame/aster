#include "filecheck.h"

#include "furigana.h"
#include "letters.h"
#include "sentences.h"
#include "utf8.h"

#include <algorithm>
#include <map>
#include <optional>
#include <utility>

namespace aster {

namespace {

using View = std::u32string_view;
constexpr size_t kNowhere = Passage::kNowhere;
// (A word that fits nearly anywhere, for what is no text: `make` でビルドする.)
constexpr View kStandsIn = U"これ";

bool isDigit(char32_t c) { return c >= U'0' && c <= U'9'; }
bool isAlnum(char32_t c) { return isAsciiLetter(c) || isDigit(c); }
bool isSpace(char32_t c) { return c == U' ' || c == U'\t'; }
bool isMark(char32_t c) { return c == U'*' || c == U'_' || c == U'~' || c == U'='; }

View trimmed(View line) {
    while (!line.empty() && (isSpace(line.front()) || line.front() == U'　')) {
        line.remove_prefix(1);
    }
    while (!line.empty() && (isSpace(line.back()) || line.back() == U'\r')) {
        line.remove_suffix(1);
    }
    return line;
}

// How long an address is that begins here (0: there is none).
size_t addressAt(View text) {
    if (!text.starts_with(U"http://") && !text.starts_with(U"https://")) {
        return 0;
    }
    const size_t end = text.find_first_of(U" \t\r\n<>\"「」『』（）()、。，．｜|");
    return std::min(end, text.size());
}

// Takes pieces of a file together.
class Builder {
public:
    Builder(View file, FileKind kind) : file_(file), kind_(kind) {}

    std::vector<Passage> take() {
        end();
        return std::move(passages_);
    }
    // What was added is a passage of its own.
    void end() {
        while (!now_.text.empty() && isSpace(now_.text.back())) {
            now_.text.pop_back();
            now_.at.pop_back();
        }
        if (std::any_of(now_.text.begin(), now_.text.end(), isJapaneseLetter)) {
            passages_.push_back(std::move(now_));
        }
        now_ = {};
    }
    bool open() const { return !now_.text.empty(); }
    void setParagraph() { now_.paragraph = true; }
    // The end of a line within a paragraph.
    void joinLine() {
        if (!now_.text.empty() && isAlnum(now_.text.back())) {
            put(U' ', kNowhere);
        }
    }
    // file[begin, end), with what there is in a line.
    void add(size_t begin, size_t end) {
        for (size_t i = begin; i < end;) {
            i = kind_ == FileKind::Markdown ? markdown(i, end) : plain(i, end);
        }
    }

private:
    void put(char32_t c, size_t at) {
        // (Aster は: the space is no part of the sentence, but how it is set.)
        if (!now_.text.empty() && now_.text.back() == U' ' && !isSpace(c)) {
            const char32_t before = now_.text.size() > 1 ? now_.text[now_.text.size() - 2] : U' ';
            if (!isAlnum(before) || !isAlnum(c)) {
                now_.text.pop_back();
                now_.at.pop_back();
            }
        }
        if (isSpace(c) && (now_.text.empty() || isSpace(now_.text.back()))) {
            return;
        }
        now_.text += c == U'\t' ? U' ' : c;
        now_.at.push_back(at);
    }
    void standIn() {
        for (const char32_t c : kStandsIn) {
            put(c, kNowhere);
        }
    }
    size_t plain(size_t i, size_t end) {
        if (const size_t length = addressAt(file_.substr(i, end - i))) {
            standIn();
            return i + length;
        }
        put(file_[i], i);
        return i + 1;
    }
    size_t markdown(size_t i, size_t end) {
        const View rest = file_.substr(i, end - i);
        const char32_t c = rest[0], before = i > 0 ? file_[i - 1] : U'\n',
                       after = rest.size() > 1 ? rest[1] : U'\n';
        if (c == U'\\' && rest.size() > 1 && after < 0x80 && !isAlnum(after)) {
            put(after, i + 1);
            return i + 2;
        }
        if (c == U'`') {
            size_t ticks = 0;
            while (ticks < rest.size() && rest[ticks] == U'`') {
                ++ticks;
            }
            for (size_t at = rest.find(rest.substr(0, ticks), ticks); at != View::npos;) {
                size_t to = at;
                while (to < rest.size() && rest[to] == U'`') {
                    ++to;
                }
                if (to - at == ticks) {
                    standIn();
                    return i + to;
                }
                at = rest.find(rest.substr(0, ticks), to);
            }
            return i + ticks;
        }
        if (c == U'!' && after == U'[') { // (an image)
            const size_t closed = rest.find(U"](");
            const size_t to = closed == View::npos ? closed : rest.find(U')', closed);
            if (to != View::npos) {
                return i + to + 1;
            }
        }
        if (c == U'[') {
            if (after == U'^') { // (a footnote)
                const size_t to = rest.find(U']');
                return to == View::npos ? i + 1 : i + to + 1;
            }
            return i + 1;
        }
        if (c == U']') {
            if (after == U'(' || after == U'[') {
                const size_t to = rest.find(after == U'(' ? U')' : U']', 2);
                return to == View::npos ? i + 1 : i + to + 1;
            }
            return i + 1;
        }
        if (c == U'<') {
            const size_t to = rest.find(U'>');
            if (to != View::npos && (isAsciiLetter(after) || after == U'/' || after == U'!')) {
                if (addressAt(rest.substr(1)) > 0) {
                    standIn();
                }
                return i + to + 1;
            }
        }
        if (c == U'&') { // (&nbsp;)
            const size_t to = rest.substr(0, 10).find(U';');
            if (to != View::npos && to > 1 &&
                std::all_of(rest.begin() + 1, rest.begin() + static_cast<std::ptrdiff_t>(to),
                            [](char32_t e) { return isAlnum(e) || e == U'#'; })) {
                return i + to + 1;
            }
        }
        if (c == U'$' && !isSpace(after) && !isDigit(after)) { // (a formula)
            const size_t to = rest.find(U'$', 1);
            if (to != View::npos && to > 1 && !isSpace(rest[to - 1])) {
                standIn();
                return i + to + 1;
            }
        }
        // (snake_case and 3 * 4 are not emphasized. == and ~~ come in twos.)
        if (isMark(c)) {
            const bool twice = after == c || before == c;
            const bool within = isAlnum(before) && isAlnum(after);
            const bool alone = isSpace(before) && isSpace(after);
            if (((c == U'*' || c == U'_') && !(c == U'_' && within) && !alone) ||
                ((c == U'~' || c == U'=') && twice)) {
                return i + 1;
            }
        }
        return plain(i, end);
    }

    View file_;
    FileKind kind_;
    std::vector<Passage> passages_;
    Passage now_;
};

// How long the mark of an item of a list is, with the spaces before and after it (0: none).
size_t itemMark(View line) {
    size_t i = 0;
    while (i < line.size() && isSpace(line[i])) {
        ++i;
    }
    const size_t mark = i;
    if (i < line.size() && (line[i] == U'-' || line[i] == U'*' || line[i] == U'+')) {
        ++i;
    } else if (i < line.size() && (line[i] == U'・' || line[i] == U'●' || line[i] == U'○')) {
        return i + 1;
    } else {
        while (i < line.size() && i < mark + 3 && isDigit(line[i])) {
            ++i;
        }
        if (i == mark || i >= line.size() || (line[i] != U'.' && line[i] != U')')) {
            return 0;
        }
        ++i;
    }
    const size_t text = i;
    while (i < line.size() && isSpace(line[i])) {
        ++i;
    }
    if (i == text) {
        return 0;
    }
    // (A box to tick.)
    if (line.substr(i).starts_with(U"[ ] ") || line.substr(i).starts_with(U"[x] ")) {
        i += 4;
    }
    return i;
}

bool isRule(View line) {
    return line.size() >= 3 && (line[0] == U'-' || line[0] == U'*' || line[0] == U'_' || line[0] == U'=') &&
           std::all_of(line.begin(), line.end(),
                       [&](char32_t c) { return c == line[0] || isSpace(c); });
}

} // namespace

FileKind fileKindOf(std::string_view path) {
    const size_t slash = path.find_last_of("/\\");
    const std::string_view name = slash == path.npos ? path : path.substr(slash + 1);
    const size_t dot = name.rfind('.');
    std::string end(dot == name.npos ? std::string_view() : name.substr(dot + 1));
    std::transform(end.begin(), end.end(), end.begin(),
                   [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c + 0x20) : c; });
    return name == "COMMIT_EDITMSG" || name == "MERGE_MSG" || name == "TAG_EDITMSG" ? FileKind::Commit
           : end == "md" || end == "markdown" || end == "mdx" || end == "mkd"     ? FileKind::Markdown
                                                                                  : FileKind::Text;
}

std::vector<Passage> passagesOf(View file, FileKind kind) {
    Builder out(file, kind);
    const bool markdown = kind == FileKind::Markdown;
    View fence;             // that code ends with
    View until;             // the end of something else that is no text
    bool blank = true;      // the line before was
    bool listed = false;    // within a list
    size_t lineBefore = 0;  // how long the line before was
    bool first = true;
    for (size_t begin = file.starts_with(U"\uFEFF") ? 1 : 0; begin < file.size();) {
        const size_t end = std::min(file.find(U'\n', begin), file.size());
        const View line = file.substr(begin, end - begin), text = trimmed(line);
        const size_t here = begin, at = text.empty() ? end : begin + static_cast<size_t>(text.data() - line.data());
        begin = end + 1;
        const bool wasBlank = std::exchange(blank, text.empty());
        const bool wasFirst = std::exchange(first, false);
        const size_t before = std::exchange(lineBefore, text.size());
        if (!until.empty()) {
            if (text.find(until) != View::npos) {
                until = {};
            }
            continue;
        }
        if (text.empty()) {
            out.end();
            continue;
        }
        if (kind == FileKind::Commit && line.starts_with(U"#")) {
            out.end();
            continue;
        }
        if (!markdown) {
            // (Lines that are cut to a width go on; a title, or a list, does not.)
            constexpr size_t kCut = 20;
            const bool starts = isSpace(line[0]) || line[0] == U'　' || itemMark(line) > 0;
            if (out.open() && (before < kCut || starts)) {
                out.end();
            }
            const bool item = itemMark(line) > 0;
            out.joinLine();
            out.add(here + std::max(itemMark(line), at - here), at + text.size());
            if (!item) {
                out.setParagraph();
            }
            if (text.back() == U'。' || text.back() == U'！' || text.back() == U'？') {
                out.end();
            }
            continue;
        }
        if (wasBlank && !isSpace(line[0]) && itemMark(line) == 0) {
            listed = false;
        }
        if (!fence.empty()) {
            if (text.starts_with(fence) && text.find_first_not_of(fence[0]) == View::npos) {
                fence = {};
            }
            continue;
        }
        if (text.starts_with(U"```") || text.starts_with(U"~~~")) {
            out.end();
            fence = text.substr(0, std::min(text.find_first_not_of(text[0]), text.size()));
            continue;
        }
        if (wasFirst && text == U"---") { // (what is before the text: title, date)
            until = U"---";
            continue;
        }
        if (text.starts_with(U"<!--")) {
            out.end();
            if (text.find(U"-->") == View::npos) {
                until = U"-->";
            }
            continue;
        }
        if (text.starts_with(U"$$")) {
            out.end();
            if (text.size() == 2 || !text.substr(2).ends_with(U"$$")) {
                until = U"$$";
            }
            continue;
        }
        const size_t mark = itemMark(line);
        if (isRule(text) || text[0] == U'>' || text.starts_with(U":::")) {
            out.end(); // (and what is quoted is someone else's)
            continue;
        }
        if (text[0] == U'[' && text.find(U"]:") != View::npos) {
            out.end(); // (an address, by its name)
            continue;
        }
        if (text[0] == U'#') {
            const size_t title = text.find_first_not_of(U'#');
            if (title != View::npos && isSpace(text[title])) {
                out.end();
                listed = false;
                out.add(at + title, at + text.size());
                out.end();
                continue;
            }
        }
        if (text[0] == U'|') {
            out.end();
            if (text.find_first_not_of(U"|-: \t") == View::npos) {
                continue;
            }
            bool code = false;
            for (size_t i = 1, cell = 1; i <= text.size(); ++i) {
                code = i < text.size() && text[i] == U'`' ? !code : code;
                if (i == text.size() || (text[i] == U'|' && text[i - 1] != U'\\' && !code)) {
                    out.add(at + cell, at + i);
                    out.end();
                    cell = i + 1;
                }
            }
            continue;
        }
        if (mark > 0) {
            out.end();
            listed = true;
            out.add(here + mark, at + text.size());
            continue;
        }
        if (wasBlank && !listed && (line.starts_with(U"    ") || line[0] == U'\t')) {
            blank = true; // (code, and so is what follows)
            continue;
        }
        out.joinLine();
        out.add(at, at + text.size());
        if (!listed) {
            out.setParagraph();
        }
    }
    return out.take();
}

std::string messageOf(const FileFinding &finding) {
    const std::string before = toU8(finding.before), instead = toU8(finding.instead);
    return finding.reason.empty()
               ? "「" + before + "」は「" + instead + "」かもしれません"
               : finding.reason + ": 「" + before + "」→「" + instead + "」";
}

std::string lineOf(const FileFinding &finding) {
    return (finding.reason.empty() ? std::string("同音語") : finding.reason) + ": " +
           toU8(finding.before) + " → " + toU8(finding.instead);
}

void IgnoredFindings::setPath(std::string path) {
    if (file_.setPath(std::move(path))) {
        words_.clear();
    }
}

void IgnoredFindings::refresh() {
    std::string text;
    if (file_.path().empty() || file_.read(text) != SharedFile::Read::Changed) {
        return;
    }
    words_.clear();
    for (size_t begin = 0; begin < text.size();) {
        const size_t end = std::min(text.find('\n', begin), text.size());
        std::string word = text.substr(begin, end - begin);
        if (word.ends_with('\r')) {
            word.pop_back();
        }
        if (!word.empty()) {
            words_.insert(toU32(word));
        }
        begin = end + 1;
    }
}

bool IgnoredFindings::add(const std::u32string &written) {
    if (written.empty() || written.find_first_of(U"\r\n") != View::npos) {
        return false;
    }
    refresh();
    words_.insert(written);
    if (file_.path().empty()) {
        return true; // (until the program ends)
    }
    std::string text;
    for (const auto &word : words_) {
        text += toU8(word) + "\n";
    }
    return file_.write(text);
}

std::vector<FileCheck::Sentence> FileCheck::unknown(const std::vector<Passage> &passages) const {
    constexpr size_t kLeft = 40;
    std::vector<Sentence> out;
    std::set<View> listed;
    for (const auto &passage : passages) {
        // (以外と → 意外と: an example, or what becomes of something. No sentence. And of a word in
        // a cell or a heading nothing tells which one it is.)
        constexpr size_t kWord = 5;
        if (!passage.paragraph && (passage.text.size() <= kWord ||
                                   passage.text.find_first_of(U"→⇒") != View::npos)) {
            continue;
        }
        for (const auto &[begin, end] : sentencesOf(passage.text)) {
            const View text = View(passage.text).substr(begin, end - begin);
            if (known_.count(std::u32string(text)) != 0 || !listed.insert(text).second) {
                continue;
            }
            const size_t left = begin - std::min(begin, kLeft);
            const auto place = std::find_if(passage.at.begin() + static_cast<std::ptrdiff_t>(begin),
                                            passage.at.end(), [](size_t at) { return at != kNowhere; });
            out.push_back({std::u32string(text), passage.text.substr(left, begin - left),
                           place == passage.at.end() ? 0 : *place});
        }
    }
    return out;
}

void FileCheck::remember(const std::u32string &sentence, std::vector<Homophone> found) {
    constexpr size_t kMostKnown = 20000;
    if (known_.size() >= kMostKnown) {
        known_.clear();
    }
    known_[sentence] = std::move(found);
}

namespace {

// Where text[begin, begin + length) of a passage is in the file, if it is there as it is.
std::optional<size_t> placeIn(const Passage &passage, size_t begin, size_t length) {
    if (length == 0 || begin + length > passage.at.size()) {
        return std::nullopt;
    }
    for (size_t i = begin; i < begin + length; ++i) {
        if (passage.at[i] == kNowhere || passage.at[i] != passage.at[begin] + (i - begin)) {
            return std::nullopt;
        }
    }
    return passage.at[begin];
}

} // namespace

std::vector<FileFinding> FileCheck::findings(const std::vector<Passage> &passages,
                                             const IgnoredFindings &ignored) const {
    std::vector<FileFinding> out;
    std::map<std::u32string, size_t> times;
    // (替え for 替える, 替えた and 切り替え.)
    auto timesOf = [&](const std::u32string &written) {
        size_t length = 0;
        while (length < written.size() && hasKanji(View(written).substr(length, 1))) {
            ++length;
        }
        const std::u32string word = written.substr(0, length + 1);
        const auto [found, added] = times.emplace(word, 0);
        for (size_t i = 0; added && i < passages.size(); ++i) {
            const std::u32string &text = passages[i].text;
            for (size_t at = text.find(word); at != View::npos; at = text.find(word, at + word.size())) {
                ++found->second;
            }
        }
        return found->second;
    };
    for (const auto &passage : passages) {
        for (const auto &[begin, end] : sentencesOf(passage.text)) {
            const auto known = known_.find(passage.text.substr(begin, end - begin));
            if (known == known_.end()) {
                continue;
            }
            for (const auto &word : known->second) {
                const auto place = placeIn(passage, begin + word.begin, word.length);
                const std::u32string before = passage.text.substr(begin + word.begin, word.length);
                // (Who writes a word so again and again means it: 既定, for a default. 「箸」 is the
                // word itself, and 短 of 短焦点 no word on its own.)
                constexpr size_t kMeant = 3;
                const auto isAt = [&](size_t at, auto &&is) {
                    return at < passage.text.size() && is(passage.text[at]);
                };
                const size_t from = begin + word.begin, to = from + word.length;
                const bool quoted = from > 0 && isAt(from - 1, [](char32_t c) { return c == U'「'; }) &&
                                    isAt(to, [](char32_t c) { return c == U'」'; });
                const auto isPart = [](char32_t c) {
                    return hasKanji({&c, 1}) || (c >= U'ァ' && c <= U'ヶ');
                };
                const bool part = word.length == 1 && ((from > 0 && isAt(from - 1, isPart)) || isAt(to, isPart));
                if (place && !ignored.has(before) &&
                    !(word.reason.empty() && (quoted || part || timesOf(before) >= kMeant))) {
                    out.push_back({*place, word.length, before, word.instead, word.reason});
                }
            }
        }
    }
    std::sort(out.begin(), out.end(),
              [](const FileFinding &a, const FileFinding &b) { return a.begin < b.begin; });
    return out;
}

std::vector<FileFinding> FileCheck::mixedIn(const std::vector<Passage> &passages, const Mixed &mixed,
                                            const IgnoredFindings &ignored) {
    // (Headings and items often end without a verb, or in another way, and so does a line that
    // is no sentence, or that tells what becomes of something.)
    Passage all;
    for (const auto &passage : passages) {
        for (const auto &[begin, end] : passage.paragraph ? sentencesOf(passage.text)
                                                          : std::vector<std::pair<size_t, size_t>>()) {
            const View text = View(passage.text).substr(begin, end - begin);
            if (text.find_first_of(U"。．！？") == View::npos || text.find_first_of(U"→⇒") != View::npos) {
                continue;
            }
            all.text += text;
            all.text += U'\n';
            all.at.insert(all.at.end(), passage.at.begin() + static_cast<std::ptrdiff_t>(begin),
                          passage.at.begin() + static_cast<std::ptrdiff_t>(end));
            all.at.push_back(kNowhere);
        }
    }
    std::vector<FileFinding> out;
    if (all.text.empty()) {
        return out;
    }
    for (const auto &word : mixed(all.text)) {
        const auto place = placeIn(all, word.begin, word.length);
        const std::u32string before =
            place ? all.text.substr(word.begin, word.length) : std::u32string();
        if (place && !ignored.has(before)) {
            out.push_back({*place, word.length, before, word.instead, word.reason});
        }
    }
    return out;
}

std::vector<FileFinding> FileCheck::together(std::vector<FileFinding> found,
                                             const std::vector<FileFinding> &mixed) {
    for (const auto &word : mixed) {
        if (std::none_of(found.begin(), found.end(), [&](const FileFinding &other) {
                return word.begin < other.begin + other.length && other.begin < word.begin + word.length;
            })) {
            found.push_back(word);
        }
    }
    std::sort(found.begin(), found.end(),
              [](const FileFinding &a, const FileFinding &b) { return a.begin < b.begin; });
    return found;
}

} // namespace aster
