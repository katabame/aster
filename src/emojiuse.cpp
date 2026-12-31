#include "emojiuse.h"

#include <algorithm>
#include <charconv>
#include <utility>

namespace aster {

namespace {

constexpr size_t kMost = 100;       // emoji
constexpr unsigned kManyTimes = 50; // of one: from there on all count half, so that new ones
                                    // may get ahead of those of long ago

} // namespace

void EmojiUse::setPath(std::string path) {
    if (file_.setPath(std::move(path))) {
        used_.clear();
    }
}

bool EmojiUse::refresh() {
    if (path().empty()) {
        return true;
    }
    std::string text;
    const auto read = file_.read(text);
    if (read == SharedFile::Read::Changed) {
        assign(text);
    }
    return read != SharedFile::Read::Failed;
}

void EmojiUse::assign(std::string_view text) {
    used_.clear();
    while (!text.empty() && used_.size() < kMost) {
        std::string_view line = text.substr(0, text.find('\n'));
        text.remove_prefix(std::min(text.size(), line.size() + 1));
        if (!line.empty() && line.back() == '\r') {
            line.remove_suffix(1);
        }
        const size_t tab = line.find('\t');
        if (line.empty() || line.front() == '#' || tab == 0 || tab == std::string_view::npos) {
            continue;
        }
        Used used{std::string(line.substr(0, tab)), 0};
        const std::string_view times = line.substr(tab + 1);
        std::from_chars(times.data(), times.data() + times.size(), used.times);
        used.times = std::clamp(used.times, 1u, kManyTimes);
        used_.push_back(std::move(used));
    }
}

std::vector<std::string> EmojiUse::latest() const {
    std::vector<std::string> out;
    for (const Used &used : used_) {
        out.push_back(used.emoji);
    }
    return out;
}

std::vector<std::string> EmojiUse::favorites() const {
    std::vector<Used> sorted = used_;
    std::stable_sort(sorted.begin(), sorted.end(),
                     [](const Used &a, const Used &b) { return a.times > b.times; });
    std::vector<std::string> out;
    for (Used &used : sorted) {
        out.push_back(std::move(used.emoji));
    }
    return out;
}

void EmojiUse::note(const std::string &emoji) {
    if (emoji.empty() || emoji.front() == '#' || emoji.find_first_of("\t\r\n") != std::string::npos) {
        return;
    }
    const bool known = refresh(); // (what was used in other applications)
    Used now{emoji, 1};
    if (const auto it = std::find_if(used_.begin(), used_.end(),
                                     [&](const Used &used) { return used.emoji == emoji; });
        it != used_.end()) {
        now.times += it->times;
        used_.erase(it);
    }
    used_.insert(used_.begin(), std::move(now));
    used_.resize(std::min(used_.size(), kMost));
    if (used_.front().times >= kManyTimes) {
        for (Used &used : used_) {
            used.times = std::max(used.times / 2, 1u);
        }
    }
    if (known) { // (else writing would lose what is in the file)
        save();
    }
}

void EmojiUse::forget(const std::string &emoji) {
    const bool known = refresh();
    if (std::erase_if(used_, [&](const Used &used) { return used.emoji == emoji; }) > 0 && known) {
        save();
    }
}

void EmojiUse::save() {
    if (path().empty()) {
        return;
    }
    std::string text = "# Aster: the emoji that were used (emoji<TAB>how often), the last one first\n";
    for (const Used &used : used_) {
        text += used.emoji + "\t" + std::to_string(used.times) + "\n";
    }
    file_.write(text);
}

} // namespace aster
