#include "wordlist.h"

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

bool WordList::load(const std::string &path) {
    std::ifstream in(pathFromUtf8(path), std::ios::binary);
    if (!in) {
        return false;
    }
    std::ostringstream text;
    text << in.rdbuf();
    assign(text.str());
    return !words_.empty();
}

void WordList::assign(std::string_view text) {
    words_.clear();
    sorted_.clear();
    size_t pos = 0;
    while (pos < text.size()) {
        size_t end = text.find('\n', pos);
        if (end == std::string_view::npos) {
            end = text.size();
        }
        std::string_view line = text.substr(pos, end - pos);
        if (!line.empty() && line.back() == '\r') {
            line.remove_suffix(1);
        }
        if (!line.empty()) {
            words_.push_back(lower(line));
        }
        pos = end + 1;
    }
    sorted_.resize(words_.size());
    for (uint32_t i = 0; i < sorted_.size(); ++i) {
        sorted_[i] = i;
    }
    std::sort(sorted_.begin(), sorted_.end(),
              [this](uint32_t a, uint32_t b) { return words_[a] < words_[b]; });
}

std::optional<size_t> WordList::rank(std::string_view word) const {
    const std::string key = lower(word);
    const auto it = std::lower_bound(sorted_.begin(), sorted_.end(), key,
                                     [this](uint32_t i, const std::string &k) { return words_[i] < k; });
    if (it == sorted_.end() || words_[*it] != key) {
        return std::nullopt;
    }
    return *it;
}

std::vector<std::string> WordList::complete(std::string_view prefix, size_t limit) const {
    const std::string key = lower(prefix);
    auto first = std::lower_bound(sorted_.begin(), sorted_.end(), key,
                                  [this](uint32_t i, const std::string &k) { return words_[i] < k; });
    std::vector<uint32_t> matches;
    for (auto it = first; it != sorted_.end(); ++it) {
        const std::string &word = words_[*it];
        if (word.compare(0, key.size(), key) != 0) {
            break;
        }
        if (word.size() > key.size()) {
            matches.push_back(*it);
        }
    }
    // Index order is frequency order.
    const size_t n = std::min(limit, matches.size());
    std::partial_sort(matches.begin(), matches.begin() + n, matches.end());
    std::vector<std::string> out;
    for (size_t i = 0; i < n; ++i) {
        out.push_back(words_[matches[i]]);
    }
    return out;
}

} // namespace aster
