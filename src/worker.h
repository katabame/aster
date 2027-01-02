#pragma once

#include "dictionary.h"
#include "homophones.h"
#include "kanjireadings.h"
#include "languagemodel.h"
#include "lattice.h"
#include "learnedwords.h"
#include "longreading.h"
#include "mixed.h"
#include "names.h"
#include "notation.h"
#include "numberstyle.h"
#include "request.h"
#include "towns.h"
#include "userdictionary.h"
#include "wordlist.h"
#include "zenz.h"

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <algorithm>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

namespace aster {

// How candidates are ranked: by their zenz log probability, less these (in
// nats). Tuned with aster-cli --eval.
struct Ranking {
    // How much Mozc's cost of a conversion counts (Mozc's costs are about 500
    // a nat), and how far behind the lattice's best a conversion can be:
    // those the lattice did not find count as that far. The longer the reading the less it
    // counts: a word alone is as likely as it is common, in a sentence zenz knows better.
    float latticeWeight = 0.7f;
    float latticeFall = 0.04f; // less with each kana
    float latticeLeast = 0.15f;
    float latticeCap = 24.0f;
    // Conversions asked of the lattice, to know the cost of what zenz writes,
    // and how many of them zenz scores (which takes much longer).
    int latticePaths = 300;
    int scoredPaths = 4;
    // For what cannot be read as the reading.
    float misfitPenalty = 4.0f;
    // Names that the dictionary does not have (names.tsv): the cost of each, as
    // Mozc's, the most they count for in place of what zenz is sure of, and how
    // much zenz says about which of those with the same reading it is.
    float nameCost = 7650.0f;
    float nameAtMost = -0.3f;
    float nameWeight = 0.3f;
    // The language model is asked about so many of the best, that are behind by no more than
    // this (with each key by less: more of them makes it slower, and not better), and how much
    // it says counts (data.languageModel).
    int modelTexts = 6;
    float modelReach = 4.0f;
    float modelReachTyped = 2.0f;
    float modelWeight = 0.5f;

    float weightFor(size_t kana) const {
        return std::max(latticeLeast, latticeWeight - latticeFall * static_cast<float>(kana));
    }
};

// How likely texts are between what is on their left and on their right (LanguageModel::score).
using TextScorer = std::function<std::vector<float>(
    const std::string &left, const std::vector<std::string> &texts, const std::string &right,
    const std::function<bool()> &cancelled)>;

// What conversion uses besides the model; each may be null.
struct ConversionData {
    const Dictionary *dictionary = nullptr;
    const KanjiReadings *readings = nullptr;
    const LatticeConverter *lattice = nullptr;
    const UserDictionary *user = nullptr;
    const Connection *connection = nullptr;
    const Notation *notation = nullptr;
    Ranking ranking = {};
    const LearnedWords *learned = nullptr; // of what the user chose before
    const Dictionary *names = nullptr;     // that the dictionary does not have
    const Towns *towns = nullptr;          // of addresses
    TextScorer languageModel = {};         // says which of the best is meant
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
    // The user's words, from the next request on (null: none).
    void setUserDictionary(std::shared_ptr<const UserDictionary> user);
    // The ways to write words the user prefers, from the next request on.
    void setNotation(std::shared_ptr<const Notation> notation);
    // The romaji table that keys are typed with (null: the standard one), from the next request on.
    void setRomajiTable(std::shared_ptr<const RomajiTable> table);
    // What the user chose before, the latest first, from the next request on:
    // the words in it are used in other sentences (null: nothing).
    using Choices = LearnedWords::Choices;
    void setChoices(std::shared_ptr<const Choices> choices);
    // Loads the model in the background if it is not loaded yet.
    void preload();
    void submit(ConversionRequest request);
    // Drops any queued or running request.
    void cancel();

    // Synchronous helper used by the worker (exposed for tests). Without a
    // model (`zenz` null) the lattice converts alone.
    static std::vector<std::string> convert(Zenz *zenz, const ConversionData &data,
                                            const ConversionRequest &request,
                                            const std::function<bool()> &cancelled = {});
    // Model results for `reading` merged with the lattice's conversions and
    // the dictionary words of exactly that reading, all ranked by their zenz
    // probability. Results that cannot be read as the reading kanji by kanji
    // rank lower.
    static std::vector<std::string> convertWithDictionary(
        Zenz &zenz, const ConversionData &data, const std::string &reading,
        const ZenzCondition &condition, int numCandidates,
        const std::function<bool()> &cancelled = {});
    // When the lattice's best path has a word of the user's, puts its text
    // (`text`: the path's, or a segment of it) first: zenz does not know the
    // word and would rank it low.
    static void preferUserWord(std::vector<ZenzCandidate> &ranked,
                               const std::vector<LatticePath> &paths, const std::string &text);
    // `best`, the best conversion of `reading` so far, as zenz scores it and
    // (`rank`) as it is ranked, with names that the dictionary does not have, in
    // the first `within` kana: with each of them, and with those that are likelier
    // than what it has there. Ranked like it.
    static std::vector<ZenzCandidate>
    withNames(Zenz &zenz, const ConversionData &data, const std::u32string &reading,
              const ZenzCondition &condition, const ZenzCandidate &best, float rank,
              size_t within, const std::function<bool()> &cancelled = {});
    static std::vector<std::string> predict(Zenz &zenz, const ConversionRequest &request,
                                            const std::function<bool()> &cancelled = {},
                                            const ConversionData &data = {});
    // What may come next after the left context, with the readings.
    static std::vector<std::pair<std::string, std::string>>
    next(Zenz &zenz, const ConversionRequest &request, const std::function<bool()> &cancelled,
         const ConversionData &data);
    // How a text is read, as the dictionary and the model (null: none) have it. `names`:
    // with the names that the dictionary does not have.
    static std::optional<std::u32string> read(Zenz *zenz, const ConversionData &data,
                                              const std::u32string &text,
                                              const ZenzCondition &condition, bool names,
                                              const std::function<bool()> &cancelled = {});
    static std::optional<std::vector<ReadWord>>
    readWords(Zenz *zenz, const ConversionData &data, const std::u32string &text,
              const ZenzCondition &condition, bool names,
              const std::function<bool()> &cancelled = {});
    // What is likely wrong in a sentence: words in other kanji, and what grammar.h, misuses.h and
    // textslips.h find (see RequestKind::Proofread).
    static std::vector<Homophone> proofread(Zenz &zenz, const ConversionRequest &request,
                                            const std::function<bool()> &cancelled,
                                            const ConversionData &data);
    // What was committed with a word in other kanji (see RequestKind::Review).
    static std::string review(Zenz &zenz, const ConversionRequest &request,
                              const std::function<bool()> &cancelled, const ConversionData &data);
    // `text`, the best conversion of `reading`, with one word in other kanji that are nearly
    // as likely there: by how much less (natural logarithms), and which word.
    struct Rival {
        std::string text;
        std::u32string word, instead;
        float behind = 0.0f;
    };
    static std::optional<Rival> rival(Zenz &zenz, const ConversionRequest &request,
                                      const std::u32string &reading, const std::u32string &text,
                                      const std::function<bool()> &cancelled,
                                      const ConversionData &data);
    // Has the language model put those of `ranked` in order that are nearly as likely as the
    // best: each has the place, and the rank, of another of them then.
    static void askLanguageModel(std::vector<ZenzCandidate> &ranked, const ZenzCondition &condition,
                                 const ConversionData &data, float reach,
                                 const std::function<bool()> &cancelled = {});
    // Puts the first candidate for `reading` with the words the user chose
    // before in place of its own first, if it is nearly as likely, or second.
    // `score` tells how likely texts are (natural logarithms).
    using Scores = std::function<std::vector<float>(const std::vector<std::string> &texts)>;
    static void preferLearned(std::vector<std::string> &candidates, std::u32string_view reading,
                              const ConversionData &data, const Scores &score);
    // Puts the candidates first that have the towns of an address as they are written.
    static void preferTowns(std::vector<std::string> &candidates, std::u32string_view reading,
                            const std::string &leftContext, const ConversionData &data);
    // Writes the candidates for `reading` as the user prefers.
    static void applyNotation(std::vector<std::string> &candidates, std::u32string_view reading,
                              const ConversionData &data);

private:
    void run();
    void suggest(const ConversionRequest &request, const UserDictionary *user);
    void learnFrom(std::shared_ptr<const Choices> choices); // worker thread only
    bool ensureModel(); // worker thread only

    ResultCallback onResult_;
    ErrorCallback onError_;

    std::mutex mutex_;
    std::condition_variable cv_;
    bool stop_ = false;
    bool preloadRequested_ = false;
    std::optional<ConversionRequest> pending_;
    std::deque<ConversionRequest> suggesting_; // RequestKind::Suggest: all of them
    ZenzOptions options_;
    uint64_t optionsGeneration_ = 0;
    std::shared_ptr<const UserDictionary> user_;
    std::shared_ptr<const Notation> notation_;
    std::shared_ptr<const RomajiTable> romaji_;
    std::shared_ptr<const Choices> choices_;
    std::atomic<uint64_t> latestId_{0};

    // Worker thread state.
    std::unique_ptr<Zenz> zenz_;
    std::unique_ptr<LanguageModel> languageModel_;
    std::unique_ptr<Dictionary> dictionary_;
    std::unique_ptr<Dictionary> names_;
    std::unique_ptr<Towns> towns_;
    std::unique_ptr<KanjiReadings> readings_;
    std::unique_ptr<Connection> connection_;
    std::unique_ptr<LatticeConverter> lattice_;
    std::unique_ptr<WordList> english_;
    std::unique_ptr<EnglishNames> englishNames_;
    LongReadings long_;
    bool findEnglish_ = true;
    bool findTokens_ = true;
    LearnedWords learned_;
    std::shared_ptr<const Choices> learnedFrom_;
    uint64_t loadedGeneration_ = ~uint64_t{0};

    std::thread thread_; // last: started after everything above is ready
};

} // namespace aster
