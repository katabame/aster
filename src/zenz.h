#pragma once

#include "request.h"
#include "textslips.h"

#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

struct llama_model;
struct llama_context;
struct llama_vocab;
struct ggml_threadpool;

namespace aster {

// File names of the model, best first: the data directory may still have the
// one of Aster 0.12 and before.
inline constexpr const char *kModelFileNames[] = {"zenz-v3.2-small.gguf", "zenz-v3.1-small.gguf"};

struct ZenzOptions {
    std::string modelPath;
    std::string dictionaryPath; // optional word dictionary (used by the worker)
    std::string extrasPath;     // optional mozc-extras.tsv: kanji readings (worker)
    std::string namesPath;      // optional names.tsv: names to be written, too (worker)
    std::string townsPath;      // optional towns.tsv: the towns of addresses (worker)
    std::string englishPath;    // optional english.txt and english-names.tsv: the
    std::string englishNamesPath; // words that may be among romaji (worker)
    bool findEnglish = true;    // look for these,
    bool findTokens = true;     // and for addresses, file names and the like
    int threads = 0;     // 0: half of the CPUs (up to 16), fewer while others use them
    int beamWidth = 6;   // number of hypotheses kept during the search
    int nCtx = 512;
    // Run on the GPU, if llama.cpp was built for one and it works: else on the
    // CPU. (What the first model of a program says holds for a Vulkan build:
    // without it, Vulkan is not even loaded.)
    bool gpu = false;
    std::string gpuState; // optional file to keep a GpuState in (gpustate.h)
    std::string connectionCache; // optional file to keep Mozc's costs in (Connection::load; worker)
    std::string languageModelPath; // optional, ranks the best candidates again (LanguageModel; worker)
    std::string stamp;   // another: the files changed, so they are loaded again

    bool operator==(const ZenzOptions &) const = default;
};

struct ZenzCandidate {
    std::string text;
    float logProb = 0.0f;
};

// Kana-kanji conversion with the zenz GPT-2 model (Zenzai).
class Zenz {
public:
    Zenz();
    ~Zenz();
    Zenz(const Zenz &) = delete;
    Zenz &operator=(const Zenz &) = delete;

    bool load(const ZenzOptions &options, std::string *error = nullptr);
    // The driver of the GPU failed (it was reset, say): nothing more comes from there.
    bool lost() const { return lost_; }
    // Then: loads the same on the CPU.
    bool goOnWithoutGpu(std::string *error = nullptr);
    void lose() { lost_ = true; } // (for tests)
    bool loaded() const { return ctx_ != nullptr; }
    // Whether the model takes the right context (zenz-v3.2 and later).
    bool knowsRightContext() const { return rightContext_; }
    // By the name of the file (the path is UTF-8, on Windows too).
    static bool takesRightContext(std::string_view modelPath);
    const std::string &modelPath() const { return options_.modelPath; }
    // The name of the GPU it runs on ("": on the CPU).
    const std::string &gpuName() const { return gpuName_; }

    // Converts `reading` (hiragana / katakana, UTF-8) and returns up to
    // `maxCandidates` conversion results, best first. Thread-safe.
    // `cancelled` is polled between decoding steps; when it returns true the
    // search stops early and returns what it has found so far.
    // `beams`: how many ways are followed at once (0: as the options have it).
    std::vector<ZenzCandidate> convert(const std::string &reading,
                                       const ZenzCondition &condition,
                                       int maxCandidates,
                                       const std::function<bool()> &cancelled = {}, int beams = 0);

    // The most likely conversion alone, or none: each token is the likeliest that fits, and no
    // other way is tried. What it found for the reading before, a kana or so shorter, is read
    // at once and kept as far as it still is the likeliest: for what is shown with each key.
    // `atMost`: where to put what score() would say of each of `others` at most, which costs
    // nothing here (0: nothing is known).
    std::vector<ZenzCandidate> convertQuickly(const std::string &reading,
                                              const ZenzCondition &condition,
                                              const std::function<bool()> &cancelled = {},
                                              const std::vector<std::string> &others = {},
                                              std::vector<float> *atMost = nullptr);

    // Log probability of each candidate (followed by the end of output) as the
    // conversion of `reading`. Used to rank dictionary words alongside the
    // model's own results. `characters`: where to put that of each character
    // (UTF-32) of each candidate, too. Thread-safe.
    std::vector<float> score(const std::string &reading, const ZenzCondition &condition,
                             const std::vector<std::string> &candidates,
                             const std::function<bool()> &cancelled = {},
                             std::vector<std::vector<float>> *characters = nullptr);

    // Log probability that each of `readings` (kana) is typed and converted to `text`: how
    // `text` is read. Thread-safe.
    std::vector<float> scoreReadings(const std::string &text, const ZenzCondition &condition,
                                     const std::vector<std::string> &readings,
                                     const std::function<bool()> &cancelled = {});

    // Log probability that each of `readings` (kana, and what was left of the keys) is typed,
    // after what they all begin with: to compare them. `whole`: and nothing after it. Thread-safe.
    std::vector<float> scoreTyped(const ZenzCondition &condition,
                                  const std::vector<std::string> &readings, bool whole,
                                  const std::function<bool()> &cancelled = {});

    // How likely each character of a typed reading is after the ones before it (natural
    // logarithms), and its end (the last one); with the kana that are likeliest there, `most` of
    // them (hiragana). Empty: it is too long. Thread-safe.
    std::vector<TypedPlace> typedPlaces(const ZenzCondition &condition, const std::string &reading,
                                        size_t most, const std::function<bool()> &cancelled = {});

    // Log probability of each character of `text` (UTF-32) as the conversion of
    // `reading`, after the ones before it. Empty: it is too long. Thread-safe.
    std::vector<float> scoreCharacters(const std::string &reading, const ZenzCondition &condition,
                                       const std::string &text);

    // Predicts how the reading continues (zenz-v3 input prediction). Returns
    // the predicted additional reading in hiragana (possibly empty). The
    // prediction stops at punctuation, at a non-kana character, or as soon as
    // the model is not confident enough.
    std::string predictReading(const std::string &reading, const ZenzCondition &condition,
                               int maxChars, float minProbability = 0.3f,
                               const std::function<bool()> &cancelled = {});

    // Predicts the reading that comes next when nothing is typed yet: up to
    // `count` beginnings, likeliest first, each as long as the model is sure.
    struct Next {
        std::string reading;
        float probability = 0.0f; // of all of it
    };
    std::vector<Next> predictNext(const ZenzCondition &condition, int count, int maxChars,
                                  float minFirst, float minProbability = 0.3f,
                                  const std::function<bool()> &cancelled = {});

    // Builds the prompt (exposed for testing / debugging). Without the output
    // tag it is the input-prediction prompt.
    static std::string buildPrompt(const std::string &reading,
                                   const ZenzCondition &condition,
                                   bool withOutputTag = true);

private:
    // buildPrompt, without what the model does not know.
    std::string promptFor(const std::string &reading, const ZenzCondition &condition,
                          bool withOutputTag = true) const;
    // score(), or with `openReading` what goes on from an input that has not ended.
    std::vector<float> scoreAfter(const std::string &reading, bool openReading,
                                  const ZenzCondition &condition,
                                  const std::vector<std::string> &candidates,
                                  const std::function<bool()> &cancelled,
                                  std::vector<std::vector<float>> *characters);
    // Loads options_.modelPath, on the GPU or not.
    bool loadOn(bool gpu, std::string *error);
    // Loads it there, and sees that it converts. `why`: what it did not do.
    bool loadOnGpu(std::string *why);
    void unload();
    std::vector<int> tokenize(const std::string &text, bool addSpecial) const;
    // Has the model read the prompt: it is in sequence 0 of the KV cache then, alone, and
    // promptLogits_ say what comes next. What is there already is not read again where that
    // changes nothing: the same question always gets the same answer. `on`: it goes on from
    // what was read last. `draft`: what may come after it, which is read along with it, into
    // sequence 1, if that changes nothing either; `drafted` is where it begins in the last batch
    // then (else -1). False: that failed.
    bool readPrompt(const std::vector<int> &prompt, bool on = false,
                    const std::vector<int> &draft = {}, int *drafted = nullptr);
    // Drops all that was written after the prompt.
    void keepPrompt();
    // `shared`: as many of the first tokens belong to sequence 1, too.
    bool decodeBatch(const std::vector<int> &tokens,
                     const std::vector<int> &positions,
                     const std::vector<int> &seqIds,
                     const std::vector<bool> &wantLogits, size_t shared = 0);
    // The logarithm of the probability that the output ends here.
    float logEnd(const float *logits) const;

    ZenzOptions options_;
    bool rightContext_ = true; // the model takes U+EE07
    llama_model *model_ = nullptr;
    llama_context *ctx_ = nullptr;
    const llama_vocab *vocab_ = nullptr;
    // What each token stands for, in bytes: a part of a character, some of them.
    std::vector<std::string> pieces_;
    std::vector<std::pair<int, char32_t>> kana_; // the tokens that are one kana (hiragana here)
    std::vector<int> ends_;                      // those that end the output
    int nSeq_ = 0;
    bool onGpu_ = false;
    bool alike_ = false; // it does not matter how many tokens are computed at once (see readPrompt)
    bool lost_ = false;
    std::vector<int> prompt_; // what the model has read (empty: nothing)
    bool asWhole_ = false;    // it is there as if it had been read at once
    size_t sure_ = 0;         // so are as many of its tokens for any other that begins with them
    std::vector<float> promptLogits_;

    // What the model said to a prompt. It would say the same again, and it is asked again
    // all the time: a live conversion, the predictions after it and Space have the same
    // reading. (Only in memory, and only of the latest few.)
    struct Scores { // (of all that were asked for together: how they are rounded depends on it)
        std::vector<std::string> texts;
        std::vector<float> logProbs;
        std::vector<std::vector<float>> characters;
    };
    struct Answers {
        std::string prompt;
        std::string reading; // (as it was typed: the prompt does not tell all of it)
        int beams = 0;       // (0: as many as the options have: with fewer it finds others)
        size_t asked = 0;    // for so many candidates (0: for none)
        std::vector<ZenzCandidate> candidates;
        std::deque<Scores> scores; // the latest first
    };
    std::deque<Answers> answers_; // the latest first
    Answers &answersFor(const std::string &prompt, const std::string &reading, int beams = 0);
    // What convertQuickly wrote last, and for what.
    std::u32string quickReading_;
    std::vector<int> quickTokens_;
    int cpus_ = 1;
    int threads_ = 1; // on a computer that does nothing else
    ggml_threadpool *pool_ = nullptr; // these threads, if llama.cpp does not keep them itself
    std::string gpuName_;
    std::mutex mutex_;
};

} // namespace aster
