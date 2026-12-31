#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace aster {

// Slack/Discord-style emoji shortcodes (:+1: → 👍): emoji-shortcodes.tsv,
// "code<TAB>emoji" lines in the order completions are offered.
class Shortcodes {
public:
    bool load(const std::string &path);
    void assign(std::string_view text);
    bool empty() const { return entries_.empty(); }

    // The emoji of exactly `code` (empty if none).
    std::string find(std::string_view code) const;
    // Codes starting with `prefix` and their emoji, one code per emoji: an
    // exact match first, then in the file's order.
    std::vector<std::pair<std::string, std::string>> complete(std::string_view prefix,
                                                              size_t limit) const;
    // The first code of an emoji that starts with `prefix` (empty: it has none).
    std::string codeOf(const std::string &emoji, std::string_view prefix = {}) const;

private:
    std::vector<std::pair<std::string, std::string>> entries_; // code, emoji
    // Where those of each emoji are, once asked.
    mutable std::unordered_map<std::string, std::vector<uint32_t>> byEmoji_;
};

} // namespace aster
