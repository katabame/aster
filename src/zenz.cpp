#include "zenz.h"

#include "cpushare.h"
#include "gpustate.h"
#include "kana.h"
#include "llamacpu.h"
#include "utf8.h"

#include <llama.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <limits>
#include <numeric>
#include <unordered_set>
#include <utility>

#ifdef _WIN32
#include <windows.h>
#ifdef _MSC_VER
#include <intrin.h>
#endif
#elif defined(ASTER_NEEDS_DOTPROD)
#include <sys/auxv.h>
#endif
#if defined(ASTER_VULKAN) && !defined(_WIN32)
#include <ggml-vulkan.h>
#endif
#ifdef ASTER_THREADPOOL
#include <ggml-cpu.h>
#endif

namespace aster {

namespace {

constexpr char32_t kInputTag = 0xEE00;
constexpr char32_t kOutputTag = 0xEE01;
constexpr char32_t kContextTag = 0xEE02;
constexpr char32_t kProfileTag = 0xEE03;
constexpr char32_t kTopicTag = 0xEE04;
constexpr char32_t kStyleTag = 0xEE05;
constexpr char32_t kPreferenceTag = 0xEE06;

constexpr size_t kMaxConditionLength = 25;
constexpr size_t kMaxLeftContextLength = 40;
constexpr size_t kMaxRightContextLength = 40; // (as azooKey: the start of it)
constexpr char32_t kRightContextTag = 0xEE07;

std::u32string suffix(std::u32string_view s, size_t n) {
    if (s.size() <= n) {
        return std::u32string(s);
    }
    return std::u32string(s.substr(s.size() - n));
}

std::u32string preprocess(std::u32string_view s) {
    std::u32string out;
    out.reserve(s.size());
    for (char32_t c : s) {
        if (c == U' ') {
            out.push_back(U'　');
        } else if (c == U'\n' || c == U'\r') {
            continue;
        } else {
            out.push_back(c);
        }
    }
    return out;
}

// What all tokens are as likely as: the sum of e^(logit - `most`), the largest logit. (Most
// of them are so unlikely that a float has nothing of them all together.)
double sumOfAll(const float *logits, int nVocab, float most) {
    const float least = most - 30.0f;
    double sum = 0.0;
    for (int t = 0; t < nVocab; ++t) {
        if (logits[t] > least) {
            sum += std::exp(static_cast<double>(logits[t] - most));
        }
    }
    return sum;
}

float largest(const float *logits, int nVocab) {
    float most = logits[0];
    for (int t = 1; t < nVocab; ++t) {
        most = std::max(most, logits[t]);
    }
    return most;
}

// log P(the next token is `token`)
float logSoftmax(const float *logits, int nVocab, int token) {
    const float most = largest(logits, nVocab);
    return logits[token] - most - static_cast<float>(std::log(sumOfAll(logits, nVocab, most)));
}

// The tokens from the likeliest on. The first few do nearly always: only then are the
// others put in order, too.
class Likeliest {
public:
    static constexpr int kMost = 512;
    Likeliest(const float *logits, int nVocab) : logits_(logits), ids_(static_cast<size_t>(nVocab)) {
        std::iota(ids_.begin(), ids_.end(), 0);
        sort(kFew);
    }
    int operator[](int index) {
        if (index >= sorted_) {
            sort(kMost);
        }
        return ids_[static_cast<size_t>(index)];
    }

private:
    static constexpr int kFew = 32;
    void sort(int until) {
        const auto end = ids_.begin() + std::min(until, static_cast<int>(ids_.size()));
        std::partial_sort(ids_.begin() + sorted_, end, ids_.end(), [this](int a, int b) {
            return logits_[a] > logits_[b] || (logits_[a] == logits_[b] && a < b);
        });
        sorted_ = static_cast<int>(end - ids_.begin());
    }
    const float *logits_;
    std::vector<int> ids_;
    int sorted_ = 0;
};

void silentLog(ggml_log_level level, const char *text, void *) {
    if (level == GGML_LOG_LEVEL_ERROR) {
        std::fputs(text, stderr);
    }
}

struct Beam {
    std::vector<int> tokens; // generated tokens
    std::string text;        // and what they stand for
    float logProb = 0.0f;
    int seq = 0;             // KV cache sequence holding prompt + tokens[0..n-1)
    int logitsIndex = -1;    // index in the last batch whose logits belong to this beam
};

#if defined(ASTER_NEEDS_DOTPROD) || defined(ASTER_NEEDS_AVX2)
// Whether the processor has what the llama.cpp in here is compiled for. (Without it, it would
// take the application or Fcitx down.)
bool processorFits() {
#if defined(ASTER_NEEDS_AVX2) && defined(_MSC_VER)
    int info[4]; // eax, ebx, ecx, edx
    __cpuid(info, 0);
    if (info[0] < 7) {
        return false;
    }
    __cpuid(info, 1);
    constexpr int kFma = 1 << 12, kSaved = 1 << 27, kF16c = 1 << 29;
    if ((info[2] & kFma) == 0 || (info[2] & kSaved) == 0 || (info[2] & kF16c) == 0 ||
        (_xgetbv(0) & 6) != 6) { // (the system keeps the registers)
        return false;
    }
    __cpuidex(info, 7, 0);
    constexpr int kAvx2 = 1 << 5, kBmi2 = 1 << 8;
    return (info[1] & kAvx2) != 0 && (info[1] & kBmi2) != 0;
#elif defined(ASTER_NEEDS_AVX2)
    return __builtin_cpu_supports("avx2") && __builtin_cpu_supports("fma") &&
           __builtin_cpu_supports("bmi2"); // (all that have these have F16C)
#elif defined(_WIN32)
    constexpr DWORD kDotProduct = 43; // PF_ARM_V82_DP_INSTRUCTIONS_AVAILABLE
    return IsProcessorFeaturePresent(kDotProduct);
#else
    constexpr unsigned long kDotProduct = 1UL << 20; // HWCAP_ASIMDDP
    return (getauxval(AT_HWCAP) & kDotProduct) != 0;
#endif
}

#ifdef ASTER_NEEDS_AVX2
constexpr const char *kNeeded = "AVX2";
#else
constexpr const char *kNeeded = "ARMv8.2 dot products";
#endif
#endif

[[maybe_unused]] constexpr const char *kNoVulkan = "GGML_DISABLE_VULKAN"; // (of llama.cpp)

// Has llama.cpp look for its backends. Merely asking Vulkan for the GPUs loads every
// driver: only for those who want it.
void findBackends([[maybe_unused]] bool gpu) {
    llama_log_set(silentLog, nullptr);
#if defined(ASTER_VULKAN) && defined(_WIN32)
    // (From the system, so that no other is loaded later.)
    if (!gpu || !LoadLibraryExW(L"vulkan-1.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32)) {
        _putenv_s(kNoVulkan, "1");
    }
#elif defined(ASTER_VULKAN)
    // (addVulkan() does it, once it is wanted: Fcitx goes on when the setting is changed.
    // Programs that it starts are not to have the variable.)
    const bool theirs = std::getenv(kNoVulkan) != nullptr;
    if (!theirs) {
        setenv(kNoVulkan, "1", 1);
    }
    ggml_backend_reg_count(); // (they are looked for)
    if (!theirs) {
        unsetenv(kNoVulkan);
    }
#endif
    llama_backend_init();
}

void addVulkan() {
#if defined(ASTER_VULKAN) && !defined(_WIN32)
    if (!ggml_backend_reg_by_name(GGML_VK_NAME) && !std::getenv(kNoVulkan)) {
        if (ggml_backend_reg_t vulkan = ggml_backend_vk_reg()) {
            ggml_backend_register(vulkan);
        }
    }
#endif
}

// The GPU llama.cpp takes: one with its own memory first. Empty: none.
std::string findGpu() {
    std::string integrated;
    for (size_t i = 0; i < ggml_backend_dev_count(); ++i) {
        ggml_backend_dev_t device = ggml_backend_dev_get(i);
        const auto type = ggml_backend_dev_type(device);
        std::string name = ggml_backend_dev_description(device);
        if (name.empty()) {
            name = ggml_backend_dev_name(device);
        }
        if (type == GGML_BACKEND_DEVICE_TYPE_GPU) {
            return name;
        }
        if (type == GGML_BACKEND_DEVICE_TYPE_IGPU && integrated.empty()) {
            integrated = name;
        }
    }
    return integrated;
}

} // namespace

const char *missingInProcessor() {
#if defined(ASTER_NEEDS_DOTPROD) || defined(ASTER_NEEDS_AVX2)
    return processorFits() ? nullptr : kNeeded;
#else
    return nullptr;
#endif
}

void readyLlama(bool gpu) {
    static const bool ready = [gpu] {
        findBackends(gpu);
        return true;
    }();
    (void)ready;
}

ggml_threadpool *keepThreads([[maybe_unused]] llama_context *context, [[maybe_unused]] int threads) {
#ifdef ASTER_THREADPOOL
    auto options = ggml_threadpool_params_default(threads);
    options.paused = true;
    ggml_threadpool *kept = ggml_threadpool_new(&options);
    llama_attach_threadpool(context, kept, nullptr);
    return kept;
#else
    return nullptr;
#endif
}

void endThreads([[maybe_unused]] ggml_threadpool *threads) {
#ifdef ASTER_THREADPOOL
    if (threads) {
        ggml_threadpool_free(threads);
    }
#endif
}

Rest::~Rest() {
#ifdef ASTER_THREADPOOL
    if (threads_) {
        ggml_threadpool_pause(threads_);
    }
#endif
}

Zenz::Zenz() = default;

Zenz::~Zenz() { unload(); }

void Zenz::unload() {
    // (What a driver that failed still has is left to it: to give it back may fail as well.)
    if (ctx_ && !lost_) {
        llama_free(ctx_);
    }
    if (model_ && !lost_) {
        llama_model_free(model_);
    }
    endThreads(pool_);
    ctx_ = nullptr;
    model_ = nullptr;
    pool_ = nullptr;
    lost_ = false;
    gpuName_.clear();
    prompt_.clear();
    answers_.clear();
    quickReading_.clear();
    quickTokens_.clear();
    pieces_.clear();
}

// Models before zenz-v3.2 do not know the right context. (Not by way of
// std::filesystem::path, which takes a std::string for the code page of
// Windows, and throws at some UTF-8.)
bool Zenz::takesRightContext(std::string_view modelPath) {
    const std::string_view name = modelPath.substr(modelPath.find_last_of("/\\") + 1);
    for (const std::string_view old : {"v3.1", "v3-1", "v2", "v1"}) {
        if (name.find(old) != std::string_view::npos) {
            return false;
        }
    }
    return true;
}

bool Zenz::load(const ZenzOptions &options, std::string *error) {
    std::unique_lock lock(mutex_);
    if (const char *needed = missingInProcessor()) {
        unload();
        if (error) {
            *error = std::string("this processor is too old for the model (it needs ") + needed + ")";
        }
        return false;
    }
    readyLlama(options.gpu);

    unload();
    options_ = options;
    rightContext_ = takesRightContext(options.modelPath);
    if (options.gpu) {
        lock.unlock(); // (convert() takes it)
        std::string why;
        if (loadOnGpu(&why)) {
            return true;
        }
        lock.lock();
        unload();
        if (!options.gpuState.empty()) {
            writeGpuState(options.gpuState, {GpuState::Kind::Cpu, why});
        }
    }
    return loadOn(false, error);
}

bool Zenz::goOnWithoutGpu(std::string *error) {
    std::lock_guard lock(mutex_);
    unload();
    if (!options_.gpuState.empty()) {
        writeGpuState(options_.gpuState, {GpuState::Kind::Cpu, kGpuFailed});
    }
    return loadOn(false, error);
}

bool Zenz::loadOnGpu(std::string *why) {
    const std::string &state = options_.gpuState;
    if (!state.empty() && readGpuState(state).unsafe()) {
        *why = kGpuCrashed;
        return false;
    }
    addVulkan();
    const std::string name = findGpu();
    if (name.empty()) {
        *why = kGpuNotFound;
        return false;
    }
    // A driver may take the program down, now or at the first conversion.
    if (!state.empty() && !writeGpuState(state, {GpuState::Kind::Trying, {}})) {
        *why = kGpuUnknown;
        return false;
    }
    *why = kGpuFailed;
    if (!loadOn(true, nullptr)) {
        return false; // (not enough memory on it, say)
    }
    // It also makes the shaders ready, which takes a moment the first time.
    // Any zenz knows this word, so another answer is the GPU's fault.
    const auto found = convert("にほんご", {}, 1);
    if (found.empty() || found.front().text != "日本語") {
        return false;
    }
    gpuName_ = name;
    if (!state.empty()) {
        writeGpuState(state, {GpuState::Kind::Gpu, name});
    }
    return true;
}

namespace {

// llama.cpp computes the attention of so many tokens at once in another way (GGML_FA_TILE_Q).
constexpr size_t kOtherwise = 64;

// Whether the numbers are the same however many tokens, fewer than that, are computed at once:
// not where llama.cpp has the weights in another order, to take four tokens together (repack.cpp:
// all of zenz on ARM, and the types Q4_0 and Q4_K on x86-64).
bool isAlike([[maybe_unused]] const llama_model *model) {
#if defined(__x86_64__) || defined(_M_X64)
    char type[16] = {};
    llama_model_meta_val_str(model, "general.file_type", type, sizeof(type));
    const int of = std::atoi(type);
    return of == LLAMA_FTYPE_MOSTLY_Q5_K_M || of == LLAMA_FTYPE_MOSTLY_Q5_K_S ||
           of == LLAMA_FTYPE_MOSTLY_Q6_K;
#else
    return false;
#endif
}

} // namespace

bool Zenz::loadOn(bool gpu, std::string *error) {
    const ZenzOptions &options = options_;
    auto mparams = llama_model_default_params();
    mparams.n_gpu_layers = gpu ? 999 : 0;
    // Without layers on it, llama.cpp still uses a GPU it found for large
    // batches: not one that just failed, or is not wanted any more.
    ggml_backend_dev_t none[] = {nullptr};
    if (!gpu && (options.gpu || ggml_backend_reg_by_name("Vulkan") != nullptr)) {
        mparams.devices = none;
    }
    // zenz declares a custom pre-tokenizer ("gpt2-small-japanese-char") that
    // only azooKey's llama.cpp fork knows. Its BPE merges never cross
    // character boundaries, so the stock GPT-2 pre-tokenizer yields the same
    // tokens. Override it so that upstream llama.cpp can load the model.
    llama_model_kv_override overrides[2] = {};
    overrides[0].tag = LLAMA_KV_OVERRIDE_TYPE_STR;
    std::snprintf(overrides[0].key, sizeof(overrides[0].key), "tokenizer.ggml.pre");
    std::snprintf(overrides[0].val_str, sizeof(overrides[0].val_str), "default");
    overrides[1].key[0] = '\0'; // terminator
    mparams.kv_overrides = overrides;
    model_ = llama_model_load_from_file(options.modelPath.c_str(), mparams);
    if (!model_) {
        if (error) {
            *error = "failed to load model: " + options.modelPath;
        }
        return false;
    }
    vocab_ = llama_model_get_vocab(model_);

    onGpu_ = gpu;
    nSeq_ = 2 * options.beamWidth + 1;
    cpus_ = cpuCount();
    threads_ = options.threads > 0 ? options.threads : std::clamp(cpus_ / 2, 1, 16);
    auto cparams = llama_context_default_params();
    cparams.n_ctx = options.nCtx;
    cparams.n_batch = options.nCtx;
    cparams.n_ubatch = options.nCtx;
    cparams.n_seq_max = nSeq_;
    cparams.n_threads = threads_;
    cparams.n_threads_batch = threads_;
    cparams.kv_unified = true;
    cparams.no_perf = true;
    ctx_ = llama_init_from_model(model_, cparams);
    if (!ctx_) {
        if (error) {
            *error = "failed to create llama context";
        }
        llama_model_free(model_);
        model_ = nullptr;
        return false;
    }
    pool_ = gpu ? nullptr : keepThreads(ctx_, threads_);
    pieces_.resize(static_cast<size_t>(llama_vocab_n_tokens(vocab_)));
    for (size_t t = 0; t < pieces_.size(); ++t) {
        char piece[256]; // (nothing for a control token)
        const int size = llama_token_to_piece(vocab_, static_cast<llama_token>(t), piece,
                                              static_cast<int32_t>(sizeof(piece)), 0, false);
        pieces_[t].assign(piece, static_cast<size_t>(std::max(size, 0)));
    }
    ends_.clear();
    for (llama_token t = 0; t < llama_vocab_n_tokens(vocab_); ++t) {
        if (t == llama_vocab_eos(vocab_) || llama_vocab_is_eog(vocab_, t)) {
            ends_.push_back(t);
        }
    }
    alike_ = !gpu && isAlike(model_);
    kana_.clear();
    for (size_t t = 0; t < pieces_.size(); ++t) {
        const std::u32string kana =
            pieces_[t].size() == 3 ? katakanaToHiragana(toU32(pieces_[t])) : std::u32string();
        if (kana.size() == 1 && ((kana[0] >= U'ぁ' && kana[0] <= U'ゔ') || kana[0] == U'ー')) {
            kana_.emplace_back(static_cast<int>(t), kana[0]);
        }
    }
    return true;
}

std::string Zenz::buildPrompt(const std::string &reading,
                              const ZenzCondition &condition,
                              bool withOutputTag) {
    std::u32string prompt;
    auto addCondition = [&prompt](char32_t tag, const std::string &value) {
        if (value.empty()) {
            return;
        }
        prompt.push_back(tag);
        prompt += suffix(preprocess(toU32(value)), kMaxConditionLength);
    };
    addCondition(kProfileTag, condition.profile);
    addCondition(kTopicTag, condition.topic);
    addCondition(kStyleTag, condition.style);
    addCondition(kPreferenceTag, condition.preference);
    if (!condition.leftContext.empty()) {
        auto ctx = suffix(preprocess(toU32(condition.leftContext)), kMaxLeftContextLength);
        if (!ctx.empty()) {
            prompt.push_back(kContextTag);
            prompt += ctx;
        }
    }
    if (!condition.rightContext.empty()) {
        auto ctx = preprocess(toU32(condition.rightContext));
        ctx.resize(std::min(ctx.size(), kMaxRightContextLength));
        if (!ctx.empty()) {
            prompt.push_back(kRightContextTag);
            prompt += ctx;
        }
    }
    prompt.push_back(kInputTag);
    prompt += normalizeForZenz(toU32(reading));
    if (withOutputTag) {
        prompt.push_back(kOutputTag);
    }
    return toU8(prompt);
}

std::string Zenz::promptFor(const std::string &reading, const ZenzCondition &condition,
                            bool withOutputTag) const {
    if (condition.rightContext.empty() || rightContext_) {
        return buildPrompt(reading, condition, withOutputTag);
    }
    ZenzCondition without = condition;
    without.rightContext.clear(); // (a tag the model was not trained with)
    return buildPrompt(reading, without, withOutputTag);
}

// With `addSpecial`, starts with the BOS token only if the model says so. zenz
// was trained without one, and its "BOS" is the padding token: forcing it on
// the prompt makes the output much worse (宿代を忘れた for しゅくだいをわすれた).
std::vector<int> Zenz::tokenize(const std::string &text, bool addSpecial) const {
    std::vector<llama_token> tokens(text.size() + 8);
    int n = llama_tokenize(vocab_, text.data(), static_cast<int32_t>(text.size()),
                           tokens.data(), static_cast<int32_t>(tokens.size()),
                           addSpecial, false);
    if (n < 0) {
        tokens.resize(-n);
        n = llama_tokenize(vocab_, text.data(), static_cast<int32_t>(text.size()),
                           tokens.data(), static_cast<int32_t>(tokens.size()),
                           addSpecial, false);
    }
    tokens.resize(std::max(n, 0));
    return {tokens.begin(), tokens.end()};
}

bool Zenz::decodeBatch(const std::vector<int> &tokens,
                       const std::vector<int> &positions,
                       const std::vector<int> &seqIds,
                       const std::vector<bool> &wantLogits, size_t shared) {
    // llama_decode aborts the process (GGML_ASSERT) on a batch larger than
    // n_batch, which is n_ctx here.
    if (tokens.empty() || static_cast<int>(tokens.size()) > options_.nCtx) {
        return false;
    }
    llama_batch batch = llama_batch_init(static_cast<int32_t>(tokens.size()), 0, 2);
    for (size_t i = 0; i < tokens.size(); ++i) {
        batch.token[i] = tokens[i];
        batch.pos[i] = positions[i];
        batch.n_seq_id[i] = i < shared ? 2 : 1;
        batch.seq_id[i][0] = seqIds[i];
        batch.seq_id[i][1] = 1;
        batch.logits[i] = wantLogits[i];
    }
    batch.n_tokens = static_cast<int32_t>(tokens.size());
    if (options_.threads <= 0) {
        const int threads = threadsBeside(othersRunning(), cpus_, threads_);
        llama_set_n_threads(ctx_, threads, threads);
    }
    int ret = -1;
    try {
        ret = llama_decode(ctx_, batch);
        if (ret == 0 && onGpu_) {
            llama_synchronize(ctx_); // (only then is it known whether it went well)
        }
    } catch (const std::exception &) { // of Vulkan: the GPU was reset, or is gone
        ret = -2;
    }
    lost_ = lost_ || (onGpu_ && ret < -1);
    llama_batch_free(batch);
    return ret == 0;
}

bool Zenz::readPrompt(const std::vector<int> &prompt, bool on, const std::vector<int> &draft,
                      int *drafted) {
    if (drafted) {
        *drafted = -1;
    }
    if (prompt.empty()) {
        return false;
    }
    if (asWhole_ && prompt == prompt_) {
        return true;
    }
    // How a number is rounded depends on what is computed with it, and that is enough to
    // change which of two candidates comes first. So a prompt is always read in the same parts,
    // each short enough to be computed in the one way, and what is there already is kept up to
    // where four tokens were taken together (isAlike: up to where it differs). A GPU rounds in
    // another way for any other number of them, and reads it as a whole.
    constexpr size_t kTogether = 4, kPart = kOtherwise - kTogether;
    const size_t part = onGpu_ ? prompt.size() : kPart;
    const auto differs =
        std::mismatch(prompt.begin(), prompt.end(), prompt_.begin(), prompt_.end()).first;
    size_t same = std::min(static_cast<size_t>(differs - prompt.begin()),
                           prompt.size() - 1); // (what comes after the last one is asked for)
    if (!on) {
        same = onGpu_ ? 0 : std::min(same, sure_);
        same = alike_ ? same : same / kTogether * kTogether;
    }
    auto *mem = llama_get_memory(ctx_);
    // (Without its data, which takes as long as a token: nothing looks at it.)
    if (same == 0) {
        llama_memory_clear(mem, false);
    } else {
        llama_memory_seq_rm(mem, 0, static_cast<llama_pos>(same), -1);
    }
    prompt_.clear();
    const float *next = nullptr;
    for (size_t at = same; at < prompt.size();) {
        const size_t end = std::min(prompt.size(), at + part);
        std::vector<int> tokens(prompt.begin() + static_cast<std::ptrdiff_t>(at),
                                prompt.begin() + static_cast<std::ptrdiff_t>(end));
        std::vector<int> sequences(tokens.size(), 0);
        std::vector<bool> logits(tokens.size(), false);
        logits.back() = end == prompt.size();
        const size_t own = tokens.size();
        const bool along = drafted && alike_ && !onGpu_ && !draft.empty() && end == prompt.size() &&
                           own + draft.size() < kOtherwise;
        if (along) {
            llama_memory_seq_rm(mem, 1, -1, -1);
            if (at > 0) {
                llama_memory_seq_cp(mem, 0, 1, -1, -1);
            }
            tokens.insert(tokens.end(), draft.begin(), draft.end());
            sequences.resize(tokens.size(), 1);
            logits.resize(tokens.size(), true);
            *drafted = static_cast<int>(own);
        }
        std::vector<int> positions(tokens.size());
        std::iota(positions.begin(), positions.end(), static_cast<int>(at));
        if (!decodeBatch(tokens, positions, sequences, logits, along ? own : 0)) {
            llama_memory_clear(mem, false);
            return false;
        }
        next = end == prompt.size() ? llama_get_logits_ith(ctx_, static_cast<int>(own) - 1) : nullptr;
        at = end;
    }
    if (!next) {
        llama_memory_clear(mem, false);
        return false;
    }
    promptLogits_.assign(next, next + llama_vocab_n_tokens(vocab_));
    prompt_ = prompt;
    asWhole_ = !on || alike_;
    if (alike_) {
        sure_ = prompt.size();
    } else if (on) {
        sure_ = std::min(sure_, same);
    } else {
        sure_ = onGpu_ ? 0 : prompt.size() / kTogether * kTogether;
    }
    return true;
}

// The model ends its output with an end-of-generation token that is not always the EOS token
// (zenz-v3 writes token 3): the end counts with all of them.
float Zenz::logEnd(const float *logits) const {
    const int nVocab = llama_vocab_n_tokens(vocab_);
    const float most = largest(logits, nVocab);
    double end = 0.0;
    for (const int t : ends_) {
        end += std::exp(static_cast<double>(logits[t] - most));
    }
    return static_cast<float>(std::log(end / sumOfAll(logits, nVocab, most)));
}

void Zenz::keepPrompt() { llama_memory_seq_keep(llama_get_memory(ctx_), 0); }

Zenz::Answers &Zenz::answersFor(const std::string &prompt, const std::string &reading, int beams) {
    constexpr size_t kLatest = 16;
    const auto known = std::find_if(answers_.begin(), answers_.end(), [&](const Answers &a) {
        return a.prompt == prompt && a.reading == reading && a.beams == beams;
    });
    if (known != answers_.end()) {
        std::rotate(answers_.begin(), known, known + 1);
    } else {
        answers_.push_front({prompt, reading, beams, 0, {}, {}});
        answers_.resize(std::min(answers_.size(), kLatest));
    }
    return answers_.front();
}

namespace {

// What the model may write for a reading: text that fits it.
class Allowed {
public:
    explicit Allowed(std::u32string reading)
        : reading_(std::move(reading)),
          // Emoji are offered apart from the conversions: only those the user typed
          // (by a shortcode) belong in the output.
          emojiTyped_(std::any_of(reading_.begin(), reading_.end(), isEmoji)),
          restoreSpaces_(reading_.find(U' ') != std::u32string::npos &&
                         reading_.find(U'　') == std::u32string::npos) {}

    // Whether it may begin like this (the last character may not be whole yet).
    bool begins(const std::string &partial) const {
        const auto state = checkUtf8(partial);
        if (state == Utf8State::Invalid) {
            return false;
        }
        // A partial character that can only become an emoji (F0 9F ...).
        if (char32_t lo, hi; !emojiTyped_ && state == Utf8State::IncompleteTail &&
                             incompleteTailRange(partial, &lo, &hi) && isEmoji(lo) && isEmoji(hi)) {
            return false;
        }
        const auto partial32 = toU32(partial);
        return std::none_of(partial32.begin(), partial32.end(),
                            [this](char32_t c) {
                                return isEmoji(c) && reading_.find(c) == std::u32string::npos;
                            }) &&
               alignsWithReading(partial32, reading_, false);
    }
    bool isWhole(const std::string &text) const {
        const auto u32 = toU32(text);
        const bool hasTag = std::any_of(u32.begin(), u32.end(),
                                        [](char32_t c) { return c >= 0xEE00 && c <= 0xEEFF; });
        return !text.empty() && !hasTag && checkUtf8(text) == Utf8State::Valid &&
               alignsWithReading(u32, reading_, true);
    }
    // zenz sees spaces as U+3000: gives back what was typed.
    std::string asTyped(const std::string &text) const {
        if (!restoreSpaces_) {
            return text;
        }
        std::u32string fixed = toU32(text);
        std::replace(fixed.begin(), fixed.end(), U'　', U' ');
        return toU8(fixed);
    }

private:
    std::u32string reading_;
    bool emojiTyped_, restoreSpaces_;
};

int mostTokens(size_t kana) { return std::max(8, static_cast<int>(kana) * 2 + 4); }

} // namespace

std::vector<ZenzCandidate> Zenz::convertQuickly(const std::string &reading,
                                                const ZenzCondition &condition,
                                                const std::function<bool()> &cancelled,
                                                const std::vector<std::string> &others,
                                                std::vector<float> *atMost) {
    std::lock_guard lock(mutex_);
    if (atMost) {
        atMost->assign(others.size(), 0.0f);
    }
    if (!ctx_ || lost_ || reading.empty()) {
        return {};
    }
    const Rest after(pool_);
    const std::vector<int> prompt = tokenize(promptFor(reading, condition), true);
    const std::u32string kana = toU32(reading);
    const Allowed allowed(kana);
    const int most = mostTokens(kana.size());
    const int promptLength = static_cast<int>(prompt.size());
    if (promptLength + most >= options_.nCtx) {
        return {};
    }

    // The draft: what was written last, if that was for about the same.
    std::vector<int> draft;
    const size_t same = static_cast<size_t>(
        std::mismatch(kana.begin(), kana.end(), quickReading_.begin(), quickReading_.end()).first -
        kana.begin());
    if (same >= 2 && same + 3 >= quickReading_.size()) {
        draft = quickTokens_;
        draft.resize(std::min(draft.size(), static_cast<size_t>(most)));
    }
    auto read = [&](const std::vector<int> &tokens, int at) {
        std::vector<int> positions(tokens.size());
        std::iota(positions.begin(), positions.end(), promptLength + at);
        return decodeBatch(tokens, positions, std::vector<int>(tokens.size(), 1),
                           std::vector<bool>(tokens.size(), true));
    };
    int drafted = -1; // where it is in what was read last
    if (!readPrompt(prompt, false, draft, &drafted)) {
        return {};
    }
    auto *mem = llama_get_memory(ctx_);
    const int nVocab = llama_vocab_n_tokens(vocab_);
    if (drafted < 0) {
        llama_memory_seq_rm(mem, 1, -1, -1);
        llama_memory_seq_cp(mem, 0, 1, -1, -1);
        if (!draft.empty() && !read(draft, 0)) {
            keepPrompt();
            return {};
        }
        drafted = 0;
    }

    // The others that begin with what is written. Once one of them goes another way, it is no
    // likelier than all up to there.
    std::vector<std::pair<size_t, std::vector<int>>> along;
    for (size_t i = 0; atMost && i < others.size(); ++i) {
        along.emplace_back(i, tokenize(others[i], false));
    }
    std::vector<ZenzCandidate> found;
    std::vector<int> written;
    std::string text;
    float logProb = 0.0f;
    size_t kept = draft.size(); // as much of the draft as may still be what is written
    const float *logits = promptLogits_.data();
    while (logits && static_cast<int>(written.size()) < most && !(cancelled && cancelled())) {
        const float largestOne = largest(logits, nVocab);
        const float logSum =
            largestOne + static_cast<float>(std::log(sumOfAll(logits, nVocab, largestOne)));
        Likeliest likeliest(logits, nVocab);
        int next = -1;
        const float before = logProb;
        for (int i = 0; i < std::min(Likeliest::kMost, nVocab) && next < 0 && found.empty(); ++i) {
            const int token = likeliest[i];
            if (llama_vocab_is_eog(vocab_, token) || token == llama_vocab_eos(vocab_)) {
                if (allowed.isWhole(text)) {
                    found.push_back({allowed.asTyped(text), logProb + logits[token] - logSum});
                }
            } else if (!llama_vocab_is_control(vocab_, token) &&
                       allowed.begins(text + pieces_[static_cast<size_t>(token)])) {
                next = token;
                logProb += logits[token] - logSum;
            }
        }
        const size_t at = written.size();
        std::erase_if(along, [&](const auto &other) {
            const auto &[i, tokens] = other;
            if (at < tokens.size() && tokens[at] == next) {
                return false;
            }
            (*atMost)[i] = before + (at < tokens.size() ? logits[tokens[at]] - logSum : logEnd(logits));
            return true;
        });
        if (next < 0) {
            break;
        }
        written.push_back(next);
        text += pieces_[static_cast<size_t>(next)];
        if (at < kept && draft[at] == next) {
            logits = llama_get_logits_ith(ctx_, drafted + static_cast<int>(at));
            continue;
        }
        if (at < kept) { // (from here on it is another text)
            llama_memory_seq_rm(mem, 1, promptLength + static_cast<int>(at), -1);
            kept = at;
        }
        logits = read({next}, static_cast<int>(at)) ? llama_get_logits_ith(ctx_, 0) : nullptr;
    }
    keepPrompt();
    if (!found.empty()) {
        quickReading_ = kana;
        quickTokens_ = std::move(written);
    }
    return found;
}

std::vector<ZenzCandidate> Zenz::convert(const std::string &reading,
                                         const ZenzCondition &condition,
                                         int maxCandidates,
                                         const std::function<bool()> &cancelled, int beams) {
    std::lock_guard lock(mutex_);
    std::vector<ZenzCandidate> results;
    if (!ctx_ || lost_ || reading.empty() || maxCandidates <= 0) {
        return results;
    }
    const Rest after(pool_);

    const std::string prompt = promptFor(reading, condition);
    const auto most = static_cast<size_t>(maxCandidates);
    const int widest = std::max(options_.beamWidth, 1);
    const int beamWidth = beams > 0 ? std::min(beams, widest) : widest;
    Answers &known = answersFor(prompt, reading, beamWidth < widest ? beamWidth : 0);
    // (There are no more than those that were found, if it was asked for more.)
    if (known.asked >= most || known.candidates.size() < known.asked) {
        results = known.candidates;
        results.resize(std::min(results.size(), most));
        return results;
    }
    const std::vector<int> promptTokens = tokenize(prompt, true);

    const std::u32string readingKana = toU32(reading);
    const Allowed allowed(readingKana);
    const int maxNewTokens = mostTokens(readingKana.size());
    if (static_cast<int>(promptTokens.size()) + maxNewTokens >= options_.nCtx) {
        return results;
    }

    if (!readPrompt(promptTokens)) {
        return results;
    }
    auto *mem = llama_get_memory(ctx_);

    const llama_token eos = llama_vocab_eos(vocab_);
    const int nVocab = llama_vocab_n_tokens(vocab_);
    const int promptLength = static_cast<int>(promptTokens.size());

    std::vector<Beam> now(1); // (the prompt, in sequence 0)
    int bank = 0; // alternates between sequence id ranges [1, B] and [B+1, 2B]

    std::unordered_set<std::string> seen;

    struct Expansion {
        int parent;
        int token;
        float logProb;
    };

    bool finished = true;
    for (int step = 0; step < maxNewTokens && !now.empty(); ++step) {
        if (cancelled && cancelled()) {
            finished = false;
            break;
        }
        std::vector<Expansion> expansions;
        for (int b = 0; b < static_cast<int>(now.size()); ++b) {
            const float *logits = step == 0 ? promptLogits_.data()
                                            : llama_get_logits_ith(ctx_, now[b].logitsIndex);
            if (!logits) {
                continue;
            }
            const float most = largest(logits, nVocab);
            const float logSum =
                most + static_cast<float>(std::log(sumOfAll(logits, nVocab, most)));
            // Take the most likely tokens whose text stays consistent with
            // the reading (constrained decoding). Look further down the list than
            // the beam width: the model may put most of its mass on outputs we
            // reject (e.g. emoji for えもじ).
            Likeliest likeliest(logits, nVocab);
            const int k = std::min(Likeliest::kMost, nVocab);
            int accepted = 0;
            for (int i = 0; i < k && accepted <= beamWidth; ++i) {
                const int token = likeliest[i];
                const float lp = now[b].logProb + logits[token] - logSum;
                if (token == eos || llama_vocab_is_eog(vocab_, token)) {
                    expansions.push_back({b, token, lp});
                    ++accepted;
                    continue;
                }
                if (llama_vocab_is_control(vocab_, token)) {
                    continue;
                }
                if (!allowed.begins(now[b].text + pieces_[static_cast<size_t>(token)])) {
                    continue;
                }
                expansions.push_back({b, token, lp});
                ++accepted;
            }
        }
        std::sort(expansions.begin(), expansions.end(),
                  [](const Expansion &a, const Expansion &c) { return a.logProb > c.logProb; });

        std::vector<Beam> next;
        const int seqBase = 1 + bank * beamWidth;
        for (const auto &e : expansions) {
            if (static_cast<int>(next.size()) >= beamWidth) {
                break;
            }
            // Once we have enough finished hypotheses, stop extending beams that
            // can no longer beat the worst of them.
            if (static_cast<int>(results.size()) >= maxCandidates &&
                e.logProb < results.back().logProb) {
                break;
            }
            const Beam &parent = now[e.parent];
            if (e.token == eos || llama_vocab_is_eog(vocab_, e.token)) {
                if (allowed.isWhole(parent.text) && seen.insert(parent.text).second) {
                    results.push_back({allowed.asTyped(parent.text), e.logProb});
                    std::sort(results.begin(), results.end(),
                              [](const ZenzCandidate &a, const ZenzCandidate &c) {
                                  return a.logProb > c.logProb;
                              });
                    if (static_cast<int>(results.size()) > maxCandidates) {
                        results.pop_back();
                    }
                }
                continue;
            }
            Beam child;
            child.tokens = parent.tokens;
            child.tokens.push_back(e.token);
            child.text = parent.text + pieces_[static_cast<size_t>(e.token)];
            child.logProb = e.logProb;
            child.seq = seqBase + static_cast<int>(next.size());
            // Record the parent's sequence for copying below.
            child.logitsIndex = parent.seq;
            next.push_back(std::move(child));
        }
        if (next.empty()) {
            break;
        }

        // Copy the parents' KV cache into the new beams' sequences, then
        // evaluate each new token.
        for (auto &child : next) {
            llama_memory_seq_rm(mem, child.seq, -1, -1);
            llama_memory_seq_cp(mem, child.logitsIndex, child.seq, -1, -1);
        }
        // Drop the sequences of the previous bank.
        const int oldBase = 1 + (1 - bank) * beamWidth;
        for (int s = oldBase; s < oldBase + beamWidth; ++s) {
            llama_memory_seq_rm(mem, s, -1, -1);
        }

        std::vector<int> toks, pos, seq;
        std::vector<bool> logits;
        for (auto &child : next) {
            toks.push_back(child.tokens.back());
            pos.push_back(promptLength + static_cast<int>(child.tokens.size()) - 1);
            seq.push_back(child.seq);
            logits.push_back(true);
        }
        if (!decodeBatch(toks, pos, seq, logits)) {
            finished = false;
            break;
        }
        for (size_t i = 0; i < next.size(); ++i) {
            next[i].logitsIndex = static_cast<int>(i);
        }
        now = std::move(next);
        bank = 1 - bank;
    }

    keepPrompt();
    if (finished) {
        known.asked = most;
        known.candidates = results;
    }
    return results;
}

std::vector<Zenz::Next> Zenz::predictNext(const ZenzCondition &condition, int count,
                                          int maxChars, float minFirst, float minProbability,
                                          const std::function<bool()> &cancelled) {
    std::lock_guard lock(mutex_);
    if (!ctx_ || lost_ || condition.leftContext.empty() || count <= 0 || maxChars <= 0) {
        return {};
    }
    const Rest after(pool_);
    const std::vector<int> prompt = tokenize(promptFor("", condition, false), true);
    if (static_cast<int>(prompt.size()) + count * maxChars >= options_.nCtx || count >= nSeq_) {
        return {};
    }
    if (!readPrompt(prompt)) {
        return {};
    }
    auto *mem = llama_get_memory(ctx_);
    const int n = static_cast<int>(prompt.size());
    const int nVocab = llama_vocab_n_tokens(vocab_);
    // The kana a token stands for (empty: something else).
    auto kanaOf = [this](int token) {
        std::u32string piece;
        if (!llama_vocab_is_eog(vocab_, token) && !llama_vocab_is_control(vocab_, token)) {
            piece = toU32(pieces_[static_cast<size_t>(token)]);
        }
        const bool kana = std::all_of(piece.begin(), piece.end(), [](char32_t c) {
            return (c >= U'ァ' && c <= U'ヶ') || c == U'ー';
        });
        return kana ? piece : std::u32string();
    };
    auto probabilities = [&](const float *logits) {
        std::vector<std::pair<float, int>> out;
        if (!logits) {
            return out;
        }
        const float most = largest(logits, nVocab);
        const double sum = sumOfAll(logits, nVocab, most);
        for (int t = 0; t < nVocab; ++t) {
            const auto p = static_cast<float>(std::exp(static_cast<double>(logits[t] - most)) / sum);
            if (p >= std::min(minFirst, minProbability)) {
                out.emplace_back(p, t);
            }
        }
        std::sort(out.rbegin(), out.rend());
        return out;
    };
    std::vector<Next> found;
    std::vector<int> tokens;
    std::vector<std::u32string> readings;
    for (const auto &[p, token] : probabilities(promptLogits_.data())) {
        if (p < minFirst || static_cast<int>(found.size()) == count) {
            break;
        }
        if (auto kana = kanaOf(token); !kana.empty()) {
            found.push_back({"", p});
            tokens.push_back(token);
            readings.push_back(std::move(kana));
        }
    }
    for (size_t i = 0; i < found.size(); ++i) {
        const int seq = static_cast<int>(i) + 1;
        llama_memory_seq_cp(mem, 0, seq, -1, -1);
        int token = tokens[i], position = n;
        bool ended = false; // (not cut short in the middle of a word)
        while (static_cast<int>(readings[i].size()) < maxChars) {
            if ((cancelled && cancelled()) || !decodeBatch({token}, {position++}, {seq}, {true})) {
                break;
            }
            const auto next = probabilities(llama_get_logits_ith(ctx_, 0));
            ended = next.empty() || next[0].first < minProbability;
            if (ended) {
                break;
            }
            token = next[0].second;
            const auto kana = kanaOf(token);
            ended = kana.empty();
            if (ended) {
                break;
            }
            readings[i] += kana;
            found[i].probability *= next[0].first;
        }
        if (ended) {
            found[i].reading = toU8(katakanaToHiragana(readings[i]));
        }
    }
    std::erase_if(found, [](const Next &next) { return next.reading.empty(); });
    keepPrompt();
    return found;
}

std::string Zenz::predictReading(const std::string &reading, const ZenzCondition &condition,
                                 int maxChars, float minProbability,
                                 const std::function<bool()> &cancelled) {
    std::lock_guard lock(mutex_);
    if (!ctx_ || lost_ || reading.empty() || maxChars <= 0) {
        return {};
    }
    const Rest after(pool_);
    std::vector<int> tokens = tokenize(promptFor(reading, condition, false), true);
    if (static_cast<int>(tokens.size()) + maxChars >= options_.nCtx) {
        return {};
    }

    const int nVocab = llama_vocab_n_tokens(vocab_);
    std::u32string predicted;
    while (static_cast<int>(predicted.size()) < maxChars) {
        // (What was predicted is a part of the reading for the conversion of it.)
        if ((cancelled && cancelled()) || !readPrompt(tokens, !predicted.empty())) {
            break;
        }
        const float *logits = promptLogits_.data();
        const int best = static_cast<int>(std::max_element(logits, logits + nVocab) - logits);
        const double probability = 1.0 / sumOfAll(logits, nVocab, logits[best]);
        if (probability < minProbability || llama_vocab_is_eog(vocab_, best) ||
            llama_vocab_is_control(vocab_, best)) {
            break;
        }
        const auto piece = toU32(pieces_[static_cast<size_t>(best)]);
        // Only katakana continues the reading; anything else (the output tag,
        // punctuation, ...) ends the prediction.
        const bool kana = !piece.empty() && std::all_of(piece.begin(), piece.end(), [](char32_t c) {
            return (c >= U'ァ' && c <= U'ヶ') || c == U'ー';
        });
        if (!kana) {
            break;
        }
        predicted += piece;
        tokens.push_back(best);
    }
    return toU8(katakanaToHiragana(predicted));
}

namespace {

// Adds the log probability of a token, which stands for `piece`, to those of the
// characters of a text. (A rare kanji is made of several tokens, others may hold
// several.)
void addToken(std::vector<float> &characters, const std::string &piece, float score) {
    const auto starts = std::count_if(piece.begin(), piece.end(), [](char c) {
        return (static_cast<unsigned char>(c) & 0xC0) != 0x80;
    });
    if (starts == 0 && !characters.empty()) {
        characters.back() += score;
        return;
    }
    characters.push_back(score);
    characters.insert(characters.end(), static_cast<size_t>(std::max<std::ptrdiff_t>(starts, 1) - 1),
                      0.0f);
}

} // namespace

std::vector<float> Zenz::score(const std::string &reading, const ZenzCondition &condition,
                               const std::vector<std::string> &candidates,
                               const std::function<bool()> &cancelled,
                               std::vector<std::vector<float>> *characters) {
    return scoreAfter(reading, false, condition, candidates, cancelled, characters);
}

std::vector<float> Zenz::scoreReadings(const std::string &text, const ZenzCondition &condition,
                                       const std::vector<std::string> &readings,
                                       const std::function<bool()> &cancelled) {
    // The model is trained with the reading, a tag and the text after each other: it knows
    // how likely all of that is.
    const std::string written = toU8(std::u32string(1, kOutputTag) + preprocess(toU32(text)));
    std::vector<std::string> whole;
    for (const auto &reading : readings) {
        whole.push_back(toU8(normalizeForZenz(toU32(reading))) + written);
    }
    return scoreAfter("", true, condition, whole, cancelled, nullptr);
}

std::vector<float> Zenz::scoreTyped(const ZenzCondition &condition,
                                    const std::vector<std::string> &readings, bool whole,
                                    const std::function<bool()> &cancelled) {
    // What they all begin with is read only once.
    std::vector<std::u32string> texts;
    for (const auto &reading : readings) {
        texts.push_back(normalizeForZenz(toU32(reading)));
        if (whole || texts.back().empty()) {
            texts.back() += kOutputTag;
        }
    }
    size_t same = texts.empty() ? 0 : texts.front().size() - 1;
    for (const auto &text : texts) {
        const auto differs = std::mismatch(text.begin(), text.end() - 1, texts.front().begin(),
                                           texts.front().end() - 1).first;
        same = std::min(same, static_cast<size_t>(differs - text.begin()));
    }
    std::vector<std::string> rest;
    for (const auto &text : texts) {
        rest.push_back(toU8(std::u32string_view(text).substr(same)));
    }
    // (What would come after the end of the reading does not count.)
    std::vector<std::vector<float>> characters;
    auto scores = scoreAfter(texts.empty() ? "" : toU8(std::u32string_view(texts.front()).substr(0, same)),
                             true, condition, rest, cancelled, &characters);
    for (size_t i = 0; i < scores.size() && i < characters.size(); ++i) {
        if (std::isfinite(scores[i])) {
            scores[i] = std::accumulate(characters[i].begin(), characters[i].end(), 0.0f);
        }
    }
    return scores;
}

std::vector<float> Zenz::scoreAfter(const std::string &reading, bool openReading,
                                    const ZenzCondition &condition,
                                    const std::vector<std::string> &candidates,
                                    const std::function<bool()> &cancelled,
                                    std::vector<std::vector<float>> *characters) {
    std::lock_guard lock(mutex_);
    const float none = -std::numeric_limits<float>::infinity();
    std::vector<float> scores(candidates.size(), none);
    std::vector<std::vector<float>> ofCharacters(candidates.size());
    if (characters) {
        *characters = ofCharacters;
    }
    if (!ctx_ || lost_ || candidates.empty()) {
        return scores;
    }
    const Rest after(pool_);
    const std::string asked = promptFor(reading, condition, !openReading);
    auto &known = answersFor(asked, reading).scores;
    if (const auto found = std::find_if(known.begin(), known.end(),
                                        [&](const Scores &s) { return s.texts == candidates; });
        found != known.end()) {
        if (characters) {
            *characters = found->characters;
        }
        return found->logProbs;
    }
    const std::vector<int> prompt = tokenize(asked, true);
    const int promptLength = static_cast<int>(prompt.size());
    if (promptLength >= options_.nCtx) {
        return scores;
    }
    const int nVocab = llama_vocab_n_tokens(vocab_);
    if (!readPrompt(prompt)) {
        return scores;
    }
    auto *mem = llama_get_memory(ctx_);
    // Evaluate candidates in groups, one KV sequence each (copied from the
    // prompt in sequence 0). A group's tokens share the KV cache with the
    // prompt (the cache is unified), so they must fit in what it leaves.
    const int maxGroup = std::max(1, nSeq_ - 1);
    const int room = options_.nCtx - promptLength;
    std::vector<std::vector<int>> allTokens(candidates.size());
    for (size_t c = 0; c < candidates.size(); ++c) {
        allTokens[c] = tokenize(candidates[c], false);
    }
    size_t start = 0;
    bool finished = true;
    while (start < candidates.size()) {
        if (cancelled && cancelled()) {
            finished = false;
            break;
        }
        // Candidates that do not fit alone get no score.
        size_t end = start;
        int used = 0;
        while (end < candidates.size() && static_cast<int>(end - start) < maxGroup) {
            const int size = static_cast<int>(allTokens[end].size());
            // (Nor so many together that they are computed in another way than what convertQuickly
            // found, or than alone.)
            if (size > 0 && size < room && used > 0 &&
                (used + size > room || (!onGpu_ && used + size >= static_cast<int>(kOtherwise)))) {
                break; // the next group
            }
            if (size > 0 && size < room) {
                used += size;
            }
            ++end;
        }
        std::vector<int> toks, pos, seq;
        std::vector<bool> wantLogits;
        std::vector<int> firstIndex(end - start, -1);
        for (size_t c = start; c < end; ++c) {
            const auto &ct = allTokens[c];
            if (ct.empty() || static_cast<int>(ct.size()) >= room) {
                continue;
            }
            const int s = 1 + static_cast<int>(c - start);
            llama_memory_seq_rm(mem, s, -1, -1);
            llama_memory_seq_cp(mem, 0, s, -1, -1);
            firstIndex[c - start] = static_cast<int>(toks.size());
            for (size_t i = 0; i < ct.size(); ++i) {
                toks.push_back(ct[i]);
                pos.push_back(promptLength + static_cast<int>(i));
                seq.push_back(s);
                wantLogits.push_back(true);
            }
        }
        if (!toks.empty() && !decodeBatch(toks, pos, seq, wantLogits)) {
            finished = false;
        } else if (!toks.empty()) {
            for (size_t c = start; c < end; ++c) {
                const auto &ct = allTokens[c];
                const int first = firstIndex[c - start];
                if (first < 0) {
                    continue;
                }
                // P(t0 | prompt) * P(t1 | prompt t0) * ... * P(end | prompt t0..tn)
                float lp = 0.0f;
                for (size_t i = 0; i < ct.size(); ++i) {
                    const float *logits =
                        i == 0 ? promptLogits_.data() // (the same for all of them)
                               : llama_get_logits_ith(ctx_, first + static_cast<int>(i) - 1);
                    const float token = logSoftmax(logits, nVocab, ct[i]);
                    lp += token;
                    addToken(ofCharacters[c], pieces_[static_cast<size_t>(ct[i])], token);
                }
                lp += logEnd(llama_get_logits_ith(ctx_, first + static_cast<int>(ct.size()) - 1));
                scores[c] = lp;
            }
        }
        for (size_t c = start; c < end; ++c) {
            llama_memory_seq_rm(mem, 1 + static_cast<int>(c - start), -1, -1);
        }
        start = end;
    }
    if (characters) {
        *characters = ofCharacters;
    }
    if (finished) {
        constexpr size_t kLatest = 6;
        known.push_front({candidates, scores, std::move(ofCharacters)});
        known.resize(std::min(known.size(), kLatest));
    }
    return scores;
}

std::vector<TypedPlace> Zenz::typedPlaces(const ZenzCondition &condition,
                                          const std::string &reading, size_t most,
                                          const std::function<bool()> &cancelled) {
    std::lock_guard lock(mutex_);
    if (!ctx_ || lost_ || (cancelled && cancelled())) {
        return {};
    }
    const Rest after(pool_);
    const std::vector<int> prompt = tokenize(promptFor("", condition, false), true);
    const std::vector<int> tokens =
        tokenize(toU8(normalizeForZenz(toU32(reading)) + kOutputTag), false);
    if (static_cast<int>(prompt.size() + tokens.size()) >= options_.nCtx || !readPrompt(prompt)) {
        return {};
    }
    auto *mem = llama_get_memory(ctx_);
    std::vector<int> places;
    for (size_t i = 0; i < tokens.size(); ++i) {
        places.push_back(static_cast<int>(prompt.size() + i));
    }
    llama_memory_seq_rm(mem, 1, -1, -1);
    llama_memory_seq_cp(mem, 0, 1, -1, -1);
    std::vector<TypedPlace> out;
    if (decodeBatch(tokens, places, std::vector<int>(tokens.size(), 1),
                    std::vector<bool>(tokens.size(), true))) {
        const int nVocab = llama_vocab_n_tokens(vocab_);
        for (size_t i = 0; i < tokens.size(); ++i) {
            const float *logits = i == 0 ? promptLogits_.data()
                                         : llama_get_logits_ith(ctx_, static_cast<int>(i) - 1);
            const float here = logSoftmax(logits, nVocab, tokens[i]);
            std::vector<float> characters;
            if (!out.empty()) {
                characters.push_back(0.0f); // (for a token that is a part of the last one)
            }
            const size_t before = characters.size();
            addToken(characters, pieces_[static_cast<size_t>(tokens[i])], here);
            if (characters.size() == before) {
                out.back().logProb += here;
                continue;
            }
            TypedPlace place;
            place.logProb = here;
            const float all = here - logits[tokens[i]];
            for (const auto &[token, kana] : kana_) {
                place.others.emplace_back(kana, logits[token] + all);
            }
            const size_t kept = std::min(most, place.others.size());
            std::partial_sort(place.others.begin(),
                              place.others.begin() + static_cast<std::ptrdiff_t>(kept),
                              place.others.end(),
                              [](const auto &a, const auto &b) { return a.second > b.second; });
            place.others.resize(kept);
            out.push_back(std::move(place));
            for (size_t c = before + 1; c < characters.size(); ++c) {
                out.push_back({}); // (several characters in one token)
            }
        }
    }
    llama_memory_seq_rm(mem, 1, -1, -1);
    return out;
}

std::vector<float> Zenz::scoreCharacters(const std::string &reading, const ZenzCondition &condition,
                                         const std::string &text) {
    std::vector<std::vector<float>> characters;
    if (!text.empty()) {
        score(reading, condition, {text}, {}, &characters);
    }
    return characters.empty() ? std::vector<float>() : std::move(characters.front());
}

} // namespace aster
