#pragma once

// The backups that Aster makes by itself, once a week, on this computer only: in the folder
// "backups" next to what was learned, each as that of the settings window (backup.h), not
// encrypted, as what it is made of is not. The last five are kept.

#include "backup.h"

#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace aster::backup {

inline constexpr size_t kBackupsKept = 5;
inline constexpr int kBackupDays = 7;

std::string autoFolder(const std::string &history);

struct Made {
    std::string file;
    int day = 0; // 20270102
    uint64_t size = 0;
};
// Those there are, the newest first.
std::vector<Made> madeBackups(const std::string &folder);
// 2027年1月2日（1.2 MB）
std::string nameOf(const Made &made);

// Makes one if the last is a week old, or there is none, and there is something in it. One that
// would be the same as the last is not made again. False: it is due and failed.
bool backUpIfDue(const Paths &paths, const std::string &folder, int64_t now);

// Takes what was forgotten out of these backups as well, soon: on a thread of its own.
class BackupForgetter {
public:
    BackupForgetter() = default;
    ~BackupForgetter(); // (what is still to do is done first)
    BackupForgetter(const BackupForgetter &) = delete;
    BackupForgetter &operator=(const BackupForgetter &) = delete;

    void setFolder(const std::string &folder);
    // The text, for all readings that begin like this.
    void forget(const std::string &reading, const std::string &text);
    void forgetAll();
    void finish(); // (for tests: waits until it is done)

private:
    void wake();
    void run();

    std::mutex mutex_;
    std::condition_variable changed_;
    std::string folder_;
    std::vector<std::pair<std::string, std::string>> forgotten_;
    bool all_ = false, busy_ = false, stopping_ = false;
    std::thread thread_;
};

} // namespace aster::backup
