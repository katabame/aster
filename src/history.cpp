#include "history.h"

#include "utf8.h"

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <fstream>

namespace aster {

namespace {

bool storable(const std::string &s) {
    return !s.empty() && s.find_first_of("\t\r\n") == std::string::npos;
}

} // namespace

void UserHistory::record(const std::string &reading, const std::string &text) {
    if (!storable(reading) || !storable(text)) {
        return;
    }
    entries_.remove_if([&](const Entry &e) { return e.reading == reading && e.text == text; });
    entries_.push_front({reading, text});
    while (entries_.size() > capacity_) {
        entries_.pop_back();
    }
}

bool UserHistory::forget(const std::string &reading, const std::string &text) {
    const size_t before = entries_.size();
    entries_.remove_if([&](const Entry &e) {
        return e.text == text && e.reading.compare(0, reading.size(), reading) == 0;
    });
    return entries_.size() != before;
}

std::string UserHistory::readingOf(const std::string &text, const std::string &whole) const {
    auto goesOn = [](const std::string &longer, const std::string &reading) {
        return longer.size() > reading.size() && longer.compare(0, reading.size(), reading) == 0;
    };
    std::string found;
    for (const auto &entry : entries_) {
        if (entry.text == text && !goesOn(whole, entry.reading) &&
            (found.empty() || goesOn(entry.reading, found))) {
            found = entry.reading;
        }
    }
    return found;
}

std::vector<std::string> UserHistory::lookup(const std::string &reading) const {
    std::vector<std::string> out;
    for (const auto &e : entries_) {
        if (e.reading == reading) {
            out.push_back(e.text);
        }
    }
    return out;
}

std::vector<std::string> UserHistory::predict(const std::string &prefix, size_t limit) const {
    std::vector<std::string> out;
    if (prefix.empty()) {
        return out;
    }
    for (const auto &e : entries_) {
        if (out.size() >= limit) {
            break;
        }
        if (e.reading.compare(0, prefix.size(), prefix) == 0 &&
            std::find(out.begin(), out.end(), e.text) == out.end()) {
            out.push_back(e.text);
        }
    }
    return out;
}

void UserHistory::rerank(const std::string &reading, std::vector<std::string> &candidates) const {
    const auto learned = lookup(reading);
    if (learned.empty()) {
        return;
    }
    std::vector<std::string> result = learned;
    for (auto &c : candidates) {
        if (std::find(learned.begin(), learned.end(), c) == learned.end()) {
            result.push_back(std::move(c));
        }
    }
    candidates = std::move(result);
}

bool UserHistory::load(const std::string &path) {
    std::ifstream in(pathFromUtf8(path), std::ios::binary);
    if (!in) {
        return false;
    }
    entries_.clear();
    std::string line;
    while (std::getline(in, line) && entries_.size() < capacity_) {
        const auto tab = line.find('\t');
        if (tab == std::string::npos) {
            continue;
        }
        std::string reading = line.substr(0, tab);
        std::string text = line.substr(tab + 1);
        if (storable(reading) && storable(text)) {
            entries_.push_back({std::move(reading), std::move(text)});
        }
    }
    return true;
}

bool UserHistory::save(const std::string &path) const {
    namespace fs = std::filesystem;
    std::error_code ec;
    const fs::path target = linkTarget(pathFromUtf8(path));
    fs::create_directories(target.parent_path(), ec);
    fs::path tmp = target;
    tmp += ".tmp";
    {
        std::ofstream out(tmp, std::ios::trunc | std::ios::binary);
        if (!out) {
            return false;
        }
        for (const auto &e : entries_) {
            out << e.reading << '\t' << e.text << '\n';
        }
        if (!out.flush()) {
            return false;
        }
    }
    fs::rename(tmp, target, ec); // replaces the old file, also on Windows
    return !ec;
}

} // namespace aster
