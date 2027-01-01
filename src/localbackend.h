#pragma once

#include "assistant.h"
#include "autobackup.h"
#include "dictionaries.h"
#include "history.h"
#include "request.h"
#include "sync.h"
#include "wordsuggest.h"
#include "worker.h"

#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

namespace aster {

// The latest requests of a client, to know what text a choice was made after:
// the segments of a sentence are chosen after one another and learned together.
class RecentRequests {
public:
    void add(const ConversionRequest &request);
    // The left context of the latest request for `reading`.
    std::string contextOf(const std::string &reading) const;

private:
    struct Item {
        std::string reading;
        std::string leftContext;
    };
    std::deque<Item> items_; // latest first
};

// Runs conversions in this process (on the worker thread) and keeps the
// learned history.
class LocalBackend : public Backend {
public:
    // Called on the worker thread.
    using ResultCallback = std::function<void(ConversionResult)>;
    using ErrorCallback = std::function<void(const std::string &)>;
    // Called on the caller's thread.
    using UsageCallback = std::function<void(size_t characters, size_t conversions)>;
    using PaceCallback = std::function<void(const Pace &pace)>;

    LocalBackend(ResultCallback onResult, ErrorCallback onError);
    ~LocalBackend() override;

    // Reloads the model and dictionary lazily if the options changed.
    void setOptions(const ZenzOptions &options);
    // Loads the history from `path` and saves it there after each change.
    // An empty path keeps the history in memory only.
    void setHistoryPath(const std::string &path);

    // The user's words, and those for a purpose in "dictionaries" next to the
    // file (see Dictionaries); read again whenever a file changes.
    void setUserDictionaryPath(const std::string &path);
    // Which of the latter are used only in some programs.
    // The romaji table of the settings (null: the standard one).
    void setRomajiTable(std::shared_ptr<const RomajiTable> table) {
        worker_.setRomajiTable(std::move(table));
    }
    void setAppDictionaries(const std::string &list);
    // Whether the text before a choice is kept with it.
    void setKeepContexts(bool keep);
    // The candidates not to show (the sessions read the file themselves): only
    // to share them with other devices.
    void setBlockedPath(const std::string &path);

    // The ways to write words the user prefers (see Notation): the file of
    // those there are, and the setting.
    // The user's own (see OwnNotation) are read again when their file changed.
    void setNotation(const std::string &path, const std::string &setting,
                     const std::string &ownPath = {}, NumberStyle numbers = NumberStyle::Keep,
                     const std::string &latinPath = {}, LatinStyle latin = LatinStyle::Keep);

    // The language model on this computer that RequestKind::Assist asks.
    void setAssistant(const AssistantOptions &options) { assistant_.setOptions(options); }

    // Shares the history and the user's words with other devices through the
    // files of this folder (empty: not), every `interval` and after changes.
    void setSyncFolder(const std::string &folder,
                       std::chrono::milliseconds interval = std::chrono::seconds(30));

    void submit(ConversionRequest request) override;
    void cancel() override;
    void preload() override;
    // Learns it after the left context of the latest request, if that was
    // for this reading.
    void record(const std::string &reading, const std::string &text) override;
    // The same, chosen after `leftContext`.
    void record(const std::string &reading, const std::string &text,
                const std::string &leftContext);
    void forget(const std::string &reading, const std::string &text) override;
    void addWord(const std::string &reading, const std::string &text) override;
    // Forgets all that was learned.
    void clearHistory();
    void finishBackups() { backups_.finish(); } // (for tests)
    void noteUsage(size_t characters, size_t conversions) override;
    void notePace(const Pace &pace) override;
    // Where these two go (set before use).
    void setUsageCallback(UsageCallback onUsage, PaceCallback onPace = {}) {
        onUsage_ = std::move(onUsage);
        onPace_ = std::move(onPace);
    }

private:
    // With mutex_ held; the words are those for the program from then on.
    void refreshUserDictionary(const std::string &program);
    void listPhrases(const ConversionRequest &request);
    void refreshChoices();        // the same: the worker uses the words in the history
    void takeHistoryChanges();    // the same: what other programs changed
    bool saveHistory();           // the same
    void clearCounts();           // the same
    Sync *sync();                 // with mutex_ held; null: no sync
    void syncSoon();              // with mutex_ held
    void syncLoop();
    void deliver(ConversionResult result); // worker thread

    ResultCallback onResult_;
    ErrorCallback onError_;
    UsageCallback onUsage_;
    PaceCallback onPace_;

    std::mutex mutex_; // guards everything below
    UserHistory history_;
    uint64_t choicesRevision_ = 0; // of the history the worker has
    std::string historyPath_;
    bool historyUnsaved_ = false; // saving it failed
    std::filesystem::file_time_type historyDirectoryTime_{}; // when last looked
    std::string userDictionaryPath_;
    std::string blockedPath_;
    std::string notation_; // the path and the setting in use
    Dictionaries dictionaries_;
    std::shared_ptr<const UserDictionary> userDictionary_; // of the latest request
    ZenzOptions options_;
    bool optionsSet_ = false;
    uint64_t latestId_ = 0;
    ConversionRequest latest_;
    RecentRequests recent_;
    void notePhrase(const ConversionRequest &request);
    void askAssistant(const ConversionRequest &request);

    WordCounts counts_;       // of words that may be worth registering
    WordCounts phrases_{2};   // of sentences written in pieces: learned the second time
    uint64_t typed_ = 0;      // requests made because something was typed, and
    std::map<uint64_t, uint64_t> suggesting_; // how many there were before a Suggest
    bool keepContexts_ = true;

    std::string syncFolder_;
    std::optional<secret::Key> syncKey_; // as setSyncFolder found it
    std::chrono::milliseconds syncInterval_{};
    std::unique_ptr<Sync> sync_;
    bool syncDue_ = false;
    bool stopping_ = false;
    std::condition_variable syncWake_;
    std::thread syncThread_; // made when a folder is set

    backup::BackupForgetter backups_;
    Assistant assistant_;     // (their threads use the members above)
    ConversionWorker worker_;
};

} // namespace aster
