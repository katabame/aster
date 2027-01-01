#pragma once

// The program that translates (translator.h): started when there is a text for it, and kept,
// with its model in memory, for the next one. The texts go to it, and what it made of them comes
// back, through pipes: nothing is seen by others, or leaves the computer.

#include <cstdint>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace aster {

// The files of the models, in the directory of the data: of those that are there, the first is
// used (the best one).
struct TranslatorModel {
    const char *file;
    const char *name;
    bool languages; // it knows others than Japanese and English (kLanguages)
};
inline constexpr TranslatorModel kTranslatorModels[] = {
    {"plamo-3-translate-2b.gguf", "PLaMo 3 Translate 2B", true},
    {"plamo-3-translate-0.8b.gguf", "PLaMo 3 Translate 0.8B", true},
    {"cat-translate-0.8b.gguf", "CAT-Translate 0.8B", false},
};
// Whether that is a model that does (by the name of its file).
bool knowsLanguages(std::string_view path);
// Has aster-cli and aster-server do nothing but this, with the path of the model and the
// number of threads (0: as many as fit).
inline constexpr const char *kTranslatorOption = "--translator";

class Translation {
public:
    struct Answer {
        std::string text;
        std::string error; // why there is none, for the user (none: it was cancelled)
    };

    Translation() = default;
    ~Translation() { end(); }
    Translation(const Translation &) = delete;
    Translation &operator=(const Translation &) = delete;

    // From now on until cancel(), ask() answers.
    void allow();
    // On the caller's thread, for as long as it takes. `command`: the program and its
    // arguments; another than before ends the one there is. `language`: the code of the one that
    // the text is to be put into (none: into English, or out of it).
    Answer ask(const std::vector<std::string> &command, const std::string &text,
               const std::string &language = {});
    // From any thread: the program ends if it runs, and so does ask().
    void cancel();
    // Ends the program (not while ask() runs).
    void end();
    bool running() const;

private:
    bool start(const std::vector<std::string> &command); // (these with the lock)
    void drop();
    void kill();

    mutable std::mutex mutex_;
    bool cancelled_ = false;
    std::vector<std::string> command_; // of the one that runs
    std::intptr_t to_ = -1, from_ = -1; // our ends: file descriptors, or handles of Windows
    std::intptr_t process_ = 0;
};

// In that program: the next text (nullopt: there will be none), and the answer to it. False:
// nobody waits for it.
struct ToTranslate {
    std::string text;
    std::string language;
};
std::optional<ToTranslate> nextToTranslate();
bool answerTranslation(bool translated, std::string_view text);

} // namespace aster
