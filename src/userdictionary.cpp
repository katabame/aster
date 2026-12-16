#include "userdictionary.h"

#include "kana.h"
#include "utf8.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <optional>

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

} // namespace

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
            f = trim(line.substr(0, tab));
            line.remove_prefix(tab == std::string_view::npos ? line.size() : tab + 1);
        }
        UserWord word{normalizeUserReading(fields[0]), std::string(fields[1]),
                      std::string(fields[2]), std::string(fields[3])};
        // 抑制単語 names a word never to offer, not one to add.
        if (word.reading.empty() || word.text.empty() || word.pos == "抑制単語" ||
            contains(word.reading, word.text)) {
            continue;
        }
        longest_ = std::max(longest_, toU32(word.reading).size());
        ++count_;
        words_[word.reading].push_back(std::move(word));
    }
    return true;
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
            if (!isAlone(w.pos)) {
                out.push_back(&w);
            }
        }
    }
    return out;
}

int addUserWords(const std::string &path, const std::vector<UserWord> &words) {
    namespace fs = std::filesystem;
    const fs::path target = pathFromUtf8(path);
    std::error_code ec;
    UserDictionary existing;
    const bool exists = fs::exists(target, ec);
    if (exists && !existing.load(path)) {
        return -1;
    }
    // What is there stays as it is, comments too (in UTF-8 from now on).
    std::string text;
    if (exists) {
        std::ifstream in(target, std::ios::binary);
        const std::string bytes((std::istreambuf_iterator<char>(in)),
                                std::istreambuf_iterator<char>());
        text = decode(bytes).value_or("");
        if (!text.empty() && text.back() != '\n') {
            text += '\n';
        }
    }
    int added = 0;
    std::vector<std::pair<std::string, std::string>> done;
    for (const auto &word : words) {
        const std::string reading = normalizeUserReading(word.reading);
        const std::string surface = field(word.text);
        const std::pair<std::string, std::string> key{reading, surface};
        if (reading.empty() || surface.empty() || reading[0] == '!' || reading[0] == '#' ||
            existing.contains(reading, surface) ||
            std::find(done.begin(), done.end(), key) != done.end()) {
            continue;
        }
        done.push_back(key);
        text += reading + '\t' + surface + '\t' + field(word.pos.empty() ? "名詞" : word.pos);
        if (!word.comment.empty()) {
            text += '\t' + field(word.comment);
        }
        text += '\n';
        ++added;
    }
    if (added == 0) {
        return 0;
    }
    fs::create_directories(target.parent_path(), ec);
    fs::path tmp = target;
    tmp += ".tmp";
    {
        std::ofstream out(tmp, std::ios::trunc | std::ios::binary);
        if (!out || !out.write(text.data(), static_cast<std::streamsize>(text.size())) ||
            !out.flush()) {
            return -1;
        }
    }
    fs::rename(tmp, target, ec);
    return ec ? -1 : added;
}

} // namespace aster
