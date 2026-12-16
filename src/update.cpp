#include "update.h"

#include "utf8.h"

#include <cctype>
#include <filesystem>
#include <fstream>

#ifdef _WIN32
#include <windows.h>
#include <winhttp.h>
#else
#include <cerrno>
#include <csignal>
#include <fcntl.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>
extern char **environ;
#endif

#ifndef ASTER_VERSION_STRING
#define ASTER_VERSION_STRING "0.0.0"
#endif

namespace aster::update {

namespace {

constexpr const char *kHost = "api.github.com";
constexpr const char *kPath = "/repos/katabame/aster/releases/latest";
constexpr const char *kReleasePage = "https://github.com/katabame/aster/releases/tag/";
constexpr int kTimeoutSeconds = 30;
constexpr size_t kMaxResponse = 4 << 20;

// The string value of the first `"key": "..."` in `json`.
std::optional<std::string> stringField(std::string_view json, std::string_view key) {
    const std::string quoted = "\"" + std::string(key) + "\"";
    size_t pos = json.find(quoted);
    if (pos == std::string_view::npos) {
        return std::nullopt;
    }
    pos += quoted.size();
    while (pos < json.size() && (json[pos] == ' ' || json[pos] == '\n' || json[pos] == '\r' ||
                                 json[pos] == '\t' || json[pos] == ':')) {
        ++pos;
    }
    if (pos >= json.size() || json[pos] != '"') {
        return std::nullopt;
    }
    std::string value;
    for (++pos; pos < json.size(); ++pos) {
        const char c = json[pos];
        if (c == '"') {
            return value;
        }
        if (c == '\\') {
            if (++pos >= json.size()) {
                break;
            }
            value += json[pos]; // \" \\ \/ (a tag has no other escapes)
        } else {
            value += c;
        }
    }
    return std::nullopt;
}

std::string userAgent() { return std::string("Aster/") + currentVersion(); }

#ifdef _WIN32
std::wstring ascii(const std::string &s) { return std::wstring(s.begin(), s.end()); }
#endif

} // namespace

const char *currentVersion() { return ASTER_VERSION_STRING; }

std::optional<Release> parseLatestRelease(std::string_view json) {
    auto tag = stringField(json, "tag_name");
    if (!tag || tag->empty()) {
        return std::nullopt;
    }
    // The tag goes into a URL: only plain version characters.
    for (const char c : *tag) {
        if (!std::isalnum(static_cast<unsigned char>(c)) && c != '.' && c != '-' && c != '_') {
            return std::nullopt;
        }
    }
    Release release;
    release.version = (*tag)[0] == 'v' || (*tag)[0] == 'V' ? tag->substr(1) : *tag;
    release.url = kReleasePage + *tag;
    if (release.version.empty() || !std::isdigit(static_cast<unsigned char>(release.version[0]))) {
        return std::nullopt;
    }
    return release;
}

int compareVersions(std::string_view a, std::string_view b) {
    // Numbers separated by dots; anything after a part's digits (-rc1) is ignored.
    auto next = [](std::string_view &s) {
        long long n = 0;
        size_t i = 0;
        while (i < s.size() && std::isdigit(static_cast<unsigned char>(s[i]))) {
            if (n < 100000000000LL) { // saturates instead of overflowing
                n = n * 10 + (s[i] - '0');
            }
            ++i;
        }
        const size_t dot = s.find('.');
        s = dot == std::string_view::npos ? std::string_view() : s.substr(dot + 1);
        return n;
    };
    while (!a.empty() || !b.empty()) {
        const long long x = next(a);
        const long long y = next(b);
        if (x != y) {
            return x < y ? -1 : 1;
        }
    }
    return 0;
}

bool shouldNotify(const Release &latest, std::string_view current, std::string_view notified) {
    return compareVersions(latest.version, current) > 0 &&
           (notified.empty() || compareVersions(latest.version, notified) > 0);
}

std::string readNotified(const std::string &path) {
    std::ifstream in(pathFromUtf8(path));
    std::string version;
    std::getline(in, version);
    while (!version.empty() && (version.back() == '\r' || version.back() == ' ')) {
        version.pop_back();
    }
    return version;
}

void writeNotified(const std::string &path, const std::string &version) {
    std::error_code ec;
    std::filesystem::create_directories(pathFromUtf8(path).parent_path(), ec);
    std::ofstream out(pathFromUtf8(path), std::ios::trunc);
    out << version << "\n";
}

#ifdef _WIN32

std::optional<Release> Fetcher::fetchLatest() {
    std::string body;
    HINTERNET session = WinHttpOpen(ascii(userAgent()).c_str(), WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                                    WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!session) {
        return std::nullopt;
    }
    const int ms = kTimeoutSeconds * 1000;
    WinHttpSetTimeouts(session, ms, ms, ms, ms);
    HINTERNET connection = WinHttpConnect(session, ascii(kHost).c_str(),
                                          INTERNET_DEFAULT_HTTPS_PORT, 0);
    HINTERNET request = connection ? WinHttpOpenRequest(connection, L"GET", ascii(kPath).c_str(),
                                                        nullptr, WINHTTP_NO_REFERER,
                                                        WINHTTP_DEFAULT_ACCEPT_TYPES,
                                                        WINHTTP_FLAG_SECURE)
                                   : nullptr;
    bool ok = false;
    if (request) {
        {
            std::lock_guard lock(mutex_);
            if (cancelled_) {
                WinHttpCloseHandle(request);
                request = nullptr;
            } else {
                running_ = reinterpret_cast<long long>(request);
            }
        }
        if (request &&
            WinHttpSendRequest(request, L"Accept: application/vnd.github+json\r\n",
                               static_cast<DWORD>(-1L), WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
            WinHttpReceiveResponse(request, nullptr)) {
            DWORD status = 0, size = sizeof(status);
            WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                                WINHTTP_HEADER_NAME_BY_INDEX, &status, &size,
                                WINHTTP_NO_HEADER_INDEX);
            ok = status == 200;
            char buffer[8192];
            DWORD read = 0;
            while (ok && WinHttpReadData(request, buffer, sizeof(buffer), &read) && read > 0) {
                body.append(buffer, read);
                if (body.size() > kMaxResponse) {
                    ok = false;
                }
            }
        }
        std::lock_guard lock(mutex_);
        if (running_ != 0) {
            WinHttpCloseHandle(request);
            running_ = 0;
        } else {
            ok = false; // cancel() closed it
        }
    }
    if (connection) {
        WinHttpCloseHandle(connection);
    }
    WinHttpCloseHandle(session);
    return ok ? parseLatestRelease(body) : std::nullopt;
}

void Fetcher::cancel() {
    std::lock_guard lock(mutex_);
    cancelled_ = true;
    if (running_ != 0) {
        WinHttpCloseHandle(reinterpret_cast<HINTERNET>(running_));
        running_ = 0;
    }
}

#else

std::optional<Release> Fetcher::fetchLatest() {
    int out[2];
    // Close-on-exec: Fcitx5 may start other programs meanwhile (posix_spawn's
    // dup2 still gives curl its stdout).
    if (pipe2(out, O_CLOEXEC) != 0) {
        return std::nullopt;
    }
    const std::string url = std::string("https://") + kHost + kPath;
    const std::string agent = userAgent();
    const std::string timeout = std::to_string(kTimeoutSeconds);
    const char *argv[] = {"curl", "-fsSL", "--max-time", timeout.c_str(), "-A", agent.c_str(),
                          "-H", "Accept: application/vnd.github+json", url.c_str(), nullptr};
    posix_spawn_file_actions_t actions;
    posix_spawn_file_actions_init(&actions);
    posix_spawn_file_actions_adddup2(&actions, out[1], STDOUT_FILENO);
    posix_spawn_file_actions_addclose(&actions, out[0]);
    posix_spawn_file_actions_addclose(&actions, out[1]);
    posix_spawn_file_actions_addopen(&actions, STDERR_FILENO, "/dev/null", 1 /* O_WRONLY */, 0);
    pid_t pid = 0;
    int spawned = -1;
    {
        std::lock_guard lock(mutex_);
        if (!cancelled_) {
            spawned = posix_spawnp(&pid, "curl", &actions, nullptr, const_cast<char **>(argv),
                                   environ);
            if (spawned == 0) {
                running_ = pid;
            }
        }
    }
    posix_spawn_file_actions_destroy(&actions);
    close(out[1]);
    std::string body;
    if (spawned == 0) {
        char buffer[8192];
        ssize_t n;
        while ((n = read(out[0], buffer, sizeof(buffer))) > 0 && body.size() <= kMaxResponse) {
            body.append(buffer, static_cast<size_t>(n));
        }
    }
    close(out[0]);
    if (spawned != 0) {
        return std::nullopt;
    }
    // Waits first and reaps under the lock: cancel() must not signal a process
    // that took over the number of this one.
    siginfo_t info{};
    while (waitid(P_PID, static_cast<id_t>(pid), &info, WEXITED | WNOWAIT) < 0 && errno == EINTR) {
    }
    int status = 0;
    pid_t reaped;
    {
        std::lock_guard lock(mutex_);
        while ((reaped = waitpid(pid, &status, 0)) < 0 && errno == EINTR) {
        }
        running_ = 0;
    }
    if (reaped != pid || !WIFEXITED(status) || WEXITSTATUS(status) != 0) {
        return std::nullopt;
    }
    return parseLatestRelease(body);
}

void Fetcher::cancel() {
    std::lock_guard lock(mutex_);
    cancelled_ = true;
    if (running_ != 0) {
        kill(static_cast<pid_t>(running_), SIGTERM);
    }
}

#endif

} // namespace aster::update
