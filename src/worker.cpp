#include "worker.h"

#include "kana.h"
#include "utf8.h"

#include <algorithm>
#include <cmath>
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
    dictionary_.reset();
    readings_.reset();
    if (!options.extrasPath.empty()) {
        auto readings = std::make_unique<KanjiReadings>();
        if (readings->load(options.extrasPath)) {
            readings_ = std::move(readings);
        } else {
            onError_("failed to open " + options.extrasPath);
        }
    }
    if (!options.dictionaryPath.empty()) {
        auto dictionary = std::make_unique<Dictionary>();
        if (dictionary->load(options.dictionaryPath)) {
            dictionary_ = std::move(dictionary);
        } else {
            onError_("failed to open dictionary: " + options.dictionaryPath);
        }
    }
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
        result.length = request->length;
        result.modelAvailable = ensureModel();
        if (result.modelAvailable && !cancelled()) {
            result.candidates = request->kind == RequestKind::Prediction
                                    ? predict(*zenz_, *request, cancelled)
                                    : convert(*zenz_, dictionary_.get(), readings_.get(), *request,
                                              cancelled);
        }
        if (!cancelled()) {
            onResult_(std::move(result));
        }
    }
}

std::vector<std::string> ConversionWorker::convertWithDictionary(
    Zenz &zenz, const Dictionary *dictionary, const KanjiReadings *readings,
    const std::string &reading, const ZenzCondition &condition, int numCandidates,
    const std::function<bool()> &cancelled) {
    constexpr size_t kMaxDictionaryWords = 16;
    std::vector<ZenzCandidate> ranked = zenz.convert(reading, condition, numCandidates, cancelled);
    if (dictionary && !(cancelled && cancelled())) {
        // The small model does not know every word (e.g. おうと → 嘔吐), so
        // dictionary words of the reading join the race, scored by zenz.
        std::vector<std::string> words;
        for (auto &entry : dictionary->lookup(reading, kMaxDictionaryWords)) {
            const bool known = std::any_of(ranked.begin(), ranked.end(), [&](const auto &c) {
                return c.text == entry.word;
            });
            if (!known && std::find(words.begin(), words.end(), entry.word) == words.end()) {
                words.push_back(std::move(entry.word));
            }
        }
        const auto scores = zenz.score(reading, condition, words, cancelled);
        for (size_t i = 0; i < words.size(); ++i) {
            if (std::isfinite(scores[i])) {
                ranked.push_back({words[i], scores[i]});
            }
        }
    }
    if (readings && !readings->empty()) {
        // The model sometimes writes more than the reading says (返還可 for
        // へんかん): such results go down, unless the model is very sure.
        constexpr float kUnexplainedPenalty = 4.0f;
        const std::u32string reading32 = toU32(reading);
        for (auto &c : ranked) {
            if (!readings->explains(toU32(c.text), reading32, dictionary)) {
                c.logProb -= kUnexplainedPenalty;
            }
        }
    }
    {
        std::stable_sort(ranked.begin(), ranked.end(),
                         [](const ZenzCandidate &a, const ZenzCandidate &b) {
                             return a.logProb > b.logProb;
                         });
    }
    std::vector<std::string> out;
    for (auto &c : ranked) {
        out.push_back(std::move(c.text));
    }
    return out;
}

std::vector<std::string> ConversionWorker::convert(Zenz &zenz, const Dictionary *dictionary,
                                                   const KanjiReadings *readings,
                                                   const ConversionRequest &request,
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
                // Cut only where both sides read as their kana (返還|認可 is
                // not a cut of へんかん|にんか... as 返還認可|...).
                if (alignsWithReading(head, reading, true) &&
                    alignsWithReading(tail, rest, true) &&
                    (!readings || readings->empty() ||
                     (readings->explains(head, reading, dictionary) &&
                      readings->explains(tail, rest, dictionary)))) {
                    add(toU8(head));
                }
            }
        }
    }
    for (const auto &text : convertWithDictionary(zenz, dictionary, readings, toU8(reading),
                                                  request.condition, request.numCandidates,
                                                  cancelled)) {
        add(text);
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
