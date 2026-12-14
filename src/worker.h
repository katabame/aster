#pragma once

#include "dictionary.h"
#include "zenz.h"

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

namespace aster {

enum class RequestKind {
    Conversion, // convert kana[0, length)
    Prediction, // suggestions while typing: kana as typed plus predicted continuation
};

struct ConversionRequest {
    uint64_t id = 0;
    RequestKind kind = RequestKind::Conversion;
    std::u32string kana;     // whole reading being composed
    size_t length = 0;       // number of leading characters to convert
    ZenzCondition condition;
    int numCandidates = 6;
};

struct ConversionResult {
    uint64_t id = 0;
    RequestKind kind = RequestKind::Conversion;
    std::u32string kana; // the request's reading
    bool modelAvailable = false;
    std::vector<std::string> candidates; // model candidates for kana[0, length)
};

// Runs zenz on a dedicated thread. Only the newest request matters: a new
// submit() drops a queued request and stops the one being computed.
class ConversionWorker {
public:
    // Called on the worker thread for every finished (not superseded) request.
    using ResultCallback = std::function<void(ConversionResult)>;
    // Called on the worker thread when loading the model fails.
    using ErrorCallback = std::function<void(const std::string &)>;

    ConversionWorker(ResultCallback onResult, ErrorCallback onError);
    ~ConversionWorker();
    ConversionWorker(const ConversionWorker &) = delete;
    ConversionWorker &operator=(const ConversionWorker &) = delete;

    // Sets the model options; the model is (re)loaded lazily on the worker.
    void setOptions(const ZenzOptions &options);
    // Loads the model in the background if it is not loaded yet.
    void preload();
    void submit(ConversionRequest request);
    // Drops any queued or running request.
    void cancel();

    // Synchronous helper used by the worker (exposed for tests).
    // `dictionary` may be null.
    static std::vector<std::string> convert(Zenz &zenz, const Dictionary *dictionary,
                                            const ConversionRequest &request,
                                            const std::function<bool()> &cancelled = {});
    // Model results for `reading` merged with dictionary words of exactly that
    // reading, all ranked by their zenz probability.
    static std::vector<std::string> convertWithDictionary(
        Zenz &zenz, const Dictionary *dictionary, const std::string &reading,
        const ZenzCondition &condition, int numCandidates,
        const std::function<bool()> &cancelled = {});
    static std::vector<std::string> predict(Zenz &zenz, const ConversionRequest &request,
                                            const std::function<bool()> &cancelled = {});

private:
    void run();
    bool ensureModel(); // worker thread only

    ResultCallback onResult_;
    ErrorCallback onError_;

    std::mutex mutex_;
    std::condition_variable cv_;
    bool stop_ = false;
    bool preloadRequested_ = false;
    std::optional<ConversionRequest> pending_;
    ZenzOptions options_;
    uint64_t optionsGeneration_ = 0;
    std::atomic<uint64_t> latestId_{0};

    // Worker thread state.
    std::unique_ptr<Zenz> zenz_;
    std::unique_ptr<Dictionary> dictionary_;
    uint64_t loadedGeneration_ = ~uint64_t{0};
    bool loadFailed_ = false;

    std::thread thread_; // last: started after everything above is ready
};

} // namespace aster
