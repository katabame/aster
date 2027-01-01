#include "translation.h"

#include "utf8.h"

#include <array>
#include <cstring>

#ifdef _WIN32
#include <windows.h>
#else
#include <cerrno>
#include <csignal>
#include <utility>
#include <fcntl.h>
#include <spawn.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

extern char **environ;
#endif

namespace aster {

namespace {

constexpr size_t kLongest = 1 << 20; // bytes, of a text: more is no text

#ifdef _WIN32

HANDLE handleOf(std::intptr_t end) { return reinterpret_cast<HANDLE>(end); }

std::intptr_t numberOf(HANDLE handle) { return reinterpret_cast<std::intptr_t>(handle); }

size_t readSome(std::intptr_t end, char *to, size_t size) {
    DWORD got = 0;
    return ReadFile(handleOf(end), to, static_cast<DWORD>(size), &got, nullptr) ? got : 0;
}

size_t writeSome(std::intptr_t end, const char *from, size_t size) {
    DWORD put = 0;
    return WriteFile(handleOf(end), from, static_cast<DWORD>(size), &put, nullptr) ? put : 0;
}

#else

size_t readSome(std::intptr_t end, char *to, size_t size) {
    ssize_t got = 0;
    while ((got = read(static_cast<int>(end), to, size)) < 0 && errno == EINTR) {
    }
    return got > 0 ? static_cast<size_t>(got) : 0;
}

// (Without a signal if nobody reads it any more: Fcitx is not to end by that.)
size_t writeSome(std::intptr_t end, const char *from, size_t size) {
    ssize_t put = 0;
    do {
        put = send(static_cast<int>(end), from, size, MSG_NOSIGNAL);
        if (put < 0 && errno == ENOTSOCK) {
            put = write(static_cast<int>(end), from, size);
        }
    } while (put < 0 && errno == EINTR);
    return put > 0 ? static_cast<size_t>(put) : 0;
}

#endif

bool readAll(std::intptr_t end, char *to, size_t size) {
    for (size_t got = 0; size > 0; to += got, size -= got) {
        if ((got = readSome(end, to, size)) == 0) {
            return false;
        }
    }
    return true;
}

// The length of a text in four bytes, and the text.
bool send(std::intptr_t end, std::string_view text) {
    std::string all(4, '\0');
    for (size_t i = 0; i < all.size(); ++i) {
        all[i] = static_cast<char>((text.size() >> (8 * i)) & 0xFF);
    }
    all += text;
    for (size_t at = 0, put = 0; at < all.size(); at += put) {
        if ((put = writeSome(end, all.data() + at, all.size() - at)) == 0) {
            return false;
        }
    }
    return true;
}

std::optional<std::string> receive(std::intptr_t end) {
    std::array<char, 4> head{};
    if (!readAll(end, head.data(), head.size())) {
        return std::nullopt;
    }
    size_t size = 0;
    for (size_t i = 0; i < head.size(); ++i) {
        size |= static_cast<size_t>(static_cast<unsigned char>(head[i])) << (8 * i);
    }
    std::string text(size <= kLongest ? size : 0, '\0');
    return size <= kLongest && readAll(end, text.data(), size) ? std::optional(std::move(text))
                                                               : std::nullopt;
}

// What comes before a text that is to be put into another language: its code, between two of
// these. (No text has any.)
constexpr char kLanguageMark = '\x01';

std::optional<ToTranslate> withLanguage(std::optional<std::string> text) {
    if (!text) {
        return std::nullopt;
    }
    ToTranslate out;
    if (const size_t end = text->find(kLanguageMark, 1); text->starts_with(kLanguageMark) && end != text->npos) {
        out.language = text->substr(1, end - 1);
        text->erase(0, end + 1);
    }
    out.text = std::move(*text);
    return out;
}

} // namespace

bool knowsLanguages(std::string_view path) {
    const size_t name = path.find_last_of("/\\");
    path.remove_prefix(name == std::string_view::npos ? 0 : name + 1);
    return path.starts_with("plamo-");
}

void Translation::allow() {
    std::lock_guard lock(mutex_);
    cancelled_ = false;
}

Translation::Answer Translation::ask(const std::vector<std::string> &command, const std::string &text,
                                     const std::string &language) {
    const std::string sent = language.empty() ? text : kLanguageMark + language + kLanguageMark + text;
    for (bool fresh = false; !fresh;) {
        std::intptr_t to = -1, from = -1;
        {
            std::lock_guard lock(mutex_);
            if (cancelled_) {
                return {};
            }
            if (command != command_) {
                drop();
            }
            fresh = process_ == 0;
            if (command.empty() || (fresh && !start(command))) {
                return {"", "翻訳するプログラムを起動できません"};
            }
            to = to_;
            from = from_;
        }
        // (cancel() ends the program meanwhile, but leaves these open.)
        std::optional<std::string> answer;
        if (send(to, sent)) {
            answer = receive(from);
        }
        if (answer && !answer->empty()) {
            const std::string told = answer->substr(1);
            return answer->front() == '+' ? Answer{told, ""} : Answer{"", told};
        }
        std::lock_guard lock(mutex_);
        drop();
        if (cancelled_) {
            return {};
        }
        // (One that was there before may have ended since: then there is another try.)
    }
    return {"", "翻訳するプログラムが途中で終わりました（メモリが足りないのかもしれません）"};
}

void Translation::cancel() {
    std::lock_guard lock(mutex_);
    cancelled_ = true;
    kill();
}

void Translation::end() {
    std::lock_guard lock(mutex_);
    drop();
}

bool Translation::running() const {
    std::lock_guard lock(mutex_);
    return process_ != 0;
}

#ifdef _WIN32

bool Translation::start(const std::vector<std::string> &command) {
    SECURITY_ATTRIBUTES inherited{sizeof(inherited), nullptr, TRUE};
    HANDLE theirIn = nullptr, ourOut = nullptr, ourIn = nullptr, theirOut = nullptr;
    if (!CreatePipe(&theirIn, &ourOut, &inherited, 0)) {
        return false;
    }
    if (!CreatePipe(&ourIn, &theirOut, &inherited, 0)) {
        CloseHandle(theirIn);
        CloseHandle(ourOut);
        return false;
    }
    SetHandleInformation(ourOut, HANDLE_FLAG_INHERIT, 0);
    SetHandleInformation(ourIn, HANDLE_FLAG_INHERIT, 0);
    // It gets these two handles, and no other that happens to be there.
    HANDLE both[] = {theirIn, theirOut};
    SIZE_T size = 0;
    InitializeProcThreadAttributeList(nullptr, 1, 0, &size);
    std::vector<char> room(size);
    STARTUPINFOEXW with{};
    with.StartupInfo.cb = sizeof(with);
    with.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    with.StartupInfo.hStdInput = theirIn;
    with.StartupInfo.hStdOutput = theirOut;
    with.lpAttributeList = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(room.data());
    std::wstring line;
    for (const std::string &part : command) { // (none has a quotation mark: a path, a number)
        line += (line.empty() ? L"\"" : L" \"") + pathFromUtf8(part).wstring() + L"\"";
    }
    PROCESS_INFORMATION started{};
    bool runs = InitializeProcThreadAttributeList(with.lpAttributeList, 1, 0, &size) != FALSE;
    if (runs) {
        runs = UpdateProcThreadAttribute(with.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST,
                                         both, sizeof(both), nullptr, nullptr) &&
               CreateProcessW(pathFromUtf8(command.front()).c_str(), line.data(), nullptr, nullptr,
                              TRUE, EXTENDED_STARTUPINFO_PRESENT | CREATE_NO_WINDOW, nullptr, nullptr,
                              &with.StartupInfo, &started);
        DeleteProcThreadAttributeList(with.lpAttributeList);
    }
    CloseHandle(theirIn);
    CloseHandle(theirOut);
    if (!runs) {
        CloseHandle(ourIn);
        CloseHandle(ourOut);
        return false;
    }
    CloseHandle(started.hThread);
    to_ = numberOf(ourOut);
    from_ = numberOf(ourIn);
    process_ = numberOf(started.hProcess);
    command_ = command;
    return true;
}

void Translation::kill() {
    if (process_ != 0) {
        TerminateProcess(handleOf(process_), 1); // (it has nothing to tidy up)
    }
}

void Translation::drop() {
    if (process_ != 0) {
        kill();
        CloseHandle(handleOf(process_));
        CloseHandle(handleOf(to_));
        CloseHandle(handleOf(from_));
    }
    process_ = 0;
    to_ = from_ = -1;
    command_.clear();
}

std::optional<ToTranslate> nextToTranslate() {
    return withLanguage(receive(numberOf(GetStdHandle(STD_INPUT_HANDLE))));
}

bool answerTranslation(bool translated, std::string_view text) {
    return send(numberOf(GetStdHandle(STD_OUTPUT_HANDLE)), (translated ? "+" : "-") + std::string(text));
}

#else

bool Translation::start(const std::vector<std::string> &command) {
    int ends[2];
    if (socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, ends) != 0) {
        return false;
    }
    std::vector<std::string> arguments = command;
    std::vector<char *> argv;
    for (std::string &argument : arguments) {
        argv.push_back(argument.data());
    }
    argv.push_back(nullptr);
    posix_spawn_file_actions_t actions;
    posix_spawn_file_actions_init(&actions);
    posix_spawn_file_actions_adddup2(&actions, ends[1], STDIN_FILENO);
    posix_spawn_file_actions_adddup2(&actions, ends[1], STDOUT_FILENO);
    posix_spawn_file_actions_addopen(&actions, STDERR_FILENO, "/dev/null", O_WRONLY, 0);
    // (Fcitx has signals blocked: this one is to end when the system says so.)
    posix_spawnattr_t attributes;
    posix_spawnattr_init(&attributes);
    sigset_t none;
    sigemptyset(&none);
    posix_spawnattr_setsigmask(&attributes, &none);
    posix_spawnattr_setflags(&attributes, POSIX_SPAWN_SETSIGMASK);
    pid_t pid = 0;
    const bool runs = posix_spawnp(&pid, argv.front(), &actions, &attributes, argv.data(), environ) == 0;
    posix_spawnattr_destroy(&attributes);
    posix_spawn_file_actions_destroy(&actions);
    close(ends[1]);
    if (!runs) {
        close(ends[0]);
        return false;
    }
    to_ = from_ = ends[0];
    process_ = pid;
    command_ = command;
    return true;
}

void Translation::kill() {
    // (Not another program that has its number by now: Fcitx reaps those that ended, too.)
    if (process_ > 0 && waitpid(static_cast<pid_t>(process_), nullptr, WNOHANG) == 0) {
        ::kill(static_cast<pid_t>(process_), SIGKILL); // (it has nothing to tidy up)
    }
}

void Translation::drop() {
    if (process_ != 0) {
        kill();
        while (waitpid(static_cast<pid_t>(process_), nullptr, 0) < 0 && errno == EINTR) {
        }
        close(static_cast<int>(to_));
    }
    process_ = 0;
    to_ = from_ = -1;
    command_.clear();
}

std::optional<ToTranslate> nextToTranslate() { return withLanguage(receive(STDIN_FILENO)); }

bool answerTranslation(bool translated, std::string_view text) {
    return send(STDOUT_FILENO, (translated ? "+" : "-") + std::string(text));
}

#endif

} // namespace aster
