#pragma once

#include <string>
#include <string_view>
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

private:
    std::vector<std::pair<std::string, std::string>> entries_; // code, emoji
};

} // namespace aster
