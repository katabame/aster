#include "sync.h"

#include "blocklist.h"
#include "utf8.h"

#include <algorithm>
#include <charconv>
#include <chrono>
#include <fstream>
#include <functional>
#include <random>
#include <set>
#include <tuple>
#include <unordered_map>

namespace aster {

namespace {

namespace fs = std::filesystem;
using Key = SyncData::Key;

constexpr std::string_view kHeader = "# aster-sync 1\n";
constexpr std::string_view kStateHeader = "# aster-sync-state 1\n";
constexpr size_t kContexts = 3;
constexpr uintmax_t kMaxFileSize = 32 << 20;
// Deletions are remembered this long, and longer while a file still has what
// was deleted.
constexpr int64_t kRemember = int64_t{400} * 24 * 60 * 60;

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
    const auto result = std::from_chars(text.data(), text.data() + text.size(), value);
    // (Far from the limits, as 1 is added at places.)
    return result.ec == std::errc() ? std::clamp<int64_t>(value, 0, int64_t{1} << 50) : 0;
}

// Whether `a` is the one to keep. (The same on every device, so any order
// will do when the times are equal.)
bool isNewer(const UserHistory::Entry &a, const UserHistory::Entry &b) {
    return std::tie(a.time, a.count, a.contexts) > std::tie(b.time, b.count, b.contexts);
}

bool isNewer(const SyncData::Word &a, const SyncData::Word &b) {
    return std::tie(a.time, a.word.pos, a.word.comment) >
           std::tie(b.time, b.word.pos, b.word.comment);
}

// Makes one of two entries for the same text.
void mergeEntry(UserHistory::Entry &kept, UserHistory::Entry older) {
    if (isNewer(older, kept)) {
        std::swap(older, kept);
    }
    if (kept.time == older.time) {
        return;
    }
    kept.count = std::max(kept.count, older.count);
    for (auto &context : older.contexts) {
        if (kept.contexts.size() < kContexts &&
            std::find(kept.contexts.begin(), kept.contexts.end(), context) ==
                kept.contexts.end()) {
            kept.contexts.push_back(std::move(context));
        }
    }
}

// The reading and the text of an entry, where they are (they have to stay there).
using KeyView = std::pair<std::string_view, std::string_view>;

struct HashKey {
    size_t operator()(const KeyView &key) const {
        const std::hash<std::string_view> hash;
        return hash(key.first) * 31 + hash(key.second);
    }
};

void addTimes(std::map<Key, int64_t> &to, const std::map<Key, int64_t> &from) {
    for (const auto &[key, time] : from) {
        auto &known = to[key];
        known = std::max(known, time);
    }
}

// As addUserWords writes it.
UserWord written(UserWord word) {
    if (word.pos.empty()) {
        word.pos = "名詞";
    }
    return word;
}

Key keyOf(const UserWord &word) { return {word.reading, word.text}; }

std::string newId() {
    std::random_device random;
    std::string id;
    for (int i = 0; i < 12; ++i) {
        id += "0123456789abcdef"[random() % 16];
    }
    return id;
}

bool isId(std::string_view id) {
    return id.size() == 12 && id.find_first_not_of("0123456789abcdef") == std::string_view::npos;
}

} // namespace

bool SyncData::isForgotten(const Key &key, int64_t time) const {
    if (cleared > 0 && time <= cleared) {
        return true;
    }
    const auto it = forgotten.find(key);
    return it != forgotten.end() && time <= it->second;
}

void SyncData::merge(const SyncData &other) {
    mergeLearned(other);
    mergeBlocked(other);
    mergeWords(other);
}

void SyncData::mergeLearned(const SyncData &other) {
    cleared = std::max(cleared, other.cleared);
    addTimes(forgotten, other.forgotten);
    for (const auto &[key, entry] : other.learned) {
        const auto [it, added] = learned.try_emplace(key, entry);
        if (!added) {
            mergeEntry(it->second, entry);
        }
    }
    std::erase_if(learned, [&](const auto &e) { return isForgotten(e.first, e.second.time); });
    std::erase_if(forgotten, [&](const auto &e) {
        return learned.count(e.first) > 0 || e.second <= cleared;
    });
}

void SyncData::mergeBlocked(const SyncData &other) {
    addTimes(blocked, other.blocked);
    addTimes(unblocked, other.unblocked);
    std::erase_if(blocked, [&](const auto &e) {
        const auto it = unblocked.find(e.first);
        return it != unblocked.end() && e.second <= it->second;
    });
    std::erase_if(unblocked, [&](const auto &e) { return blocked.count(e.first) > 0; });
}

void SyncData::mergeWords(const SyncData &other) {
    addTimes(removed, other.removed);
    for (const auto &[key, word] : other.words) {
        const auto [it, added] = words.try_emplace(key, word);
        if (!added && isNewer(word, it->second)) {
            it->second = word;
        }
    }
    std::erase_if(words, [&](const auto &e) {
        const auto it = removed.find(e.first);
        return it != removed.end() && e.second.time <= it->second;
    });
    std::erase_if(removed, [&](const auto &e) { return words.count(e.first) > 0; });
}

std::optional<SyncData> SyncData::parse(std::string_view text) {
    if (text.substr(0, kHeader.size()) != kHeader || checkUtf8(text) != Utf8State::Valid) {
        return std::nullopt;
    }
    SyncData data;
    // (A line without its end was cut off.)
    for (size_t end; (end = text.find('\n')) != std::string_view::npos;
         text.remove_prefix(end + 1)) {
        const std::string_view line = text.substr(0, end);
        if (line.empty() || line[0] == '#' || line.find('\r') != std::string_view::npos) {
            continue;
        }
        const auto f = split(line);
        if (f[0] == "cleared" && f.size() >= 2) {
            data.cleared = toNumber(f[1]);
            continue;
        }
        if (f.size() < 4 || f[2].empty()) {
            continue;
        }
        const Key key(f[1], f[2]);
        const int64_t time = toNumber(f[3]);
        if (f[0] == "blocked") {
            data.blocked[key] = time;
        } else if (f[0] == "unblocked") {
            data.unblocked[key] = time;
        }
        if (f[1].empty()) {
            continue;
        }
        if (f[0] == "learned" && f.size() >= 5) {
            UserHistory::Entry entry{key.first, key.second, time, 1, {}};
            entry.count = static_cast<int>(std::clamp<int64_t>(toNumber(f[4]), 1, 1000000));
            for (size_t i = 5; i < f.size() && entry.contexts.size() < kContexts; ++i) {
                if (!f[i].empty()) {
                    entry.contexts.emplace_back(f[i]);
                }
            }
            data.learned[key] = std::move(entry);
        } else if (f[0] == "forgotten") {
            data.forgotten[key] = time;
        } else if (f[0] == "word" && f.size() >= 6) {
            // Only what the dictionary file would give back the same.
            UserWord word{key.first, key.second, std::string(f[4]), std::string(f[5])};
            UserDictionary check;
            check.assign(key.first + '\t' + key.second + '\t' + word.pos + '\t' + word.comment);
            if (const auto words = check.words(); words.size() == 1 && words[0] == word) {
                data.words[key] = {std::move(word), time};
            }
        } else if (f[0] == "removed") {
            data.removed[key] = time;
        }
    }
    return data;
}

std::string SyncData::format() const {
    std::vector<const UserHistory::Entry *> entries;
    for (const auto &[key, entry] : learned) {
        entries.push_back(&entry);
    }
    return format(std::move(entries));
}

std::string SyncData::format(std::vector<const UserHistory::Entry *> entries) const {
    // (In an order that hardly changes: less for the other program to copy.)
    std::sort(entries.begin(), entries.end(), [](const auto *a, const auto *b) {
        const int order = a->reading.compare(b->reading);
        return order != 0 ? order < 0 : a->text < b->text;
    });
    std::string out(kHeader);
    if (cleared > 0) {
        out += "cleared\t" + std::to_string(cleared) + '\n';
    }
    for (const auto *entry : entries) {
        out += "learned\t";
        out += entry->reading;
        out += '\t';
        out += entry->text;
        out += '\t';
        out += std::to_string(entry->time);
        out += '\t';
        out += std::to_string(entry->count);
        for (const auto &context : entry->contexts) {
            out += '\t';
            out += context;
        }
        out += '\n';
    }
    auto line = [&](const char *kind, const Key &key, int64_t time) {
        out += std::string(kind) + '\t' + key.first + '\t' + key.second + '\t' +
               std::to_string(time);
    };
    for (const auto &[key, time] : forgotten) {
        line("forgotten", key, time);
        out += '\n';
    }
    for (const auto &[key, word] : words) {
        line("word", key, word.time);
        out += '\t' + word.word.pos + '\t' + word.word.comment + '\n';
    }
    for (const auto &[key, time] : removed) {
        line("removed", key, time);
        out += '\n';
    }
    for (const auto &[key, time] : blocked) {
        line("blocked", key, time);
        out += '\n';
    }
    for (const auto &[key, time] : unblocked) {
        line("unblocked", key, time);
        out += '\n';
    }
    return out;
}

Sync::Sync(std::string statePath) : path_(std::move(statePath)) {
    // The state: a line of its own, and then a sync file without what is
    // learned.
    if (auto text = fileContents(pathFromUtf8(path_))) {
        std::string_view rest = *text;
        if (rest.substr(0, kStateHeader.size()) == kStateHeader) {
            rest.remove_prefix(kStateHeader.size());
            const size_t end = rest.find('\n');
            const auto fields = split(rest.substr(0, end));
            auto data = end == std::string_view::npos ? std::nullopt
                                                      : SyncData::parse(rest.substr(end + 1));
            if (data && fields.size() == 3 && isId(fields[0])) {
                id_ = fields[0];
                joined_ = fields[1] == "1";
                hadHistory_ = fields[2] == "1";
                data_ = std::move(*data);
                saved_ = std::move(*text);
            }
        }
    }
    if (id_.empty()) {
        id_ = newId();
    }
}

bool Sync::isSyncFile(const std::string &name) {
    return name.size() > 10 && name.starts_with("aster-") &&
           (name.ends_with(".tsv") || name.ends_with(".enc"));
}

bool Sync::isEncryptedFile(const std::string &name) {
    return isSyncFile(name) && name.ends_with(".enc");
}

std::string Sync::encryptedName(const std::string &name) {
    return name.substr(0, name.rfind('.')) + ".enc";
}

int64_t Sync::timeFor(const std::string &reading, const std::string &text, int64_t now) const {
    if (data_.cleared > 0) {
        now = std::max(now, data_.cleared + 1);
    }
    const auto it = data_.forgotten.find({reading, text});
    return it != data_.forgotten.end() ? std::max(now, it->second + 1) : now;
}

void Sync::forgot(const UserHistory::Entry &entry, int64_t now) {
    auto &time = data_.forgotten[{entry.reading, entry.text}];
    time = std::max({time, entry.time, now});
}

void Sync::clearedAll(const UserHistory &history, int64_t now) {
    data_.cleared = std::max(data_.cleared, now);
    for (const auto &entry : history.entries()) {
        data_.cleared = std::max(data_.cleared, entry.time);
    }
    for (const auto &[key, time] : data_.forgotten) {
        data_.cleared = std::max(data_.cleared, time);
    }
    data_.forgotten.clear();
    hadHistory_ = false;
}

void Sync::foundEmpty(int64_t now) {
    if (joined_ && hadHistory_) {
        clearedAll(UserHistory(), now);
    }
}

// What the user changed in the dictionary since the last sync.
void Sync::readWords(const UserDictionary &file, const SyncData &others, int64_t now) {
    std::map<Key, SyncData::Word> current;
    for (const auto &read : file.words()) {
        const UserWord word = written(read);
        const Key key = keyOf(word);
        const auto old = data_.words.find(key);
        if (old != data_.words.end() && old->second.word == word) {
            current[key] = old->second;
            continue;
        }
        if (old == data_.words.end() && !joined_) {
            // The first sync only adds: the others may know the word better,
            // but its deletion there does not count here.
            if (const auto it = others.words.find(key); it != others.words.end()) {
                current[key] = it->second;
                continue;
            }
        }
        int64_t time = now;
        if (old != data_.words.end()) {
            time = std::max(time, old->second.time + 1);
        }
        if (const auto it = data_.removed.find(key); it != data_.removed.end()) {
            time = std::max(time, it->second + 1);
        }
        if (const auto it = others.removed.find(key); it != others.removed.end() && !joined_) {
            time = std::max(time, it->second + 1);
        }
        current[key] = {word, time};
    }
    for (const auto &[key, word] : data_.words) {
        if (current.count(key) == 0) {
            auto &time = data_.removed[key];
            time = std::max({time, word.time, now});
        }
    }
    data_.words = std::move(current);
}

// Writes what the others changed into the dictionary, and keeps what is in it
// then: a word that could not be written must not look deleted next time.
bool Sync::writeWords(const std::string &path, const std::map<Key, SyncData::Word> &before) {
    std::vector<UserWord> add, remove;
    for (const auto &[key, word] : data_.words) {
        const auto it = before.find(key);
        if (it == before.end()) {
            add.push_back(word.word);
        } else if (it->second.word != word.word) {
            replaceUserWord(path, it->second.word, word.word);
        }
    }
    for (const auto &[key, word] : before) {
        if (data_.words.count(key) == 0) {
            remove.push_back(word.word);
        }
    }
    if (!remove.empty()) {
        removeUserWords(path, remove);
    }
    if (!add.empty()) {
        addUserWords(path, add);
    }
    UserDictionary file;
    std::error_code ec;
    if (fs::exists(pathFromUtf8(path), ec) && !file.load(path)) {
        return false;
    }
    std::map<Key, SyncData::Word> now;
    for (const auto &read : file.words()) {
        const UserWord word = written(read);
        const Key key = keyOf(word);
        if (const auto it = data_.words.find(key);
            it != data_.words.end() && it->second.word == word) {
            now[key] = it->second;
        } else if (const auto old = before.find(key); old != before.end()) {
            now[key] = {word, old->second.time};
        }
        // (Others were added this moment: the next sync finds them.)
    }
    data_.words = std::move(now);
    return true;
}

Sync::Stamp Sync::stampOf(const std::string &path) {
    std::error_code ec;
    const fs::path file = pathFromUtf8(path);
    const auto time = fs::last_write_time(file, ec);
    const auto size = ec ? 0 : fs::file_size(file, ec);
    return ec ? Stamp() : Stamp(time, size);
}

bool Sync::dictionaryChanged(const std::string &path) const {
    return !dictionary_ || *dictionary_ != stampOf(path);
}

// Brings the dictionary file in line with the others.
void Sync::updateWords(const std::string &dictionaryPath, const SyncData &others, int64_t now) {
    UserDictionary file;
    std::error_code ec;
    const bool exists = fs::exists(pathFromUtf8(dictionaryPath), ec);
    // A file that cannot be read is left alone. One that is gone is written
    // again: that is not how words are deleted.
    const bool useWords = !dictionaryPath.empty() && !ec && (!exists || file.load(dictionaryPath));
    if (useWords && exists) {
        readWords(file, others, now);
    }
    const auto words = data_.words;
    const auto removed = data_.removed;
    data_.mergeWords(others);
    const size_t wanted = data_.words.size();
    if (!useWords) {
        data_.words = words;
        data_.removed = removed;
    } else if (!writeWords(dictionaryPath, exists ? words : std::map<Key, SyncData::Word>())) {
        data_.words = words;
        data_.removed = removed;
    }
    if (useWords && data_.words.size() < wanted) {
        dictionary_.reset(); // not all could be written: try again
    }
    std::erase_if(data_.removed, [&](const auto &e) {
        return e.second < now - kRemember && others.words.count(e.first) == 0;
    });
}

bool Sync::blockedChanged() const {
    return !blockedPath_.empty() && (!blockedStamp_ || *blockedStamp_ != stampOf(blockedPath_));
}

// The candidates not to show: what the user changed here, then what the others
// did. A file that cannot be read is left alone, and one that is gone is
// written again (as for the words).
void Sync::updateBlocked(const SyncData &others, int64_t now) {
    if (blockedPath_.empty()) {
        return;
    }
    blockedStamp_ = stampOf(blockedPath_);
    std::error_code ec;
    const bool exists = fs::exists(pathFromUtf8(blockedPath_), ec);
    BlockList file;
    file.setPath(blockedPath_);
    if (ec || !file.refresh()) {
        blockedStamp_.reset();
        return;
    }
    SyncData own; // only these
    own.blocked = data_.blocked;
    own.unblocked = data_.unblocked;
    if (exists) {
        for (const auto &entry : file.entries()) {
            if (own.blocked.count(entry) == 0) {
                int64_t time = now;
                for (const auto *from : {&std::as_const(own.unblocked), &others.unblocked}) {
                    // (New here: later than when it was shown again, also if
                    // a clock is wrong.)
                    if (const auto it = from->find(entry); it != from->end()) {
                        time = std::max(time, it->second + 1);
                    }
                }
                own.blocked[entry] = time;
                own.unblocked.erase(entry);
            }
        }
        for (const auto &[entry, time] : data_.blocked) {
            if (file.entries().count(entry) == 0) {
                own.blocked.erase(entry);
                own.unblocked[entry] = std::max(now, time + 1);
            }
        }
    }
    SyncData all = own;
    all.mergeBlocked(others);
    std::set<Key> add, remove;
    for (const auto &[entry, time] : all.blocked) {
        if (file.entries().count(entry) == 0) {
            add.insert(entry);
        }
    }
    for (const auto &entry : file.entries()) {
        if (all.blocked.count(entry) == 0) {
            remove.insert(entry);
        }
    }
    if ((!add.empty() || !remove.empty()) && !file.change(add, remove)) {
        // Not written: what is kept must be what is in the file, or it would
        // look like the user's change the next time.
        data_.blocked = std::move(own.blocked);
        data_.unblocked = std::move(own.unblocked);
        blockedStamp_.reset();
        return;
    }
    if (!add.empty() || !remove.empty()) {
        blockedStamp_.reset(); // (others may have written it too: look again)
    }
    data_.blocked = std::move(all.blocked);
    data_.unblocked = std::move(all.unblocked);
    std::erase_if(data_.unblocked, [&](const auto &e) {
        return e.second < now - kRemember && others.blocked.count(e.first) == 0;
    });
}

// What was learned and forgotten, here and by the others. (The same as
// SyncData::mergeLearned, but there may be tens of thousands, while somebody
// types: so without a map of them.)
bool Sync::updateLearned(UserHistory &history, const SyncData &others, int64_t now) {
    std::vector<UserHistory::Entry> entries;
    entries.reserve(history.size() + others.learned.size());
    // Where each is. (The texts are those of `history` and `others`, which stay
    // as they are: merging two entries takes the texts of either.)
    std::unordered_map<KeyView, size_t, HashKey> places;
    places.reserve(history.size() + others.learned.size());
    for (const auto &entry : history.entries()) {
        if (!places.emplace(KeyView(entry.reading, entry.text), entries.size()).second) {
            continue;
        }
        auto &known = entries.emplace_back(entry);
        if (!joined_) { // the first sync only adds
            if (others.cleared > 0) {
                known.time = std::max(known.time, others.cleared + 1);
            }
            if (const auto it = others.forgotten.find({known.reading, known.text});
                it != others.forgotten.end()) {
                known.time = std::max(known.time, it->second + 1);
            }
        }
    }
    for (const auto &[key, entry] : others.learned) {
        const auto [at, added] = places.emplace(KeyView(key.first, key.second), entries.size());
        if (added) {
            entries.push_back(entry);
        } else {
            mergeEntry(entries[at->second], entry);
        }
    }

    data_.cleared = std::max(data_.cleared, others.cleared);
    addTimes(data_.forgotten, others.forgotten);
    std::vector<bool> gone(entries.size());
    if (data_.cleared > 0) {
        for (size_t i = 0; i < entries.size(); ++i) {
            gone[i] = entries[i].time <= data_.cleared;
        }
    }
    std::erase_if(data_.forgotten, [&](const auto &e) {
        const auto at = places.find(KeyView(e.first.first, e.first.second));
        if (at != places.end() && entries[at->second].time <= e.second) {
            gone[at->second] = true;
        }
        // (Learned again, or cleared, or known by no file any more.)
        return (at != places.end() && !gone[at->second]) || e.second <= data_.cleared ||
               (e.second < now - kRemember && others.learned.count(e.first) == 0);
    });
    places.clear();
    size_t kept = 0;
    for (size_t i = 0; i < entries.size(); ++i) {
        if (!gone[i]) {
            if (kept != i) {
                entries[kept] = std::move(entries[i]);
            }
            ++kept;
        }
    }
    entries.resize(kept);

    // Most recent first; those of the same time as they were here.
    std::stable_sort(entries.begin(), entries.end(),
                     [](const auto &a, const auto &b) { return a.time > b.time; });
    return history.assign(std::move(entries));
}

bool Sync::update(UserHistory &history, const std::string &dictionaryPath, const SyncData &others,
                  int64_t now, bool withWords) {
    const bool changed = updateLearned(history, others, now);
    if (withWords) {
        // (Before it is read: a change after that is seen next time.)
        dictionary_ = stampOf(dictionaryPath);
        updateWords(dictionaryPath, others, now);
    }
    updateBlocked(others, now);
    joined_ = true;
    hadHistory_ = history.size() > 0;
    return changed;
}

std::string Sync::contents(const UserHistory &history) const {
    std::vector<const UserHistory::Entry *> entries;
    entries.reserve(history.size());
    for (const auto &entry : history.entries()) {
        entries.push_back(&entry);
    }
    return data_.format(std::move(entries));
}

bool Sync::save() {
    std::string text = std::string(kStateHeader) + id_ + '\t' + (joined_ ? '1' : '0') + '\t' +
                       (hadHistory_ ? '1' : '0') + '\n' + data_.format();
    if (text == saved_) {
        return true;
    }
    const fs::path path = pathFromUtf8(path_);
    std::error_code ec;
    fs::create_directories(path.parent_path(), ec); // nothing was saved yet
    if (!SyncFolder::write(path, text)) {
        return false;
    }
    saved_ = std::move(text);
    return true;
}

bool SyncFolder::setKey(const std::optional<secret::Key> &key) {
    if (key == key_) {
        return false;
    }
    key_ = key;
    files_.clear(); // (they may be readable now)
    return true;
}

bool SyncFolder::needsKey(const std::string &own) const {
    return !key_ && std::any_of(files_.begin(), files_.end(), [&](const auto &file) {
        const std::string name = toU8Path(file.first.filename());
        return Sync::isEncryptedFile(name) && name != Sync::encryptedName(own);
    });
}

std::optional<SyncData> SyncFolder::read(const fs::path &folder) {
    std::error_code ec;
    changed_ = false;
    if (!fs::is_directory(folder, ec)) {
        files_.clear();
        return std::nullopt;
    }
    std::map<fs::path, File> files;
    // A file written this moment may be written again without its time or size
    // telling.
    const auto settled = fs::file_time_type::clock::now() - std::chrono::seconds(5);
    for (fs::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code error;
        if (!Sync::isSyncFile(toU8Path(it->path().filename())) || !it->is_regular_file(error)) {
            continue;
        }
        File file;
        file.time = fs::last_write_time(it->path(), error);
        file.size = error ? 0 : fs::file_size(it->path(), error);
        if (error || file.size > kMaxFileSize) {
            continue;
        }
        const auto known = files_.find(it->path());
        if (known != files_.end() && file.time < settled && known->second.time == file.time &&
            known->second.size == file.size) {
            file.hash = known->second.hash;
            file.data = std::move(known->second.data);
        } else if (auto text = fileContents(it->path())) {
            if (Sync::isEncryptedFile(toU8Path(it->path().filename()))) {
                auto plain = key_ ? secret::decrypt(*text, *key_) : std::nullopt;
                text = plain ? std::move(plain) : std::move(text); // (else it is none that parses)
            }
            file.hash = std::hash<std::string>()(*text);
            file.data = SyncData::parse(*text);
            changed_ = changed_ || known == files_.end() || known->second.hash != file.hash;
        } else {
            changed_ = true;
        }
        files[it->path()] = std::move(file);
    }
    changed_ = changed_ || files.size() != files_.size();
    files_ = std::move(files);
    SyncData all;
    for (const auto &[path, file] : files_) {
        if (file.data) {
            all.merge(*file.data);
        }
    }
    return all;
}

bool SyncFolder::writeOwn(const fs::path &path, const std::string &contents) {
    fs::path encrypted = path;
    encrypted.replace_extension(".enc");
    const fs::path &own = key_ ? encrypted : path, &other = key_ ? path : encrypted;
    if (!key_) {
        if (!write(own, contents)) {
            return false;
        }
    } else {
        // (Each time it is encrypted it is another file: only if there is something new.)
        const auto there = fileContents(own);
        const auto known = there ? secret::decrypt(*there, *key_) : std::nullopt;
        if (known != contents) {
            const auto file = secret::encrypt(contents, *key_);
            if (!file || !write(own, *file)) {
                return false;
            }
        }
    }
    File &file = files_[own];
    file.time = {}; // to be read again
    file.hash = std::hash<std::string>()(contents);
    // (Tried again until it is gone: it can be read by anybody, or keeps those without the key
    // from sharing.)
    if (!removeFile(other)) {
        return false;
    }
    files_.erase(other);
    return true;
}

bool SyncFolder::write(const fs::path &path, const std::string &contents) {
    if (const auto now = fileContents(path); now && *now == contents) {
        return true;
    }
    const fs::path target = linkTarget(path);
    fs::path tmp = target;
    tmp += ".tmp";
    {
        std::ofstream out(tmp, std::ios::trunc | std::ios::binary);
        if (!out || !out.write(contents.data(), static_cast<std::streamsize>(contents.size())) ||
            !out.flush()) {
            return false;
        }
    }
    return replaceFile(tmp, target);
}

} // namespace aster
