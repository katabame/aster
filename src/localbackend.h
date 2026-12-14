#pragma once

#include "history.h"
#include "request.h"
#include "worker.h"

#include <functional>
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

    LocalBackend(ResultCallback onResult, ErrorCallback onError);
    ~LocalBackend() override;

    // Reloads the model and dictionary lazily if the options changed.
    void setOptions(const ZenzOptions &options);
    // Loads the history from `path` and saves it there after each change.
    // An empty path keeps the history in memory only.
    void setHistoryPath(const std::string &path);

    void submit(ConversionRequest request) override;
    void cancel() override;
    void preload() override;
    void record(const std::string &reading, const std::string &text) override;

private:
    void deliver(ConversionResult result); // worker thread

    ResultCallback onResult_;
    ErrorCallback onError_;

    std::mutex mutex_; // guards everything below
    UserHistory history_;
    std::string historyPath_;
    ZenzOptions options_;
    bool optionsSet_ = false;
    uint64_t latestId_ = 0;
    bool latestUseHistory_ = true;
    int latestNumCandidates_ = 0;

    ConversionWorker worker_; // last: its thread uses the members above
};

} // namespace aster
