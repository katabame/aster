#pragma once

// Discord Rich Presence (opt-in): while Aster is being used, the user's
// Discord profile shows it, with how much was typed today. Nothing typed is
// sent, only the counts. Talks to the Discord desktop app over its local IPC
// socket (Linux) or named pipe (Windows).

#include "usage.h"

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
    uint64_t characters = 0;   // committed today
    uint64_t conversions = 0;  // conversions committed today
    int64_t start = 0;         // when this stretch of typing began (Unix time)
    bool typing = true;        // typed lately (or idle, when always shown)
    System system;
    uint64_t speed = 0;        // characters a minute (0: not shown, or not known)
};

// The JSON of a SET_ACTIVITY command.
std::string setActivityCommand(const Activity &activity, uint64_t pid, uint64_t nonce);

// Shows the presence while text is being typed, on a thread of its own.
class Presence {
public:
    // The numbers are those of `usage`, which is to live longer.
    Presence(std::string version, UsageLog &usage);
    ~Presence();
    Presence(const Presence &) = delete;
    Presence &operator=(const Presence &) = delete;

    // Off by default. An empty client id means kDefaultClientId. `always`:
    // shown while Aster runs, not only while typing. `speed`: with how fast it is typed.
    void configure(bool enabled, const std::string &clientId, bool always = false,
                   bool speed = false);
    // Text was committed, and is in the numbers (any thread).
    void note();

    // How long the presence stays after the last typing.
    static constexpr std::chrono::minutes kIdle{5};

private:
    void run();

    const std::string version_;
    UsageLog &usage_;
    const System system_;
    std::mutex mutex_;
    std::condition_variable wake_;
    bool stop_ = false;
    bool poked_ = false; // something changed: look again now
    bool enabled_ = false;
    bool always_ = false;
    bool speed_ = false;
    std::string clientId_;
    std::chrono::steady_clock::time_point lastTyped_{};
    bool typed_ = false;
    int64_t activeSince_ = 0;
    std::thread thread_; // last
};

} // namespace aster::discord
