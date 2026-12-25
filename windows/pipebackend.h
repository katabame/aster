#pragma once

#include "pipe.h"
#include "request.h"

#include <windows.h>

#include <functional>
#include <memory>
#include <atomic>
#include <deque>
#include <mutex>
#include <optional>
#include <string>
#include <thread>

namespace aster::win {

// Backend that sends requests to the conversion server. A background thread
// keeps the connection (starting the server when it is not running) and
// receives the results.
class PipeBackend : public Backend {
public:
    // Called on the background thread (or, for a request that cannot be sent,
    // on the caller's thread): hop to the UI thread before touching a session.
    using ResultCallback = std::function<void(ConversionResult)>;

    // `serverPath`: aster-server.exe, started when no server answers (unless
    // empty, or this process is sandboxed).
    PipeBackend(std::wstring serverPath, ResultCallback onResult);
    ~PipeBackend() override;

    void submit(ConversionRequest request) override;
    void cancel() override;
    void preload() override;
    void record(const std::string &reading, const std::string &text) override;
    void forget(const std::string &reading, const std::string &text) override;
    void addWord(const std::string &reading, const std::string &text) override;
    void noteUsage(size_t characters, size_t conversions) override;
    void notePace(const Pace &pace) override;
    // Whether these tell the server (which shows or keeps it, if a setting says so).
    void setUsageEnabled(bool enabled) { usageEnabled_ = enabled; }

    bool connected() const;
    // Waits until connected (for tests).
    bool waitConnected(DWORD timeoutMs) const;

private:
    void run();
    bool ready() const; // connected, and the server answered Hello (mutex_ held)
    bool helloPending() const {
        std::lock_guard lock(mutex_);
        return helloPending_;
    }
    bool send(const protocol::Message &message); // with mutex_ held
    // What waited for the connection (mutex_ held).
    void sendWaiting();
    // The request as this server takes it (mutex_ held).
    ConversionRequest forServer(ConversionRequest request) const;
    // Sends what must not get lost (words added, learned and forgotten), or
    // keeps it until connected. With mutex_ held.
    void sendOrKeep(protocol::Message message);
    void failOutstanding(std::unique_lock<std::mutex> &lock);

    std::wstring serverPath_;
    ResultCallback onResult_;
    HANDLE stopEvent_;
    HANDLE connectedEvent_;

    mutable std::mutex mutex_;
    std::shared_ptr<PipeConnection> connection_;
    std::optional<ConversionRequest> outstanding_; // sent or waiting to be sent
    bool outstandingSent_ = false;
    ULONGLONG outstandingDeadline_ = 0;
    bool preloadWanted_ = false;
    std::deque<protocol::Message> kept_; // sent once connected
    bool helloPending_ = false;      // asked the server what it takes
    bool knowsRightContext_ = false; // it answered (0.14.0 and later)
    ULONG oldServer_ = 0;            // the process of a server before 0.14.0
    ULONGLONG lastServerStart_ = 0;
    std::atomic<bool> usageEnabled_{false};

    std::thread thread_; // last
};

} // namespace aster::win
