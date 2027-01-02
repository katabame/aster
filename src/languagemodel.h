#pragma once

// A small model of the Japanese language beside zenz (llm-jp-3-150m, made smaller by
// scripts/build-language-model.py). zenz knows how a reading is written, and this knows better
// what people write: which of two words that read the same is meant. It says so about the few
// candidates that zenz finds nearly as likely as its first.

#include "unigram.h"

#include <cstddef>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

struct ggml_threadpool;
struct llama_model;
struct llama_context;
struct llama_vocab;

namespace aster {

// The file, in the directory of the data.
inline constexpr const char *kLanguageModelFile = "llm-jp-3-150m.gguf";

// Texts that begin alike, as what the model has to read of them: what several of them have in
// common only once.
struct ReadingPlan {
    struct Token {
        int id = 0;
        int position = 0;
        std::vector<int> texts; // whose it is
        bool asked = false;     // what comes after it is asked for
    };
    size_t same = 0;           // tokens that all of them begin with
    std::vector<Token> tokens; // from `kept` on, each after the one before it
    // Of each text, from `same` on: its tokens, and the one in `tokens` that each comes after.
    struct Step {
        int id = 0;
        size_t after = 0;
    };
    std::vector<std::vector<Step>> steps;
};
// `read`: what the model has read last. As much of that as they all begin with is not in the
// plan, but for the last token before they differ.
ReadingPlan planReading(const std::vector<std::vector<int>> &texts, const std::vector<int> &read);

// How likely texts are between what is on their left and on their right (LanguageModel::score).
using TextScorer = std::function<std::vector<float>(
    const std::string &left, const std::vector<std::string> &texts, const std::string &right,
    const std::function<bool()> &cancelled)>;

class LanguageModel {
public:
    LanguageModel() = default;
    ~LanguageModel();
    LanguageModel(const LanguageModel &) = delete;
    LanguageModel &operator=(const LanguageModel &) = delete;

    // On the CPU. threads: 0: half of the CPUs (up to 16), fewer while others use them.
    bool load(const std::string &path, int threads, std::string *error = nullptr);

    // How likely each of `texts` is between what is on its left and its right (natural
    // logarithms), to compare them: what they all begin with does not count. Empty: that is not
    // known (they are too long, or it was stopped).
    std::vector<float> score(const std::string &left, const std::vector<std::string> &texts,
                             const std::string &right, const std::function<bool()> &cancelled = {});
    // The same as a function, for as long as this is there.
    TextScorer scorer();

    // (For tests.)
    std::vector<int> tokenize(std::string_view text) const { return pieces_.cut(text); }

private:
    Unigram pieces_;
    int begin_ = -1; // the token before every text
    llama_model *model_ = nullptr;
    llama_context *context_ = nullptr;
    const llama_vocab *vocab_ = nullptr;
    ggml_threadpool *pool_ = nullptr;
    int cpus_ = 1, threads_ = 1;
    bool fixedThreads_ = false;
    std::vector<int> read_; // what is in sequence 0 of its KV cache
};

// The logarithm of the sum of e to the power of each of `count` numbers.
float logSumExp(const float *numbers, size_t count);

} // namespace aster
