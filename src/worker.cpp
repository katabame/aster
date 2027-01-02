#include "worker.h"

#include "furigana.h"
#include "grammar.h"

#include "cpushare.h"
#include "honorific.h"
#include "kana.h"
#include "misuses.h"
#include "reading.h"
#include "respell.h"
#include "restyle.h"
#include "romaji.h"
#include "segments.h"
#include "textslips.h"
#include "typo.h"
#include "utf8.h"
#include "wordsuggest.h"

#include <algorithm>
#include <cmath>
#include <chrono>
#include <numeric>
#include <unordered_map>

namespace aster {

namespace {

// Dictionary words of the reading to be scored by zenz.
constexpr size_t kMaxDictionaryWords = 16;
// Conversions offered when the lattice converts alone.
constexpr size_t kLatticeOnlyPaths = 6;

// Names that the dictionary does not have, for one reading: how unlikely they may
// be (see NamePlace::lead), at how many places, and how many at each.
constexpr float kNamesLeast = -6.0f;
constexpr size_t kNamePlaces = 3, kNamesAtPlace = 5;
// How many ways a predicted reading is followed at once: with 2 as many predictions are right as
// with 6, as long as no more than four of them are wanted.
constexpr int kGuessBeams = 2, kGuessed = 4;
// How much Mozc's costs count where there is no model.
constexpr float kCostsAlone = 0.4f;

NameData nameDataOf(const ConversionData &data) {
    return {data.names, data.dictionary, data.connection, data.lattice, data.user};
}

// Where in a conversion the reading from `begin` to `end` is written (characters).
// nullopt: there is no such place, as a word goes on there.
std::optional<std::pair<size_t, size_t>> placeIn(const std::vector<AlignedWord> &words,
                                                 size_t begin, size_t end) {
    std::optional<size_t> from, to;
    for (const auto &word : words) {
        if (word.begin == begin) {
            from = word.textBegin;
        }
        if (word.end == end) {
            to = word.textEnd;
        }
    }
    return from && to ? std::optional(std::pair(*from, *to)) : std::nullopt;
}

// `reading` with a name in it that the dictionary does not have, by the costs of
// the lattice alone: with those that are likelier than its words, and the others.
struct NamesAlone {
    std::vector<std::string> likelier, others;
};

NamesAlone namesAlone(const ConversionData &data, const std::u32string &reading) {
    NamesAlone out;
    const auto places = findNames(reading, nameDataOf(data),
                                  static_cast<int>(data.ranking.nameCost), kNamesLeast);
    auto text = [&](size_t begin, size_t end) {
        const auto paths = data.lattice->convert(
            std::u32string_view(reading).substr(begin, end - begin), 1, 0, data.user);
        return paths.empty() ? std::string() : paths.front().text();
    };
    for (size_t p = 0; p < std::min(places.size(), kNamePlaces); ++p) {
        const NamePlace &place = places[p];
        const std::string before = text(0, place.begin), after = text(place.end, reading.size());
        for (size_t i = 0; i < std::min(place.names.size(), kNamesAtPlace); ++i) {
            (place.lead > 0.0f ? out.likelier : out.others).push_back(before + place.names[i] + after);
        }
    }
    return out;
}

bool likelier(const ZenzCandidate &a, const ZenzCandidate &b) { return a.logProb > b.logProb; }

// Adds those of `more` to `ranked`, each once.
void addCandidates(std::vector<ZenzCandidate> &ranked, std::vector<ZenzCandidate> more) {
    for (auto &c : more) {
        const auto known = std::find_if(ranked.begin(), ranked.end(),
                                        [&c](const auto &other) { return other.text == c.text; });
        if (known == ranked.end()) {
            ranked.push_back(std::move(c));
        } else {
            known->logProb = std::max(known->logProb, c.logProb);
        }
    }
}

// The lattice's conversions within reach of its best, and how far (in nats)
// each is behind it: zenz decides, but the lattice tips close calls.
class LatticePrior {
public:
    LatticePrior() = default;
    LatticePrior(const ConversionData &data, std::u32string_view reading, size_t boundary = 0)
        : ranking_(data.ranking), weight_(ranking_.weightFor(reading.size())) {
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
        return weight_ *
               (found == behind_.end() ? ranking_.latticeCap : found->second);
    }

private:
    Ranking ranking_;
    float weight_ = 0.0f;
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

void ConversionWorker::setRomajiTable(std::shared_ptr<const RomajiTable> table) {
    std::lock_guard lock(mutex_);
    romaji_ = std::move(table);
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
        const SegmentData words{data.dictionary, data.connection, data.lattice, data.user};
        data.notation->latin().applyTo(candidates, reading, words, data.learned);
        data.notation->applyTo(candidates, reading, words);
    }
}

void ConversionWorker::preferTowns(std::vector<std::string> &candidates,
                                   std::u32string_view reading, const std::string &leftContext,
                                   const ConversionData &data) {
    if (!data.towns) {
        return;
    }
    auto found = data.towns->inConversion(candidates, reading, leftContext,
                                          {data.dictionary, data.connection, data.lattice, data.user});
    std::erase_if(candidates, [&found](const std::string &text) {
        return std::find(found.begin(), found.end(), text) != found.end();
    });
    candidates.insert(candidates.begin(), found.begin(), found.end());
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
        if (std::string error; zenz_ && zenz_->lost() && !zenz_->goOnWithoutGpu(&error)) {
            onError_(error);
        }
        return zenz_ && zenz_->loaded();
    }
    loadedGeneration_ = generation;
    zenz_.reset();
    languageModel_.reset();
    learned_.clear();
    learnedFrom_.reset();
    lattice_.reset();
    connection_.reset();
    dictionary_.reset();
    names_.reset();
    towns_.reset();
    readings_.reset();
    long_.clear();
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
    if (!options.namesPath.empty()) {
        auto names = std::make_unique<Dictionary>();
        if (names->load(options.namesPath)) {
            names_ = std::move(names);
        } else {
            onError_("failed to open " + options.namesPath);
        }
    }
    if (!options.townsPath.empty()) {
        auto towns = std::make_unique<Towns>();
        if (towns->load(options.townsPath)) {
            towns_ = std::move(towns);
        } else {
            onError_("failed to open " + options.townsPath);
        }
    }
    if (dictionary_) {
        // Mozc's connection costs, next to the dictionary (an older data
        // directory has none: then there is no lattice).
        const auto dir = pathFromUtf8(options.dictionaryPath).parent_path();
        auto connection = std::make_unique<Connection>();
        if (connection->load(toU8Path(dir / "mozc-connection.txt"),
                             toU8Path(dir / "mozc-pos.txt"), options.connectionCache)) {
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
    if (!options.languageModelPath.empty()) {
        auto model = std::make_unique<LanguageModel>();
        if (model->load(options.languageModelPath, options.threads, &error)) {
            languageModel_ = std::move(model);
        } else {
            onError_(error);
        }
    }
    return true;
}

void ConversionWorker::run() {
    askForShortSlices();
    while (true) {
        std::optional<ConversionRequest> request;
        std::shared_ptr<const UserDictionary> user;
        std::shared_ptr<const Notation> notation;
        std::shared_ptr<const RomajiTable> romaji;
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
            romaji = romaji_;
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

        if (request->kind == RequestKind::Next || request->kind == RequestKind::Review ||
            (request->kind == RequestKind::Correction && // (while more is typed)
             request->kana.find(kSegmentsSeparator) != std::u32string::npos)) {
            // Wait briefly: while the user keeps typing, each key supersedes the one before and
            // nothing needs to be computed. (Not for the predictions of a text, which are looked
            // at while it is typed: to compute them is hardly more work, as the next key stops it.)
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
        data.names = names_.get();
        data.towns = towns_.get();
        data.languageModel = languageModel_ ? languageModel_->scorer() : TextScorer();
        const MixedData mixed{data.dictionary, data.connection, data.lattice,
                              data.user,       english_.get(),  englishNames_.get(),
                              findEnglish_ && !(romaji && romaji->standsAlone()), findTokens_};
        // The keys that were typed, with their table. nullopt: that is another one than here (the
        // settings have just changed, and not everyone has read them).
        auto typed = [&]() -> std::optional<TypedKeys> {
            TypedKeys keys = TypedKeys::ofRequest(request->kana);
            if (keys.tableId != (romaji ? romaji->id() : 0)) {
                return std::nullopt;
            }
            keys.table = romaji;
            return keys;
        };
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
                    const auto front = long_.frontOf(
                        *request, {data.dictionary, data.connection, data.lattice, data.user});
                    result.candidates =
                        predict(*zenz_, LongReadings::after(*request, front), cancelled, data);
                    for (auto &text : result.candidates) {
                        text.insert(0, front.text);
                    }
                }
            } else if (request->kind == RequestKind::Next) {
                if (result.modelAvailable) {
                    for (auto &[text, reading] : next(*zenz_, *request, cancelled, data)) {
                        result.candidates.push_back(std::move(text));
                        result.learned.push_back(std::move(reading));
                    }
                }
            } else if (request->kind == RequestKind::Review) {
                const size_t what = request->kana.rfind(kSegmentsSeparator);
                if (result.modelAvailable && what != std::u32string::npos &&
                    std::u32string_view(request->kana).substr(what + 1) == U"rival") {
                    // While it is typed. Measured on 1,525 sentences: with this, 2.7 of 100 that
                    // are right have such a word, and of 56 that are right with another one 27.
                    constexpr float kNearly = 0.75f;
                    const size_t first = request->kana.find(kSegmentsSeparator);
                    const size_t second = request->kana.find(kSegmentsSeparator, first + 1);
                    const std::u32string text =
                        request->kana.substr(first + 1, second - first - 1);
                    // (Of a long one only what comes after its front, which was looked at before.)
                    ConversionRequest whole = *request;
                    whole.kana.resize(first);
                    whole.length = first;
                    auto front = long_.frontOf(
                        whole, {data.dictionary, data.connection, data.lattice, data.user});
                    if (!text.starts_with(toU32(front.text))) {
                        front = {};
                    }
                    const ConversionRequest rest = LongReadings::after(whole, front);
                    if (const auto other = rival(*zenz_, rest, rest.kana,
                                                 text.substr(toU32(front.text).size()), cancelled,
                                                 data);
                        other && other->behind <= kNearly) {
                        result.candidates.push_back(front.text + other->text);
                        result.learned = {toU8(other->word), toU8(other->instead)};
                    }
                } else if (result.modelAvailable) {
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
                                                 std::to_string(word.length) +
                                                 (word.reason.empty() ? "" : " " + word.reason));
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
                const auto keys = typed();
                if (const auto name =
                        keys ? nameBeforePeriod(*keys, mixed, cancelled) : std::nullopt) {
                    result.candidates.push_back(*name);
                }
            } else if (request->kind == RequestKind::English) {
                const auto keys = typed();
                if (const auto found = keys ? findEnglish(*keys, mixed, cancelled) : std::nullopt) {
                    result.kana = found->reading;
                    result.length = found->length;
                    for (const auto &word : found->words) {
                        result.candidates.push_back(word.typed);
                        result.learned.push_back(word.written);
                    }
                }
            } else if (request->kind == RequestKind::Reading) {
                if (const auto reading = read(zenz_ && zenz_->loaded() ? zenz_.get() : nullptr, data,
                                              request->kana, request->condition, true, cancelled)) {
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
            } else if (request->kind == RequestKind::Honorific) {
                result.modelAvailable = data.dictionary && data.dictionary->loaded() &&
                                        data.connection && data.connection->loaded();
                for (const auto &one : honorifics(
                         request->kana, {data.dictionary, data.connection, data.readings, data.user})) {
                    result.candidates.push_back(toU8(one.text));
                    result.learned.push_back(kindName(one.kind));
                }
            } else if (request->kind == RequestKind::Words) {
                const std::u32string_view asked = request->kana;
                const size_t at = std::min(asked.find(kSegmentsSeparator), asked.size());
                for (const auto &reading :
                     splitReading(asked.substr(0, at), asked.substr(std::min(at + 1, asked.size())),
                                  {data.dictionary, data.connection, data.lattice, data.user})) {
                    result.candidates.push_back(toU8(reading));
                }
            } else if (request->kind == RequestKind::Correction) {
                const auto keys = typed();
                const auto reading =
                    keys && data.lattice && data.dictionary
                        ? correctTypo(*keys, *data.dictionary,
                                      *data.lattice, data.user, cancelled,
                                      result.modelAvailable
                                          ? TypedScores([&](const std::vector<std::string> &readings,
                                                            bool whole) {
                                                return zenz_->scoreTyped(request->condition, readings,
                                                                         whole, cancelled);
                                            })
                                          : TypedScores())
                        : std::nullopt;
                if (const auto word = !reading && keys && !keys->complete && mixed.english
                                          ? misspelledWord(*keys, mixed)
                                          : std::nullopt) {
                    result.kana = toU32(*word);
                    result.length = result.kana.size();
                    result.candidates = {*word};
                }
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
                const bool whole = request->length >= request->kana.size();
                const auto front =
                    whole && request->numCandidates == 1 && result.modelAvailable
                        ? long_.frontOf(*request, {data.dictionary, data.connection, data.lattice,
                                                   data.user})
                        : LongReadings::Front();
                const ConversionRequest rest = LongReadings::after(*request, front);
                result.candidates =
                    convert(result.modelAvailable ? zenz_.get() : nullptr, data, rest, cancelled);
                const auto reading = std::u32string_view(rest.kana).substr(0, rest.length);
                dropOtherNumbers(result.candidates, reading);
                applyNotation(result.candidates, reading, data);
                for (auto &text : result.candidates) {
                    text.insert(0, front.text);
                }
                if (whole && !result.candidates.empty() && !cancelled()) {
                    long_.note(*request, front, result.candidates.front());
                }
            }
        }
        if (zenz_ && zenz_->lost()) {
            // The GPU failed meanwhile: the same once more, on the CPU.
            std::lock_guard lock(mutex_);
            if (!pending_ && !cancelled()) {
                pending_ = std::move(request);
            }
            continue;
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

std::vector<ZenzCandidate>
ConversionWorker::withNames(Zenz &zenz, const ConversionData &data, const std::u32string &reading,
                            const ZenzCondition &condition, const ZenzCandidate &best, float rank,
                            size_t within, const std::function<bool()> &cancelled) {
    if (!data.lattice || (cancelled && cancelled())) {
        return {};
    }
    const Ranking &ranking = data.ranking;
    auto places = findNames(reading, nameDataOf(data), static_cast<int>(ranking.nameCost),
                            kNamesLeast);
    std::erase_if(places, [within](const NamePlace &place) { return place.end > within; });
    if (places.empty()) {
        return {};
    }
    places.resize(std::min(places.size(), kNamePlaces));
    const std::u32string text = toU32(best.text);
    const auto aligned =
        alignWords(text, reading, {data.dictionary, data.connection, data.lattice, data.user});
    auto latticeText = [&](std::u32string_view kana) {
        const auto paths = data.lattice->convert(kana, 1, 0, data.user);
        return paths.empty() ? std::u32string() : toU32(paths.front().text());
    };
    struct Written {
        size_t place;                          // of `places`
        std::u32string before, name, after;
        bool fits; // the rest is that of the best conversion
    };
    std::vector<Written> written;
    std::vector<std::string> texts;
    for (size_t p = 0; p < places.size(); ++p) {
        const NamePlace &place = places[p];
        const auto at = placeIn(aligned, place.begin, place.end);
        if (!at && within < reading.size()) {
            continue; // (where the segment ends in it is not known)
        }
        const std::u32string_view kana = reading;
        const std::u32string before =
            at ? text.substr(0, at->first) : latticeText(kana.substr(0, place.begin));
        const std::u32string after = at ? text.substr(at->second) : latticeText(kana.substr(place.end));
        for (const auto &name : place.names) {
            written.push_back({p, before, toU32(name), after, at.has_value()});
            texts.push_back(toU8(before) + name + toU8(after));
        }
    }
    std::vector<std::vector<float>> characters;
    const auto scores = zenz.score(toU8(reading), condition, texts, cancelled, &characters);

    struct Named {
        size_t text;
        float rank;
    };
    std::vector<ZenzCandidate> out;
    std::vector<Named> better; // than the best conversion, one at a place
    for (size_t p = 0; p < places.size(); ++p) {
        // How likely zenz finds the names themselves, and all of them together.
        std::vector<std::pair<size_t, float>> own;
        double sum = 0.0;
        for (size_t i = 0; i < written.size(); ++i) {
            if (written[i].place != p || !std::isfinite(scores[i])) {
                continue;
            }
            const auto from = characters[i].begin() + static_cast<std::ptrdiff_t>(std::min(
                                                          written[i].before.size(), characters[i].size()));
            const auto length = std::min(static_cast<std::ptrdiff_t>(written[i].name.size()),
                                         characters[i].end() - from);
            own.emplace_back(i, std::accumulate(from, from + length, 0.0f));
            sum += std::exp(static_cast<double>(ranking.nameWeight * own.back().second));
        }
        std::vector<Named> named;
        for (const auto &[i, inside] : own) {
            // zenz does not know most names. One is as likely as Mozc's costs say,
            // and those with one reading share that.
            const float lead = places[p].lead;
            const float asName = std::min(lead, ranking.nameAtMost) + ranking.nameWeight * inside -
                                 static_cast<float>(std::log(sum));
            const float asText =
                inside - ranking.weightFor(reading.size()) * std::clamp(-lead, 0.0f, ranking.latticeCap);
            named.push_back({i, (written[i].fits ? rank - best.logProb : 0.0f) + scores[i] - inside +
                                    std::max(asName, asText)});
        }
        std::stable_sort(named.begin(), named.end(),
                         [](const Named &a, const Named &b) { return a.rank > b.rank; });
        named.resize(std::min(named.size(), kNamesAtPlace));
        for (const auto &name : named) {
            out.push_back({texts[name.text], name.rank});
        }
        const bool apart = std::none_of(better.begin(), better.end(), [&](const Named &other) {
            const NamePlace &a = places[written[other.text].place], &b = places[p];
            return a.begin < b.end && b.begin < a.end;
        });
        if (!named.empty() && named.front().rank > rank && written[named.front().text].fits && apart) {
            better.push_back(named.front());
        }
    }
    if (better.size() > 1) {
        std::sort(better.begin(), better.end(), [&](const Named &a, const Named &b) {
            return written[a.text].before.size() > written[b.text].before.size(); // the last first
        });
        std::u32string all = text;
        float together = rank;
        for (const auto &name : better) {
            const Written &w = written[name.text];
            all.replace(w.before.size(), text.size() - w.before.size() - w.after.size(), w.name);
            together += name.rank - rank;
        }
        out.push_back({toU8(all), together});
    }
    return out;
}

void ConversionWorker::askLanguageModel(std::vector<ZenzCandidate> &ranked,
                                        const ZenzCondition &condition, const ConversionData &data,
                                        float reach, const std::function<bool()> &cancelled) {
    if (!data.languageModel || ranked.size() < 2) {
        return;
    }
    std::vector<size_t> best(ranked.size());
    std::iota(best.begin(), best.end(), size_t{0});
    std::stable_sort(best.begin(), best.end(),
                     [&](size_t a, size_t b) { return likelier(ranked[a], ranked[b]); });
    best.resize(std::min(best.size(), static_cast<size_t>(data.ranking.modelTexts)));
    const float least = ranked[best.front()].logProb - reach;
    std::erase_if(best, [&](size_t i) { return ranked[i].logProb < least; });
    if (best.size() < 2) {
        return; // (it is sure)
    }
    std::vector<std::string> texts;
    std::vector<float> ranks;
    for (const size_t i : best) {
        texts.push_back(ranked[i].text);
        ranks.push_back(ranked[i].logProb);
    }
    const auto said =
        data.languageModel(condition.leftContext, texts, condition.rightContext, cancelled);
    if (said.empty()) {
        return;
    }
    std::vector<size_t> order(best.size());
    std::iota(order.begin(), order.end(), size_t{0});
    std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b) {
        return ranks[a] + data.ranking.modelWeight * said[a] >
               ranks[b] + data.ranking.modelWeight * said[b];
    });
    for (size_t place = 0; place < order.size(); ++place) {
        ranked[best[order[place]]].logProb = ranks[place];
    }
}

std::vector<std::string> ConversionWorker::convertWithDictionary(
    Zenz &zenz, const ConversionData &data, const std::string &reading,
    const ZenzCondition &condition, int numCandidates, const std::function<bool()> &cancelled) {
    const Dictionary *dictionary = data.dictionary;
    const KanjiReadings *readings = data.readings;
    const std::u32string reading32 = toU32(reading);
    // The small model does not know every word (e.g. おうと → 嘔吐) and sometimes goes astray, so
    // the lattice's conversions and the dictionary words of the reading join the race.
    const LatticePrior prior = data.lattice ? LatticePrior(data, reading32) : LatticePrior();
    const auto &paths = prior.paths();
    std::vector<std::string> fromLattice, fromDictionary;
    for (size_t i = 0; i < std::min(paths.size(), static_cast<size_t>(data.ranking.scoredPaths)); ++i) {
        fromLattice.push_back(paths[i].text());
    }
    if (dictionary) {
        for (auto &entry : dictionary->lookup(reading, 4 * kMaxDictionaryWords)) {
            fromDictionary.push_back(std::move(entry.word));
        }
    }
    // (For one that is shown while typing, its own first choice will do: with what the lattice
    // finds, the best of them is as often right as with more of its own.)
    const bool quickly = numCandidates == 1 && data.lattice;
    std::vector<std::string> others;
    std::vector<float> atMost;
    if (quickly) {
        others = fromLattice;
        others.insert(others.end(), fromDictionary.begin(), fromDictionary.end());
    }
    std::vector<ZenzCandidate> ranked =
        quickly ? zenz.convertQuickly(reading, condition, cancelled, others, &atMost)
                : zenz.convert(reading, condition, numCandidates, cancelled);
    // What is taken off how likely zenz finds a text.
    auto behind = [&](const std::string &text) {
        float all = prior.penalty(text);
        // The model sometimes writes more than the reading says (返還可 for
        // へんかん): such results go down, unless the model is very sure.
        if (readings && !readings->empty() &&
            std::none_of(paths.begin(), paths.end(), [&text](const LatticePath &p) {
                return p.hasUserWord() && p.text() == text; // the user says how it reads
            }) &&
            !readings->explains(toU32(text), reading32, dictionary)) {
            all += data.ranking.misfitPenalty;
        }
        return all;
    };
    if (!(cancelled && cancelled())) {
        std::vector<std::string> words;
        auto addWord = [&ranked, &words](const std::string &word) {
            const bool known = std::any_of(ranked.begin(), ranked.end(), [&](const auto &c) {
                return c.text == word;
            });
            if (!known && std::find(words.begin(), words.end(), word) == words.end()) {
                words.push_back(word);
            }
        };
        // Scoring takes time: the lattice's conversions join only when
        // zenz missed its best one (else its costs just re-rank), or where
        // the language model is to have something to choose from.
        if (!fromLattice.empty() &&
            ((quickly && data.languageModel) ||
             std::none_of(ranked.begin(), ranked.end(),
                          [&](const auto &c) { return c.text == fromLattice.front(); }))) {
            std::for_each(fromLattice.begin(), fromLattice.end(), addWord);
        }
        // (The same word may be there with several parts of speech.)
        const size_t before = words.size();
        for (const auto &word : fromDictionary) {
            if (words.size() - before >= kMaxDictionaryWords) {
                break;
            }
            addWord(word);
        }
        if (quickly && !ranked.empty()) {
            // Only the best is shown: those that cannot be that are not scored.
            constexpr float kRounding = 0.01f;
            const float best = ranked.front().logProb - behind(ranked.front().text) - kRounding -
                               (data.languageModel ? data.ranking.modelReachTyped : 0.0f);
            std::erase_if(words, [&](const std::string &word) {
                const auto at = std::find(others.begin(), others.end(), word) - others.begin();
                const float most = atMost[static_cast<size_t>(at)];
                if (most - prior.penalty(word) >= best) {
                    return false;
                }
                ranked.push_back({word, most});
                return true;
            });
        }
        const auto scores = zenz.score(reading, condition, words, cancelled);
        for (size_t i = 0; i < words.size(); ++i) {
            if (std::isfinite(scores[i])) {
                ranked.push_back({words[i], scores[i]});
            }
        }
    }
    const std::vector<ZenzCandidate> asZenz = ranked;
    for (auto &c : ranked) {
        c.logProb -= behind(c.text);
    }
    askLanguageModel(ranked, condition, data,
                     quickly ? data.ranking.modelReachTyped : data.ranking.modelReach, cancelled);
    if (data.names && !ranked.empty()) {
        const auto best = std::min_element(ranked.begin(), ranked.end(), likelier);
        addCandidates(ranked, withNames(zenz, data, reading32, condition,
                                        asZenz[static_cast<size_t>(best - ranked.begin())],
                                        best->logProb, std::u32string::npos, cancelled));
    }
    preferUserWord(ranked, paths, paths.empty() ? std::string() : paths.front().text());
    std::stable_sort(ranked.begin(), ranked.end(), likelier);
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
            const NamesAlone names = namesAlone(data, reading);
            for (const auto &text : names.likelier) {
                add(text);
            }
            for (const auto &path : prior.paths()) {
                std::string head;
                for (const auto &word : path.words) {
                    if (word.end <= length) {
                        head += word.text;
                    }
                }
                add(head);
            }
            for (const auto &text : names.others) {
                add(text);
            }
            if (boundary == 0) {
                preferTowns(candidates, reading, request.condition.leftContext, data);
            }
            if (boundary == 0 && data.learned) {
                // (How much more a word may cost to be taken does not depend on how long the
                // reading is: there is nothing here to weigh the costs against.)
                ConversionData alone = data;
                alone.ranking.latticeWeight = kCostsAlone;
                alone.ranking.latticeFall = alone.ranking.latticeLeast = 0.0f;
                const LatticePrior costs(alone, reading);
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
        LatticePrior prior;
        // All of the best of them, as zenz scores it and as it is ranked, and how
        // many of its characters are not of the segment.
        std::optional<ZenzCandidate> best;
        float bestRank = 0.0f;
        size_t bestRest = 0;
        auto addHead = [&](std::string head, const ZenzCandidate &all, size_t restSize) {
            const float rank = all.logProb - prior.penalty(all.text);
            if (!best || rank > bestRank) {
                best = all;
                bestRank = rank;
                bestRest = restSize;
            }
            heads.push_back({std::move(head), rank});
        };
        const auto whole = zenz->convert(toU8(request.kana), request.condition,
                                         request.numCandidates, cancelled);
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
                    addHead(toU8(head), cand, tail.size());
                }
            }
        }
        if (!paths.empty() && !(cancelled && cancelled())) {
            std::vector<std::string> texts, latticeHeads;
            std::vector<size_t> restSizes;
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
                restSizes.push_back(toU32(text.substr(head.size())).size());
                texts.push_back(std::move(text));
                latticeHeads.push_back(std::move(head));
            }
            const auto scores =
                zenz->score(toU8(request.kana), request.condition, texts, cancelled);
            for (size_t i = 0; i < texts.size(); ++i) {
                if (std::isfinite(scores[i])) {
                    addHead(latticeHeads[i], {texts[i], scores[i]}, restSizes[i]);
                }
            }
        }
        if (data.names && best) {
            std::vector<ZenzCandidate> named;
            for (const auto &c : withNames(*zenz, data, request.kana, request.condition, *best,
                                           bestRank, length, cancelled)) {
                const std::u32string text = toU32(c.text);
                named.push_back({toU8(text.substr(0, text.size() - bestRest)), c.logProb});
            }
            addCandidates(heads, std::move(named));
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
        std::stable_sort(heads.begin(), heads.end(), likelier);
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
        if (length == request.kana.size()) {
            preferTowns(candidates, reading, request.condition.leftContext, data);
        }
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
    auto convert = [&](const std::string &of, int count, int asked, int beams = 0) {
        std::vector<std::string> texts;
        if (cancelled && cancelled()) {
            return texts;
        }
        const std::u32string kana = toU32(of);
        auto found = zenz.convert(of, request.condition, asked, cancelled, beams);
        found.resize(std::min(found.size(), static_cast<size_t>(count)));
        if (data.names && !found.empty()) {
            const ZenzCandidate best = found.front();
            addCandidates(found, withNames(zenz, data, kana, request.condition, best, best.logProb,
                                           std::u32string::npos, cancelled));
            std::stable_sort(found.begin(), found.end(), likelier);
        }
        for (auto &candidate : found) {
            texts.push_back(std::move(candidate.text));
        }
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
        // (Who wants more of them than usual is to get them.)
        predicted = convert(reading + extension, limit, limit, limit > kGuessed ? 0 : kGuessBeams);
    }
    // (Of as many as a conversion asks for: zenz keeps them for Space, which comes next.)
    const std::vector<std::string> exact =
        convert(reading, std::min(limit, 3), ConversionRequest().numCandidates);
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

std::optional<ConversionWorker::Rival>
ConversionWorker::rival(Zenz &zenz, const ConversionRequest &request, const std::u32string &reading,
                        const std::u32string &text, const std::function<bool()> &cancelled,
                        const ConversionData &data) {
    if (!data.dictionary || !data.connection || !data.lattice) {
        return std::nullopt;
    }
    ConversionRequest whole = request;
    whole.kind = RequestKind::Conversion;
    whole.kana = reading;
    whole.length = reading.size();
    std::vector<Homophone> words;
    constexpr size_t kLookedAt = 5;
    const auto candidates = convert(&zenz, data, whole, cancelled);
    for (size_t i = 0; i < candidates.size() && i < kLookedAt; ++i) {
        if (candidates[i] == toU8(text)) {
            continue;
        }
        for (auto &word : homophonesOf(text, toU32(candidates[i]), reading,
                                       {data.dictionary, data.connection, data.lattice, data.user})) {
            if (std::find(words.begin(), words.end(), word) == words.end()) {
                words.push_back(std::move(word));
            }
        }
    }
    if (words.empty() || (cancelled && cancelled())) {
        return std::nullopt;
    }
    std::vector<std::string> texts = {toU8(text)};
    for (const auto &word : words) {
        std::u32string with = text;
        texts.push_back(toU8(with.replace(word.begin, word.length, word.instead)));
    }
    auto scores = zenz.score(toU8(reading), request.condition, texts, cancelled);
    if (data.languageModel) { // (it may be why this one came first)
        const auto said = data.languageModel(request.condition.leftContext, texts,
                                             request.condition.rightContext, cancelled);
        for (size_t i = 0; i < said.size(); ++i) {
            scores[i] += data.ranking.modelWeight * said[i];
        }
    }
    const auto best = std::max_element(scores.begin() + 1, scores.end());
    if (!std::isfinite(scores[0]) || !std::isfinite(*best)) {
        return std::nullopt;
    }
    const auto i = static_cast<size_t>(best - scores.begin());
    const Homophone &word = words[i - 1];
    return Rival{texts[i], text.substr(word.begin, word.length), word.instead, scores[0] - *best};
}

std::optional<std::u32string> ConversionWorker::read(Zenz *zenz, const ConversionData &data,
                                                     const std::u32string &text,
                                                     const ZenzCondition &condition, bool names,
                                                     const std::function<bool()> &cancelled) {
    const auto words = readWords(zenz, data, text, condition, names, cancelled);
    return words ? readingOfWords(*words) : std::nullopt;
}

std::optional<std::vector<ReadWord>>
ConversionWorker::readWords(Zenz *zenz, const ConversionData &data, const std::u32string &text,
                            const ZenzCondition &condition, bool names,
                            const std::function<bool()> &cancelled) {
    const ReadingData from{data.dictionary, data.connection, data.readings, data.user,
                           names ? data.names : nullptr};
    if (!zenz) {
        return findWords(text, from);
    }
    return chooseWords(text, from, [&](const std::vector<std::u32string> &readings) {
        std::vector<std::string> kana;
        for (const auto &reading : readings) {
            kana.push_back(toU8(reading));
        }
        return zenz->scoreReadings(toU8(text), condition, kana, cancelled);
    });
}

std::vector<Homophone> ConversionWorker::proofread(Zenz &zenz, const ConversionRequest &request,
                                                   const std::function<bool()> &cancelled,
                                                   const ConversionData &data) {
    if (!data.dictionary || !data.connection || !data.lattice) {
        return {};
    }
    const ReadingData parts{data.dictionary, data.connection, data.readings, data.user};
    if (const size_t end = request.kana.find(kSegmentsSeparator); end != std::u32string::npos) {
        return mixedOf(std::u32string_view(request.kana).substr(0, end), data.notation, parts);
    }
    std::vector<Homophone> found = misusesOf(request.kana);
    auto add = [&found](std::vector<Homophone> more) {
        for (auto &word : more) {
            if (std::none_of(found.begin(), found.end(), [&](const Homophone &other) {
                    return word.begin < other.begin + other.length &&
                           other.begin < word.begin + word.length;
                })) {
                found.push_back(std::move(word));
            }
        }
        std::sort(found.begin(), found.end(),
                  [](const Homophone &a, const Homophone &b) { return a.begin < b.begin; });
    };
    const auto words = readWords(&zenz, data, request.kana, request.condition, false, cancelled);
    if (!words || (cancelled && cancelled())) {
        return found;
    }
    add(grammarOf(request.kana, *words, parts));
    {
        std::vector<Homophone> slips;
        for (auto &slip : textSlips(
                 request.kana, *words, parts,
                 [&](const std::string &kana) {
                     constexpr size_t kOthers = 6;
                     return zenz.typedPlaces(request.condition, kana, kOthers, cancelled);
                 },
                 [&](const std::vector<std::string> &readings, bool whole) {
                     return zenz.scoreTyped(request.condition, readings, whole, cancelled);
                 })) {
            slips.push_back(std::move(slip.word));
        }
        add(std::move(slips));
    }
    const auto reading = hasKanji(request.kana) ? readingOfWords(*words) : std::nullopt;
    if (!reading || (cancelled && cancelled())) {
        return found;
    }
    ConversionRequest whole = request;
    whole.kind = RequestKind::Conversion;
    whole.kana = *reading;
    whole.length = reading->size();
    const auto candidates = convert(&zenz, data, whole, cancelled);
    if (candidates.empty() || candidates[0] == toU8(request.kana) || (cancelled && cancelled())) {
        return found;
    }
    const auto others = homophonesOf(request.kana, toU32(candidates[0]), *reading,
                                     {data.dictionary, data.connection, data.lattice, data.user});
    if (others.empty()) {
        return found;
    }
    std::vector<std::string> texts = {toU8(request.kana)};
    for (const auto &word : others) {
        std::u32string text = request.kana;
        texts.push_back(toU8(text.replace(word.begin, word.length, word.instead)));
    }
    // Measured on sentences of Wikipedia and Mozc's tests.
    constexpr float kLikelier = 2.0f;
    const auto scores = zenz.score(toU8(*reading), request.condition, texts, cancelled);
    std::vector<Homophone> likelier;
    for (size_t i = 0; scores.size() == texts.size() && i < others.size(); ++i) {
        if (scores[i + 1] >= scores[0] + kLikelier) {
            likelier.push_back(others[i]);
            likelier.back().likelier = scores[i + 1] - scores[0];
        }
    }
    add(std::move(likelier));
    return found;
}

} // namespace aster
