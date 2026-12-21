#include "userdictionary.h"

#include "inflection.h"
#include "kana.h"
#include "utf8.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <optional>
#include <set>
#include <utility>

namespace aster {

namespace {

std::string_view trim(std::string_view s) {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\r')) {
        s.remove_prefix(1);
    }
    while (!s.empty() && (s.back() == ' ' || s.back() == '\r')) {
        s.remove_suffix(1);
    }
    return s;
}

// The text of a file in UTF-8 or UTF-16 (with a byte order mark).
std::optional<std::string> decode(std::string_view bytes) {
    if (bytes.substr(0, 3) == "\xEF\xBB\xBF") {
        bytes.remove_prefix(3);
    }
    const bool little = bytes.substr(0, 2) == "\xFF\xFE";
    if (!little && bytes.substr(0, 2) != "\xFE\xFF") {
        if (checkUtf8(bytes) != Utf8State::Valid) {
            return std::nullopt;
        }
        return std::string(bytes);
    }
    bytes.remove_prefix(2);
    std::u32string text;
    char32_t high = 0;
    for (size_t i = 0; i + 1 < bytes.size(); i += 2) {
        const auto a = static_cast<unsigned char>(bytes[i]);
        const auto b = static_cast<unsigned char>(bytes[i + 1]);
        const char32_t unit = little ? a | b << 8 : b | a << 8;
        if (unit >= 0xD800 && unit < 0xDC00) {
            high = unit;
        } else if (unit >= 0xDC00 && unit < 0xE000) {
            if (high != 0) {
                text += 0x10000 + ((high - 0xD800) << 10) + (unit - 0xDC00);
            }
            high = 0;
        } else {
            text += unit;
            high = 0;
        }
    }
    return toU8(text);
}

bool isAlone(const std::string &pos) {
    return pos == "短縮よみ" || pos == "記号" || pos == "顔文字" || pos == "サジェストのみ";
}

// Without tabs and line breaks, which separate the fields.
std::string field(std::string text) {
    std::replace_if(text.begin(), text.end(),
                    [](char c) { return c == '\t' || c == '\n' || c == '\r'; }, ' ');
    return text;
}

// A word's text as it is stored: its spaces stay (" 様", "Aster "), but one of
// spaces only is none.
std::string wordText(std::string_view text) {
    while (!text.empty() && text.back() == '\r') {
        text.remove_suffix(1);
    }
    std::string out = field(std::string(text));
    return isBlankText(out) ? std::string() : out;
}

} // namespace

bool isBlankText(std::string_view text) {
    for (const char32_t c : toU32(text)) {
        if (c != U' ' && c != U'　' && c != U'\t' && c != U'\r' && c != U'\n') {
            return false;
        }
    }
    return true;
}

std::string normalizeUserReading(std::string_view reading) {
    reading = trim(reading);
    if (reading.find_first_of("\t\n") != std::string_view::npos) {
        return {};
    }
    return toU8(katakanaToHiragana(toU32(reading)));
}

bool UserDictionary::load(const std::string &path) {
    std::ifstream in(pathFromUtf8(path), std::ios::binary);
    if (!in) {
        return false;
    }
    const std::string bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    return assign(bytes);
}

bool UserDictionary::assign(std::string_view bytes) {
    words_.clear();
    inflected_.clear();
    count_ = 0;
    longest_ = 0;
    const auto text = decode(bytes);
    if (!text) {
        return false;
    }
    std::string_view rest = *text;
    while (!rest.empty()) {
        const size_t end = rest.find('\n');
        std::string_view line = rest.substr(0, end);
        rest.remove_prefix(end == std::string_view::npos ? rest.size() : end + 1);
        if (line.empty() || line[0] == '!' || line[0] == '#') {
            continue;
        }
        std::string_view fields[4];
        for (auto &f : fields) {
            const size_t tab = line.find('\t');
            f = line.substr(0, tab);
            line.remove_prefix(tab == std::string_view::npos ? line.size() : tab + 1);
        }
        const std::string text = wordText(fields[1]); // (its spaces are the user's)
        for (auto &f : fields) {
            f = trim(f);
        }
        UserWord word{normalizeUserReading(fields[0]), text,
                      std::string(fields[2]), std::string(fields[3])};
        // 抑制単語 names a word never to offer, not one to add.
        if (!word.reading.empty() && !word.text.empty() && word.pos != "抑制単語") {
            add(std::move(word));
        }
    }
    return true;
}

void UserDictionary::add(UserWord word) {
    if (contains(word.reading, word.text)) {
        return;
    }
    longest_ = std::max(longest_, toU32(word.reading).size());
    ++count_;
    for (auto &form : inflect(word)) {
        longest_ = std::max(longest_, toU32(form.reading).size());
        inflected_[form.reading].push_back(std::move(form));
    }
    words_[word.reading].push_back(std::move(word));
}

void UserDictionary::add(const UserDictionary &other) {
    for (const auto &[reading, list] : other.words_) {
        for (const auto &word : list) {
            add(word);
        }
    }
}

std::vector<UserWord> UserDictionary::words() const {
    std::vector<UserWord> out;
    for (const auto &[reading, list] : words_) {
        out.insert(out.end(), list.begin(), list.end());
    }
    return out;
}

bool UserDictionary::contains(const std::string &reading, const std::string &text) const {
    const auto it = words_.find(reading);
    return it != words_.end() && std::any_of(it->second.begin(), it->second.end(),
                                             [&](const UserWord &w) { return w.text == text; });
}

std::vector<std::string> UserDictionary::lookup(const std::string &reading) const {
    std::vector<std::string> out;
    if (const auto it = words_.find(reading); it != words_.end()) {
        for (const auto &w : it->second) {
            if (w.pos != "サジェストのみ") {
                out.push_back(w.text);
            }
        }
    }
    return out;
}

std::vector<std::string> UserDictionary::predict(const std::string &prefix, size_t limit) const {
    std::vector<std::string> out;
    if (prefix.empty()) {
        return out;
    }
    for (auto it = words_.lower_bound(prefix);
         it != words_.end() && it->first.compare(0, prefix.size(), prefix) == 0; ++it) {
        for (const auto &w : it->second) {
            if (out.size() >= limit) {
                return out;
            }
            if (std::find(out.begin(), out.end(), w.text) == out.end()) {
                out.push_back(w.text);
            }
        }
    }
    return out;
}

std::vector<const UserWord *> UserDictionary::inSentence(const std::string &reading) const {
    std::vector<const UserWord *> out;
    if (const auto it = words_.find(reading); it != words_.end()) {
        for (const auto &w : it->second) {
            // (The dictionary form is among the inflected ones.)
            if (!isAlone(w.pos) && inflect(w).empty()) {
                out.push_back(&w);
            }
        }
    }
    if (const auto it = inflected_.find(reading); it != inflected_.end()) {
        for (const auto &w : it->second) {
            out.push_back(&w);
        }
    }
    return out;
}

namespace {

// What is in a file as UTF-8, ending in a line break ("" if there is none).
// nullopt: it cannot be read.
std::optional<std::string> readText(const std::filesystem::path &path) {
    std::error_code ec;
    if (!std::filesystem::exists(path, ec)) {
        return ec ? std::nullopt : std::optional<std::string>("");
    }
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        return std::nullopt;
    }
    const std::string bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    auto text = decode(bytes);
    if (text && !text->empty() && text->back() != '\n') {
        *text += '\n';
    }
    return text;
}

bool writeText(const std::filesystem::path &path, const std::string &text) {
    const std::filesystem::path target = linkTarget(path);
    std::error_code ec;
    std::filesystem::create_directories(target.parent_path(), ec);
    std::filesystem::path tmp = target;
    tmp += ".tmp";
    {
        std::ofstream out(tmp, std::ios::trunc | std::ios::binary);
        if (!out || !out.write(text.data(), static_cast<std::streamsize>(text.size())) ||
            !out.flush()) {
            return false;
        }
    }
    return replaceFile(tmp, target);
}

// The line of a word. Empty when it has no reading or text.
std::string lineOf(const UserWord &word) {
    const std::string reading = normalizeUserReading(word.reading);
    const std::string surface = wordText(word.text);
    if (reading.empty() || surface.empty() || reading[0] == '!' || reading[0] == '#') {
        return {};
    }
    std::string line = reading + '\t' + surface + '\t' + field(word.pos.empty() ? "名詞" : word.pos);
    if (!word.comment.empty()) {
        line += '\t' + field(word.comment);
    }
    return line + '\n';
}

using WordKey = std::pair<std::string, std::string>; // reading, text

WordKey keyOf(const UserWord &word) {
    return {normalizeUserReading(word.reading), wordText(word.text)};
}

// The word a line is about (empty: none, such as a comment).
WordKey keyOfLine(std::string_view line) {
    if (line.empty() || line[0] == '!' || line[0] == '#') {
        return {};
    }
    const size_t tab = line.find('\t');
    if (tab == std::string_view::npos) {
        return {};
    }
    std::string_view rest = line.substr(tab + 1);
    const size_t second = rest.find('\t');
    if (second != std::string_view::npos &&
        trim(rest.substr(second + 1, rest.find('\t', second + 1) - second - 1)) == "抑制単語") {
        return {}; // not a word of the dictionary
    }
    return {normalizeUserReading(line.substr(0, tab)), wordText(rest.substr(0, second))};
}

// Replaces the lines of `words` in `text`: the first one found with
// `replacement`, the others with nothing. Returns how many there were.
int replaceLines(std::string &text, const std::set<WordKey> &words, const std::string &replacement) {
    std::string out;
    int found = 0;
    std::string_view rest = text;
    while (!rest.empty()) {
        const size_t end = rest.find('\n');
        const std::string_view line = rest.substr(0, end);
        const size_t length = end == std::string_view::npos ? rest.size() : end + 1;
        if (const WordKey key = keyOfLine(line); !key.first.empty() && words.count(key)) {
            if (found++ == 0) {
                out += replacement;
            }
        } else {
            out += rest.substr(0, length);
        }
        rest.remove_prefix(length);
    }
    text = std::move(out);
    return found;
}

} // namespace

std::vector<std::string> userWordPos() {
    std::vector<std::string> names = {"名詞", "固有名詞", "人名", "姓", "名", "組織", "地名",
                                      "名詞サ変", "名詞形動", "副詞", "数", "短縮よみ", "記号",
                                      "顔文字", "サジェストのみ"};
    for (const auto &pos : inflectingPos()) {
        names.emplace_back(pos.name); // (in the dictionary form)
    }
    return names;
}

int addUserWords(const std::string &path, const std::vector<UserWord> &words) {
    const auto target = pathFromUtf8(path);
    auto text = readText(target); // what is there stays, comments too
    UserDictionary existing;
    if (!text || !existing.assign(*text)) {
        return -1;
    }
    int added = 0;
    std::set<WordKey> done;
    for (const auto &word : words) {
        const std::string line = lineOf(word);
        const WordKey key = keyOf(word);
        if (line.empty() || existing.contains(key.first, key.second) || !done.insert(key).second) {
            continue;
        }
        *text += line;
        ++added;
    }
    if (added == 0) {
        return 0;
    }
    return writeText(target, *text) ? added : -1;
}

int removeUserWords(const std::string &path, const std::vector<UserWord> &words) {
    const auto target = pathFromUtf8(path);
    auto text = readText(target);
    if (!text) {
        return -1;
    }
    std::set<WordKey> keys;
    for (const auto &word : words) {
        keys.insert(keyOf(word));
    }
    const int removed = replaceLines(*text, keys, "");
    if (removed == 0) {
        return 0;
    }
    return writeText(target, *text) ? removed : -1;
}

bool replaceUserWord(const std::string &path, const UserWord &old, const UserWord &now) {
    const auto target = pathFromUtf8(path);
    auto text = readText(target);
    const std::string line = lineOf(now);
    UserDictionary existing;
    if (!text || line.empty() || !existing.assign(*text)) {
        return false;
    }
    const WordKey before = keyOf(old), after = keyOf(now);
    if (before != after && existing.contains(after.first, after.second)) {
        return false;
    }
    if (replaceLines(*text, {before}, line) == 0) {
        *text += line; // gone meanwhile
    }
    return writeText(target, *text);
}

} // namespace aster
