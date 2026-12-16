#pragma once

#include "history.h"
#include "request.h"
#include "worker.h"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <string>

namespace aster {

// Runs conversions in this process (on the worker thread) and keeps the
// learned history.
class LocalBackend : public Backend {
public:
    // Called on the worker thread.
    using ResultCallback = std::function<void(ConversionResult)>;
    using ErrorCallback = std::function<void(const std::string &)>;
    // Called on the caller's thread.
    using UsageCallback = std::function<void(size_t characters, size_t conversions)>;

    LocalBackend(ResultCallback onResult, ErrorCallback onError);
    ~LocalBackend() override;

    // Reloads the model and dictionary lazily if the options changed.
    void setOptions(const ZenzOptions &options);
    // Loads the history from `path` and saves it there after each change.
    // An empty path keeps the history in memory only.
    void setHistoryPath(const std::string &path);

    // The user's words; read again whenever the file changes.
    void setUserDictionaryPath(const std::string &path);

    void submit(ConversionRequest request) override;
    void cancel() override;
    void preload() override;
    // Learns it after the left context of the latest request, if that was
    // for this reading.
    void record(const std::string &reading, const std::string &text) override;
    // The same with the request given (the server has several clients).
    void record(const std::string &reading, const std::string &text,
                const ConversionRequest &request);
    void forget(const std::string &reading, const std::string &text) override;
    void addWord(const std::string &reading, const std::string &text) override;
    // Forgets all that was learned.
    void clearHistory();
    void noteUsage(size_t characters, size_t conversions) override;
    // Where noteUsage goes (set before use).
    void setUsageCallback(UsageCallback onUsage) { onUsage_ = std::move(onUsage); }

private:
    void refreshUserDictionary(); // with mutex_ held
    void deliver(ConversionResult result); // worker thread

    ResultCallback onResult_;
    ErrorCallback onError_;
    UsageCallback onUsage_;

    std::mutex mutex_; // guards everything below
    UserHistory history_;
    std::string historyPath_;
    std::string userDictionaryPath_;
    std::filesystem::file_time_type userDictionaryTime_{};
    uintmax_t userDictionarySize_ = 0;
    std::shared_ptr<const UserDictionary> userDictionary_;
    ZenzOptions options_;
    bool optionsSet_ = false;
    uint64_t latestId_ = 0;
    ConversionRequest latest_;
    ConversionRequest contextRequest_; // the latest one with a context

    ConversionWorker worker_; // last: its thread uses the members above
};

} // namespace aster
