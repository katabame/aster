#pragma once

// Rewriting text with a language model that runs on this computer (ollama,
// llama-server …): through the interface those have in common, OpenAI's. The
// text and what is to be made of it go there, and nowhere else. Or in English, with a
// model that Aster runs itself.

#include "translation.h"

#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

namespace aster {

class Http;

struct AssistantOptions {
    std::string url;   // of the server: http://localhost:11434 (empty: not used)
    std::string model; // (empty: the first that the server has)
    // For kToEnglish: the program that translates, with its arguments (none: there is no model),
    std::vector<std::string> translator;
    std::chrono::milliseconds kept = std::chrono::minutes(10); // and how long it waits for more

    bool operator==(const AssistantOptions &) const = default;
};

// What is sent for a text. `plain`: without what not every server knows, that
// the model is not to think first.
std::string assistantRequest(const std::string &model, const std::string &instruction,
                             const std::string &text, bool plain);
// The text in the answer to it, for `original`: without what a model may put
// around it, and with the spaces and line breaks that the original has there.
std::string tidyAnswer(std::string_view answer, std::string_view original);

class Assistant {
public:
    struct Answer {
        std::string text;
        std::string error; // why there is none, for the user
    };
    // Called on the assistant's thread.
    using Callback = std::function<void(uint64_t id, Answer answer)>;

    explicit Assistant(Callback onAnswer) : onAnswer_(std::move(onAnswer)) {}
    ~Assistant();
    Assistant(const Assistant &) = delete;
    Assistant &operator=(const Assistant &) = delete;

    void setOptions(const AssistantOptions &options);
    // Asks for the text to be rewritten, instead of what was asked for before.
    void ask(uint64_t id, std::string instruction, std::string text);
    // Nothing is waited for any more: there will be no answer.
    void cancel();

    // The same at once, on the caller's thread.
    static Answer rewrite(const AssistantOptions &options, const std::string &instruction,
                          const std::string &text, Http &http);

private:
    struct Job {
        uint64_t id = 0;
        std::string instruction;
        std::string text;
    };
    void run();
    Answer translate(const AssistantOptions &options, const std::string &text,
                     const std::string &language);

    Callback onAnswer_;
    Translation translation_;
    std::mutex mutex_; // guards everything below
    std::condition_variable wake_;
    AssistantOptions options_;
    std::optional<Job> job_;     // to be done
    std::function<void()> stop_; // the one being done (none: nobody waits for it)
    bool stopping_ = false;
    std::thread thread_; // made when something is asked for
};

} // namespace aster
