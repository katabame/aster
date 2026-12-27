#include "history.h"

#include "usage.h"
#include "utf8.h"

#include <chrono>
#include <algorithm>
#include <bit>
#include <charconv>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <optional>
#include <random>
#include <string_view>
#include <unordered_map>

namespace aster {

namespace {

bool storable(const std::string &s) {
    return !s.empty() && s.find_first_of("\t\r\n") == std::string::npos;
}

constexpr size_t kContextLength = 10; // characters kept of a context
constexpr size_t kContexts = 3;       // contexts kept of an entry
constexpr size_t kSameContext = 2;    // characters that make two contexts alike

constexpr size_t kLatest = 1000;                 // entries that are never dropped
constexpr size_t kMostAdded = 500;               // entries behind the others in the file
constexpr std::string_view kLater = "# later"; // before them (older versions pass over it)

size_t characters(std::string_view text) {
    return static_cast<size_t>(std::count_if(text.begin(), text.end(), [](char c) {
        return (static_cast<unsigned char>(c) & 0xC0) != 0x80;
    }));
}

// How many times as long as a sentence chosen once an entry is kept.
int64_t lasting(const UserHistory::Entry &entry) {
    const size_t length = characters(entry.reading);
    const int64_t kind = length <= 8 ? 4 : length <= 12 ? 2 : 1; // (a word, a few, a sentence)
    return kind * std::bit_width(static_cast<unsigned>(std::max(entry.count, 1)));
}

void drop(std::list<UserHistory::Entry> &entries, const std::vector<bool> &those) {
    auto it = entries.begin();
    for (const bool gone : those) {
        it = gone ? entries.erase(it) : std::next(it);
    }
}

void drop(std::vector<UserHistory::Entry> &entries, const std::vector<bool> &those) {
    size_t kept = 0;
    for (size_t i = 0; i < entries.size(); ++i) {
        if (!those[i]) {
            if (kept != i) {
                entries[kept] = std::move(entries[i]);
            }
            ++kept;
        }
    }
    entries.resize(kept);
}

// Drops entries (most recent first) until `capacity` are left. This depends on
// the entries alone, so that devices that share theirs drop the same ones.
template <typename Entries>
void cut(Entries &entries, size_t capacity) {
    if (entries.size() <= capacity) {
        return;
    }
    struct Old {
        int64_t age; // as if it were a sentence chosen once
        size_t place;
    };
    std::vector<Old> old;
    const int64_t newest = entries.front().time;
    size_t place = 0;
    for (const auto &entry : entries) {
        if (place >= std::min(kLatest, capacity)) {
            old.push_back({std::max<int64_t>(newest - entry.time, 0) / lasting(entry), place});
        }
        ++place;
    }
    const auto surplus = static_cast<std::ptrdiff_t>(entries.size() - capacity);
    std::nth_element(old.begin(), old.begin() + surplus - 1, old.end(),
                     [](const Old &a, const Old &b) {
                         return a.age != b.age ? a.age > b.age : a.place > b.place;
                     });
    std::vector<bool> those(entries.size());
    for (auto it = old.begin(); it != old.begin() + surplus; ++it) {
        those[it->place] = true;
    }
    drop(entries, those);
}

std::string lineOf(const UserHistory::Entry &entry) {
    std::string line = entry.reading + '\t' + entry.text + '\t' + std::to_string(entry.time) +
                       '\t' + std::to_string(entry.count);
    for (const auto &context : entry.contexts) {
        line += '\t' + context;
    }
    return line + '\n';
}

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
    cut(entries_, capacity_);
    ++revision_;
}

bool UserHistory::forget(const std::string &reading, const std::string &text) {
    ++revision_;
    return entries_.remove_if([&](const Entry &e) {
        return e.text == text && e.reading.compare(0, reading.size(), reading) == 0;
    }) > 0;
}

bool UserHistory::assign(std::vector<Entry> entries) {
    cut(entries, capacity_);
    if (std::equal(entries.begin(), entries.end(), entries_.begin(), entries_.end())) {
        return false;
    }
    entries_.assign(std::make_move_iterator(entries.begin()),
                    std::make_move_iterator(entries.end()));
    ++revision_;
    return true;
}

bool UserHistory::erase(const std::string &reading, const std::string &text) {
    ++revision_;
    return entries_.remove_if([&](const Entry &e) {
        return e.reading == reading && e.text == text;
    }) > 0;
}

void UserHistory::erase(const std::unordered_set<const Entry *> &those) {
    ++revision_;
    entries_.remove_if([&](const Entry &e) { return those.count(&e) > 0; });
}

bool UserHistory::merge(const std::vector<Entry> &entries) {
    std::vector<Entry> all(entries_.begin(), entries_.end());
    std::map<std::pair<std::string, std::string>, size_t> places;
    for (size_t i = 0; i < all.size(); ++i) {
        places.emplace(std::pair(all[i].reading, all[i].text), i);
    }
    for (const auto &entry : entries) {
        if (!storable(entry.reading) || !storable(entry.text)) {
            continue;
        }
        const auto [at, added] = places.emplace(std::pair(entry.reading, entry.text), all.size());
        if (added) {
            all.push_back(entry);
            continue;
        }
        Entry &known = all[at->second];
        known.time = std::max(known.time, entry.time);
        known.count = std::max(known.count, entry.count);
        for (const auto &context : entry.contexts) {
            if (known.contexts.size() < kContexts &&
                std::find(known.contexts.begin(), known.contexts.end(), context) ==
                    known.contexts.end()) {
                known.contexts.push_back(context);
            }
        }
    }
    std::stable_sort(all.begin(), all.end(),
                     [](const Entry &a, const Entry &b) { return a.time > b.time; });
    return assign(std::move(all));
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

std::vector<UserHistory::Entry> UserHistory::next(const std::string &leftContext,
                                                  size_t limit) const {
    // (って or では alone says nothing; a short sentence so far does.)
    constexpr size_t kTelling = 4, kShort = 3;
    const std::u32string context = toU32(contextOf(leftContext));
    std::vector<std::pair<size_t, const Entry *>> found;
    for (const auto &entry : entries_) {
        size_t best = 0;
        for (const auto &known : entry.contexts) {
            const std::u32string other = toU32(known);
            const size_t common = commonEnd(other, context);
            if (common >= kTelling ||
                (common >= kShort && common == other.size() && common == context.size())) {
                best = std::max(best, common);
            }
        }
        if (best > 0 && toU32(entry.reading).size() >= 2) {
            found.emplace_back(best, &entry);
        }
    }
    std::stable_sort(found.begin(), found.end(),
                     [](const auto &a, const auto &b) { return a.first > b.first; });
    std::vector<Entry> out;
    for (const auto &[match, entry] : found) {
        if (out.size() < limit && std::none_of(out.begin(), out.end(), [&](const Entry &other) {
                return other.text == entry->text;
            })) {
            out.push_back(*entry);
        }
    }
    return out;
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
    fileSize_ = 0;
    added_ = 0;
    const auto text = fileContents(pathFromUtf8(path));
    unread_ = !text;
    if (!text) {
        return false;
    }
    auto entries = parse(*text);
    cut(entries, capacity_);
    entries_.assign(std::make_move_iterator(entries.begin()), std::make_move_iterator(entries.end()));
    ++revision_;
    if (text->ends_with('\n')) { // (else nothing can be added behind it)
        fileSize_ = text->size();
        const size_t later = text->find('\n' + std::string(kLater) + '\n');
        added_ = later == std::string::npos
                     ? 0
                     : static_cast<size_t>(std::count(text->begin() + static_cast<std::ptrdiff_t>(
                                                                         later + kLater.size() + 2),
                                                      text->end(), '\n'));
    }
    return true;
}

bool UserHistory::catchUp(const std::string &path) {
    if (!unread_) {
        return true;
    }
    const std::vector<Entry> chosen(entries_.begin(), entries_.end());
    if (!load(path)) {
        std::error_code ec;
        return !std::filesystem::exists(pathFromUtf8(path), ec) && !ec; // (there is none)
    }
    if (!chosen.empty()) {
        merge(chosen);
        fileSize_ = 0; // (the file does not have these: it is written whole next)
    }
    return true;
}

std::vector<UserHistory::Entry> UserHistory::parse(std::string_view text) {
    struct Line {
        std::string_view key; // the reading and the text
        Entry entry;
    };
    std::vector<Line> lines;
    std::optional<size_t> later; // where those begin that were added
    while (!text.empty()) {
        const size_t end = text.find('\n');
        if (end == std::string_view::npos && later) {
            break; // cut off while it was written
        }
        std::string_view line = text.substr(0, end);
        text.remove_prefix(end == std::string_view::npos ? text.size() : end + 1);
        if (!line.empty() && line.back() == '\r') {
            line.remove_suffix(1);
        }
        if (line == kLater && !later) {
            later = lines.size();
            continue;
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
            lines.push_back({line.substr(0, fields[0].size() + 1 + fields[1].size()),
                             std::move(entry)});
        }
    }
    if (later) {
        const auto added = lines.begin() + static_cast<std::ptrdiff_t>(*later);
        std::reverse(added, lines.end());
        std::rotate(lines.begin(), added, lines.end());
    }
    std::vector<Entry> entries;
    entries.reserve(lines.size());
    std::unordered_map<std::string_view, size_t> places;
    places.reserve(lines.size());
    bool sorted = true;
    for (auto &[key, entry] : lines) {
        const auto [at, isNew] = places.emplace(key, entries.size());
        if (isNew) {
            entries.push_back(std::move(entry));
        } else if (entry.time > entries[at->second].time) {
            // (Aster before 0.23.0 wrote the file with those that were added.)
            entries[at->second] = std::move(entry);
            sorted = false;
        }
    }
    if (!sorted) {
        std::stable_sort(entries.begin(), entries.end(),
                         [](const Entry &a, const Entry &b) { return a.time > b.time; });
    }
    return entries;
}

std::string UserHistory::text() const {
    std::string text;
    for (const auto &entry : entries_) {
        text += lineOf(entry);
    }
    return text;
}

bool UserHistory::save(const std::string &path) {
    namespace fs = std::filesystem;
    if (!catchUp(path)) {
        return false;
    }
    fileSize_ = 0;
    added_ = 0;
    std::error_code ec;
    const fs::path target = linkTarget(pathFromUtf8(path));
    fs::create_directories(target.parent_path(), ec);
    fs::path tmp = target;
    tmp += ".tmp";
    const std::string all = text();
    {
        std::ofstream out(tmp, std::ios::trunc | std::ios::binary);
        if (!out || !(out << all) || !out.flush()) {
            return false;
        }
    }
    if (!replaceFile(tmp, target)) {
        return false;
    }
    fileSize_ = all.size();
    unread_ = false;
    return true;
}

bool UserHistory::saveLatest(const std::string &path) {
    namespace fs = std::filesystem;
    if (unread_) {
        return save(path);
    }
    const fs::path target = linkTarget(pathFromUtf8(path));
    std::error_code ec;
    const uintmax_t size = fs::file_size(target, ec);
    if (ec || size == 0 || entries_.empty()) {
        return save(path); // (emptied by hand: as if nothing had happened)
    }
    if (size != fileSize_) {
        if (const auto text = fileSize_ > 0 ? fileContents(target) : std::nullopt) {
            merge(parse(*text));
        }
        return save(path);
    }
    if (added_ >= kMostAdded) {
        return save(path);
    }
    std::string line = lineOf(entries_.front());
    if (added_ == 0) {
        line = std::string(kLater) + '\n' + line;
    }
    {
        std::ofstream out(target, std::ios::app | std::ios::binary);
        if (!out || !(out << line) || !out.flush()) {
            out.close();
            return save(path);
        }
    }
    fileSize_ += line.size();
    ++added_;
    return true;
}

const std::vector<std::pair<UserHistory::Unused, const char *>> &UserHistory::unusedKinds() {
    static const std::vector<std::pair<Unused, const char *>> kinds = {
        {Unused::Any, "すべて"},
        {Unused::Year, "1 年以上選んでいない"},
        {Unused::OnceQuarter, "1 回だけで、3 か月以上前"}};
    return kinds;
}

bool UserHistory::isUnused(const Entry &entry, Unused kind, int64_t now) {
    constexpr int64_t kDay = 24 * 60 * 60;
    const int64_t days = (now - entry.time) / kDay;
    switch (kind) {
    case Unused::Any: return true;
    case Unused::Year: return entry.time <= 0 || days >= 365;
    case Unused::OnceQuarter: return entry.count <= 1 && (entry.time <= 0 || days >= 90);
    }
    return false;
}

std::string UserHistory::lastChosen(const Entry &entry) {
    if (entry.time <= 0) {
        return {};
    }
    const std::chrono::year_month_day day(
        localDay(std::chrono::sys_seconds(std::chrono::seconds(entry.time))));
    char text[32];
    std::snprintf(text, sizeof(text), "%d/%02u/%02u", static_cast<int>(day.year()),
                  static_cast<unsigned>(day.month()), static_cast<unsigned>(day.day()));
    return text;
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

namespace {

constexpr std::string_view kChangesHeader = "# aster-history-changes 1";

} // namespace

bool HistoryChanges::leave(const std::string &historyPath) const {
    namespace fs = std::filesystem;
    if (historyPath.empty()) {
        return false;
    }
    std::string text = std::string(kChangesHeader) + '\n';
    for (const auto &f : forgotten) {
        if (storable(f.reading) && storable(f.text)) {
            text += "forget\t" + f.reading + '\t' + f.text + '\t' + std::to_string(f.time) + '\n';
        }
    }
    for (const auto &e : learned) {
        if (storable(e.reading) && storable(e.text)) {
            text += "learned\t" + e.reading + '\t' + e.text + '\t' + std::to_string(e.time) + '\t' +
                    std::to_string(e.count);
            for (const auto &context : e.contexts) {
                if (storable(context)) {
                    text += '\t' + context;
                }
            }
            text += '\n';
        }
    }
    const fs::path dir = pathFromUtf8(historyPath).parent_path();
    std::error_code ec;
    fs::create_directories(dir, ec);
    std::random_device random;
    const std::string name =
        "history-changes-" + std::to_string(random()) + std::to_string(random());
    const fs::path tmp = dir / (name + ".tmp"), target = dir / (name + ".tsv");
    {
        std::ofstream out(tmp, std::ios::trunc | std::ios::binary);
        if (!out || !out.write(text.data(), static_cast<std::streamsize>(text.size())) ||
            !out.flush()) {
            out.close();
            fs::remove(tmp, ec);
            return false;
        }
    }
    return replaceFile(tmp, target); // (there as a whole, or not at all)
}

HistoryChanges HistoryChanges::find(const std::string &historyPath,
                                    std::vector<std::filesystem::path> *files) {
    namespace fs = std::filesystem;
    HistoryChanges changes;
    std::error_code ec;
    for (fs::directory_iterator it(pathFromUtf8(historyPath).parent_path(), ec), end;
         !ec && it != end; it.increment(ec)) {
        const std::string name = toU8Path(it->path().filename());
        if (name.compare(0, 16, "history-changes-") != 0 || name.size() < 20 ||
            name.compare(name.size() - 4, 4, ".tsv") != 0) {
            continue;
        }
        std::ifstream in(it->path(), std::ios::binary);
        std::string line;
        if (!in || !std::getline(in, line) || line != kChangesHeader) {
            continue;
        }
        while (std::getline(in, line)) {
            const auto f = split(line);
            if (f.size() < 4 || f[1].empty() || f[2].empty()) {
                continue;
            }
            if (f[0] == "forget") {
                changes.forgotten.push_back(
                    {std::string(f[1]), std::string(f[2]), toNumber(f[3])});
            } else if (f[0] == "learned" && f.size() >= 5) {
                UserHistory::Entry entry{std::string(f[1]), std::string(f[2]), toNumber(f[3]), 1, {}};
                entry.count = static_cast<int>(std::clamp<int64_t>(toNumber(f[4]), 1, 1000000));
                for (size_t i = 5; i < f.size() && entry.contexts.size() < kContexts; ++i) {
                    if (!f[i].empty()) {
                        entry.contexts.emplace_back(f[i]);
                    }
                }
                changes.learned.push_back(std::move(entry));
            }
        }
        if (files) {
            files->push_back(it->path());
        }
    }
    return changes;
}

std::vector<std::pair<const UserHistory::Entry *, int64_t>>
HistoryChanges::forgets(const UserHistory &history) const {
    std::vector<std::pair<const UserHistory::Entry *, int64_t>> found;
    if (forgotten.empty()) {
        return found;
    }
    std::map<std::pair<std::string_view, std::string_view>, int64_t> times; // the last of each
    for (const auto &f : forgotten) {
        auto &time = times[{f.reading, f.text}];
        time = std::max(time, f.time);
    }
    for (const auto &entry : history.entries()) {
        if (const auto at = times.find({entry.reading, entry.text});
            at != times.end() && entry.time <= at->second) {
            found.emplace_back(&entry, at->second);
        }
    }
    return found;
}

void HistoryChanges::apply(UserHistory &history) const {
    std::unordered_set<const UserHistory::Entry *> those;
    for (const auto &[entry, time] : forgets(history)) {
        those.insert(entry);
    }
    if (!those.empty()) {
        history.erase(those);
    }
    if (!learned.empty()) {
        history.merge(learned);
    }
}

} // namespace aster
