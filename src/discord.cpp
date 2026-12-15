#include "discord.h"

#include <cstdio>
#include <cstring>
#include <ctime>
#include <string_view>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#else
#include <poll.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
#include <cerrno>
#include <cstdlib>
#include <fstream>
#include <iterator>
#endif

namespace aster::discord {

// The "Aster" application (its name is what Discord shows).
const char *const kDefaultClientId = "1582316860073054292";

namespace {

std::string jsonString(std::string_view text) {
    std::string out = "\"";
    for (const char c : text) {
        switch (c) {
        case '"': out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\n': out += "\\n"; break;
        default:
            if (static_cast<unsigned char>(c) < 0x20) {
                char buf[8];
                std::snprintf(buf, sizeof buf, "\\u%04x", c);
                out += buf;
            } else {
                out += c;
            }
        }
    }
    return out + "\"";
}

// Opcodes of Discord's IPC frames.
constexpr uint32_t kHandshake = 0;
constexpr uint32_t kFrame = 1;
constexpr uint32_t kClose = 2;

int localDay() {
    const std::time_t now = std::time(nullptr);
    std::tm tm{};
#ifdef _WIN32
    localtime_s(&tm, &now);
#else
    localtime_r(&now, &tm);
#endif
    return (tm.tm_year + 1900) * 10000 + (tm.tm_mon + 1) * 100 + tm.tm_mday;
}

uint64_t processId() {
#ifdef _WIN32
    return GetCurrentProcessId();
#else
    return static_cast<uint64_t>(getpid());
#endif
}

} // namespace

std::string groupDigits(size_t n) {
    std::string digits = std::to_string(n);
    std::string out;
    for (size_t i = 0; i < digits.size(); ++i) {
        if (i > 0 && (digits.size() - i) % 3 == 0) {
            out += ',';
        }
        out += digits[i];
    }
    return out;
}

System systemFromOsRelease(std::string_view text) {
    std::string_view id;
    while (!text.empty()) {
        const size_t end = text.find('\n');
        std::string_view line = text.substr(0, end);
        text.remove_prefix(end == std::string_view::npos ? text.size() : end + 1);
        if (line.substr(0, 3) != "ID=") {
            continue;
        }
        line.remove_prefix(3);
        if (line.size() >= 2 && (line.front() == '"' || line.front() == '\'') &&
            line.back() == line.front()) {
            line = line.substr(1, line.size() - 2);
        }
        id = line;
    }
    if (id == "arch") {
        return {"arch", "Arch"};
    }
    if (id == "fedora") {
        return {"fedora", "Fedora"};
    }
    if (id == "ubuntu") {
        return {"ubuntu", "Ubuntu"};
    }
    return {};
}

System currentSystem() {
#ifdef _WIN32
    return {"windows", "Windows"};
#else
    for (const char *path : {"/etc/os-release", "/usr/lib/os-release"}) {
        if (std::ifstream file(path); file) {
            return systemFromOsRelease(
                std::string(std::istreambuf_iterator<char>(file), {}));
        }
    }
    return {};
#endif
}

std::string setActivityCommand(const Activity &activity, uint64_t pid, uint64_t nonce) {
    const std::string state = "今日 " + groupDigits(activity.characters) + " 文字・" +
                              groupDigits(activity.conversions) + " 回変換";
    std::string json = "{\"cmd\":\"SET_ACTIVITY\",\"args\":{\"pid\":" + std::to_string(pid) +
                       ",\"activity\":{\"details\":" +
                       jsonString(activity.typing ? "日本語を入力中" : "待機中") +
                       ",\"state\":" + jsonString(state);
    if (activity.start > 0) {
        json += ",\"timestamps\":{\"start\":" + std::to_string(activity.start) + "}";
    }
    json += ",\"assets\":{\"large_image\":\"aster\",\"large_text\":" +
            jsonString("Aster " + activity.version);
    if (!activity.system.image.empty()) {
        json += ",\"small_image\":" + jsonString(activity.system.image) +
                ",\"small_text\":" + jsonString(activity.system.name);
    }
    json += "},\"buttons\":[{\"label\":\"GitHub\",\"url\":\"https://github.com/katabame/aster\"}]"
            "}},\"nonce\":\"" + std::to_string(nonce) + "\"}";
    return json;
}

// A connection to the Discord app.
class Connection {
public:
    ~Connection() { close(); }

    bool open() {
#ifdef _WIN32
        for (int i = 0; i < 10; ++i) {
            const std::wstring name = L"\\\\.\\pipe\\discord-ipc-" + std::to_wstring(i);
            pipe_ = CreateFileW(name.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr,
                                OPEN_EXISTING,
                                // Whoever made the pipe cannot act as us.
                                SECURITY_SQOS_PRESENT | SECURITY_IDENTIFICATION, nullptr);
            if (pipe_ != INVALID_HANDLE_VALUE) {
                return true;
            }
        }
        return false;
#else
        // Discord, and Discord in a Flatpak or a Snap.
        std::vector<std::string> dirs;
        for (const char *var : {"XDG_RUNTIME_DIR", "TMPDIR", "TMP", "TEMP"}) {
            if (const char *dir = std::getenv(var); dir && *dir) {
                dirs.emplace_back(dir);
            }
        }
        dirs.emplace_back("/tmp");
        for (const auto &dir : dirs) {
            for (const char *sub : {"", "app/com.discordapp.Discord/", "snap.discord/"}) {
                for (int i = 0; i < 10; ++i) {
                    const std::string path =
                        dir + "/" + sub + "discord-ipc-" + std::to_string(i);
                    sockaddr_un addr{};
                    if (path.size() >= sizeof addr.sun_path) {
                        continue;
                    }
                    addr.sun_family = AF_UNIX;
                    std::memcpy(addr.sun_path, path.c_str(), path.size() + 1);
                    const int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
                    if (fd < 0) {
                        return false;
                    }
                    if (connect(fd, reinterpret_cast<sockaddr *>(&addr), sizeof addr) == 0) {
                        fd_ = fd;
                        return true;
                    }
                    ::close(fd);
                }
            }
        }
        return false;
#endif
    }

    bool isOpen() const {
#ifdef _WIN32
        return pipe_ != INVALID_HANDLE_VALUE;
#else
        return fd_ >= 0;
#endif
    }

    // Whether Discord is still there (it may have quit since the last
    // exchange, and nothing else would tell until the next one).
    bool alive() const {
#ifdef _WIN32
        return isOpen() && PeekNamedPipe(pipe_, nullptr, 0, nullptr, nullptr, nullptr);
#else
        if (!isOpen()) {
            return false;
        }
        char byte;
        const ssize_t n = recv(fd_, &byte, 1, MSG_PEEK | MSG_DONTWAIT);
        return n > 0 || (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR));
#endif
    }

    void close() {
#ifdef _WIN32
        if (pipe_ != INVALID_HANDLE_VALUE) {
            CloseHandle(pipe_);
            pipe_ = INVALID_HANDLE_VALUE;
        }
#else
        if (fd_ >= 0) {
            ::close(fd_);
            fd_ = -1;
        }
#endif
    }

    // Sends a frame and reads the answer. False when the connection is gone
    // or Discord refused (closing it).
    bool exchange(uint32_t opcode, const std::string &json) {
        std::string frame(8, '\0');
        const uint32_t length = static_cast<uint32_t>(json.size());
        for (int i = 0; i < 4; ++i) {
            frame[i] = static_cast<char>((opcode >> (8 * i)) & 0xff);
            frame[4 + i] = static_cast<char>((length >> (8 * i)) & 0xff);
        }
        frame += json;
        if (!write(frame)) {
            close();
            return false;
        }
        char header[8];
        if (!read(header, sizeof header)) {
            close();
            return false;
        }
        uint32_t answerOp = 0, answerLength = 0;
        for (int i = 0; i < 4; ++i) {
            answerOp |= static_cast<uint32_t>(static_cast<unsigned char>(header[i])) << (8 * i);
            answerLength |= static_cast<uint32_t>(static_cast<unsigned char>(header[4 + i]))
                            << (8 * i);
        }
        if (answerLength > (1u << 20)) {
            close();
            return false;
        }
        std::string body(answerLength, '\0');
        if (answerLength > 0 && !read(body.data(), answerLength)) {
            close();
            return false;
        }
        if (answerOp == kClose || body.find("\"evt\":\"ERROR\"") != std::string::npos) {
            close(); // a wrong client id, for one
            return false;
        }
        return true;
    }

private:
    static constexpr int kTimeoutMs = 3000;

    bool write(const std::string &data) {
#ifdef _WIN32
        DWORD written = 0;
        return WriteFile(pipe_, data.data(), static_cast<DWORD>(data.size()), &written,
                         nullptr) &&
               written == data.size();
#else
        size_t done = 0;
        while (done < data.size()) {
            const ssize_t n = send(fd_, data.data() + done, data.size() - done, MSG_NOSIGNAL);
            if (n <= 0) {
                return false;
            }
            done += static_cast<size_t>(n);
        }
        return true;
#endif
    }

    bool read(char *out, size_t size) {
#ifdef _WIN32
        // A blocking read could hang on a Discord that does not answer.
        const ULONGLONG deadline = GetTickCount64() + kTimeoutMs;
        while (true) {
            DWORD available = 0;
            if (!PeekNamedPipe(pipe_, nullptr, 0, nullptr, &available, nullptr)) {
                return false;
            }
            if (available >= size) {
                break;
            }
            if (GetTickCount64() > deadline) {
                return false;
            }
            Sleep(20);
        }
        DWORD got = 0;
        return ReadFile(pipe_, out, static_cast<DWORD>(size), &got, nullptr) && got == size;
#else
        size_t done = 0;
        while (done < size) {
            pollfd p{fd_, POLLIN, 0};
            if (poll(&p, 1, kTimeoutMs) <= 0) {
                return false;
            }
            const ssize_t n = recv(fd_, out + done, size - done, 0);
            if (n <= 0) {
                return false;
            }
            done += static_cast<size_t>(n);
        }
        return true;
#endif
    }

#ifdef _WIN32
    HANDLE pipe_ = INVALID_HANDLE_VALUE;
#else
    int fd_ = -1;
#endif
};

Presence::Presence(std::string version)
    : version_(std::move(version)), system_(currentSystem()), day_(localDay()), thread_([this] { run(); }) {}

Presence::~Presence() {
    {
        std::lock_guard lock(mutex_);
        stop_ = true;
    }
    wake_.notify_all();
    thread_.join();
}

void Presence::configure(bool enabled, const std::string &clientId, bool always) {
    {
        std::lock_guard lock(mutex_);
        enabled_ = enabled;
        always_ = always;
        clientId_ = clientId.empty() ? kDefaultClientId : clientId;
        poked_ = true;
    }
    wake_.notify_all();
}

void Presence::rollDay() {
    const int today = localDay();
    if (today != day_) {
        day_ = today;
        characters_ = 0;
        conversions_ = 0;
    }
}

void Presence::note(size_t characters, size_t conversions) {
    bool started = false;
    {
        std::lock_guard lock(mutex_);
        rollDay();
        characters_ += characters;
        conversions_ += conversions;
        const auto now = std::chrono::steady_clock::now();
        if (!typed_ || now - lastTyped_ > kIdle) {
            activeSince_ = static_cast<int64_t>(std::time(nullptr));
            started = true;
            poked_ = true;
        }
        typed_ = true;
        lastTyped_ = now;
    }
    if (started) {
        wake_.notify_all(); // show it now, not at the next round
    }
}

void Presence::run() {
    // Discord limits how often the activity may change.
    constexpr auto kInterval = std::chrono::seconds(15);
    Connection connection;
    std::string connectedId;
    std::string shown; // the activity last sent (without the nonce)
    int64_t shownSince = 0; // when the presence went up (shown always)
    uint64_t nonce = 0;
    std::unique_lock lock(mutex_);
    while (!stop_) {
        rollDay();
        const bool typing = typed_ && std::chrono::steady_clock::now() - lastTyped_ <= kIdle;
        const bool active = enabled_ && !clientId_.empty() && (typing || always_);
        if (!active || clientId_ != connectedId || !connection.alive()) {
            // Closing the connection takes the presence away.
            connection.close();
            connectedId.clear();
            shown.clear();
        }
        if (active) {
            if (!connection.isOpen()) {
                shownSince = static_cast<int64_t>(std::time(nullptr));
            }
            Activity activity{version_, characters_, conversions_,
                              always_ ? shownSince : activeSince_, typing, system_};
            const std::string clientId = clientId_;
            lock.unlock();
            if (!connection.isOpen() && connection.open()) {
                if (connection.exchange(kHandshake,
                                        "{\"v\":1,\"client_id\":" + jsonString(clientId) + "}")) {
                    connectedId = clientId;
                }
            }
            const std::string command = setActivityCommand(activity, processId(), 0);
            if (connection.isOpen() && command != shown &&
                connection.exchange(kFrame, setActivityCommand(activity, processId(), ++nonce))) {
                shown = command;
            }
            if (!connection.isOpen()) {
                connectedId.clear();
                shown.clear();
            }
            lock.lock();
        }
        wake_.wait_for(lock, kInterval, [this] { return stop_ || poked_; });
        poked_ = false;
    }
}

} // namespace aster::discord
