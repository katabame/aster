#include "localbackend.h"

#include "utf8.h"

namespace aster {

LocalBackend::LocalBackend(ResultCallback onResult, ErrorCallback onError)
    : onResult_(std::move(onResult)), onError_(std::move(onError)),
      worker_([this](ConversionResult result) { deliver(std::move(result)); },
              [this](const std::string &error) { onError_(error); }) {}

LocalBackend::~LocalBackend() = default;

void LocalBackend::setOptions(const ZenzOptions &options) {
    {
        std::lock_guard lock(mutex_);
        if (optionsSet_ && options == options_) {
            return; // keep the loaded model
        }
        options_ = options;
        optionsSet_ = true;
    }
    worker_.setOptions(options);
}

void LocalBackend::setHistoryPath(const std::string &path) {
    std::lock_guard lock(mutex_);
    if (path == historyPath_) {
        return;
    }
    historyPath_ = path;
    history_.clear();
    if (!path.empty()) {
        history_.load(path);
    }
}

void LocalBackend::submit(ConversionRequest request) {
    {
        std::lock_guard lock(mutex_);
        latestId_ = request.id;
        latestUseHistory_ = request.useHistory;
        latestNumCandidates_ = request.numCandidates;
    }
    worker_.submit(std::move(request));
}

void LocalBackend::cancel() { worker_.cancel(); }

void LocalBackend::preload() { worker_.preload(); }

void LocalBackend::noteUsage(size_t characters, size_t conversions) {
    if (onUsage_) {
        onUsage_(characters, conversions);
    }
}

void LocalBackend::record(const std::string &reading, const std::string &text) {
    std::string error;
    {
        std::lock_guard lock(mutex_);
        history_.record(reading, text);
        if (!historyPath_.empty() && !history_.save(historyPath_)) {
            error = "failed to save " + historyPath_;
        }
    }
    if (!error.empty()) {
        onError_(error);
    }
}

void LocalBackend::deliver(ConversionResult result) {
    {
        std::lock_guard lock(mutex_);
        if (result.id == latestId_ && latestUseHistory_) {
            if (result.kind == RequestKind::Prediction) {
                result.learned = history_.predict(toU8(result.kana),
                                                  static_cast<size_t>(latestNumCandidates_));
            } else {
                result.learned = history_.lookup(toU8(result.kana.substr(0, result.length)));
            }
        }
    }
    onResult_(std::move(result));
}

} // namespace aster
