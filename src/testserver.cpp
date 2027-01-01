#include "testserver.h"

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <utility>

namespace aster {

namespace {

#ifdef _WIN32
using Socket = SOCKET;
constexpr int kNoSignal = 0;
void closeSocket(Socket s) { closesocket(s); }
void startSockets() {
    static const int started = [] {
        WSADATA data;
        return WSAStartup(MAKEWORD(2, 2), &data);
    }();
    (void)started;
}
#else
using Socket = int;
constexpr int kNoSignal = MSG_NOSIGNAL;
void closeSocket(Socket s) { close(s); }
void startSockets() {}
#endif

// Whether there is something to read (or the other end has hung up).
bool readable(Socket s, int milliseconds) {
#ifdef _WIN32
    fd_set set;
    FD_ZERO(&set);
    FD_SET(s, &set);
    timeval time{milliseconds / 1000, (milliseconds % 1000) * 1000};
    return select(0, &set, nullptr, nullptr, &time) > 0;
#else
    pollfd waiting{s, POLLIN, 0};
    return poll(&waiting, 1, milliseconds) > 0;
#endif
}

} // namespace

TestServer::TestServer(Handler handler) : handler_(std::move(handler)) {
    startSockets();
    const Socket listener = socket(AF_INET, SOCK_STREAM, 0);
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    socklen_t size = sizeof(address);
    if (bind(listener, reinterpret_cast<sockaddr *>(&address), sizeof(address)) == 0 &&
        listen(listener, 8) == 0 &&
        getsockname(listener, reinterpret_cast<sockaddr *>(&address), &size) == 0) {
        port_ = ntohs(address.sin_port);
    }
    listener_ = static_cast<long long>(listener);
    thread_ = std::thread([this] { run(); });
}

TestServer::~TestServer() {
    stopping_ = true;
    thread_.join();
    closeSocket(static_cast<Socket>(listener_));
}

std::vector<TestServer::Request> TestServer::requests() const {
    std::lock_guard lock(mutex_);
    return requests_;
}

bool underWine() {
#ifdef _WIN32
    const HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
    return ntdll && GetProcAddress(ntdll, "wine_get_version") != nullptr;
#else
    return false;
#endif
}

void TestServer::run() {
    const Socket listener = static_cast<Socket>(listener_);
    while (!stopping_) {
        if (!readable(listener, 50)) {
            continue;
        }
        const Socket client = accept(listener, nullptr, nullptr);
        if (client == static_cast<Socket>(-1)) {
            continue;
        }
#ifdef _WIN32
        if (underWine()) { // (which may leave the connection of a download open that was stopped, and read no more)
            const DWORD limit = 4000;
            setsockopt(client, SOL_SOCKET, SO_SNDTIMEO, reinterpret_cast<const char *>(&limit), sizeof(limit));
        }
#endif
        std::string text;
        size_t end = std::string::npos, length = 0;
        char buffer[4096];
        while (end == std::string::npos || text.size() < end + 4 + length) {
            const auto n = readable(client, 3000) ? recv(client, buffer, sizeof(buffer), 0) : 0;
            if (n <= 0) {
                break;
            }
            text.append(buffer, static_cast<size_t>(n));
            if (end == std::string::npos && (end = text.find("\r\n\r\n")) != std::string::npos) {
                std::transform(text.begin() + static_cast<std::ptrdiff_t>(text.find("\r\n")),
                               text.begin() + static_cast<std::ptrdiff_t>(end),
                               text.begin() + static_cast<std::ptrdiff_t>(text.find("\r\n")),
                               [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
                constexpr const char *kLength = "\r\ncontent-length:";
                const size_t at = text.find(kLength);
                length = at < end ? std::strtoul(text.c_str() + at + std::strlen(kLength), nullptr, 10) : 0;
            }
        }
        if (end != std::string::npos) {
            Request request;
            const size_t line = text.find("\r\n");
            request.line = text.substr(0, line);
            request.headers = text.substr(line, end - line);
            request.body = text.substr(end + 4);
            {
                std::lock_guard lock(mutex_);
                requests_.push_back(request);
            }
            request.gone = [client](int milliseconds) {
                char next;
                return readable(client, milliseconds) && recv(client, &next, 1, MSG_PEEK) <= 0;
            };
            const Reply reply = handler_(request);
            const std::string answer =
                "HTTP/1.1 " + std::to_string(reply.status) +
                " Test\r\nContent-Type: application/json\r\nContent-Length: " +
                std::to_string(reply.body.size()) + "\r\n" + reply.headers + "Connection: close\r\n\r\n" +
                reply.body.substr(0, reply.body.size() - std::min(reply.missing, reply.body.size()));
            // (Slowly: in so many pieces, one after the other.)
            constexpr int kPieces = 20;
            const size_t most = reply.milliseconds > 0 ? answer.size() / kPieces + 1 : answer.size();
            for (size_t done = 0; done < answer.size() && !stopping_;) {
                const auto n = send(client, answer.data() + done,
                                    static_cast<int>(std::min(answer.size() - done, most)), kNoSignal);
                if (n <= 0) {
                    break;
                }
                done += static_cast<size_t>(n);
                if (reply.milliseconds > 0) {
                    std::this_thread::sleep_for(std::chrono::milliseconds(reply.milliseconds / kPieces));
                }
            }
        }
        closeSocket(client);
    }
}

} // namespace aster
