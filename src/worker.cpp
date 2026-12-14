#include "worker.h"

#include "kana.h"
#include "utf8.h"

#include <algorithm>
#include <chrono>

namespace aster {

ConversionWorker::ConversionWorker(ResultCallback onResult, ErrorCallback onError)
    : onResult_(std::move(onResult)), onError_(std::move(onError)),
      thread_([this] { run(); }) {}

ConversionWorker::~ConversionWorker() {
    {
        std::lock_guard lock(mutex_);
        stop_ = true;
        pending_.reset();
    }
    latestId_ = ~uint64_t{0}; // makes a running search stop early
    cv_.notify_all();
    thread_.join();
}

void ConversionWorker::setOptions(const ZenzOptions &options) {
    std::lock_guard lock(mutex_);
    options_ = options;
    ++optionsGeneration_;
}

void ConversionWorker::preload() {
    {
        std::lock_guard lock(mutex_);
        preloadRequested_ = true;
    }
    cv_.notify_all();
}

void ConversionWorker::submit(ConversionRequest request) {
    {
        std::lock_guard lock(mutex_);
        latestId_ = request.id;
        pending_ = std::move(request);
    }
    cv_.notify_all();
}

void ConversionWorker::cancel() {
    std::lock_guard lock(mutex_);
    pending_.reset();
    latestId_ = 0;
}

bool ConversionWorker::ensureModel() {
    ZenzOptions options;
    uint64_t generation;
    {
        std::lock_guard lock(mutex_);
        options = options_;
        generation = optionsGeneration_;
    }
    if (generation == loadedGeneration_) {
        return zenz_ && zenz_->loaded();
    }
    loadedGeneration_ = generation;
    zenz_.reset();
    if (options.modelPath.empty()) {
        onError_("zenz model not found. Run download-model.sh or set ModelPath.");
        return false;
    }
    auto zenz = std::make_unique<Zenz>();
    std::string error;
    if (!zenz->load(options, &error)) {
        onError_(error);
        return false;
    }
    zenz_ = std::move(zenz);
    return true;
}

void ConversionWorker::run() {
    while (true) {
        std::optional<ConversionRequest> request;
        bool doPreload = false;
        {
            std::unique_lock lock(mutex_);
            cv_.wait(lock, [this] { return stop_ || pending_ || preloadRequested_; });
            if (stop_) {
                return;
            }
            request.swap(pending_);
            doPreload = preloadRequested_;
            preloadRequested_ = false;
        }
        if (!request) {
            if (doPreload) {
                ensureModel();
            }
            continue;
        }

        if (request->kind == RequestKind::Prediction) {
            // Wait briefly: while the user keeps typing, each key supersedes
            // the previous prediction and nothing needs to be computed.
            std::unique_lock lock(mutex_);
            if (cv_.wait_for(lock, std::chrono::milliseconds(60),
                             [this] { return stop_ || pending_.has_value(); })) {
                continue;
            }
        }

        const uint64_t id = request->id;
        auto cancelled = [this, id] { return latestId_.load() != id; };
        ConversionResult result;
        result.id = id;
        result.kind = request->kind;
        result.kana = request->kana;
        result.modelAvailable = ensureModel();
        if (result.modelAvailable && !cancelled()) {
            result.candidates = request->kind == RequestKind::Prediction
                                    ? predict(*zenz_, *request, cancelled)
                                    : convert(*zenz_, *request, cancelled);
        }
        if (!cancelled()) {
            onResult_(std::move(result));
        }
    }
}

std::vector<std::string> ConversionWorker::convert(Zenz &zenz, const ConversionRequest &request,
                                                   const std::function<bool()> &cancelled) {
    std::vector<std::string> candidates;
    auto add = [&candidates](const std::string &text) {
        if (!text.empty() &&
            std::find(candidates.begin(), candidates.end(), text) == candidates.end()) {
            candidates.push_back(text);
        }
    };
    const size_t length = std::min(request.length, request.kana.size());
    const std::u32string reading = request.kana.substr(0, length);
    if (length < request.kana.size()) {
        // Partial conversion: convert the whole reading so that the rest of
        // the sentence informs this segment, then cut each result where it
        // aligns with the segment boundary.
        const std::u32string rest = request.kana.substr(length);
        for (const auto &cand : zenz.convert(toU8(request.kana), request.condition,
                                             request.numCandidates, cancelled)) {
            const auto text = toU32(cand.text);
            for (size_t k = 1; k < text.size(); ++k) {
                const std::u32string_view head(text.data(), k);
                const std::u32string_view tail(text.data() + k, text.size() - k);
                if (alignsWithReading(head, reading, true) &&
                    alignsWithReading(tail, rest, true)) {
                    add(toU8(head));
                }
            }
        }
    }
    for (const auto &cand :
         zenz.convert(toU8(reading), request.condition, request.numCandidates, cancelled)) {
        add(cand.text);
    }
    return candidates;
}

std::vector<std::string> ConversionWorker::predict(Zenz &zenz, const ConversionRequest &request,
                                                   const std::function<bool()> &cancelled) {
    std::vector<std::string> candidates;
    const int limit = std::max(request.numCandidates, 1);
    auto add = [&candidates, limit](const std::string &text) {
        if (!text.empty() && static_cast<int>(candidates.size()) < limit &&
            std::find(candidates.begin(), candidates.end(), text) == candidates.end()) {
            candidates.push_back(text);
        }
    };
    const std::string reading = toU8(request.kana);
    const std::string extension =
        zenz.predictReading(reading, request.condition, 12, 0.3f, cancelled);
    std::vector<ZenzCandidate> predicted;
    if (!extension.empty() && !(cancelled && cancelled())) {
        predicted = zenz.convert(reading + extension, request.condition, limit, cancelled);
    }
    std::vector<ZenzCandidate> exact;
    if (!(cancelled && cancelled())) {
        exact = zenz.convert(reading, request.condition, std::min(limit, 3), cancelled);
    }
    // Interleave: the best prediction, the best conversion as typed, then the rest.
    const size_t n = std::max(predicted.size(), exact.size());
    for (size_t i = 0; i < n; ++i) {
        if (i < predicted.size()) {
            add(predicted[i].text);
        }
        if (i < exact.size()) {
            add(exact[i].text);
        }
    }
    return candidates;
}

} // namespace aster
