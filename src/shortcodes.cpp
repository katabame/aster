#include "shortcodes.h"

#include "utf8.h"

#include <algorithm>
#include <fstream>
#include <sstream>

namespace aster {

namespace {

std::string lower(std::string_view s) {
    std::string out(s);
    for (char &c : out) {
        if (c >= 'A' && c <= 'Z') {
            c = static_cast<char>(c - 'A' + 'a');
        }
    }
    return out;
}

} // namespace

bool Shortcodes::load(const std::string &path) {
    std::ifstream in(pathFromUtf8(path), std::ios::binary);
    if (!in) {
        return false;
    }
    std::ostringstream text;
    text << in.rdbuf();
    assign(text.str());
    return !entries_.empty();
}

void Shortcodes::assign(std::string_view text) {
    entries_.clear();
    byEmoji_.clear();
    size_t pos = 0;
    while (pos < text.size()) {
        size_t end = text.find('\n', pos);
        if (end == std::string_view::npos) {
            end = text.size();
        }
        std::string_view line = text.substr(pos, end - pos);
        pos = end + 1;
        if (!line.empty() && line.back() == '\r') {
            line.remove_suffix(1);
        }
        const size_t tab = line.find('\t');
        if (tab != std::string_view::npos && tab > 0 && tab + 1 < line.size()) {
            entries_.emplace_back(lower(line.substr(0, tab)), std::string(line.substr(tab + 1)));
        }
    }
}

std::string Shortcodes::find(std::string_view code) const {
    const std::string key = lower(code);
    for (const auto &[c, emoji] : entries_) {
        if (c == key) {
            return emoji;
        }
    }
    return {};
}

std::vector<std::pair<std::string, std::string>> Shortcodes::complete(std::string_view prefix,
                                                                      size_t limit) const {
    const std::string key = lower(prefix);
    std::vector<std::pair<std::string, std::string>> out;
    auto seen = [&out](const std::string &emoji) {
        return std::any_of(out.begin(), out.end(), [&](const auto &e) { return e.second == emoji; });
    };
    if (const std::string exact = find(key); !exact.empty() && limit > 0) {
        out.emplace_back(key, exact);
    }
    for (const auto &[code, emoji] : entries_) {
        if (out.size() >= limit) {
            break;
        }
        if (code.compare(0, key.size(), key) == 0 && !seen(emoji)) {
            out.emplace_back(code, emoji);
        }
    }
    return out;
}

std::string Shortcodes::codeOf(const std::string &emoji, std::string_view prefix) const {
    if (byEmoji_.empty()) {
        for (size_t i = 0; i < entries_.size(); ++i) {
            // (Those with a ":" are for an emoji in a skin tone: no code that is typed.)
            if (entries_[i].first.find(':') == std::string::npos) {
                byEmoji_[entries_[i].second].push_back(static_cast<uint32_t>(i));
            }
        }
    }
    if (const auto it = byEmoji_.find(emoji); it != byEmoji_.end()) {
        const std::string key = lower(prefix);
        for (const uint32_t i : it->second) {
            if (entries_[i].first.starts_with(key)) {
                return entries_[i].first;
            }
        }
    }
    return {};
}

} // namespace aster
