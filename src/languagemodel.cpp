#include "languagemodel.h"

#include "cpushare.h"
#include "llamacpu.h"
#include "utf8.h"

#include <llama.h>

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <numeric>

namespace aster {

namespace {

constexpr int kMostTexts = 8;
constexpr int kContext = 512;       // tokens
constexpr int kBatch = 60;          // at once: from 64 on llama.cpp computes in another way
                                    // (GGML_FA_TILE_Q), and the same question would get another
                                    // answer, depending on what was read before;
constexpr size_t kAsked = 32;       // and those of which what comes next is asked for (each
                                    // takes as much memory as there are pieces)
constexpr size_t kLeft = 60, kRight = 40; // characters

// As most text has it: letters, digits and signs in half width, and lines that end with \n. (Some
// applications on Windows have \r\n, or only \r.)
std::string usual(std::u32string_view text) {
    std::u32string out;
    for (size_t i = 0; i < text.size(); ++i) {
        const char32_t c = text[i];
        if (c == U'\r') {
            out += i + 1 < text.size() && text[i + 1] == U'\n' ? U"" : U"\n";
        } else {
            out += c >= U'！' && c <= U'～' ? c - 0xFEE0 : c == U'　' ? U' ' : c;
        }
    }
    return toU8(out);
}

} // namespace

ReadingPlan planReading(const std::vector<std::vector<int>> &texts, const std::vector<int> &read) {
    ReadingPlan plan;
    if (texts.empty()) {
        return plan;
    }
    const std::vector<int> &first = texts.front();
    plan.same = first.size();
    for (const auto &text : texts) {
        const auto differs = std::mismatch(text.begin(), text.end(), first.begin(), first.end()).first;
        plan.same = std::min(plan.same, static_cast<size_t>(differs - text.begin()));
    }
    std::vector<int> all(texts.size());
    std::iota(all.begin(), all.end(), 0);
    const size_t kept = std::min(
        static_cast<size_t>(std::mismatch(first.begin(), first.end(), read.begin(), read.end()).first -
                            first.begin()),
        plan.same == 0 ? 0 : plan.same - 1);
    for (size_t i = kept; i < plan.same; ++i) {
        plan.tokens.push_back({first[i], static_cast<int>(i), all, false});
    }
    // Then what comes after that, by how far it is: those that are alike up to there go on
    // together.
    plan.steps.resize(texts.size());
    constexpr size_t kNone = static_cast<size_t>(-1);
    std::vector<size_t> last(texts.size(), plan.tokens.empty() ? kNone : plan.tokens.size() - 1);
    for (size_t at = plan.same;; ++at) {
        const size_t begin = plan.tokens.size();
        for (size_t t = 0; t < texts.size(); ++t) {
            if (at >= texts[t].size() || last[t] == kNone) {
                continue;
            }
            const int id = texts[t][at];
            plan.steps[t].push_back({id, last[t]});
            plan.tokens[last[t]].asked = true;
            // (Nothing is asked about what comes after the last one of a text.)
            if (at + 1 == texts[t].size()) {
                last[t] = kNone;
                continue;
            }
            size_t same = begin;
            while (same < plan.tokens.size() &&
                   (plan.tokens[same].id != id ||
                    plan.steps[static_cast<size_t>(plan.tokens[same].texts.front())].back().after != last[t])) {
                ++same;
            }
            if (same == plan.tokens.size()) {
                plan.tokens.push_back({id, static_cast<int>(at), {}, false});
            }
            plan.tokens[same].texts.push_back(static_cast<int>(t));
            last[t] = same;
        }
        if (plan.tokens.size() == begin) {
            break;
        }
    }
    return plan;
}

// (There are tens of thousands of them for each token, so it is written for the compiler to take
// several at once. The error is less than one in ten thousand.)
float logSumExp(const float *numbers, size_t count) {
    constexpr size_t kTogether = 16;
    float most = -HUGE_VALF;
    for (size_t i = 0; i < count; ++i) {
        most = std::max(most, numbers[i]);
    }
    float sums[kTogether] = {};
    auto add = [&sums, most](const float *from) {
        for (size_t i = 0; i < kTogether; ++i) {
            // 2 to the power of x: of the whole part, in the exponent of a float, and of the rest.
            const float x = std::max((from[i] - most) * 1.44269504f, -60.0f) + 127.0f;
            const auto whole = static_cast<int32_t>(x);
            const float rest = x - static_cast<float>(whole);
            const float part = 1.0f + rest * (0.695976f + rest * (0.224940f + rest * 0.079024f));
            sums[i] += std::bit_cast<float>(whole << 23) * part;
        }
    };
    size_t at = 0;
    for (; at + kTogether <= count; at += kTogether) {
        add(numbers + at);
    }
    if (at < count) {
        float left[kTogether];
        std::fill(std::begin(left), std::end(left), -HUGE_VALF);
        std::copy(numbers + at, numbers + count, left);
        add(left);
    }
    return most + std::log(std::accumulate(std::begin(sums), std::end(sums), 0.0f));
}

LanguageModel::~LanguageModel() {
    if (context_) {
        llama_free(context_);
    }
    if (model_) {
        llama_model_free(model_);
    }
    endThreads(pool_);
}

bool LanguageModel::load(const std::string &path, int threads, std::string *error) {
    auto fails = [error](const std::string &why) {
        if (error) {
            *error = why;
        }
        return false;
    };
    if (const char *needed = missingInProcessor()) {
        return fails(std::string("this processor is too old for the language model (it needs ") + needed + ")");
    }
    readyLlama(false);
    auto options = llama_model_default_params();
    options.n_gpu_layers = 0;
    ggml_backend_dev_t none[] = {nullptr}; // (one that is there would take large batches)
    options.devices = none;
    options.use_extra_bufts = false; // (no second copy of the weights, as it would have on ARM)
    model_ = llama_model_load_from_file(path.c_str(), options);
    if (!model_) {
        return fails("failed to load the language model: " + path);
    }
    vocab_ = llama_model_get_vocab(model_);
    for (int id = 0; id < llama_vocab_n_tokens(vocab_); ++id) {
        const std::string_view piece = llama_vocab_get_text(vocab_, id);
        const auto kind = llama_vocab_get_attr(vocab_, id);
        if (unsigned byte = 0; piece.size() == 6 && std::sscanf(piece.data(), "<0x%2X>", &byte) == 1) {
            pieces_.addByte(static_cast<unsigned char>(byte), id);
        } else if (piece == "<s>") {
            begin_ = id;
        } else if ((kind & (LLAMA_TOKEN_ATTR_CONTROL | LLAMA_TOKEN_ATTR_UNKNOWN)) == 0 && !piece.empty()) {
            pieces_.add(piece, id, llama_vocab_get_score(vocab_, id));
        }
    }
    if (begin_ < 0 || !pieces_.isWhole()) {
        return fails("not a language model for this: " + path);
    }
    cpus_ = cpuCount();
    fixedThreads_ = threads > 0;
    threads_ = fixedThreads_ ? threads : std::clamp(cpus_ / 2, 1, 16);
    auto context = llama_context_default_params();
    context.n_ctx = kContext;
    context.n_batch = context.n_ubatch = kBatch;
    context.n_seq_max = kMostTexts + 1;
    context.n_threads = context.n_threads_batch = threads_;
    context.kv_unified = true;
    context.no_perf = true;
    context_ = llama_init_from_model(model_, context);
    if (!context_) {
        return fails("failed to create the context of the language model");
    }
    pool_ = keepThreads(context_, threads_);
    return true;
}

TextScorer LanguageModel::scorer() {
    return [this](const std::string &left, const std::vector<std::string> &texts,
                  const std::string &right, const std::function<bool()> &cancelled) {
        return score(left, texts, right, cancelled);
    };
}

std::vector<float> LanguageModel::score(const std::string &left, const std::vector<std::string> &texts,
                                        const std::string &right,
                                        const std::function<bool()> &cancelled) {
    if (!context_ || texts.size() < 2 || texts.size() > kMostTexts) {
        return {};
    }
    const Rest after(pool_);
    const std::u32string before = toU32(left), behind = toU32(right);
    // (The space is before every text it was trained with.)
    const std::string around[] = {
        " " + usual(std::u32string_view(before).substr(before.size() - std::min(before.size(), kLeft))),
        usual(std::u32string_view(behind).substr(0, kRight))};
    std::vector<std::vector<int>> all;
    size_t longest = 0;
    for (const auto &text : texts) {
        all.push_back(pieces_.cut(around[0] + usual(toU32(text)) + around[1]));
        all.back().insert(all.back().begin(), begin_);
        longest = std::max(longest, all.back().size());
    }
    const ReadingPlan plan = planReading(all, read_);
    const size_t kept = plan.tokens.empty() ? plan.same : static_cast<size_t>(plan.tokens.front().position);
    if (kept + plan.tokens.size() > kContext || longest > kContext) {
        return {};
    }
    auto *memory = llama_get_memory(context_);
    if (kept == 0) {
        llama_memory_clear(memory, false);
    } else {
        llama_memory_seq_rm(memory, 0, static_cast<llama_pos>(kept), -1);
    }
    read_.resize(std::min(read_.size(), kept));
    for (int s = 1; s <= static_cast<int>(texts.size()); ++s) {
        llama_memory_seq_rm(memory, s, -1, -1);
        if (kept > 0) {
            llama_memory_seq_cp(memory, 0, s, -1, -1);
        }
    }
    if (!fixedThreads_) {
        const int threads = threadsBeside(othersRunning(), cpus_, threads_);
        llama_set_n_threads(context_, threads, threads);
    }
    std::vector<float> scores(texts.size(), 0.0f);
    const int pieces = llama_vocab_n_tokens(vocab_);
    llama_batch batch = llama_batch_init(kBatch, 0, kMostTexts + 1);
    bool read = true;
    for (size_t at = 0; read && at < plan.tokens.size();) {
        if (cancelled && cancelled()) {
            read = false;
            break;
        }
        batch.n_tokens = 0;
        size_t asked = 0, end = at;
        for (; end < plan.tokens.size() && batch.n_tokens < kBatch && asked < kAsked; ++end) {
            const auto &token = plan.tokens[end];
            const int i = batch.n_tokens++;
            batch.token[i] = token.id;
            batch.pos[i] = token.position;
            int n = 0;
            if (static_cast<size_t>(token.position) < plan.same) {
                batch.seq_id[i][n++] = 0;
            }
            for (const int text : token.texts) {
                batch.seq_id[i][n++] = text + 1;
            }
            batch.n_seq_id[i] = n;
            batch.logits[i] = token.asked;
            asked += token.asked ? 1 : 0;
        }
        if (llama_decode(context_, batch) != 0) {
            read = false;
            break;
        }
        std::vector<float> sums(end - at, 0.0f);
        for (size_t t = 0; t < texts.size(); ++t) {
            for (const auto &step : plan.steps[t]) {
                if (step.after < at || step.after >= end) {
                    continue;
                }
                const float *numbers = llama_get_logits_ith(context_, static_cast<int32_t>(step.after - at));
                if (!numbers) {
                    read = false;
                    break;
                }
                float &sum = sums[step.after - at];
                sum = sum == 0.0f ? logSumExp(numbers, static_cast<size_t>(pieces)) : sum;
                scores[t] += numbers[step.id] - sum;
            }
        }
        at = end;
    }
    llama_batch_free(batch);
    if (!read) {
        llama_memory_clear(memory, false);
        read_.clear();
        return {};
    }
    llama_memory_seq_keep(memory, 0);
    read_.assign(all.front().begin(), all.front().begin() + static_cast<std::ptrdiff_t>(plan.same));
    return scores;
}

} // namespace aster
