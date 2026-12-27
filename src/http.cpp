#include "http.h"

#include "utf8.h"

#include <chrono>
#include <cstdlib>
#include <utility>

#ifdef _WIN32
#include <windows.h>
#include <winhttp.h>
#else
#include <cerrno>
#include <csignal>
#include <fcntl.h>
#include <spawn.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <unistd.h>
extern char **environ;
#endif

namespace aster {

namespace {

constexpr size_t kMaxAnswer = 4 << 20; // (of what is kept in memory)

#ifdef _WIN32

std::wstring wide(const std::string &text) {
    const int size = static_cast<int>(text.size());
    std::wstring out(static_cast<size_t>(MultiByteToWideChar(CP_UTF8, 0, text.data(), size, nullptr, 0)),
                     L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.data(), size, out.data(), static_cast<int>(out.size()));
    return out;
}

struct Handle {
    HINTERNET handle = nullptr;
    ~Handle() {
        if (handle) {
            WinHttpCloseHandle(handle);
        }
    }
};

#else

bool writeAll(int file, const std::string &data) {
    size_t done = 0;
    while (done < data.size()) {
        const ssize_t n = write(file, data.data() + done, data.size() - done);
        if (n < 0 && errno != EINTR) {
            return false;
        }
        done += n > 0 ? static_cast<size_t>(n) : 0;
    }
    return true;
}

// Longer than what curl writes after the answer.
constexpr size_t kAfterAnswer = 32;

// Takes that (the status, and how curl ended) off what it wrote.
std::optional<HttpAnswer> answerOf(std::string output) {
    const size_t line = output.rfind('\n');
    if (line == std::string::npos) {
        return std::nullopt;
    }
    char *rest = nullptr;
    HttpAnswer answer;
    answer.status = static_cast<int>(std::strtol(output.c_str() + line + 1, &rest, 10));
    if (*rest != ' ' || std::string_view(rest) != " 0" || answer.status == 0) {
        return std::nullopt; // (it was not connected, or not all came)
    }
    output.resize(line);
    answer.body = std::move(output);
    return answer;
}

#endif

} // namespace

#ifdef _WIN32

std::optional<HttpAnswer> Http::send(const HttpRequest &asked) {
    const auto began = std::chrono::steady_clock::now();
    const std::wstring url = wide(asked.url);
    URL_COMPONENTS parts{};
    parts.dwStructSize = sizeof(parts);
    parts.dwHostNameLength = parts.dwUrlPathLength = parts.dwExtraInfoLength = static_cast<DWORD>(-1);
    if (!WinHttpCrackUrl(url.c_str(), 0, 0, &parts) ||
        (asked.direct && parts.nScheme != INTERNET_SCHEME_HTTP)) {
        return std::nullopt;
    }
    const std::wstring host(parts.lpszHostName, parts.dwHostNameLength);
    std::wstring path(parts.lpszUrlPath, parts.dwUrlPathLength);
    path.append(parts.lpszExtraInfo, parts.dwExtraInfoLength);

    Handle session, connection;
    session.handle = WinHttpOpen(asked.agent.empty() ? nullptr : wide(asked.agent).c_str(),
                                 asked.direct ? WINHTTP_ACCESS_TYPE_NO_PROXY
                                              : WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                                 WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!session.handle) {
        return std::nullopt;
    }
    const int all = asked.seconds * 1000, connecting = asked.connectSeconds * 1000;
    WinHttpSetTimeouts(session.handle, connecting, connecting, all, all);
    connection.handle = WinHttpConnect(session.handle, host.c_str(), parts.nPort, 0);
    if (!connection.handle) {
        return std::nullopt;
    }
    const HINTERNET request = WinHttpOpenRequest(
        connection.handle, asked.body ? L"POST" : L"GET", path.c_str(), nullptr, WINHTTP_NO_REFERER,
        WINHTTP_DEFAULT_ACCEPT_TYPES,
        parts.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0);
    if (!request) {
        return std::nullopt;
    }
    if (asked.direct) {
        DWORD off = WINHTTP_DISABLE_COOKIES | WINHTTP_DISABLE_REDIRECTS |
                    WINHTTP_DISABLE_AUTHENTICATION;
        WinHttpSetOption(request, WINHTTP_OPTION_DISABLE_FEATURE, &off, sizeof(off));
    }
    {
        std::lock_guard lock(mutex_);
        if (cancelled_) {
            WinHttpCloseHandle(request);
            return std::nullopt;
        }
        running_ = reinterpret_cast<long long>(request);
    }
    std::wstring headers;
    for (const auto &header : asked.headers) {
        headers += wide(header) + L"\r\n";
    }
    std::string body = asked.body.value_or("");
    const DWORD size = static_cast<DWORD>(body.size());
    HttpAnswer answer;
    bool ok = WinHttpSendRequest(request, headers.empty() ? WINHTTP_NO_ADDITIONAL_HEADERS : headers.c_str(),
                                 headers.empty() ? 0 : static_cast<DWORD>(-1L),
                                 size == 0 ? WINHTTP_NO_REQUEST_DATA : body.data(), size, size, 0) &&
              WinHttpReceiveResponse(request, nullptr);
    DWORD status = 0, statusSize = sizeof(status);
    ok = ok && WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                                   WINHTTP_HEADER_NAME_BY_INDEX, &status, &statusSize,
                                   WINHTTP_NO_HEADER_INDEX);
    answer.status = static_cast<int>(status);
    std::vector<char> buffer(1 << 16);
    for (DWORD read = 1; ok && read > 0;) {
        ok = WinHttpReadData(request, buffer.data(), static_cast<DWORD>(buffer.size()), &read) != FALSE;
        const std::string_view piece(buffer.data(), ok ? read : 0);
        if (asked.take) { // (WinHTTP looks at how long it takes until more comes)
            ok = ok && (piece.empty() || asked.take(piece));
            continue;
        }
        answer.body += piece;
        ok = ok && answer.body.size() <= kMaxAnswer &&
             std::chrono::steady_clock::now() - began < std::chrono::seconds(asked.seconds);
    }
    std::lock_guard lock(mutex_);
    if (cancelled_) {
        return std::nullopt; // (cancel() closed it)
    }
    WinHttpCloseHandle(request);
    running_ = 0;
    return ok ? std::optional(std::move(answer)) : std::nullopt;
}

void Http::cancel() {
    std::lock_guard lock(mutex_);
    cancelled_ = true;
    if (running_ != 0) {
        WinHttpCloseHandle(reinterpret_cast<HINTERNET>(running_));
        running_ = 0;
    }
}

#else

std::optional<HttpAnswer> Http::send(const HttpRequest &asked) {
    // What is sent is given to curl in memory: among its arguments, other users
    // of the computer would see it.
    int in = -1;
    if (asked.body) {
        in = memfd_create("aster", MFD_CLOEXEC);
        if (in < 0 || !writeAll(in, *asked.body) || lseek(in, 0, SEEK_SET) != 0) {
            if (in >= 0) {
                close(in);
            }
            return std::nullopt;
        }
    }
    int out[2];
    // Close-on-exec: Fcitx5 may start other programs meanwhile (posix_spawn's
    // dup2 still gives curl its stdin and stdout).
    if (pipe2(out, O_CLOEXEC) != 0) {
        if (in >= 0) {
            close(in);
        }
        return std::nullopt;
    }
    std::vector<std::string> args = {"curl"};
    if (asked.direct) { // (-q goes first: the user's settings of curl may have a proxy)
        args.insert(args.end(), {"-q", "--noproxy", "*", "--proto", "=http"});
    } else {
        args.push_back("-L");
    }
    args.insert(args.end(), {"-sS", "--globoff", "--connect-timeout",
                             std::to_string(asked.connectSeconds), "-w", "\n%{http_code} %{exitcode}"});
    // (Less than a byte a second for so long: nothing comes any more.)
    args.insert(args.end(), {asked.take ? "--speed-time" : "--max-time", std::to_string(asked.seconds)});
    if (!asked.agent.empty()) {
        args.insert(args.end(), {"-A", asked.agent});
    }
    for (const auto &header : asked.headers) {
        args.insert(args.end(), {"-H", header});
    }
    if (asked.body) {
        args.insert(args.end(), {"--data-binary", "@-"});
    }
    args.push_back(asked.url);
    std::vector<char *> argv;
    for (auto &arg : args) {
        argv.push_back(arg.data());
    }
    argv.push_back(nullptr);

    posix_spawn_file_actions_t actions;
    posix_spawn_file_actions_init(&actions);
    if (in >= 0) {
        posix_spawn_file_actions_adddup2(&actions, in, STDIN_FILENO);
    } else {
        posix_spawn_file_actions_addopen(&actions, STDIN_FILENO, "/dev/null", O_RDONLY, 0);
    }
    posix_spawn_file_actions_adddup2(&actions, out[1], STDOUT_FILENO);
    posix_spawn_file_actions_addopen(&actions, STDERR_FILENO, "/dev/null", O_WRONLY, 0);
    pid_t pid = 0;
    bool spawned = false;
    {
        std::lock_guard lock(mutex_);
        if (!cancelled_) {
            spawned = posix_spawnp(&pid, "curl", &actions, nullptr, argv.data(), environ) == 0;
            running_ = spawned ? pid : 0;
        }
    }
    posix_spawn_file_actions_destroy(&actions);
    close(out[1]);
    if (in >= 0) {
        close(in);
    }
    std::string output;
    bool enough = false;
    if (spawned) {
        std::vector<char> buffer(1 << 16);
        ssize_t n;
        while (((n = read(out[0], buffer.data(), buffer.size())) > 0 || (n < 0 && errno == EINTR)) &&
               output.size() <= kMaxAnswer) {
            output.append(buffer.data(), n > 0 ? static_cast<size_t>(n) : 0);
            if (asked.take && output.size() > kAfterAnswer) {
                const size_t piece = output.size() - kAfterAnswer;
                enough = !asked.take(std::string_view(output).substr(0, piece));
                if (enough) {
                    kill(pid, SIGKILL);
                    break;
                }
                output.erase(0, piece);
            }
        }
    }
    close(out[0]);
    if (!spawned) {
        return std::nullopt;
    }
    // Waits first and reaps under the lock: cancel() must not signal a process
    // that took over the number of this one.
    siginfo_t info{};
    while (waitid(P_PID, static_cast<id_t>(pid), &info, WEXITED | WNOWAIT) < 0 && errno == EINTR) {
    }
    {
        std::lock_guard lock(mutex_);
        while (waitpid(pid, nullptr, 0) < 0 && errno == EINTR) { // (Fcitx5 may have reaped it already)
        }
        running_ = 0;
        if (cancelled_ || enough) {
            return std::nullopt;
        }
    }
    auto answer = answerOf(std::move(output));
    if (answer && asked.take) { // (the end of it)
        if (!answer->body.empty() && !asked.take(answer->body)) {
            return std::nullopt;
        }
        answer->body.clear();
    }
    return answer;
}

void Http::cancel() {
    std::lock_guard lock(mutex_);
    cancelled_ = true;
    if (running_ != 0) {
        kill(static_cast<pid_t>(running_), SIGKILL); // (it has nothing to tidy up)
    }
}

#endif

} // namespace aster
