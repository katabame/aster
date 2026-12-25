#pragma once

#include "history.h"
#include "secret.h"
#include "userdictionary.h"

#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace aster {

// What a device knows of the learned texts and the user's words, with the time
// each of them changed. Devices exchange it as files in a folder that some
// other program shares (Syncthing, say): each writes its own and reads all.
// The newest change of a text wins, so the order of merging does not matter.
struct SyncData {
    using Key = std::pair<std::string, std::string>; // reading, text
    struct Word {
        UserWord word;
        int64_t time = 0;
    };

    int64_t cleared = 0; // all learned up to this time is forgotten (0: never)
    std::map<Key, UserHistory::Entry> learned;
    std::map<Key, int64_t> forgotten;
    std::map<Key, Word> words;
    std::map<Key, int64_t> removed; // words taken out
    // Candidates not to show (the reading may be empty: every reading), and
    // those shown again. (Aster before 0.15.0 passes over both.)
    std::map<Key, int64_t> blocked;
    std::map<Key, int64_t> unblocked;

    void merge(const SyncData &other);
    void mergeLearned(const SyncData &other); // only what was learned and forgotten
    void mergeWords(const SyncData &other);   // only the words
    void mergeBlocked(const SyncData &other); // only the candidates not to show
    bool isForgotten(const Key &key, int64_t time) const;

    // A tab-separated file. nullopt: it is not one, or not UTF-8.
    static std::optional<SyncData> parse(std::string_view text);
    std::string format() const;
    // The same with these in place of `learned`.
    std::string format(std::vector<const UserHistory::Entry *> entries) const;
};

// The sync of this device. It keeps what cannot be told from the history and
// the dictionary themselves (what was deleted, and when) in a file of its own.
// Not thread-safe.
class Sync {
public:
    explicit Sync(std::string statePath);

    const std::string &id() const { return id_; }
    // The name of the file this device writes, and of the same if it is encrypted.
    std::string fileName() const { return "aster-" + id_ + ".tsv"; }
    static std::string encryptedName(const std::string &name);
    static bool isSyncFile(const std::string &name); // either of them
    static bool isEncryptedFile(const std::string &name);

    // What the user did to the history. `timeFor` is the time to record a
    // text with (later than its deletion, also if a clock is wrong).
    int64_t timeFor(const std::string &reading, const std::string &text, int64_t now) const;
    void forgot(const UserHistory::Entry &entry, int64_t now); // then save()
    void clearedAll(const UserHistory &history, int64_t now);  // then save()
    // The history file was found empty: the user emptied it, unless it was so.
    void foundEmpty(int64_t now);

    // The file of the candidates not to show (empty: they are not shared).
    void setBlockedPath(const std::string &path) { blockedPath_ = path; }

    // Brings the history and the dictionary file in line with what the other
    // devices know. Returns whether the history changed.
    // Unless `words`, the dictionary and the words of the others are the same as
    // last time, and left out (there may be very many). Typing waits for this.
    bool update(UserHistory &history, const std::string &dictionaryPath, const SyncData &others,
                int64_t now, bool words = true);
    // Whether the dictionary is not as the last update() found it.
    bool dictionaryChanged(const std::string &path) const;
    // The same for the candidates not to show.
    bool blockedChanged() const;
    // What to write to this device's file, after update() of the history.
    std::string contents(const UserHistory &history) const;
    bool save(); // the state, if it changed

private:
    bool updateLearned(UserHistory &history, const SyncData &others, int64_t now);
    void updateWords(const std::string &path, const SyncData &others, int64_t now);
    void readWords(const UserDictionary &file, const SyncData &others, int64_t now);
    bool writeWords(const std::string &path, const std::map<SyncData::Key, SyncData::Word> &before);
    void updateBlocked(const SyncData &others, int64_t now);

    std::string path_;
    std::string id_;
    std::string saved_;       // the state file as it is
    bool joined_ = false;     // synced before
    bool hadHistory_ = false; // something was learned at the last sync
    SyncData data_; // (but `learned` is the history)
    using Stamp = std::pair<std::filesystem::file_time_type, uintmax_t>;
    static Stamp stampOf(const std::string &path);
    std::optional<Stamp> dictionary_; // as it was before the last update()
    std::string blockedPath_;
    std::optional<Stamp> blockedStamp_;
};

// Reads the files of a folder again only when they changed.
class SyncFolder {
public:
    // What the files of this device are encrypted with (nullopt: they are not), and those of
    // the others are read with. Returns whether that is new.
    bool setKey(const std::optional<secret::Key> &key);
    // Whether other devices encrypt their files while this one has no key, by the last
    // read(): its own would tell what they hide. `own`: Sync::fileName().
    bool needsKey(const std::string &own) const;
    // What all files say together. nullopt: there is no such folder.
    std::optional<SyncData> read(const std::filesystem::path &folder);
    // Whether the last read() found something else than the one before (what
    // writeOwn() wrote is nothing new).
    bool changed() const { return changed_; }
    // The file of this device, `path` being that of Sync::fileName(): encrypted under another
    // name if there is a key. The other one goes.
    bool writeOwn(const std::filesystem::path &path, const std::string &contents);
    // Writes a file unless it has these contents already.
    static bool write(const std::filesystem::path &path, const std::string &contents);

private:
    struct File {
        std::filesystem::file_time_type time{};
        uintmax_t size = 0;
        size_t hash = 0; // of the contents, decrypted if they can be
        std::optional<SyncData> data;
    };
    bool changed_ = false;
    std::map<std::filesystem::path, File> files_;
    std::optional<secret::Key> key_;
};

} // namespace aster
