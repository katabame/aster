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
//   aster-server --learn-from FILE...  look for words to learn in texts of the
//                            user's, for the settings window (textwords.h); no
//                            running server is asked
//   aster-server --lsp       serve an editor at the other end of the standard input and
//                            output (lsp.h); no running server is asked
//   aster-server --translator MODEL THREADS  put texts into English, for the
//                            running server (translation.h)

#include "common.h"
#include "autobackup.h"
#include "discord.h"
#include "documents.h"
#include "gpustate.h"
#include "history.h"
#include "learntext.h"
#include "localbackend.h"
#include "lsp.h"
#include "pipe.h"
#include "resource.h"
#include "romaji.h"
#include "textlooker.h"
#include "translation.h"
#include "translator.h"
#include "update.h"
#include "utf8.h"

#include <windows.h>
#include <shellapi.h>

#include <algorithm>
#include <atomic>
#include <csignal>
#include <ctime>
#include <cstdlib>
#include <filesystem>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <thread>
#include <vector>

namespace aster::win {
namespace {

constexpr wchar_t kLogName[] = L"server";

std::string findDataFile(const Settings &settings, const char *key, const char *env,
                         const std::string &fileName) {
    if (std::string configured = *key ? settings.get(key) : std::string(); !configured.empty()) {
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

// The files that the settings name, or those that come with Aster.
ZenzOptions optionsOf(const Settings &settings) {
    ZenzOptions options;
    options.gpu = settings.getBool("UseGpu", false);
    options.gpuState = narrow(gpuStatePath());
    options.connectionCache = narrow(connectionCachePath());
    for (const char *name : kModelFileNames) {
        options.modelPath = findDataFile(settings, "ModelPath", "ASTER_MODEL", name);
        if (!options.modelPath.empty()) {
            break;
        }
    }
    options.dictionaryPath =
        findDataFile(settings, "DictionaryPath", "ASTER_DICTIONARY", "dictionary.tsv");
    options.extrasPath = findDataFile(settings, "ExtrasPath", "ASTER_EXTRAS", "mozc-extras.tsv");
    options.findEnglish = settings.getBool("CorrectEnglish", true);
    options.findTokens = settings.getBool("KeepTyped", true);
    if (options.findEnglish || options.findTokens) {
        options.englishPath = findDataFile(settings, "", "ASTER_ENGLISH", "english.txt");
        options.englishNamesPath =
            findDataFile(settings, "", "ASTER_ENGLISH_NAMES", "english-names.tsv");
    }
    options.townsPath = findDataFile(settings, "", "ASTER_TOWNS", "towns.tsv");
    if (settings.getBool("EnableNames", true)) {
        options.namesPath = findDataFile(settings, "", "ASTER_NAMES", "names.tsv");
    }
    if (const std::string path = narrow(languageModelPath());
        settings.getBool("UseLanguageModel", false) &&
        GetFileAttributesW(widen(path).c_str()) != INVALID_FILE_ATTRIBUTES) {
        options.languageModelPath = path;
    }
    options.threads = settings.getInt("Threads", 0, 0, 64);
    options.beamWidth = settings.getInt("BeamWidth", 6, 1, 16);
    return options;
}

// Looks for words to learn in these files, as the running server would convert
// them, and writes a TextWordsReport to the standard output.
int learnFromTexts(const std::vector<std::string> &files) {
    SetPriorityClass(GetCurrentProcess(), BELOW_NORMAL_PRIORITY_CLASS); // (typing goes first)
    const Settings settings = Settings::load();
    ZenzOptions options = optionsOf(settings);
    // (The server keeps what became of the GPU in that file.)
    options.gpu = options.gpu && readGpuState(options.gpuState).kind == GpuState::Kind::Gpu;
    options.gpuState.clear();

    Dictionary dictionary;
    Connection connection;
    const auto dir = pathFromUtf8(options.dictionaryPath).parent_path();
    if (options.dictionaryPath.empty() || !dictionary.load(options.dictionaryPath) ||
        !connection.load(toU8Path(dir / "mozc-connection.txt"), toU8Path(dir / "mozc-pos.txt"))) {
        return 1;
    }
    const LatticeConverter lattice(dictionary, connection);
    KanjiReadings readings;
    readings.load(options.extrasPath);
    UserDictionary user;
    user.load(narrow(userDictionaryPath())); // (there may be none)
    Notation notation;
    notation.load(findDataFile(settings, "", "ASTER_NOTATION", "notation.tsv"));
    notation.prefer(settings.get("Notation"));
    notation.setNumbers(parseNumberStyle(settings.get("NumberStyle")));
    LatinNames latin;
    latin.setStyle(parseLatinStyle(settings.get("LatinNames", "all")));
    latin.load(findDataFile(settings, "", "ASTER_LATIN_NAMES", "latin-names.tsv"));
    notation.setLatin(std::move(latin));
    UserHistory history;
    history.load(narrow(historyPath()));
    HistoryChanges::find(narrow(historyPath())).apply(history);
    LearnedWords::Choices chosen;
    for (const auto &entry : history.entries()) {
        chosen.push_back({entry.reading, entry.text});
    }
    Zenz zenz;
    if (std::string error;
        !options.modelPath.empty() && !zenz.load(options, &error)) { // (then the lattice converts)
        log(kLogName, error);
    }
    ConversionData data{&dictionary, &readings,   lattice.available() ? &lattice : nullptr,
                        &user,       &connection, &notation};
    Dictionary names;
    data.names = !options.namesPath.empty() && names.load(options.namesPath) ? &names : nullptr;
    Towns towns;
    data.towns = !options.townsPath.empty() && towns.load(options.townsPath) ? &towns : nullptr;
    LanguageModel languageModel;
    if (std::string error; !options.languageModelPath.empty()) {
        if (languageModel.load(options.languageModelPath, options.threads, &error)) {
            data.languageModel = languageModel.scorer();
        } else {
            log(kLogName, error);
        }
    }
    SeenDocuments seen;
    seen.load(seenDocumentsPath(narrow(historyPath())));
    CoInitializeEx(nullptr, COINIT_MULTITHREADED); // (for PDF: pdftext.cpp)
    const HANDLE out = GetStdHandle(STD_OUTPUT_HANDLE);
    const bool finished = reportTextWords(
        files, seen, zenz.loaded() ? &zenz : nullptr, data, chosen, [out](const std::string &line) {
            DWORD written = 0;
            return WriteFile(out, line.data(), static_cast<DWORD>(line.size()), &written, nullptr) &&
                   written == line.size();
        });
    return finished ? 0 : 1;
}

// Marks what may be wrong in the files that are open in an editor.
int serveEditorHere() {
    SetPriorityClass(GetCurrentProcess(), BELOW_NORMAL_PRIORITY_CLASS);
    const Settings settings = Settings::load();
    ZenzOptions options = optionsOf(settings);
    options.gpu = options.gpu && readGpuState(options.gpuState).kind == GpuState::Kind::Gpu;
    options.gpuState.clear();
    const std::string user = narrow(userDictionaryPath());
    const auto data = std::make_unique<TextLookerData>();
    data->load(options, user, findDataFile(settings, "", "ASTER_NOTATION", "notation.tsv"),
               settings.get("Notation"));
    const HANDLE in = GetStdHandle(STD_INPUT_HANDLE), out = GetStdHandle(STD_OUTPUT_HANDLE);
    return serveEditor(
        data->looker(), toU8Path(pathFromUtf8(user).parent_path() / kIgnoredFindings),
        [in](char *bytes, size_t size) -> size_t {
            DWORD got = 0;
            return ReadFile(in, bytes, static_cast<DWORD>(size), &got, nullptr) ? got : 0;
        },
        [out](std::string_view bytes) {
            while (!bytes.empty()) {
                DWORD written = 0;
                if (!WriteFile(out, bytes.data(), static_cast<DWORD>(bytes.size()), &written, nullptr) ||
                    written == 0) {
                    return;
                }
                bytes.remove_prefix(written);
            }
        });
}

// The program at the other end of a pipe (empty: not known).
std::string clientProgram(HANDLE pipe) {
    ULONG id = 0;
    if (!GetNamedPipeClientProcessId(pipe, &id)) {
        return {};
    }
    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, id);
    if (!process) {
        return {};
    }
    std::wstring path(32768, L'\0');
    DWORD size = static_cast<DWORD>(path.size());
    const bool ok = QueryFullProcessImageNameW(process, 0, path.data(), &size) != FALSE;
    CloseHandle(process);
    path.resize(ok ? size : 0);
    return narrow(path);
}

// When the server goes down while it uses the GPU, the next one leaves it
// alone (until the setting is chosen again). Called in a broken process: only
// the system is asked.
std::wstring crashStatePath;

void noteCrash() {
    const HANDLE file = CreateFileW(crashStatePath.c_str(), GENERIC_READ | GENERIC_WRITE,
                                    FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        return; // (the GPU is not wanted)
    }
    char kind[3] = {};
    DWORD n = 0;
    if (ReadFile(file, kind, sizeof(kind), &n, nullptr) && n == 3 && kind[0] == 'g') { // gpu
        constexpr char kCrashed[] = "cpu\tcrashed\n";
        SetFilePointer(file, 0, nullptr, FILE_BEGIN);
        WriteFile(file, kCrashed, sizeof(kCrashed) - 1, &n, nullptr);
        SetEndOfFile(file);
    }
    CloseHandle(file);
}

// llama.cpp aborts, and an error of Vulkan ends the program by abort() too.
void onAbort(int) { noteCrash(); }

LONG WINAPI onCrash(EXCEPTION_POINTERS *) {
    noteCrash();
    return EXCEPTION_CONTINUE_SEARCH;
}

class Server {
public:
    explicit Server(HANDLE shutdown)
        : shutdown_(shutdown), backend_([this](ConversionResult result) { deliver(std::move(result)); },
                   [](const std::string &error) { log(kLogName, error); }) {
        configure();
        if (*gpu_) {
            backend_.preload(); // (the GPU takes a moment to get ready)
        }
    }

    // Accepts clients until `shutdown` is signalled.
    void run() {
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
                    const HANDLE events[] = {connected, shutdown_};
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
        std::lock_guard one(configureMutex_); // (each client has a thread)
        const Settings settings = Settings::load();
        if (settings.unreadable() && gpu_) {
            return; // (all stays as it is)
        }
        // Whether a program uses Vulkan is decided once: to change it, this
        // server ends. The text services start another.
        const bool gpu = settings.getBool("UseGpu", false);
        if (gpu_ && *gpu_ != gpu) {
            log(kLogName, "the setting of the GPU changed");
            SetEvent(shutdown_);
            return;
        }
        if (!gpu) {
            DeleteFileW(gpuStatePath().c_str()); // (chosen again, it is tried again)
        }
        gpu_ = gpu;
        backend_.setOptions(optionsOf(settings));
        usage_.setPath(settings.getBool("KeepUsage", false) ? narrow(usagePath()) : "");
        presence_.configure(settings.getBool("DiscordPresence", false),
                            settings.get("DiscordClientId"),
                            settings.getBool("DiscordAlways", false),
                            settings.getBool("DiscordSpeed", false));
        backend_.setUserDictionaryPath(narrow(userDictionaryPath()));
        backend_.setHistoryPath(narrow(historyPath()));
        backend_.setBlockedPath(narrow(blockedPath()));
        backend_.setNotation(findDataFile(settings, "", "ASTER_NOTATION", "notation.tsv"),
                             settings.get("Notation"), narrow(ownNotationPath()),
                             parseNumberStyle(settings.get("NumberStyle")),
                             findDataFile(settings, "", "ASTER_LATIN_NAMES", "latin-names.tsv"),
                             parseLatinStyle(settings.get("LatinNames", "all")));
        const std::string table = settings.get("RomajiTable");
        backend_.setRomajiTable(table.empty()
                                    ? nullptr
                                    : RomajiTable::load(narrow(romajiTablePath(table)),
                                                        settings.getBool("KeepRepeatedLetters", false)));
        backend_.setAppDictionaries(settings.get("AppDictionaries"));
        backend_.setKeepContexts(settings.getBool("UseContext", true));
        AssistantOptions assistant;
        assistant.url = settings.get("AssistantUrl");
        assistant.model = settings.get("AssistantModel");
        if (const std::wstring model = translatorPath(); !model.empty()) {
            const auto directory = moduleDirectory(reinterpret_cast<const void *>(&findDataFile));
            assistant.translator = {narrow(directory + L"\\aster-server.exe"), kTranslatorOption,
                                    narrow(model),
                                    std::to_string(settings.getInt("Threads", 0, 0, 64))};
        }
        backend_.setAssistant(assistant);
        backend_.setSyncFolder(settings.get("SyncFolder"));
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
        const std::string program = clientProgram(client->connection.handle());
        RecentRequests recent; // of this client: what its choices were made after
        while (client->connection.receive(message)) {
            switch (message.type) {
            case protocol::Type::Submit: {
                // Ids are per client; the backend needs unique ones.
                ConversionRequest request = std::move(message.request);
                if (request.kind == RequestKind::Pace) { // (nothing is answered)
                    if (const auto pace = parsePace(toU8(request.kana))) {
                        usage_.note(*pace);
                    }
                    break;
                }
                request.program = program;
                recent.add(request);
                const uint64_t serverId = nextId_++;
                if (request.kind == RequestKind::Phrase) { // (nothing is answered)
                    request.id = serverId;
                    backend_.submit(std::move(request));
                    break;
                }
                if (request.kind == RequestKind::Suggest) { // (beside the others)
                    {
                        std::lock_guard lock(mutex_);
                        if (suggestRoutes_.size() > 64) {
                            suggestRoutes_.erase(suggestRoutes_.begin());
                        }
                        suggestRoutes_[serverId] = {client, request.id, request.kind, request.kana,
                                                    request.length};
                    }
                    request.id = serverId;
                    backend_.submit(std::move(request));
                    break;
                }
                if (request.kind == RequestKind::Assist) {
                    assist(client, std::move(request), serverId);
                    break;
                }
                std::map<uint64_t, Route> dropped;
                {
                    // The routes and the backend change together: between two
                    // clients, the request that runs must be the one routed.
                    std::lock_guard requests(requestMutex_);
                    {
                        std::lock_guard lock(mutex_);
                        // Only the newest request is computed: older routes are dead.
                        dropped.swap(routes_);
                        routes_[serverId] = {client, request.id, request.kind, request.kana,
                                             request.length};
                    }
                    request.id = serverId;
                    backend_.submit(std::move(request));
                }
                // A request of another application that will not be computed
                // gets an empty result now, so that its session does not wait.
                for (auto &[id, route] : dropped) {
                    if (route.client.lock() != client) {
                        answerEmpty(route);
                    }
                }
                break;
            }
            case protocol::Type::Cancel: {
                std::lock_guard requests(requestMutex_);
                // Only the client's own request: another application's goes on.
                bool own = false;
                {
                    std::lock_guard lock(mutex_);
                    own = !routes_.empty() && routes_.begin()->second.client.lock() == client;
                    if (own) {
                        routes_.clear();
                    }
                }
                if (own) {
                    backend_.cancel();
                }
                break;
            }
            case protocol::Type::Preload:
                configure(); // picks up changed settings
                backend_.preload();
                break;
            case protocol::Type::Record:
                backend_.record(message.reading, message.text,
                                recent.contextOf(message.reading));
                break;
            case protocol::Type::Forget:
                backend_.forget(message.reading, message.text);
                break;
            case protocol::Type::AddWord:
                backend_.addWord(message.reading, message.text);
                break;
            case protocol::Type::ClearHistory:
                backend_.clearHistory();
                break;
            case protocol::Type::Usage:
                usage_.note(message.characters, message.conversions);
                presence_.note();
                break;
            case protocol::Type::Hello: {
                protocol::Message hello;
                hello.type = protocol::Type::Hello;
                client->connection.send(hello);
                break;
            }
            case protocol::Type::Result:
                break; // not sent by clients
            }
        }
        ConversionRequest nothing; // (nobody waits for its text any more)
        nothing.kind = RequestKind::Assist;
        assist(client, std::move(nothing), nextId_++);
        client->done = true;
    }

    // Has the language model rewrite a text, beside the conversions: one at a
    // time, instead of the one before. An empty request ends the client's own.
    void assist(const std::shared_ptr<Client> &client, ConversionRequest request, uint64_t serverId) {
        std::map<uint64_t, Route> dropped;
        {
            std::lock_guard requests(requestMutex_);
            {
                std::lock_guard lock(mutex_);
                const bool ends = request.kana.empty();
                if (ends && (assistRoutes_.empty() ||
                             assistRoutes_.begin()->second.client.lock() != client)) {
                    return;
                }
                dropped.swap(assistRoutes_);
                if (!ends) {
                    assistRoutes_[serverId] = {client, request.id, request.kind, request.kana,
                                               request.length};
                }
            }
            request.id = serverId;
            backend_.submit(std::move(request));
        }
        for (auto &[id, route] : dropped) {
            if (route.client.lock() != client) {
                answerEmpty(route); // (of another application, which waits)
            }
        }
    }

    // Where the result of a request goes.
    struct Route {
        std::weak_ptr<Client> client;
        uint64_t clientId = 0;
        RequestKind kind = RequestKind::Conversion;
        std::u32string kana;
        size_t length = 0;
    };

    static void answerEmpty(const Route &route) {
        const auto client = route.client.lock();
        if (!client) {
            return;
        }
        protocol::Message message;
        message.type = protocol::Type::Result;
        message.result.id = route.clientId;
        message.result.kind = route.kind;
        message.result.kana = route.kana;
        message.result.length = route.length;
        client->connection.send(message);
    }

    // On the threads of the backend.
    void deliver(ConversionResult result) {
        std::shared_ptr<Client> client;
        {
            std::lock_guard lock(mutex_);
            auto &routes = result.kind == RequestKind::Suggest  ? suggestRoutes_
                           : result.kind == RequestKind::Assist ? assistRoutes_
                                                                : routes_;
            const auto it = routes.find(result.id);
            if (it == routes.end()) {
                return;
            }
            client = it->second.client.lock();
            result.id = it->second.clientId;
            routes.erase(it);
        }
        if (client) {
            protocol::Message message;
            message.type = protocol::Type::Result;
            message.result = std::move(result);
            client->connection.send(message);
        }
    }

    HANDLE shutdown_;
    std::mutex configureMutex_; // taken before the others
    std::optional<bool> gpu_; // as this server was started
    std::atomic<uint64_t> nextId_{1};
    std::mutex requestMutex_; // taken before mutex_
    std::mutex mutex_;
    std::vector<std::shared_ptr<Client>> clients_;
    std::map<uint64_t, Route> routes_;
    std::map<uint64_t, Route> suggestRoutes_; // of RequestKind::Suggest: none supersedes another
    std::map<uint64_t, Route> assistRoutes_;  // of RequestKind::Assist: one at most
    UsageLog usage_;
    discord::Presence presence_{update::currentVersion(), usage_};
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

// What is done once an hour: a backup, when it is time for one (autobackup.h), and
// to tell about new releases, as GitHub has them, with a
// notification (a balloon of a tray icon; a toast on Windows 10 and 11).
class UpdateChecker {
public:
    UpdateChecker() : stop_(CreateEventW(nullptr, TRUE, FALSE, nullptr)) {
        thread_ = std::thread([this] { loop(); });
    }
    ~UpdateChecker() {
        SetEvent(stop_);
        fetcher_.cancel();
        thread_.join();
        CloseHandle(stop_);
    }
    UpdateChecker(const UpdateChecker &) = delete;
    UpdateChecker &operator=(const UpdateChecker &) = delete;

private:
    static constexpr UINT kIconMessage = WM_APP + 1;
    static constexpr DWORD kShowMs = 10 * 60 * 1000; // the icon stays this long at most

    struct Shown {
        std::wstring url;
        bool done = false;
    };

    void loop() {
        DWORD wait = update::kFirstCheckDelaySeconds * 1000;
        while (WaitForSingleObject(stop_, wait) == WAIT_TIMEOUT) {
            wait = update::kCheckIntervalSeconds * 1000;
            const Settings settings = Settings::load();
            if (const auto paths = backupPaths();
                settings.getBool("AutoBackup", true) &&
                !backup::backUpIfDue(paths, backup::autoFolder(paths.history), std::time(nullptr))) {
                log(kLogName, "the backup could not be made");
            }
            if (!settings.getBool("CheckForUpdates", true)) {
                continue;
            }
            const auto latest = fetcher_.fetchLatest();
            const std::string state = narrow(localDirectory() + L"\\update-notified.txt");
            // (Without its installer, which comes a few minutes later: told next time.)
            if (latest && latest->installer &&
                update::shouldNotify(*latest, update::currentVersion(), update::readNotified(state))) {
                log(kLogName, "new release " + latest->version);
                if (show(*latest)) {
                    update::writeNotified(state, latest->version);
                }
            }
        }
    }

    static LRESULT CALLBACK windowProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam) {
        auto *shown = reinterpret_cast<Shown *>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        if (message == kIconMessage && shown) {
            switch (LOWORD(lParam)) {
            case NIN_BALLOONUSERCLICK:
            case NIN_SELECT:
            case NIN_KEYSELECT:
                if (!openSettings(L"--updates")) {
                    ShellExecuteW(nullptr, L"open", shown->url.c_str(), nullptr, nullptr,
                                  SW_SHOWNORMAL);
                }
                shown->done = true;
                break;
            case NIN_BALLOONTIMEOUT:
                shown->done = true;
                break;
            default:
                break;
            }
            return 0;
        }
        return DefWindowProcW(hwnd, message, wParam, lParam);
    }

    // Shows the notification and waits until it is clicked, dismissed or the
    // server stops. Returns false if it could not be shown.
    bool show(const update::Release &release) {
        const HINSTANCE instance = GetModuleHandleW(nullptr);
        WNDCLASSEXW wc{sizeof(wc)};
        wc.lpfnWndProc = windowProc;
        wc.hInstance = instance;
        wc.lpszClassName = L"AsterUpdateNotification";
        RegisterClassExW(&wc); // fails harmlessly when already registered
        HWND hwnd = CreateWindowExW(0, wc.lpszClassName, L"Aster", 0, 0, 0, 0, 0, nullptr,
                                    nullptr, instance, nullptr);
        if (!hwnd) {
            return false;
        }
        Shown shown{widen(release.url)};
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(&shown));

        NOTIFYICONDATAW icon{};
        icon.cbSize = sizeof(icon);
        icon.hWnd = hwnd;
        icon.uID = 1;
        icon.uFlags = NIF_ICON | NIF_TIP | NIF_MESSAGE | NIF_INFO;
        icon.uCallbackMessage = kIconMessage;
        icon.hIcon = static_cast<HICON>(LoadImageW(instance, MAKEINTRESOURCEW(IDI_ASTER), IMAGE_ICON,
                                                   GetSystemMetrics(SM_CXSMICON),
                                                   GetSystemMetrics(SM_CYSMICON), 0));
        const HICON own = icon.hIcon;
        if (!icon.hIcon) {
            icon.hIcon = LoadIconW(nullptr, IDI_INFORMATION); // shared: not destroyed
        }
        lstrcpynW(icon.szTip, L"Aster", ARRAYSIZE(icon.szTip));
        lstrcpynW(icon.szInfoTitle, widen("Aster " + release.version + " が公開されました").c_str(),
                  ARRAYSIZE(icon.szInfoTitle));
        lstrcpynW(icon.szInfo,
                  widen(std::string("お使いのバージョンは ") + update::currentVersion() +
                        " です。クリックすると、変わったところを見て更新できます。")
                      .c_str(),
                  ARRAYSIZE(icon.szInfo));
        icon.dwInfoFlags = NIIF_INFO;
        const bool added = Shell_NotifyIconW(NIM_ADD, &icon);
        if (added) {
            icon.uVersion = NOTIFYICON_VERSION_4;
            Shell_NotifyIconW(NIM_SETVERSION, &icon);
            const ULONGLONG until = GetTickCount64() + kShowMs;
            while (!shown.done) {
                const ULONGLONG now = GetTickCount64();
                if (now >= until) {
                    break;
                }
                const DWORD r = MsgWaitForMultipleObjects(1, &stop_, FALSE,
                                                          static_cast<DWORD>(until - now),
                                                          QS_ALLINPUT);
                if (r != WAIT_OBJECT_0 + 1) {
                    break; // stopping, or the time is up
                }
                MSG msg;
                while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
                    TranslateMessage(&msg);
                    DispatchMessageW(&msg);
                }
            }
            Shell_NotifyIconW(NIM_DELETE, &icon);
        } else {
            log(kLogName, "could not show the update notification");
        }
        if (own) {
            DestroyIcon(own);
        }
        DestroyWindow(hwnd);
        return added;
    }

    HANDLE stop_;
    update::Fetcher fetcher_;
    std::thread thread_;
};

int runServer() {
    HANDLE mutex = CreateMutexW(nullptr, TRUE, serverMutexName().c_str());
    if (!mutex || GetLastError() == ERROR_ALREADY_EXISTS) {
        return 0; // already running
    }
    HANDLE shutdown = CreateEventW(nullptr, TRUE, FALSE, serverShutdownEventName().c_str());
    SetProcessPriorityBoost(GetCurrentProcess(), FALSE);
    // The threads that run the model wait for each other after every step. At the
    // usual priority, one that shares its CPU with a busy program holds up all.
    SetPriorityClass(GetCurrentProcess(), ABOVE_NORMAL_PRIORITY_CLASS);
    log(kLogName, "started");
    crashStatePath = gpuStatePath();
    std::signal(SIGABRT, onAbort);
    SetUnhandledExceptionFilter(onCrash);
    {
        UpdateChecker updates;
        Server server(shutdown);
        server.run();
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
    std::vector<std::string> files;
    for (int i = 2; i < argc; ++i) {
        files.push_back(aster::win::narrow(argv[i]));
    }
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
    if (command == L"--learn-from") {
        return aster::win::learnFromTexts(files);
    }
    if (command == L"--lsp") {
        return aster::win::serveEditorHere();
    }
    if (command == aster::win::widen(aster::kTranslatorOption) && files.size() == 2) {
        return aster::runTranslator(files[0], std::atoi(files[1].c_str()));
    }
    return aster::win::runServer();
}
