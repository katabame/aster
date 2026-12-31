#include "wordlist.h"

#include "utf8.h"

#include <algorithm>
#include <fstream>
#include <limits>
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

constexpr size_t kMeantRank = 20000;              // the words that a mistake is looked for in
constexpr size_t kMeantLetters = 4, kMostMeant = 20; // of the shortest and the longest of them

uint32_t hashOf(std::string_view word) { // (FNV-1a)
    uint32_t hash = 2166136261u;
    for (const char c : word) {
        hash = (hash ^ static_cast<unsigned char>(c)) * 16777619u;
    }
    return hash;
}

// The word with each doubled letter once.
std::string undoubled(std::string_view word) {
    std::string out;
    for (const char c : word) {
        if (out.empty() || out.back() != c) {
            out += c;
        }
    }
    return out;
}

// Calls `each` with what two words that are alike have in common: the word, without the letters
// that are doubled, and without each letter.
template <typename F> void forEachAlike(const std::string &word, const F &each) {
    each(word);
    each(undoubled(word));
    for (size_t i = 0; i < word.size(); ++i) {
        each(word.substr(0, i) + word.substr(i + 1));
    }
}

} // namespace

std::optional<int> mistakeIn(std::string_view typed, std::string_view word) {
    if (undoubled(typed) == undoubled(word)) {
        return 0;
    }
    size_t begin = 0;
    while (begin < typed.size() && begin < word.size() && typed[begin] == word[begin]) {
        ++begin;
    }
    typed.remove_prefix(begin);
    word.remove_prefix(begin);
    while (!typed.empty() && !word.empty() && typed.back() == word.back()) {
        typed.remove_suffix(1);
        word.remove_suffix(1);
    }
    if (typed.size() == 2 && word.size() == 2 && typed[0] == word[1] && typed[1] == word[0]) {
        return 1;
    }
    return typed.size() <= 1 && word.size() <= 1 ? std::optional<int>(2) : std::nullopt;
}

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
    alike_.clear();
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

void WordList::index() const {
    for (uint32_t i = 0; i < std::min(words_.size(), kMeantRank); ++i) {
        const std::string &word = words_[i];
        if (word.size() >= kMeantLetters && word.size() <= kMostMeant) {
            forEachAlike(word, [&](const std::string &part) { alike_.emplace_back(hashOf(part), i); });
        }
    }
    std::sort(alike_.begin(), alike_.end());
    alike_.erase(std::unique(alike_.begin(), alike_.end()), alike_.end());
    alike_.shrink_to_fit();
}

std::optional<std::string> WordList::meant(std::string_view word) const {
    const std::string typed = lower(word);
    if (typed.size() < kMeantLetters || typed.size() > kMostMeant || rank(typed) ||
        !std::all_of(typed.begin(), typed.end(), [](char c) { return c >= 'a' && c <= 'z'; })) {
        return std::nullopt;
    }
    if (alike_.empty()) {
        index();
    }
    // The likeliest of them: a mistake that is made often makes up for a rarer word.
    double best = std::numeric_limits<double>::max();
    std::optional<uint32_t> found;
    forEachAlike(typed, [&](const std::string &part) {
        const uint32_t hash = hashOf(part);
        for (auto it = std::lower_bound(alike_.begin(), alike_.end(), std::pair(hash, uint32_t{0}));
             it != alike_.end() && it->first == hash; ++it) {
            const auto far = mistakeIn(typed, words_[it->second]);
            static constexpr double kWeights[] = {0.02, 0.1, 1.0};
            const double cost =
                far ? (static_cast<double>(it->second) + 50.0) * kWeights[*far] : best;
            if (cost < best) {
                best = cost;
                found = it->second;
            }
        }
    });
    return found ? std::optional(words_[*found]) : std::nullopt;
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
