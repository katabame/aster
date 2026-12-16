#include "localbackend.h"

#include "kana.h"
#include "utf8.h"

#include <algorithm>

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

void LocalBackend::setUserDictionaryPath(const std::string &path) {
    std::lock_guard lock(mutex_);
    if (path != userDictionaryPath_) {
        userDictionaryPath_ = path;
        userDictionaryTime_ = {};
        userDictionarySize_ = 0;
        userDictionary_.reset();
        worker_.setUserDictionary(nullptr);
    }
}

void LocalBackend::refreshUserDictionary() {
    if (userDictionaryPath_.empty()) {
        return;
    }
    const auto path = pathFromUtf8(userDictionaryPath_);
    std::error_code ec;
    auto time = std::filesystem::last_write_time(path, ec);
    uintmax_t size = ec ? 0 : std::filesystem::file_size(path, ec);
    if (ec) {
        time = {}; // no file: no words
        size = 0;
    }
    if (time == userDictionaryTime_ && size == userDictionarySize_) {
        return;
    }
    userDictionaryTime_ = time;
    userDictionarySize_ = size;
    auto loaded = std::make_shared<UserDictionary>();
    if (!ec && !loaded->load(userDictionaryPath_)) {
        onError_("cannot read " + userDictionaryPath_ + " (it must be UTF-8 or UTF-16)");
    }
    userDictionary_ = loaded->empty() ? nullptr : std::move(loaded);
    worker_.setUserDictionary(userDictionary_);
}

void LocalBackend::submit(ConversionRequest request) {
    {
        std::lock_guard lock(mutex_);
        refreshUserDictionary();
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

void LocalBackend::forget(const std::string &reading, const std::string &text) {
    std::string error;
    {
        std::lock_guard lock(mutex_);
        if (history_.forget(reading, text) && !historyPath_.empty() &&
            !history_.save(historyPath_)) {
            error = "failed to save " + historyPath_;
        }
    }
    if (!error.empty()) {
        onError_(error);
    }
}

void LocalBackend::clearHistory() {
    std::string error;
    {
        std::lock_guard lock(mutex_);
        history_.clear();
        if (!historyPath_.empty() && !history_.save(historyPath_)) {
            error = "failed to save " + historyPath_;
        }
    }
    if (!error.empty()) {
        onError_(error);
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
        bool latest = result.id == latestId_;
        if (result.kind == RequestKind::Reading) {
            // A text chosen before: its reading is known.
            if (result.id == latestId_ && latestUseHistory_) {
                if (std::string reading = history_.readingOf(
                        toU8(result.kana),
                        result.candidates.empty() ? std::string() : result.candidates.front());
                    !reading.empty()) {
                    result.candidates = {std::move(reading)};
                }
            }
            latest = false;
        }
        if (latest && userDictionary_) {
            // The user's own words come before the model's.
            auto words = result.kind == RequestKind::Prediction
                             ? userDictionary_->predict(toU8(result.kana),
                                                        static_cast<size_t>(latestNumCandidates_))
                             : userDictionary_->lookup(toU8(katakanaToHiragana(
                                   result.kana.substr(0, result.length))));
            for (auto &candidate : result.candidates) {
                if (std::find(words.begin(), words.end(), candidate) == words.end()) {
                    words.push_back(std::move(candidate));
                }
            }
            result.candidates = std::move(words);
        }
        if (latest && latestUseHistory_) {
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
