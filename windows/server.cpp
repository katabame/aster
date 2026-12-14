// aster-server: the conversion server of the Windows text service.
//
// Every application that uses Aster loads the text service DLL; loading the
// zenz model into each of them would cost ~100 MB per application. Instead,
// one server per user session holds the model and the learned history, and
// the DLLs send their requests over a named pipe.
//
//   aster-server             run the server (started at logon and by the DLL)
//   aster-server --shutdown  stop the running server
//   aster-server --enable    add Aster to the current user's keyboards
//   aster-server --disable   remove it from the current user's keyboards

#include "common.h"
#include "localbackend.h"
#include "pipe.h"
#include "utf8.h"

#include <windows.h>
#include <shellapi.h>

#include <algorithm>
#include <atomic>
#include <filesystem>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <thread>
#include <vector>

namespace aster::win {
namespace {

constexpr wchar_t kLogName[] = L"server";
constexpr char kModelFileName[] = "zenz-v3.1-small.gguf";

std::string findDataFile(const Settings &settings, const char *key, const char *env,
                         const std::string &fileName) {
    if (std::string configured = settings.get(key); !configured.empty()) {
        return configured;
    }
    if (const DWORD n = GetEnvironmentVariableW(widen(env).c_str(), nullptr, 0); n > 1) {
        std::wstring value(n, L'\0');
        value.resize(GetEnvironmentVariableW(widen(env).c_str(), value.data(), n));
        return narrow(value);
    }
    const std::wstring name = widen(fileName);
    for (const std::wstring &dir :
         {installDirectory(reinterpret_cast<const void *>(&findDataFile)) + L"\\data",
          localDirectory()}) {
        const std::wstring path = dir + L"\\" + name;
        if (GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES) {
            return narrow(path);
        }
    }
    return {};
}

class Server {
public:
    Server()
        : backend_([this](ConversionResult result) { deliver(std::move(result)); },
                   [](const std::string &error) { log(kLogName, error); }) {
        configure();
    }

    // Accepts clients until `shutdown` is signalled.
    void run(HANDLE shutdown) {
        bool first = true;
        HANDLE connected = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        while (true) {
            HANDLE pipe = createServerPipe(first);
            if (!pipe) {
                log(kLogName, first ? "the server pipe already exists (another server?)"
                                    : "cannot create the server pipe");
                break;
            }
            first = false;
            OVERLAPPED ov{};
            ov.hEvent = connected;
            ResetEvent(connected);
            bool ok = ConnectNamedPipe(pipe, &ov) != FALSE;
            if (!ok) {
                const DWORD error = GetLastError();
                if (error == ERROR_PIPE_CONNECTED) {
                    ok = true;
                } else if (error == ERROR_IO_PENDING) {
                    const HANDLE events[] = {connected, shutdown};
                    if (WaitForMultipleObjects(2, events, FALSE, INFINITE) != WAIT_OBJECT_0) {
                        CancelIoEx(pipe, &ov);
                        DWORD ignored;
                        GetOverlappedResult(pipe, &ov, &ignored, TRUE);
                        CloseHandle(pipe);
                        break;
                    }
                    DWORD ignored;
                    ok = GetOverlappedResult(pipe, &ov, &ignored, FALSE) != FALSE;
                }
            }
            if (!ok) {
                CloseHandle(pipe);
                continue;
            }
            startClient(pipe);
        }
        CloseHandle(connected);
        stopClients();
    }

private:
    struct Client {
        explicit Client(HANDLE pipe) : connection(pipe) {}
        PipeConnection connection;
        std::thread thread;
        std::atomic<bool> done{false};
    };

    void configure() {
        const Settings settings = Settings::load();
        ZenzOptions options;
        options.modelPath = findDataFile(settings, "ModelPath", "ASTER_MODEL", kModelFileName);
        options.dictionaryPath =
            findDataFile(settings, "DictionaryPath", "ASTER_DICTIONARY", "dictionary.tsv");
        options.threads = settings.getInt("Threads", 0, 0, 64);
        if (options.threads <= 0) {
            const unsigned hw = std::thread::hardware_concurrency();
            options.threads = static_cast<int>(std::clamp(hw / 2, 1u, 16u));
        }
        options.beamWidth = settings.getInt("BeamWidth", 6, 1, 16);
        backend_.setOptions(options);
        std::wstring history = roamingDirectory() + L"\\history.tsv";
        wchar_t historyOverride[MAX_PATH] = {};
        if (const DWORD n = GetEnvironmentVariableW(L"ASTER_HISTORY", historyOverride, MAX_PATH);
            n > 0 && n < MAX_PATH) {
            history = historyOverride;
        }
        backend_.setHistoryPath(narrow(history));
    }

    void startClient(HANDLE pipe) {
        auto client = std::make_shared<Client>(pipe);
        std::lock_guard lock(mutex_);
        // Forget clients that went away.
        std::erase_if(clients_, [](const std::shared_ptr<Client> &c) {
            if (c->done) {
                c->thread.join();
                return true;
            }
            return false;
        });
        client->thread = std::thread([this, client] { serve(client); });
        clients_.push_back(client);
    }

    void stopClients() {
        std::vector<std::shared_ptr<Client>> clients;
        {
            std::lock_guard lock(mutex_);
            clients.swap(clients_);
        }
        for (auto &c : clients) {
            c->connection.close();
            c->thread.join();
        }
    }

    void serve(const std::shared_ptr<Client> &client) {
        protocol::Message message;
        while (client->connection.receive(message)) {
            switch (message.type) {
            case protocol::Type::Submit: {
                // Ids are per client; the backend needs unique ones.
                ConversionRequest request = std::move(message.request);
                const uint64_t serverId = nextId_++;
                {
                    std::lock_guard lock(mutex_);
                    // Only the newest request is computed: older routes are dead.
                    routes_.clear();
                    routes_[serverId] = {client, request.id};
                }
                request.id = serverId;
                backend_.submit(std::move(request));
                break;
            }
            case protocol::Type::Cancel:
                backend_.cancel();
                break;
            case protocol::Type::Preload:
                configure(); // picks up changed settings
                backend_.preload();
                break;
            case protocol::Type::Record:
                backend_.record(message.reading, message.text);
                break;
            case protocol::Type::Result:
                break; // not sent by clients
            }
        }
        client->done = true;
    }

    // Worker thread.
    void deliver(ConversionResult result) {
        std::shared_ptr<Client> client;
        {
            std::lock_guard lock(mutex_);
            const auto it = routes_.find(result.id);
            if (it == routes_.end()) {
                return;
            }
            client = it->second.first.lock();
            result.id = it->second.second;
            routes_.erase(it);
        }
        if (client) {
            protocol::Message message;
            message.type = protocol::Type::Result;
            message.result = std::move(result);
            client->connection.send(message);
        }
    }

    std::atomic<uint64_t> nextId_{1};
    std::mutex mutex_;
    std::vector<std::shared_ptr<Client>> clients_;
    std::map<uint64_t, std::pair<std::weak_ptr<Client>, uint64_t>> routes_;
    LocalBackend backend_; // last: its worker calls deliver()
};

using InstallLayoutOrTipFn = BOOL(WINAPI *)(LPCWSTR, DWORD);
constexpr DWORD kIlotUninstall = 0x00000001;

int setKeyboard(bool enable) {
    HMODULE input = LoadLibraryExW(L"input.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    auto install =
        input ? reinterpret_cast<InstallLayoutOrTipFn>(GetProcAddress(input, "InstallLayoutOrTip"))
              : nullptr;
    const bool ok = install && install(tipSpec().c_str(), enable ? 0 : kIlotUninstall);
    if (input) {
        FreeLibrary(input);
    }
    return ok ? 0 : 1;
}

int shutdownServer() {
    HANDLE event = OpenEventW(EVENT_MODIFY_STATE, FALSE, serverShutdownEventName().c_str());
    if (!event) {
        return 0; // not running
    }
    SetEvent(event);
    CloseHandle(event);
    // Wait until it has exited (it holds the mutex while running).
    if (HANDLE mutex = OpenMutexW(SYNCHRONIZE, FALSE, serverMutexName().c_str())) {
        const DWORD r = WaitForSingleObject(mutex, 10000);
        if (r == WAIT_OBJECT_0 || r == WAIT_ABANDONED) {
            ReleaseMutex(mutex);
        }
        CloseHandle(mutex);
    }
    return 0;
}

int runServer() {
    HANDLE mutex = CreateMutexW(nullptr, TRUE, serverMutexName().c_str());
    if (!mutex || GetLastError() == ERROR_ALREADY_EXISTS) {
        return 0; // already running
    }
    HANDLE shutdown = CreateEventW(nullptr, TRUE, FALSE, serverShutdownEventName().c_str());
    SetProcessPriorityBoost(GetCurrentProcess(), FALSE);
    log(kLogName, "started");
    {
        Server server;
        server.run(shutdown);
    }
    log(kLogName, "stopped");
    CloseHandle(shutdown);
    ReleaseMutex(mutex);
    CloseHandle(mutex);
    return 0;
}

} // namespace
} // namespace aster::win

int WINAPI WinMain(HINSTANCE, HINSTANCE, LPSTR, int) {
    int argc = 0;
    LPWSTR *argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    const std::wstring command = argc > 1 ? argv[1] : L"";
    LocalFree(argv);
    if (command == L"--shutdown") {
        return aster::win::shutdownServer();
    }
    if (command == L"--enable" || command == L"--disable") {
        CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        const int r = aster::win::setKeyboard(command == L"--enable");
        CoUninitialize();
        return r;
    }
    return aster::win::runServer();
}
