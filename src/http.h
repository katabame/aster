#pragma once

// Requests over HTTP: with the curl program on Linux, with WinHTTP on Windows.

#include <functional>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace aster {

struct HttpRequest {
    std::string url;                  // http://… or https://…
    std::vector<std::string> headers; // "Accept: application/json"
    std::optional<std::string> body;  // to be sent with POST (none: GET)
    std::string agent;                // what asks (empty: not told)
    int connectSeconds = 30;          // how long it may take to be connected,
    int seconds = 30;                 // and all of it (with `take`: until more comes)
    // Takes what comes, piece by piece, in place of HttpAnswer::body: for a file, which may be
    // as large as it likes. What comes with an error is given to it, too: the status, known
    // at the end, tells. False: no more of it (then there is no answer).
    std::function<bool(std::string_view piece)> take;
    // For a program on this computer: http alone, never through a proxy, and not
    // to where the answer may send one.
    bool direct = false;
};

struct HttpAnswer {
    int status = 0; // 200, 404 …
    std::string body;
};

// One at a time. cancel() from another thread makes a running send() return,
// and those after it answer nothing.
class Http {
public:
    // nullopt: there was no answer.
    std::optional<HttpAnswer> send(const HttpRequest &request);
    void cancel();

private:
    std::mutex mutex_;
    bool cancelled_ = false;
    long long running_ = 0; // curl's pid, or WinHTTP's handle of the request
};

} // namespace aster
