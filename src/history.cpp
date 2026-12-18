#include "history.h"

#include "utf8.h"

#include <algorithm>
#include <charconv>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string_view>

namespace aster {

namespace {

bool storable(const std::string &s) {
    return !s.empty() && s.find_first_of("\t\r\n") == std::string::npos;
}

constexpr size_t kContextLength = 10; // characters kept of a context
constexpr size_t kContexts = 3;       // contexts kept of an entry
constexpr size_t kSameContext = 2;    // characters that make two contexts alike

// How many characters two texts have in common at their ends.
size_t commonEnd(const std::u32string &a, const std::u32string &b) {
    size_t n = 0;
    while (n < a.size() && n < b.size() && a[a.size() - 1 - n] == b[b.size() - 1 - n]) {
        ++n;
    }
    return n;
}

// How well an entry's contexts match (0: not at all).
size_t contextMatch(const UserHistory::Entry &entry, const std::u32string &context) {
    size_t best = 0;
    for (const auto &known : entry.contexts) {
        const std::u32string other = toU32(known);
        const size_t common = commonEnd(other, context);
        // (A context of one character is the whole start of a sentence.)
        if (common >= kSameContext || (common == 1 && common == context.size() &&
                                       common == other.size())) {
            best = std::max(best, common);
        }
    }
    return best;
}

std::vector<std::string_view> split(std::string_view line) {
    std::vector<std::string_view> fields;
    while (true) {
        const size_t tab = line.find('\t');
        fields.push_back(line.substr(0, tab));
        if (tab == std::string_view::npos) {
            return fields;
        }
        line.remove_prefix(tab + 1);
    }
}

int64_t toNumber(std::string_view text) {
    int64_t value = 0;
    std::from_chars(text.data(), text.data() + text.size(), value);
    return std::max<int64_t>(value, 0);
}

} // namespace

std::string UserHistory::contextOf(const std::string &leftContext) {
    const std::u32string text = toU32(leftContext);
    size_t begin = text.size();
    while (begin > 0 && text.size() - begin < kContextLength) {
        const char32_t c = text[begin - 1];
        if (c < 0x20 || std::u32string_view(U"。．！？!?").find(c) != std::u32string_view::npos) {
            break; // another sentence
        }
        --begin;
    }
    return toU8(text.substr(begin));
}

void UserHistory::record(const std::string &reading, const std::string &text,
                         const std::string &leftContext, int64_t time) {
    if (!storable(reading) || !storable(text)) {
        return;
    }
    Entry entry{reading, text, time, 1, {}};
    for (auto it = entries_.begin(); it != entries_.end();) {
        if (it->reading == reading && it->text == text) {
            entry.count = std::min(it->count, 1000000) + 1;
            entry.contexts = std::move(it->contexts);
            it = entries_.erase(it);
        } else {
            ++it;
        }
    }
    if (const std::string context = contextOf(leftContext); !context.empty()) {
        std::erase(entry.contexts, context);
        entry.contexts.insert(entry.contexts.begin(), context);
        if (entry.contexts.size() > kContexts) {
            entry.contexts.resize(kContexts);
        }
    }
    entries_.push_front(std::move(entry));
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

bool UserHistory::assign(std::vector<Entry> entries) {
    if (entries.size() > capacity_) {
        entries.erase(entries.begin() + static_cast<std::ptrdiff_t>(capacity_), entries.end());
    }
    if (std::equal(entries.begin(), entries.end(), entries_.begin(), entries_.end())) {
        return false;
    }
    entries_.assign(std::make_move_iterator(entries.begin()),
                    std::make_move_iterator(entries.end()));
    return true;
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

std::vector<UserHistory::Found> UserHistory::find(const std::string &reading,
                                                  const std::string &leftContext) const {
    struct Ranked {
        const Entry *entry;
        size_t match;
    };
    const std::u32string context = toU32(contextOf(leftContext));
    std::vector<Ranked> found;
    for (const auto &e : entries_) {
        if (e.reading == reading) {
            found.push_back({&e, contextMatch(e, context)});
        }
    }
    std::stable_sort(found.begin(), found.end(),
                     [](const Ranked &a, const Ranked &b) { return a.match > b.match; });
    std::vector<Found> fitting, others;
    for (const auto &[entry, match] : found) {
        // Chosen again and again, and nothing else for this reading: it is
        // what the user always means (the way a name is written).
        const bool always = found.size() == 1 && entry->count > 1;
        const bool fits = match > 0 || context.empty() || entry->contexts.empty() || always;
        (fits ? fitting : others).push_back({entry->text, fits});
    }
    fitting.insert(fitting.end(), others.begin(), others.end());
    return fitting;
}

std::vector<std::string> UserHistory::predict(const std::string &prefix, size_t limit,
                                              const std::string &leftContext) const {
    std::vector<std::string> out;
    if (prefix.empty()) {
        return out;
    }
    const std::u32string context = toU32(contextOf(leftContext));
    std::vector<std::pair<size_t, const Entry *>> found;
    for (const auto &e : entries_) {
        if (e.reading.compare(0, prefix.size(), prefix) == 0) {
            found.emplace_back(contextMatch(e, context), &e);
        }
    }
    std::stable_sort(found.begin(), found.end(),
                     [](const auto &a, const auto &b) { return a.first > b.first; });
    for (const auto &[match, e] : found) {
        if (out.size() >= limit) {
            break;
        }
        if (std::find(out.begin(), out.end(), e->text) == out.end()) {
            out.push_back(e->text);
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
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        const auto fields = split(line);
        if (fields.size() < 2) {
            continue;
        }
        Entry entry{std::string(fields[0]), std::string(fields[1]), 0, 1, {}};
        if (fields.size() > 3) {
            entry.time = toNumber(fields[2]);
            entry.count = static_cast<int>(std::clamp<int64_t>(toNumber(fields[3]), 1, 1000000));
        }
        for (size_t i = 4; i < fields.size() && entry.contexts.size() < kContexts; ++i) {
            if (!fields[i].empty()) {
                entry.contexts.emplace_back(fields[i]);
            }
        }
        if (storable(entry.reading) && storable(entry.text)) {
            entries_.push_back(std::move(entry));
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
            out << e.reading << '\t' << e.text << '\t' << std::to_string(e.time) << '\t'
                << std::to_string(e.count);
            for (const auto &context : e.contexts) {
                out << '\t' << context;
            }
            out << '\n';
        }
        if (!out.flush()) {
            return false;
        }
    }
    fs::rename(tmp, target, ec); // replaces the old file, also on Windows
    return !ec;
}

UserHistory::Stats UserHistory::stats(size_t top, int64_t now) const {
    constexpr int64_t kWeek = 7 * 24 * 60 * 60;
    Stats stats;
    std::vector<const Entry *> all;
    for (const auto &entry : entries_) {
        ++stats.entries;
        stats.choices += static_cast<size_t>(std::max(entry.count, 1));
        if (entry.time > 0 && now - entry.time < kWeek) {
            ++stats.lastWeek;
        }
        all.push_back(&entry);
    }
    // (The list is most recent first: a stable sort keeps that among equals.)
    std::stable_sort(all.begin(), all.end(),
                     [](const Entry *a, const Entry *b) { return a->count > b->count; });
    for (size_t i = 0; i < std::min(top, all.size()); ++i) {
        stats.top.push_back(*all[i]);
    }
    return stats;
}

} // namespace aster
