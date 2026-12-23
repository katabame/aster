#include "worker.h"

#include "cpushare.h"
#include "kana.h"
#include "reading.h"
#include "respell.h"
#include "restyle.h"
#include "segments.h"
#include "typo.h"
#include "utf8.h"
#include "wordsuggest.h"

#include <algorithm>
#include <cmath>
#include <chrono>
#include <unordered_map>

namespace aster {

namespace {

// Dictionary words of the reading to be scored by zenz.
constexpr size_t kMaxDictionaryWords = 16;
// Conversions offered when the lattice converts alone.
constexpr size_t kLatticeOnlyPaths = 6;

// The lattice's conversions within reach of its best, and how far (in nats)
// each is behind it: zenz decides, but the lattice tips close calls.
class LatticePrior {
public:
    LatticePrior() = default;
    LatticePrior(const ConversionData &data, std::u32string_view reading, size_t boundary = 0)
        : ranking_(data.ranking) {
        paths_ = data.lattice->convert(reading, static_cast<size_t>(ranking_.latticePaths),
                                       boundary, data.user);
        for (size_t i = 0; i < paths_.size(); ++i) {
            const float behind = static_cast<float>(paths_[i].cost - paths_[0].cost) / 500.0f;
            if (behind > ranking_.latticeCap) {
                paths_.resize(i);
                break;
            }
            behind_.emplace(paths_[i].text(), behind);
        }
    }

    const std::vector<LatticePath> &paths() const { return paths_; }

    // What to take off the log probability of `text`.
    float penalty(const std::string &text) const {
        if (paths_.empty()) {
            return 0.0f;
        }
        const auto found = behind_.find(text);
        return ranking_.latticeWeight *
               (found == behind_.end() ? ranking_.latticeCap : found->second);
    }

private:
    Ranking ranking_;
    std::vector<LatticePath> paths_;
    std::unordered_map<std::string, float> behind_;
};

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

void ConversionWorker::setNotation(std::shared_ptr<const Notation> notation) {
    std::lock_guard lock(mutex_);
    notation_ = std::move(notation);
}

void ConversionWorker::setChoices(std::shared_ptr<const Choices> choices) {
    std::lock_guard lock(mutex_);
    choices_ = std::move(choices);
}

void ConversionWorker::preferLearned(std::vector<std::string> &candidates,
                                     std::u32string_view reading, const ConversionData &data,
                                     const Scores &score) {
    if (!data.learned || candidates.empty()) {
        return;
    }
    const auto variants =
        data.learned->variantsOf(toU32(candidates.front()), reading,
                                 {data.dictionary, data.connection, data.lattice, data.user});
    if (variants.empty()) {
        return;
    }
    std::vector<std::string> texts = {candidates.front()};
    for (const auto &variant : variants) {
        texts.push_back(variant.text);
    }
    const auto scores = score(texts);
    const LearnedWords::Variant *best = nullptr;
    float most = 0.0f; // by how much it is more likely than it has to be
    for (size_t i = 0; i < variants.size(); ++i) {
        if (!std::isfinite(scores[0]) || !std::isfinite(scores[i + 1])) {
            continue;
        }
        const float margin = scores[i + 1] - scores[0] + variants[i].allowance;
        if (margin > -variants[i].allowance && (!best || margin > most)) {
            best = &variants[i];
            most = margin;
        }
    }
    if (best) {
        std::erase(candidates, best->text);
        candidates.insert(candidates.begin() + (most > 0.0f ? 0 : 1), best->text);
    }
}

void ConversionWorker::applyNotation(std::vector<std::string> &candidates,
                                     std::u32string_view reading, const ConversionData &data) {
    if (data.notation) {
        data.notation->applyTo(candidates, reading,
                               {data.dictionary, data.connection, data.lattice, data.user});
    }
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
        if (request.kind == RequestKind::Suggest) {
            constexpr size_t kMaxWaiting = 16;
            if (suggesting_.size() < kMaxWaiting) {
                suggesting_.push_back(std::move(request));
            }
        } else {
            latestId_ = request.id;
            pending_ = std::move(request);
        }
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
    learned_.clear();
    learnedFrom_.reset();
    lattice_.reset();
    connection_.reset();
    dictionary_.reset();
    readings_.reset();
    english_.reset();
    englishNames_.reset();
    findEnglish_ = options.findEnglish;
    findTokens_ = options.findTokens;
    if (!options.englishPath.empty()) {
        auto words = std::make_unique<WordList>();
        if (words->load(options.englishPath)) {
            english_ = std::move(words);
        } else {
            onError_("failed to open " + options.englishPath);
        }
    }
    if (!options.englishNamesPath.empty()) {
        auto names = std::make_unique<EnglishNames>();
        if (names->load(options.englishNamesPath)) {
            englishNames_ = std::move(names);
        } else {
            onError_("failed to open " + options.englishNamesPath);
        }
    }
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
    askForShortSlices();
    while (true) {
        std::optional<ConversionRequest> request;
        std::shared_ptr<const UserDictionary> user;
        std::shared_ptr<const Notation> notation;
        std::shared_ptr<const Choices> choices;
        bool doPreload = false;
        std::deque<ConversionRequest> suggesting;
        {
            std::unique_lock lock(mutex_);
            cv_.wait(lock, [this] { 
                return stop_ || pending_ || preloadRequested_ || !suggesting_.empty();
            });
            if (stop_) {
                return;
            }
            request.swap(pending_);
            suggesting.swap(suggesting_);
            user = user_;
            notation = notation_;
            choices = choices_;
            doPreload = preloadRequested_;
            preloadRequested_ = false;
        }
        if (!suggesting.empty()) { // (they take no time)
            ensureModel();
            for (const auto &item : suggesting) {
                suggest(item, user.get());
            }
        }
        if (!request) {
            if (doPreload) {
                ensureModel();
                learnFrom(std::move(choices));
            }
            continue;
        }

        if (request->kind == RequestKind::Prediction || request->kind == RequestKind::Next ||
            request->kind == RequestKind::Review) {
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
        ConversionData data{dictionary_.get(), readings_.get(), lattice_.get(),
                            user.get(), connection_.get(), notation.get()};
        const MixedData mixed{data.dictionary, data.connection, data.lattice,
                              data.user,       english_.get(),  englishNames_.get(),
                              findEnglish_,    findTokens_};
        // (What was chosen says nothing about whether a text is right: Review.)
        if (request->useHistory && (request->kind == RequestKind::Conversion ||
                                    request->kind == RequestKind::Correction ||
                                    request->kind == RequestKind::Prediction ||
                                    request->kind == RequestKind::Next)) {
            learnFrom(std::move(choices));
            data.learned = &learned_;
        }
        if (!cancelled()) {
            if (request->kind == RequestKind::Prediction) {
                if (result.modelAvailable) {
                    result.candidates = predict(*zenz_, *request, cancelled, data);
                }
            } else if (request->kind == RequestKind::Next) {
                if (result.modelAvailable) {
                    for (auto &[text, reading] : next(*zenz_, *request, cancelled, data)) {
                        result.candidates.push_back(std::move(text));
                        result.learned.push_back(std::move(reading));
                    }
                }
            } else if (request->kind == RequestKind::Review) {
                if (result.modelAvailable) {
                    if (auto text = review(*zenz_, *request, cancelled, data); !text.empty()) {
                        result.candidates.push_back(std::move(text));
                    }
                }
            } else if (request->kind == RequestKind::Proofread) {
                // (Nothing can be found without the data for readings.)
                result.modelAvailable =
                    result.modelAvailable && data.lattice && data.lattice->available();
                if (result.modelAvailable) {
                    for (const auto &word : proofread(*zenz_, *request, cancelled, data)) {
                        result.candidates.push_back(toU8(word.instead));
                        result.learned.push_back(std::to_string(word.begin) + " " +
                                                 std::to_string(word.length));
                    }
                }
            } else if (request->kind == RequestKind::Restyle) {
                // (The model is not needed: the dictionary and its parts of speech are.)
                result.modelAvailable = data.dictionary && data.dictionary->loaded() &&
                                        data.connection && data.connection->loaded();
                if (result.modelAvailable) {
                    if (const auto restyled = restyle(
                            request->kana,
                            {data.dictionary, data.connection, data.readings, data.user})) {
                        result.candidates.push_back(toU8(restyled->text));
                        result.learned = {restyled->style == TextStyle::Polite ? "polite" : "plain",
                                          std::to_string(restyled->changed),
                                          std::to_string(restyled->left)};
                    }
                }
            } else if (request->kind == RequestKind::Respell) {
                result.modelAvailable = data.dictionary && data.dictionary->loaded() &&
                                        data.connection && data.connection->loaded();
                if (result.modelAvailable && data.notation) {
                    const auto respelled = respellWords(
                        request->kana, *data.notation,
                        {data.dictionary, data.connection, data.readings, data.user});
                    result.candidates.push_back(toU8(respelled.text));
                    result.learned.push_back(std::to_string(respelled.changed));
                }
            } else if (request->kind == RequestKind::Period) {
                if (const auto name = nameBeforePeriod(TypedKeys::ofRequest(request->kana),
                                                       mixed, cancelled)) {
                    result.candidates.push_back(*name);
                }
            } else if (request->kind == RequestKind::English) {
                const auto found =
                    findEnglish(TypedKeys::ofRequest(request->kana), mixed, cancelled);
                if (found) {
                    result.kana = found->reading;
                    result.length = found->length;
                    for (const auto &word : found->words) {
                        result.candidates.push_back(word.typed);
                        result.learned.push_back(word.written);
                    }
                }
            } else if (request->kind == RequestKind::Reading) {
                if (const auto reading = findReading(
                        request->kana,
                        {data.dictionary, data.connection, data.readings, data.user})) {
                    result.candidates.push_back(toU8(*reading));
                }
            } else if (request->kind == RequestKind::Segments) {
                const size_t at = request->kana.find(kSegmentsSeparator);
                if (at != std::u32string::npos) {
                    for (const auto &segment :
                         findSegments(std::u32string_view(request->kana).substr(at + 1),
                                      std::u32string_view(request->kana).substr(0, at),
                                      {data.dictionary, data.connection, data.lattice, data.user})) {
                        result.candidates.push_back(toU8(segment.text));
                        result.learned.push_back(toU8(segment.reading));
                    }
                }
            } else if (request->kind == RequestKind::Correction) {
                const auto reading =
                    data.lattice && data.dictionary
                        ? correctTypo(TypedKeys::ofRequest(request->kana), *data.dictionary,
                                      *data.lattice, data.user, cancelled)
                        : std::nullopt;
                if (reading) {
                    ConversionRequest meant = *request;
                    meant.kind = RequestKind::Conversion;
                    meant.kana = *reading;
                    meant.length = reading->size();
                    result.candidates = convert(result.modelAvailable ? zenz_.get() : nullptr,
                                                data, meant, cancelled);
                    applyNotation(result.candidates, meant.kana, data);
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
                applyNotation(result.candidates,
                              std::u32string_view(request->kana).substr(0, request->length), data);
            }
        }
        if (!cancelled()) {
            onResult_(std::move(result));
        }
    }
}

void ConversionWorker::learnFrom(std::shared_ptr<const Choices> choices) {
    if (choices != learnedFrom_) {
        learnedFrom_ = std::move(choices);
        learned_.assign(learnedFrom_,
                        {dictionary_.get(), connection_.get(), lattice_.get(), nullptr},
                        readings_.get());
    }
}

void ConversionWorker::suggest(const ConversionRequest &request, const UserDictionary *user) {
    std::vector<std::u32string> parts(1);
    for (const char32_t c : request.kana) {
        if (c == kSegmentsSeparator) {
            parts.emplace_back();
        } else {
            parts.back() += c;
        }
    }
    ConversionResult result;
    result.id = request.id;
    result.kind = request.kind;
    result.kana = request.kana;
    result.length = request.length;
    if (parts.size() == 4 && dictionary_) {
        if (const auto word =
                compoundOf(parts[1], parts[0], parts[3], parts[2],
                           {dictionary_.get(), connection_.get(), lattice_.get(), user})) {
            result.candidates.push_back(toU8(word->text));
            result.learned.push_back(toU8(word->reading));
        }
    }
    onResult_(std::move(result));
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
    LatticePrior prior;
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
            prior = LatticePrior(data, toU32(reading));
            const auto &paths = prior.paths();
            // Scoring takes time: the lattice's conversions join only when
            // zenz missed its best one (else its costs just re-rank).
            const size_t scored =
                std::min(paths.size(), static_cast<size_t>(data.ranking.scoredPaths));
            const std::string best = paths.empty() ? std::string() : paths.front().text();
            if (std::none_of(ranked.begin(), ranked.end(),
                             [&best](const auto &c) { return c.text == best; })) {
                for (size_t i = 0; i < scored; ++i) {
                    addWord(paths[i].text());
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
        for (auto &c : ranked) {
            c.logProb -= prior.penalty(c.text);
        }
    }
    const auto &paths = prior.paths();
    if (readings && !readings->empty()) {
        // The model sometimes writes more than the reading says (返還可 for
        // へんかん): such results go down, unless the model is very sure.
        const std::u32string reading32 = toU32(reading);
        for (auto &c : ranked) {
            if (std::any_of(paths.begin(), paths.end(), [&c](const LatticePath &p) {
                    return p.hasUserWord() && p.text() == c.text;
                })) {
                continue; // the user says how it reads
            }
            if (!readings->explains(toU32(c.text), reading32, dictionary)) {
                c.logProb -= data.ranking.misfitPenalty;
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
            ConversionData few = data;
            few.ranking.latticePaths = kLatticeOnlyPaths;
            const LatticePrior prior(few, request.kana, boundary);
            for (const auto &path : prior.paths()) {
                std::string head;
                for (const auto &word : path.words) {
                    if (word.end <= length) {
                        head += word.text;
                    }
                }
                add(head);
            }
            if (boundary == 0 && data.learned) {
                const LatticePrior costs(data, reading);
                preferLearned(candidates, reading, data, [&](const std::vector<std::string> &texts) {
                    std::vector<float> scores;
                    for (const auto &text : texts) {
                        scores.push_back(-costs.penalty(text));
                    }
                    return scores;
                });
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
        LatticePrior prior;
        if (data.lattice) {
            prior = LatticePrior(data, request.kana, length);
        }
        const auto &paths = prior.paths();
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
                    heads.push_back({toU8(head), cand.logProb - prior.penalty(cand.text)});
                }
            }
        }
        if (!paths.empty() && !(cancelled && cancelled())) {
            std::vector<std::string> texts, latticeHeads;
            const size_t scored =
                std::min(paths.size(), static_cast<size_t>(data.ranking.scoredPaths));
            for (size_t i = 0; i < scored; ++i) {
                const auto &path = paths[i];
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
                texts.push_back(std::move(text));
                latticeHeads.push_back(std::move(head));
            }
            const auto scores =
                zenz->score(toU8(request.kana), request.condition, texts, cancelled);
            for (size_t i = 0; i < texts.size(); ++i) {
                if (std::isfinite(scores[i])) {
                    heads.push_back({latticeHeads[i], scores[i] - prior.penalty(texts[i])});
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
    } else if (!(cancelled && cancelled())) {
        preferLearned(candidates, reading, data, [&](const std::vector<std::string> &texts) {
            return zenz->score(toU8(reading), request.condition, texts, cancelled);
        });
    }
    return candidates;
}

std::vector<std::string> ConversionWorker::predict(Zenz &zenz, const ConversionRequest &request,
                                                   const std::function<bool()> &cancelled,
                                                   const ConversionData &data) {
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
    const SegmentData words{data.dictionary, data.connection, data.lattice, data.user};
    // As the user writes: with the words chosen before, and in their notation.
    auto convert = [&](const std::string &of, int count) {
        std::vector<std::string> texts;
        if (cancelled && cancelled()) {
            return texts;
        }
        for (auto &candidate : zenz.convert(of, request.condition, count, cancelled)) {
            texts.push_back(std::move(candidate.text));
        }
        const std::u32string kana = toU32(of);
        preferLearned(texts, kana, data, [&](const std::vector<std::string> &all) {
            return zenz.score(of, request.condition, all, cancelled);
        });
        if (data.notation && data.notation->active()) {
            for (auto &text : texts) {
                text = data.notation->apply(text, kana, words);
            }
        }
        return texts;
    };
    std::vector<std::string> predicted;
    if (!extension.empty()) {
        predicted = convert(reading + extension, limit);
    }
    const std::vector<std::string> exact = convert(reading, std::min(limit, 3));
    // Interleave: the best prediction, the best conversion as typed (and with the
    // word being typed as it was chosen before), then the rest.
    const size_t n = std::max(predicted.size(), exact.size());
    for (size_t i = 0; i < n; ++i) {
        if (i < predicted.size()) {
            add(predicted[i]);
        }
        if (i < exact.size()) {
            add(exact[i]);
        }
        if (i == 0 && data.learned && !exact.empty()) {
            add(data.learned->begunIn(toU32(exact.front()), request.kana, words));
        }
    }
    return candidates;
}

std::vector<std::pair<std::string, std::string>>
ConversionWorker::next(Zenz &zenz, const ConversionRequest &request,
                       const std::function<bool()> &cancelled, const ConversionData &data) {
    // Measured by cutting sentences (Wikipedia, Mozc's tests) between two
    // segments: with one this likely, it is right 37% and 50% of the time.
    constexpr float kLikely = 0.2f; // the best of them
    constexpr float kLeast = 0.1f;  // and the others
    constexpr int kMaxKana = 20;
    std::vector<std::pair<std::string, std::string>> out;
    const auto found =
        zenz.predictNext(request.condition, request.numCandidates, kMaxKana, kLeast, 0.5f, cancelled);
    auto fits = [](const Zenz::Next &n, float least) {
        return n.probability >= least && toU32(n.reading).size() >= 2;
    };
    if (std::none_of(found.begin(), found.end(),
                     [&](const Zenz::Next &n) { return fits(n, kLikely); })) {
        return out;
    }
    for (const auto &item : found) {
        if (!fits(item, kLeast) || (cancelled && cancelled())) {
            continue;
        }
        std::vector<std::string> texts;
        for (auto &c : zenz.convert(item.reading, request.condition, 1, cancelled)) {
            texts.push_back(std::move(c.text));
        }
        preferLearned(texts, toU32(item.reading), data, [&](const std::vector<std::string> &all) {
            return zenz.score(item.reading, request.condition, all, cancelled);
        });
        applyNotation(texts, toU32(item.reading), data);
        if (!texts.empty() && std::none_of(out.begin(), out.end(), [&](const auto &other) {
                return other.first == texts[0];
            })) {
            out.emplace_back(texts[0], item.reading);
        }
    }
    return out;
}

std::string ConversionWorker::review(Zenz &zenz, const ConversionRequest &request,
                                     const std::function<bool()> &cancelled,
                                     const ConversionData &data) {
    const size_t first = request.kana.find(kSegmentsSeparator);
    const size_t second = first == std::u32string::npos
                              ? first
                              : request.kana.find(kSegmentsSeparator, first + 1);
    if (second == std::u32string::npos || !data.connection || !data.lattice) {
        return {};
    }
    ConversionRequest whole = request;
    whole.kind = RequestKind::Conversion;
    whole.kana = request.kana.substr(0, first);
    whole.length = whole.kana.size();
    const std::u32string text = request.kana.substr(first + 1, second - first - 1);
    const std::u32string kept = request.kana.substr(second + 1);
    const auto candidates = convert(&zenz, data, whole, cancelled);
    if (candidates.empty() || candidates[0] == toU8(text) || (cancelled && cancelled())) {
        return {};
    }
    std::string other = withHomophonesOf(
        text, toU32(candidates[0]), whole.kana,
        {data.dictionary, data.connection, data.lattice, data.user}, kept);
    if (other.empty()) {
        return {};
    }
    // Only if the model finds it likelier, too. Measured on sentences of
    // Wikipedia and Mozc's tests, committed segment by segment: what is right
    // is found fault with 0.5% of the time.
    constexpr float kLikelier = 0.5f;
    const auto scores =
        zenz.score(toU8(whole.kana), request.condition, {toU8(text), other}, cancelled);
    return scores.size() == 2 && scores[1] >= scores[0] + kLikelier ? other : std::string();
}

std::vector<Homophone> ConversionWorker::proofread(Zenz &zenz, const ConversionRequest &request,
                                                   const std::function<bool()> &cancelled,
                                                   const ConversionData &data) {
    if (!data.dictionary || !data.connection || !data.lattice) {
        return {};
    }
    const auto reading =
        findReading(request.kana, {data.dictionary, data.connection, data.readings, data.user});
    if (!reading || (cancelled && cancelled())) {
        return {};
    }
    ConversionRequest whole = request;
    whole.kind = RequestKind::Conversion;
    whole.kana = *reading;
    whole.length = reading->size();
    const auto candidates = convert(&zenz, data, whole, cancelled);
    if (candidates.empty() || candidates[0] == toU8(request.kana) || (cancelled && cancelled())) {
        return {};
    }
    const auto words = homophonesOf(request.kana, toU32(candidates[0]), *reading,
                                    {data.dictionary, data.connection, data.lattice, data.user});
    if (words.empty()) {
        return {};
    }
    std::vector<std::string> texts = {toU8(request.kana)};
    for (const auto &word : words) {
        std::u32string text = request.kana;
        texts.push_back(toU8(text.replace(word.begin, word.length, word.instead)));
    }
    // Measured on sentences of Wikipedia and Mozc's tests.
    constexpr float kLikelier = 2.0f;
    const auto scores = zenz.score(toU8(*reading), request.condition, texts, cancelled);
    std::vector<Homophone> likely;
    for (size_t i = 0; scores.size() == texts.size() && i < words.size(); ++i) {
        if (scores[i + 1] >= scores[0] + kLikelier) {
            likely.push_back(words[i]);
        }
    }
    return likely;
}

} // namespace aster
