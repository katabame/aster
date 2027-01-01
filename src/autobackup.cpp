#include "autobackup.h"

#include "history.h"
#include "utf8.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <optional>
#include <system_error>

namespace aster::backup {

namespace {

namespace fs = std::filesystem;

constexpr std::string_view kBegin = "aster-", kEnd = ".txt";

// The day of aster-20270102.txt (0: it is another file).
int dayOf(const std::string &name) {
    if (name.size() != kBegin.size() + 8 + kEnd.size() || !name.starts_with(kBegin) || !name.ends_with(kEnd)) {
        return 0;
    }
    int day = 0;
    for (const char c : std::string_view(name).substr(kBegin.size(), 8)) {
        if (c < '0' || c > '9') {
            return 0;
        }
        day = day * 10 + (c - '0');
    }
    return day;
}

int localDayOf(int64_t now) {
    const auto time = static_cast<std::time_t>(now);
    std::tm local{};
#ifdef _WIN32
    localtime_s(&local, &time);
#else
    localtime_r(&time, &local);
#endif
    return (local.tm_year + 1900) * 10000 + (local.tm_mon + 1) * 100 + local.tm_mday;
}

// Seconds since it was written (as the clock of files has it).
std::optional<int64_t> ageOf(const std::string &file) {
    std::error_code ec;
    const auto time = fs::last_write_time(pathFromUtf8(file), ec);
    return ec ? std::nullopt
              : std::optional<int64_t>(std::chrono::duration_cast<std::chrono::seconds>(
                                           fs::file_time_type::clock::now() - time)
                                           .count());
}

} // namespace

std::string autoFolder(const std::string &history) {
    return toU8Path(pathFromUtf8(history).parent_path() / "backups");
}

std::vector<Made> madeBackups(const std::string &folder) {
    std::vector<Made> out;
    std::error_code ec;
    for (fs::directory_iterator it(pathFromUtf8(folder), ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code unknown;
        const int day = dayOf(toU8Path(it->path().filename()));
        const auto size = it->file_size(unknown);
        if (day > 0 && !unknown && it->is_regular_file(unknown)) {
            out.push_back({toU8Path(it->path()), day, size});
        }
    }
    std::sort(out.begin(), out.end(), [](const Made &a, const Made &b) { return a.day > b.day; });
    return out;
}

std::string nameOf(const Made &made) {
    char size[32];
    if (made.size < 1'000'000) {
        std::snprintf(size, sizeof(size), "%llu KB", static_cast<unsigned long long>((made.size + 999) / 1000));
    } else {
        std::snprintf(size, sizeof(size), "%.1f MB", static_cast<double>(made.size) / 1e6);
    }
    return std::to_string(made.day / 10000) + "年" + std::to_string(made.day / 100 % 100) + "月" +
           std::to_string(made.day % 100) + "日（" + size + "）";
}

bool backUpIfDue(const Paths &paths, const std::string &folder, int64_t now) {
    constexpr int64_t kWeek = int64_t{kBackupDays} * 24 * 3600, kSoon = 3600;
    const std::vector<Made> there = madeBackups(folder);
    if (!there.empty()) {
        // (A clock that was wrong for a while must not stop them for ever.)
        const auto age = ageOf(there.front().file);
        if (!age || (*age >= -kSoon && *age < kWeek)) {
            return true;
        }
    }
    std::error_code ec;
    const auto written = [&ec](const std::string &path) {
        const auto size = path.empty() ? 0 : fs::file_size(pathFromUtf8(path), ec);
        return !ec && size > 0;
    };
    if (!written(paths.history) && !written(paths.userDictionary)) {
        return true; // (nobody would miss anything)
    }
    const std::string day = std::to_string(localDayOf(now));
    const std::string file = toU8Path(pathFromUtf8(folder) / (std::string(kBegin) + day + std::string(kEnd)));
    const std::string made = file + ".new";
    if (save(paths, made) != Error::None) {
        removeFile(pathFromUtf8(made));
        return false;
    }
    if (!there.empty()) {
        const auto last = fileContents(pathFromUtf8(there.front().file));
        if (last && last == fileContents(pathFromUtf8(made))) {
            removeFile(pathFromUtf8(made)); // (nothing changed: this is as good as a new one)
            fs::last_write_time(pathFromUtf8(there.front().file), fs::file_time_type::clock::now(), ec);
            return !ec;
        }
    }
    if (!replaceFile(pathFromUtf8(made), pathFromUtf8(file))) {
        removeFile(pathFromUtf8(made));
        return false;
    }
    const std::vector<Made> all = madeBackups(folder);
    for (size_t i = kBackupsKept; i < all.size(); ++i) {
        removeFile(pathFromUtf8(all[i].file));
    }
    return true;
}

// What was forgotten -----------------------------------------------------------

BackupForgetter::~BackupForgetter() {
    {
        std::lock_guard lock(mutex_);
        stopping_ = true;
        changed_.notify_all();
    }
    if (thread_.joinable()) {
        thread_.join();
    }
}

void BackupForgetter::setFolder(const std::string &folder) {
    std::lock_guard lock(mutex_);
    folder_ = folder;
}

void BackupForgetter::forget(const std::string &reading, const std::string &text) {
    std::lock_guard lock(mutex_);
    forgotten_.emplace_back(reading, text);
    wake();
}

void BackupForgetter::forgetAll() {
    std::lock_guard lock(mutex_);
    all_ = true;
    wake();
}

void BackupForgetter::finish() {
    std::unique_lock lock(mutex_);
    changed_.wait(lock, [this] { return forgotten_.empty() && !all_ && !busy_; });
}

// (With the lock.)
void BackupForgetter::wake() {
    if (folder_.empty()) {
        forgotten_.clear();
        all_ = false;
        return;
    }
    if (!thread_.joinable()) {
        thread_ = std::thread([this] { run(); });
    }
    changed_.notify_all();
}

void BackupForgetter::run() {
    std::unique_lock lock(mutex_);
    for (;;) {
        changed_.wait(lock, [this] { return stopping_ || all_ || !forgotten_.empty(); });
        if (!all_ && forgotten_.empty()) {
            return;
        }
        const auto forgotten = std::exchange(forgotten_, {});
        const bool all = std::exchange(all_, false);
        const std::string folder = folder_;
        busy_ = true;
        lock.unlock();
        for (const Made &made : madeBackups(folder)) {
            // (Most of what is forgotten was only just learned, and is in none of them.)
            const auto text = all ? std::nullopt : fileContents(pathFromUtf8(made.file));
            if (text && std::none_of(forgotten.begin(), forgotten.end(), [&](const auto &word) {
                    return text->find("\t" + word.second) != std::string::npos;
                })) {
                continue;
            }
            changeHistory(made.file, [&](const std::string &text) {
                if (all) {
                    return std::string();
                }
                UserHistory history;
                history.assign(UserHistory::parse(text));
                bool changed = false;
                for (const auto &[reading, word] : forgotten) {
                    changed = history.forget(reading, word) || changed;
                }
                return changed ? history.text() : text;
            });
        }
        lock.lock();
        busy_ = false;
        changed_.notify_all();
    }
}

} // namespace aster::backup
