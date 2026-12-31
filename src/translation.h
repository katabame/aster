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

// The file of the model, in the directory of the data.
inline constexpr const char *kTranslatorFile = "cat-translate-0.8b.gguf";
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
    // arguments; another than before ends the one there is.
    Answer ask(const std::vector<std::string> &command, const std::string &text);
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
std::optional<std::string> nextToTranslate();
bool answerTranslation(bool translated, std::string_view text);

} // namespace aster
