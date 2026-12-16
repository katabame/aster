#include "worker.h"

#include "kana.h"
#include "reading.h"
#include "typo.h"
#include "utf8.h"

#include <algorithm>
#include <cmath>
#include <chrono>

namespace aster {

namespace {

// Conversions taken from the lattice, and dictionary words of the reading,
// to be scored by zenz.
constexpr size_t kLatticePaths = 6;
constexpr size_t kMaxDictionaryWords = 16;

// How much Mozc's cost of a conversion counts beside the zenz probability
// (Mozc's costs are about 500 a nat), and how far behind the lattice's best a
// conversion can be; conversions the lattice did not find count as that far.
// Tuned on a set of sentences: zenz decides, the lattice tips close calls
// (宿題を忘れた over 宿代を忘れた).
constexpr float kLatticeWeight = 0.25f;
constexpr float kLatticeCap = 8.0f;

// How far (in nats) the conversion `text` is behind the lattice's best.
float latticeBehind(const std::string &text, const std::vector<LatticePath> &paths) {
    for (const auto &path : paths) {
        if (path.text() == text) {
            return std::min(kLatticeCap,
                            static_cast<float>(path.cost - paths.front().cost) / 500.0f);
        }
    }
    return kLatticeCap;
}

// The lattice's conversions within reach of its best.
std::vector<LatticePath> latticePaths(const LatticeConverter &lattice, std::u32string_view reading,
                                      const UserDictionary *user, size_t boundary = 0) {
    auto paths = lattice.convert(reading, kLatticePaths, boundary, user);
    if (!paths.empty()) {
        const int limit = paths.front().cost + static_cast<int>(kLatticeCap * 500.0f);
        paths.erase(std::remove_if(paths.begin(), paths.end(),
                                   [limit](const LatticePath &p) { return p.cost > limit; }),
                    paths.end());
    }
    return paths;
}

void addLatticePrior(std::vector<ZenzCandidate> &ranked, const std::vector<LatticePath> &paths) {
    if (paths.empty()) {
        return;
    }
    for (auto &c : ranked) {
        c.logProb -= kLatticeWeight * latticeBehind(c.text, paths);
    }
}

} // namespace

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

void ConversionWorker::setUserDictionary(std::shared_ptr<const UserDictionary> user) {
    std::lock_guard lock(mutex_);
    user_ = std::move(user);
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
    lattice_.reset();
    connection_.reset();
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
    if (dictionary_) {
        // Mozc's connection costs, next to the dictionary (an older data
        // directory has none: then there is no lattice).
        const auto dir = pathFromUtf8(options.dictionaryPath).parent_path();
        auto connection = std::make_unique<Connection>();
        if (connection->load(toU8Path(dir / "mozc-connection.txt"),
                             toU8Path(dir / "mozc-pos.txt"))) {
            connection_ = std::move(connection);
            auto lattice = std::make_unique<LatticeConverter>(*dictionary_, *connection_);
            if (lattice->available()) {
                lattice_ = std::move(lattice);
            }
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
        std::shared_ptr<const UserDictionary> user;
        bool doPreload = false;
        {
            std::unique_lock lock(mutex_);
            cv_.wait(lock, [this] { return stop_ || pending_ || preloadRequested_; });
            if (stop_) {
                return;
            }
            request.swap(pending_);
            user = user_;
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
        const ConversionData data{dictionary_.get(), readings_.get(), lattice_.get(),
                                  user.get(), connection_.get()};
        if (!cancelled()) {
            if (request->kind == RequestKind::Prediction) {
                if (result.modelAvailable) {
                    result.candidates = predict(*zenz_, *request, cancelled);
                }
            } else if (request->kind == RequestKind::Reading) {
                if (const auto reading = findReading(
                        request->kana,
                        {data.dictionary, data.connection, data.readings, data.user})) {
                    result.candidates.push_back(toU8(*reading));
                }
            } else if (request->kind == RequestKind::Correction) {
                const auto reading =
                    data.lattice && data.dictionary
                        ? correctTypo(toU8(request->kana), *data.dictionary, *data.lattice,
                                      data.user, cancelled)
                        : std::nullopt;
                if (reading) {
                    ConversionRequest meant = *request;
                    meant.kind = RequestKind::Conversion;
                    meant.kana = *reading;
                    meant.length = reading->size();
                    result.candidates = convert(result.modelAvailable ? zenz_.get() : nullptr,
                                                data, meant, cancelled);
                    if (result.candidates.size() > 1) {
                        result.candidates.resize(1);
                    }
                    result.kana = meant.kana;
                    result.length = meant.length;
                }
            } else {
                // Without the model the lattice still converts.
                result.candidates =
                    convert(result.modelAvailable ? zenz_.get() : nullptr, data, *request,
                            cancelled);
            }
        }
        if (!cancelled()) {
            onResult_(std::move(result));
        }
    }
}

void ConversionWorker::preferUserWord(std::vector<ZenzCandidate> &ranked, const std::vector<LatticePath> &paths,
                                      const std::string &text) {
    if (paths.empty() || !paths.front().hasUserWord() || text.empty()) {
        return;
    }
    float top = 0.0f;
    bool any = false;
    for (const auto &c : ranked) {
        top = any ? std::max(top, c.logProb) : c.logProb;
        any = true;
    }
    const auto it = std::find_if(ranked.begin(), ranked.end(),
                                 [&text](const auto &c) { return c.text == text; });
    if (it != ranked.end()) {
        it->logProb = top + 1.0f;
    } else {
        ranked.push_back({text, top + 1.0f});
    }
}

std::vector<std::string> ConversionWorker::convertWithDictionary(
    Zenz &zenz, const ConversionData &data, const std::string &reading,
    const ZenzCondition &condition, int numCandidates, const std::function<bool()> &cancelled) {
    const Dictionary *dictionary = data.dictionary;
    const KanjiReadings *readings = data.readings;
    std::vector<ZenzCandidate> ranked = zenz.convert(reading, condition, numCandidates, cancelled);
    std::vector<LatticePath> paths;
    if (!(cancelled && cancelled())) {
        // The small model does not know every word (e.g. おうと → 嘔吐) and
        // sometimes goes astray, so the lattice's conversions and the
        // dictionary words of the reading join the race, scored by zenz.
        std::vector<std::string> words;
        auto addWord = [&ranked, &words](std::string word) {
            const bool known = std::any_of(ranked.begin(), ranked.end(), [&](const auto &c) {
                return c.text == word;
            });
            if (!known && std::find(words.begin(), words.end(), word) == words.end()) {
                words.push_back(std::move(word));
            }
        };
        if (data.lattice) {
            paths = latticePaths(*data.lattice, toU32(reading), data.user);
            // Scoring takes time: the lattice's conversions join only when
            // zenz missed its best one (else its costs just re-rank).
            const std::string best = paths.empty() ? std::string() : paths.front().text();
            if (!best.empty() && std::none_of(ranked.begin(), ranked.end(),
                                              [&best](const auto &c) { return c.text == best; })) {
                for (const auto &path : paths) {
                    addWord(path.text());
                }
            }
        }
        if (dictionary) {
            // The same word may be there with several parts of speech.
            const size_t before = words.size();
            for (auto &entry : dictionary->lookup(reading, 4 * kMaxDictionaryWords)) {
                if (words.size() - before >= kMaxDictionaryWords) {
                    break;
                }
                addWord(std::move(entry.word));
            }
        }
        const auto scores = zenz.score(reading, condition, words, cancelled);
        for (size_t i = 0; i < words.size(); ++i) {
            if (std::isfinite(scores[i])) {
                ranked.push_back({words[i], scores[i]});
            }
        }
        addLatticePrior(ranked, paths);
    }
    if (readings && !readings->empty()) {
        // The model sometimes writes more than the reading says (返還可 for
        // へんかん): such results go down, unless the model is very sure.
        constexpr float kUnexplainedPenalty = 4.0f;
        const std::u32string reading32 = toU32(reading);
        for (auto &c : ranked) {
            if (std::any_of(paths.begin(), paths.end(), [&c](const LatticePath &p) {
                    return p.hasUserWord() && p.text() == c.text;
                })) {
                continue; // the user says how it reads
            }
            if (!readings->explains(toU32(c.text), reading32, dictionary)) {
                c.logProb -= kUnexplainedPenalty;
            }
        }
    }
    preferUserWord(ranked, paths, paths.empty() ? std::string() : paths.front().text());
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

std::vector<std::string> ConversionWorker::convert(Zenz *zenz, const ConversionData &data,
                                                   const ConversionRequest &request,
                                                   const std::function<bool()> &cancelled) {
    const Dictionary *dictionary = data.dictionary;
    const KanjiReadings *readings = data.readings;
    std::vector<std::string> candidates;
    auto add = [&candidates](const std::string &text) {
        if (!text.empty() &&
            std::find(candidates.begin(), candidates.end(), text) == candidates.end()) {
            candidates.push_back(text);
        }
    };
    const size_t length = std::min(request.length, request.kana.size());
    const std::u32string reading = request.kana.substr(0, length);
    // The lattice alone, the segment cut at its boundary.
    auto latticeOnly = [&] {
        if (data.lattice) {
            const size_t boundary = length < request.kana.size() ? length : 0;
            for (const auto &path : latticePaths(*data.lattice, request.kana, data.user, boundary)) {
                std::string head;
                for (const auto &word : path.words) {
                    if (word.end <= length) {
                        head += word.text;
                    }
                }
                add(head);
            }
        }
    };
    if (!zenz) {
        latticeOnly();
        return candidates;
    }
    if (length < request.kana.size()) {
        // Partial conversion: convert the whole reading so that the rest of
        // the sentence informs this segment, then cut each result where it
        // aligns with the segment boundary. The lattice's conversions, cut
        // there by construction, compete by their zenz probability.
        const std::u32string rest = request.kana.substr(length);
        std::vector<ZenzCandidate> heads;
        const auto whole = zenz->convert(toU8(request.kana), request.condition,
                                         request.numCandidates, cancelled);
        std::vector<LatticePath> paths;
        if (data.lattice) {
            paths = latticePaths(*data.lattice, request.kana, data.user, length);
        }
        for (const auto &cand : whole) {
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
                    heads.push_back({toU8(head), cand.logProb - (paths.empty()
                                                     ? 0.0f
                                                     : kLatticeWeight *
                                                           latticeBehind(cand.text, paths))});
                }
            }
        }
        if (!paths.empty() && !(cancelled && cancelled())) {
            std::vector<std::string> texts, latticeHeads;
            std::vector<float> behind;
            for (const auto &path : paths) {
                std::string text = path.text();
                if (std::any_of(whole.begin(), whole.end(),
                                [&text](const auto &c) { return c.text == text; })) {
                    continue;
                }
                std::string head;
                for (const auto &word : path.words) {
                    if (word.end <= length) {
                        head += word.text;
                    }
                }
                behind.push_back(latticeBehind(text, paths));
                texts.push_back(std::move(text));
                latticeHeads.push_back(std::move(head));
            }
            const auto scores =
                zenz->score(toU8(request.kana), request.condition, texts, cancelled);
            for (size_t i = 0; i < texts.size(); ++i) {
                if (std::isfinite(scores[i])) {
                    heads.push_back({latticeHeads[i], scores[i] - kLatticeWeight * behind[i]});
                }
            }
        }
        if (!paths.empty()) {
            std::string head;
            bool user = false;
            for (const auto &word : paths.front().words) {
                if (word.end <= length) {
                    head += word.text;
                    user = user || word.user;
                }
            }
            if (user) {
                preferUserWord(heads, paths, head);
            }
        }
        std::stable_sort(heads.begin(), heads.end(),
                         [](const ZenzCandidate &a, const ZenzCandidate &b) {
                             return a.logProb > b.logProb;
                         });
        for (const auto &h : heads) {
            add(h.text);
        }
    }
    for (const auto &text : convertWithDictionary(*zenz, data, toU8(reading), request.condition,
                                                  request.numCandidates, cancelled)) {
        add(text);
    }
    if (candidates.empty() && !(cancelled && cancelled())) {
        // A reading too long for the model's context.
        latticeOnly();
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
