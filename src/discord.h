#pragma once

// Discord Rich Presence (opt-in): while Aster is being used, the user's
// Discord profile shows it, with how much was typed today. Nothing typed is
// sent, only the counts. Talks to the Discord desktop app over its local IPC
// socket (Linux) or named pipe (Windows).

#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>

namespace aster::discord {

// The application registered for Aster in the Discord developer portal.
extern const char *const kDefaultClientId;

// The operating system, shown as a little logo: the name of the art asset and
// the text over it. Empty when there is no logo for it.
struct System {
    std::string image; // "fedora"
    std::string name;  // "Fedora"
};

// From the text of an os-release file. Only the distribution itself counts,
// not what it derives from: another one's logo would be wrong.
System systemFromOsRelease(std::string_view text);
// The one Aster runs on.
System currentSystem();

// What the profile shows.
struct Activity {
    std::string version;       // "0.6.0"
    size_t characters = 0;     // committed today
    size_t conversions = 0;    // conversions committed today
    int64_t start = 0;         // when this stretch of typing began (Unix time)
    bool typing = true;        // typed lately (or idle, when always shown)
    System system;
};

// The JSON of a SET_ACTIVITY command.
std::string setActivityCommand(const Activity &activity, uint64_t pid, uint64_t nonce);
// 1234567 → "1,234,567".
std::string groupDigits(size_t n);

// Shows the presence while text is being typed, on a thread of its own.
class Presence {
public:
    explicit Presence(std::string version);
    ~Presence();
    Presence(const Presence &) = delete;
    Presence &operator=(const Presence &) = delete;

    // Off by default. An empty client id means kDefaultClientId. `always`:
    // shown while Aster runs, not only while typing.
    void configure(bool enabled, const std::string &clientId, bool always = false);
    // Text was committed (any thread).
    void note(size_t characters, size_t conversions);

    // How long the presence stays after the last typing.
    static constexpr std::chrono::minutes kIdle{5};

private:
    void run();
    void rollDay(); // with mutex_ held

    const std::string version_;
    const System system_;
    std::mutex mutex_;
    std::condition_variable wake_;
    bool stop_ = false;
    bool poked_ = false; // something changed: look again now
    bool enabled_ = false;
    bool always_ = false;
    std::string clientId_;
    std::chrono::steady_clock::time_point lastTyped_{};
    bool typed_ = false;
    int64_t activeSince_ = 0;
    int day_ = 0;
    size_t characters_ = 0;
    size_t conversions_ = 0;
    std::thread thread_; // last
};

} // namespace aster::discord
