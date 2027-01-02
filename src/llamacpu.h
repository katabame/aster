#pragma once

// What the models share that llama.cpp runs (zenz.cpp).

struct ggml_threadpool;
struct llama_context;

namespace aster {

// What the llama.cpp in here is compiled for and the processor does not have. (Used without it,
// that would take the application or Fcitx down.) Null: it has all.
const char *missingInProcessor();

// Has llama.cpp look for what it can run on, the first time. `gpu`: it may be a GPU.
void readyLlama(bool gpu);

// Threads that are kept for this context on the CPU: where llama.cpp does not keep them itself
// (without OpenMP), it would make them anew for every token. Null: it does.
ggml_threadpool *keepThreads(llama_context *context, int threads);
void endThreads(ggml_threadpool *threads); // (after the context)

// Has them sleep once there is nothing to compute any more. (They watch for more work for a
// while, as there is within one conversion.)
class Rest {
public:
    explicit Rest(ggml_threadpool *threads) : threads_(threads) {}
    ~Rest();
    Rest(const Rest &) = delete;
    Rest &operator=(const Rest &) = delete;

private:
    ggml_threadpool *threads_;
};

} // namespace aster
