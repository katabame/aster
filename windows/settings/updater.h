#pragma once

#include "update.h"

#include <windows.h>

#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace aster::win {

// Looks for new versions, and fetches the installer of one and runs it: one thing at a time,
// on a thread of its own.
//
// The installer asks for the rights of an administrator itself. It is not started with them:
// it could not start the conversion server without them then, as the user who is there.
class Updater {
public:
    enum class Stage {
        Idle,
        Looking,
        NotReached, // GitHub
        Looked,     // releases() are known
        Fetching,
        Installing, // (or it waits for the user to allow it)
        // How that ended.
        Done,
        DoneOnRestart, // of Windows
        Stopped,
        Refused,    // by the user
        NotFetched, // not all of it came
        NotSaved,   // code: of the error
        Wrong,      // it is not the file that GitHub has
        NotStarted, // code: of the error
        Failed,     // code: what the installer returned
    };
    struct Status {
        Stage stage = Stage::Idle;
        uint64_t fetched = 0; // bytes
        unsigned long code = 0;
    };

    // `directory`: where the installer is as long as it is of use.
    Updater(update::Source source, std::wstring directory);
    ~Updater(); // (an installer that runs goes on)
    Updater(const Updater &) = delete;
    Updater &operator=(const Updater &) = delete;

    void look();
    void install(const update::Installer &installer);
    void stop(); // while it fetches
    bool busy() const;
    Status status() const;
    std::vector<update::Release> releases() const; // the newest first

private:
    void start(Stage stage);
    void end(Stage stage, unsigned long code = 0);
    void fetchAndRun(const update::Installer &installer);
    void run(const std::wstring &path, const update::Installer &installer);

    const update::Source source_;
    const std::wstring directory_;
    const HANDLE leaving_; // an event: the window closes
    std::unique_ptr<update::Fetcher> fetcher_; // (one that was cancelled answers nothing any more)
    mutable std::mutex mutex_;
    Status status_;
    bool stopped_ = false;
    std::vector<update::Release> releases_;
    std::thread thread_;
};

} // namespace aster::win
