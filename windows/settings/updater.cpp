#include "updater.h"

#include "common.h"
#include "sha256.h"

#include <filesystem>
#include <system_error>
#include <utility>

namespace aster::win {

namespace {

constexpr DWORD kRestartCode = ERROR_SUCCESS_REBOOT_REQUIRED; // (asked for below)
constexpr DWORD kRefusedCode = 2; // of Inno Setup: "Cancel" when Windows asked for the rights
constexpr int kBusyTries = 50; // 100 ms each

// For the log.
const char *nameOf(Updater::Stage stage) {
    using Stage = Updater::Stage;
    switch (stage) {
    case Stage::Done: return "done";
    case Stage::DoneOnRestart: return "done once Windows is restarted";
    case Stage::Stopped: return "stopped";
    case Stage::Refused: return "refused";
    case Stage::NotFetched: return "not fetched";
    case Stage::NotSaved: return "not saved";
    case Stage::Wrong: return "not the file that GitHub has";
    case Stage::NotStarted: return "not started";
    default: return "failed";
    }
}

// What an earlier update left there, and the directory, if there is nothing else in it. (Not
// what is in directories there: there are none.)
void clear(const std::wstring &directory) {
    std::error_code ec;
    for (const auto &entry : std::filesystem::directory_iterator(directory, ec)) {
        DeleteFileW(entry.path().c_str());
    }
    RemoveDirectoryW(directory.c_str());
}

// Opens it so that nobody can change it, nor put another in its place, until it is closed.
HANDLE openLocked(const std::wstring &path) {
    HANDLE file = INVALID_HANDLE_VALUE;
    for (int i = 0; i < kBusyTries; ++i) { // (what looks for viruses may have it for a moment)
        file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                           FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file != INVALID_HANDLE_VALUE || GetLastError() != ERROR_SHARING_VIOLATION) {
            break;
        }
        Sleep(100);
    }
    return file;
}

} // namespace

Updater::Updater(update::Source source, std::wstring directory)
    : source_(std::move(source)), directory_(std::move(directory)),
      leaving_(CreateEventW(nullptr, TRUE, FALSE, nullptr)) {
    clear(directory_);
}

Updater::~Updater() {
    SetEvent(leaving_);
    stop();
    if (fetcher_) {
        fetcher_->cancel(); // (also while it looks)
    }
    if (thread_.joinable()) {
        thread_.join();
    }
    CloseHandle(leaving_);
}

bool Updater::busy() const {
    const Stage stage = status().stage;
    return stage == Stage::Looking || stage == Stage::Fetching || stage == Stage::Installing;
}

Updater::Status Updater::status() const {
    std::lock_guard lock(mutex_);
    return status_;
}

std::vector<update::Release> Updater::releases() const {
    std::lock_guard lock(mutex_);
    return releases_;
}

void Updater::start(Stage stage) {
    if (thread_.joinable()) {
        thread_.join();
    }
    fetcher_ = std::make_unique<update::Fetcher>(source_);
    std::lock_guard lock(mutex_);
    status_ = {stage};
    stopped_ = false;
}

void Updater::end(Stage stage, unsigned long code) {
    std::lock_guard lock(mutex_);
    status_.stage = stage;
    status_.code = code;
}

void Updater::look() {
    if (busy()) {
        return;
    }
    start(Stage::Looking);
    thread_ = std::thread([this] {
        auto releases = fetcher_->fetchReleases();
        std::lock_guard lock(mutex_);
        status_.stage = releases && !releases->empty() ? Stage::Looked : Stage::NotReached;
        if (status_.stage == Stage::Looked) {
            releases_ = std::move(*releases);
        }
    });
}

void Updater::install(const update::Installer &installer) {
    if (busy()) {
        return;
    }
    start(Stage::Fetching);
    thread_ = std::thread([this, installer] {
        fetchAndRun(installer);
        clear(directory_);
        const Status ended = status();
        log(L"settings", "update with " + installer.url + ": " + nameOf(ended.stage) + ", code " +
                             std::to_string(ended.code));
    });
}

void Updater::stop() {
    {
        std::lock_guard lock(mutex_);
        if (status_.stage != Stage::Fetching) {
            return;
        }
        stopped_ = true;
    }
    fetcher_->cancel();
}

void Updater::fetchAndRun(const update::Installer &installer) {
    const std::wstring path = directory_ + L"\\" + widen(installer.url.substr(installer.url.rfind('/') + 1));
    clear(directory_);
    std::error_code ec;
    std::filesystem::create_directories(directory_, ec);
    const HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                                    FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        end(Stage::NotSaved, GetLastError());
        return;
    }
    DWORD error = 0;
    uint64_t fetched = 0;
    const bool all = fetcher_->fetch(installer, [&](std::string_view piece) {
        DWORD written = 0;
        if (!WriteFile(file, piece.data(), static_cast<DWORD>(piece.size()), &written, nullptr)) {
            error = GetLastError();
            return false;
        }
        fetched += piece.size();
        std::lock_guard lock(mutex_);
        status_.fetched = fetched;
        return fetched <= installer.size && !stopped_;
    });
    CloseHandle(file);
    {
        // (From here on it cannot be stopped.)
        std::lock_guard lock(mutex_);
        status_.stage = stopped_                            ? Stage::Stopped
                        : error != 0                        ? Stage::NotSaved
                        : fetched > installer.size          ? Stage::Wrong
                        : !all || fetched < installer.size ? Stage::NotFetched
                                                            : Stage::Installing;
        status_.code = error;
        if (status_.stage != Stage::Installing) {
            return;
        }
    }
    run(path, installer);
}

void Updater::run(const std::wstring &path, const update::Installer &installer) {
    // What is looked at here is what is run: it stays open until the installer has ended.
    const HANDLE file = openLocked(path);
    if (file == INVALID_HANDLE_VALUE) {
        end(Stage::NotStarted, GetLastError());
        return;
    }
    const bool same = sha256Of(file) == installer.sha256;
    if (!same || WaitForSingleObject(leaving_, 0) == WAIT_OBJECT_0) {
        CloseHandle(file);
        end(same ? Stage::Stopped : Stage::Wrong);
        return;
    }
    // Only its progress is shown, and it cannot be stopped halfway, when some files would be
    // moved aside with nothing in their place (aster.iss).
    std::wstring command = L"\"" + path + L"\" /SILENT /SUPPRESSMSGBOXES /NORESTART /NOCANCEL /RESTARTEXITCODE=" +
                           std::to_wstring(kRestartCode);
    wchar_t system[MAX_PATH] = {}; // (not where it was started, which may be a directory to be removed)
    GetSystemDirectoryW(system, MAX_PATH);
    STARTUPINFOW si{sizeof(si)};
    PROCESS_INFORMATION started{};
    if (!CreateProcessW(path.c_str(), command.data(), nullptr, nullptr, FALSE, 0, nullptr, system, &si,
                        &started)) {
        const DWORD error = GetLastError();
        CloseHandle(file);
        end(Stage::NotStarted, error);
        return;
    }
    AllowSetForegroundWindow(started.dwProcessId);
    CloseHandle(started.hThread);
    const HANDLE events[] = {started.hProcess, leaving_};
    DWORD code = STILL_ACTIVE;
    if (WaitForMultipleObjects(2, events, FALSE, INFINITE) == WAIT_OBJECT_0) {
        GetExitCodeProcess(started.hProcess, &code);
    }
    CloseHandle(started.hProcess);
    CloseHandle(file);
    end(code == 0              ? Stage::Done
        : code == kRestartCode ? Stage::DoneOnRestart
        : code == kRefusedCode ? Stage::Refused
                               : Stage::Failed,
        code);
}

} // namespace aster::win
