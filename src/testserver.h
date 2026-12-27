#pragma once

// A little HTTP server on this computer, for the tests: it stands in for one
// that runs a language model.

#include <atomic>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace aster {

class TestServer {
public:
    struct Request {
        std::string line;    // "POST /v1/chat/completions HTTP/1.1"
        std::string headers; // in lower case
        std::string body;
        // Whether the other end has hung up, once so many milliseconds have gone by.
        std::function<bool(int milliseconds)> gone;
    };
    struct Reply {
        int status = 200;
        std::string body;
        std::string headers{};   // "Location: …\r\n"
        size_t missing = 0;      // bytes at the end of the body that never come
        int milliseconds = 0;    // how long it takes to send the body
    };
    using Handler = std::function<Reply(const Request &)>;

    // Answers one request after the other, on a thread of its own.
    explicit TestServer(Handler handler);
    ~TestServer();
    TestServer(const TestServer &) = delete;
    TestServer &operator=(const TestServer &) = delete;

    std::string address() const { return "http://127.0.0.1:" + std::to_string(port_); }
    int port() const { return port_; }
    // The requests so far: their first lines and bodies.
    std::vector<Request> requests() const;

private:
    void run();

    Handler handler_;
    long long listener_ = -1;
    int port_ = 0;
    std::atomic<bool> stopping_{false};
    mutable std::mutex mutex_;
    std::vector<Request> requests_;
    std::thread thread_;
};

// Whether this is Wine, whose WinHTTP goes on with a request that was cancelled: a
// server does not see the end of it.
bool underWine();

} // namespace aster
