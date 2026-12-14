#pragma once

#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

struct llama_model;
struct llama_context;
struct llama_vocab;

namespace aster {

struct ZenzOptions {
    std::string modelPath;
    std::string dictionaryPath; // optional word dictionary (used by the worker)
    int threads = 4;
    int beamWidth = 6;   // number of hypotheses kept during the search
    int nCtx = 512;
    bool gpu = false;    // offload layers to the GPU if llama.cpp supports it
};

struct ZenzCondition {
    std::string profile;     // U+EE03 (v3)
    std::string topic;       // U+EE04
    std::string style;       // U+EE05
    std::string preference;  // U+EE06
    std::string leftContext; // U+EE02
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
    bool loaded() const { return ctx_ != nullptr; }
    const std::string &modelPath() const { return options_.modelPath; }

    // Converts `reading` (hiragana / katakana, UTF-8) and returns up to
    // `maxCandidates` conversion results, best first. Thread-safe.
    // `cancelled` is polled between decoding steps; when it returns true the
    // search stops early and returns what it has found so far.
    std::vector<ZenzCandidate> convert(const std::string &reading,
                                       const ZenzCondition &condition,
                                       int maxCandidates,
                                       const std::function<bool()> &cancelled = {});

    // Log probability of each candidate (followed by the end of output) as the
    // conversion of `reading`. Used to rank dictionary words alongside the
    // model's own results. Thread-safe.
    std::vector<float> score(const std::string &reading, const ZenzCondition &condition,
                             const std::vector<std::string> &candidates,
                             const std::function<bool()> &cancelled = {});

    // Predicts how the reading continues (zenz-v3 input prediction). Returns
    // the predicted additional reading in hiragana (possibly empty). The
    // prediction stops at punctuation, at a non-kana character, or as soon as
    // the model is not confident enough.
    std::string predictReading(const std::string &reading, const ZenzCondition &condition,
                               int maxChars, float minProbability = 0.3f,
                               const std::function<bool()> &cancelled = {});

    // Builds the prompt (exposed for testing / debugging). Without the output
    // tag it is the input-prediction prompt.
    static std::string buildPrompt(const std::string &reading,
                                   const ZenzCondition &condition,
                                   bool withOutputTag = true);

private:
    std::vector<int> tokenize(const std::string &text, bool addSpecial) const;
    std::string detokenize(const std::vector<int> &tokens) const;
    bool decodeBatch(const std::vector<int> &tokens,
                     const std::vector<int> &positions,
                     const std::vector<int> &seqIds,
                     const std::vector<bool> &wantLogits);

    ZenzOptions options_;
    llama_model *model_ = nullptr;
    llama_context *ctx_ = nullptr;
    const llama_vocab *vocab_ = nullptr;
    int nSeq_ = 0;
    std::mutex mutex_;
};

} // namespace aster
