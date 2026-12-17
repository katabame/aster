#include "blocklist.h"

#include "utf8.h"

#include <chrono>
#include <fstream>
#include <random>
#include <sstream>

namespace aster {

namespace {

// (A reading or a text with a tab or a line break could not be read back.)
bool storable(const std::string &text) {
    return text.find_first_of("\t\r\n") == std::string::npos;
}

} // namespace

void BlockList::setPath(std::string path) {
    if (path != path_) {
        path_ = std::move(path);
        read_ = false;
        entries_.clear();
    }
}

void BlockList::refresh() {
    if (path_.empty()) {
        return;
    }
    const auto path = pathFromUtf8(path_);
    std::error_code ec;
    const auto time = std::filesystem::last_write_time(path, ec);
    if (ec) {
        // No file (yet): nothing is blocked.
        entries_.clear();
        read_ = true;
        size_ = 0;
        time_ = {};
        return;
    }
    const auto size = std::filesystem::file_size(path, ec);
    // (A file written just now may change again within the same time stamp.)
    const bool recent = std::filesystem::file_time_type::clock::now() - time < std::chrono::seconds(5);
    if (read_ && time == time_ && size == size_ && !recent) {
        return;
    }
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        return; // (try again next time)
    }
    std::ostringstream text;
    text << in.rdbuf();
    assign(text.str());
    read_ = true;
    time_ = time;
    size_ = size;
}

void BlockList::assign(std::string_view text) {
    entries_.clear();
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
        if (line.empty() || line.front() == '#') {
            continue;
        }
        const size_t tab = line.find('\t');
        if (tab == std::string_view::npos) {
            entries_.emplace(std::string(), std::string(line)); // every reading
            continue;
        }
        std::string_view rest = line.substr(tab + 1);
        rest = rest.substr(0, rest.find('\t')); // (more columns: for later)
        if (!rest.empty()) {
            entries_.emplace(std::string(line.substr(0, tab)), std::string(rest));
        }
    }
}

bool BlockList::blocks(std::string_view reading, std::string_view text) const {
    return entries_.count({std::string(reading), std::string(text)}) > 0 ||
           entries_.count({std::string(), std::string(text)}) > 0;
}

bool BlockList::blocksPrefix(std::string_view prefix, std::string_view text) const {
    for (const auto &[reading, blocked] : entries_) {
        if (blocked == text && (reading.compare(0, prefix.size(), prefix) == 0 ||
                                prefix.compare(0, reading.size(), reading) == 0)) {
            return true;
        }
    }
    return false;
}

bool BlockList::add(const std::string &reading, const std::string &text) {
    if (path_.empty() || text.empty() || !storable(reading) || !storable(text)) {
        return false;
    }
    read_ = false;
    refresh(); // (what other applications added)
    if (!entries_.emplace(reading, text).second) {
        return true;
    }
    return write();
}

bool BlockList::remove(const std::string &reading, const std::string &text) {
    if (path_.empty()) {
        return false;
    }
    read_ = false;
    refresh();
    if (entries_.erase({reading, text}) == 0) {
        return true;
    }
    return write();
}

bool BlockList::write() {
    std::string text =
        "# Aster: candidates not to show (reading<TAB>text; no reading: for every reading)\n";
    for (const auto &[reading, blocked] : entries_) {
        text += reading + "\t" + blocked + "\n";
    }
    const std::filesystem::path target = linkTarget(pathFromUtf8(path_));
    std::error_code ec;
    std::filesystem::create_directories(target.parent_path(), ec);
    // (Applications may write at the same time: each its own temporary file.)
    std::filesystem::path tmp = target;
    tmp += "." + std::to_string(std::random_device{}()) + ".tmp";
    {
        std::ofstream out(tmp, std::ios::trunc | std::ios::binary);
        if (!out || !out.write(text.data(), static_cast<std::streamsize>(text.size())) ||
            !out.flush()) {
            out.close();
            std::filesystem::remove(tmp, ec);
            return false;
        }
    }
    std::filesystem::rename(tmp, target, ec);
    if (ec) {
        std::filesystem::remove(tmp, ec);
        return false;
    }
    read_ = false;
    refresh();
    return true;
}

} // namespace aster
