#pragma once

#include <cstdint>
#include <filesystem>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace aster {

// Candidates the user does not want to see (blocked.tsv, next to the user
// dictionary): a reading and a text on each line, by a tab. An empty reading
// blocks the text for every reading. Lines starting with # are comments.
// Every application reads the file (the Session adds emoji and symbols of its
// own, which the server cannot leave out), and reads it again once changed.
class BlockList {
public:
    using Entry = std::pair<std::string, std::string>; // reading, text

    void setPath(std::string path);
    const std::string &path() const { return path_; }

    // Reads the file again if it changed since (or was never read).
    // False if it is there but cannot be read (the entries stay).
    bool refresh();
    // Reads `text` as the file's contents.
    void assign(std::string_view text);

    // Whether `text` is blocked for `reading`.
    bool blocks(std::string_view reading, std::string_view text) const;
    // Whether it is blocked for a reading that starts with `prefix` (what a
    // prediction was made for), or that `prefix` starts with (a prediction
    // blocked when chosen for the start of its reading: きょ → 今日).
    bool blocksPrefix(std::string_view prefix, std::string_view text) const;

    // Adds an entry, or removes one, and writes the file (as it is now, with
    // what other applications put in it). False if it cannot be written.
    bool add(const std::string &reading, const std::string &text);
    bool remove(const std::string &reading, const std::string &text);
    // Several at once, some to add and some to remove.
    bool change(const std::set<Entry> &add, const std::set<Entry> &remove);

    const std::set<Entry> &entries() const { return entries_; }

private:
    bool write();

    std::string path_;
    std::set<Entry> entries_;
    bool read_ = false;
    std::filesystem::file_time_type time_{};
    uintmax_t size_ = 0;
};

} // namespace aster
