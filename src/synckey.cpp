#include "synckey.h"

#include "sync.h"
#include "utf8.h"

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <system_error>
#include <thread>
#include <vector>

namespace aster {

namespace {

namespace fs = std::filesystem;

constexpr uintmax_t kMaxFileSize = 64 << 20;

fs::path nextTo(const std::string &history, const char *name) {
    return pathFromUtf8(history).parent_path() / name;
}

// How often what cannot be read now is tried again, in all for as long as replaceFile tries: the
// input method or the program that sends the files may have it, and nobody else then (on
// Windows). It would pass for a file with another passphrase.
constexpr int kTries = 10;
constexpr std::chrono::milliseconds kMoment(20);

std::optional<std::string> readSoon(const fs::path &path) {
    auto contents = fileContents(path);
    std::error_code ec;
    for (int tries = 0; !contents && tries < kTries && fs::exists(path, ec); ++tries) {
        std::this_thread::sleep_for(kMoment);
        contents = fileContents(path);
    }
    return contents;
}

// The name of the file that this device writes ("": it wrote none yet).
std::string ownName(const std::string &history) {
    const std::string state = toU8Path(nextTo(history, "sync-state.tsv"));
    std::error_code ec;
    for (int tries = 0; tries < kTries && fs::exists(pathFromUtf8(state), ec); ++tries) {
        // (Where the state cannot be read now, each has a new name.)
        if (const std::string name = Sync(state).fileName(); Sync(state).fileName() == name) {
            return name;
        }
        std::this_thread::sleep_for(kMoment);
    }
    return {};
}

struct Shared {
    std::string contents; // of an encrypted one
    bool own = false;
    bool encrypted = false;
};

// nullopt: there is no such folder.
std::optional<std::vector<Shared>> filesIn(const std::string &folder, const std::string &own) {
    std::error_code ec;
    if (folder.empty() || !fs::is_directory(pathFromUtf8(folder), ec)) {
        return std::nullopt;
    }
    std::vector<Shared> files;
    for (fs::directory_iterator it(pathFromUtf8(folder), ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code error;
        const std::string name = toU8Path(it->path().filename());
        if (!Sync::isSyncFile(name) || !it->is_regular_file(error) ||
            fs::file_size(it->path(), error) > kMaxFileSize || error) {
            continue;
        }
        Shared file;
        file.encrypted = Sync::isEncryptedFile(name);
        file.own = !own.empty() && (name == own || name == Sync::encryptedName(own));
        if (file.encrypted) {
            file.contents = readSoon(it->path()).value_or("");
        }
        files.push_back(std::move(file));
    }
    return files;
}

bool writeKey(const std::string &history, const secret::Key &key) {
    const fs::path path = nextTo(history, "sync-key");
    fs::path tmp = path;
    tmp += ".tmp";
    std::error_code ec;
    fs::create_directories(path.parent_path(), ec);
    fs::remove(tmp, ec); // (its permissions may be others)
    {
        std::ofstream out(tmp, std::ios::trunc | std::ios::binary);
        // (Before there is anything in it.)
        fs::permissions(tmp, fs::perms::owner_read | fs::perms::owner_write, ec);
        if (!out || !(out << secret::keyText(key)) || !out.flush()) {
            out.close();
            fs::remove(tmp, ec);
            return false;
        }
    }
    return replaceFile(tmp, path);
}

} // namespace

std::string syncKeyPath(const std::string &history) { return toU8Path(nextTo(history, "sync-key")); }

std::optional<secret::Key> readSyncKey(const std::string &history) {
    const auto text = history.empty() ? std::nullopt : readSoon(nextTo(history, "sync-key"));
    return text ? secret::parseKey(*text) : std::nullopt;
}

bool isSyncKeyLost(const std::string &history) {
    std::error_code ec;
    return !history.empty() && !readSyncKey(history) &&
           (fs::exists(nextTo(history, "sync-key"), ec) || ec);
}

SyncJoin joinSync(const std::string &history, const std::string &folder,
                  const std::string &passphrase, bool anyway, secret::Cost cost) {
    const auto files = filesIn(folder, ownName(history));
    if (!files) {
        return SyncJoin::NoFolder;
    }
    // The key of each salt that is there. (Two devices may have begun at the same time: all
    // take the first of these, whichever begins.)
    constexpr size_t kMost = 8;
    std::vector<secret::Key> tried;
    std::optional<secret::Key> chosen;
    bool others = false, opened = false; // files of other devices, and one of these
    for (const auto &file : *files) {
        if (!file.encrypted) {
            continue;
        }
        others = others || !file.own;
        const auto head = secret::keyOf(file.contents);
        if (!head || head->cost.memory > 4 * secret::Cost().memory ||
            head->cost.passes > 4 * secret::Cost().passes) {
            continue; // (of a later version, or not one of these)
        }
        auto known = std::find_if(tried.begin(), tried.end(), [&](const secret::Key &key) {
            return key.salt == head->salt && key.cost == head->cost;
        });
        if (known == tried.end()) {
            const auto key = tried.size() < kMost
                                 ? secret::keyFor(passphrase, head->salt, head->cost)
                                 : std::nullopt;
            if (!key) {
                continue;
            }
            known = tried.insert(tried.end(), *key);
        }
        if (secret::decrypt(file.contents, *known)) {
            opened = opened || !file.own;
            if (!chosen || known->salt < chosen->salt) {
                chosen = *known;
            }
        }
    }
    if (others && !opened && !anyway) {
        return SyncJoin::Wrong;
    }
    if (!chosen) {
        chosen = secret::newKey(passphrase, cost);
    }
    return chosen && writeKey(history, *chosen) ? SyncJoin::Done : SyncJoin::Failed;
}

bool leaveSync(const std::string &history, const std::string &folder) {
    std::error_code ec;
    const fs::path path = nextTo(history, "sync-key");
    if (!removeFile(path) || fs::exists(path, ec)) { // (the input method may be reading it)
        return false;
    }
    // (Else the others would take this device for one that encrypts still. The program that sends
    // the files to them may have it open for longer than a moment.)
    if (const std::string own = ownName(history); !own.empty() && !folder.empty()) {
        const fs::path file = pathFromUtf8(folder) / pathFromUtf8(Sync::encryptedName(own));
        for (int tries = 0; tries < 5 && !removeFile(file); ++tries) {
        }
    }
    return true;
}

SyncLook lookAtSync(const std::string &history, const std::string &folder) {
    SyncLook look;
    const auto key = readSyncKey(history);
    look.encrypted = key.has_value();
    const auto files = filesIn(folder, ownName(history));
    look.folder = files.has_value();
    for (const auto &file : files.value_or(std::vector<Shared>())) {
        if (file.own) {
            continue;
        }
        if (!file.encrypted) {
            ++look.plain;
        } else if (key && secret::decrypt(file.contents, *key)) {
            ++look.readable;
        } else {
            ++look.locked;
        }
    }
    return look;
}

std::string syncLookText(const SyncLook &look) {
    const auto count = [](size_t n) { return std::to_string(n); };
    if (!look.folder) {
        return look.encrypted ? "暗号化します。今は、共有するフォルダーがありません。"
                              : "暗号化すると、共有するファイルを合言葉なしでは読めなくなります。先に、共有する"
                                "フォルダーを決めてください。";
    }
    if (!look.encrypted) {
        return look.locked > 0
                   ? "ほかの端末のファイルが暗号化されています。合言葉を入れるまで、この端末は共有しません。"
                   : "共有するファイルは、暗号化していません。";
    }
    std::string text = "共有するファイルを暗号化しています。";
    if (look.locked > 0) {
        text += "読めないファイルが " + count(look.locked) +
                " 個あります（合言葉の違う端末か、使わなくなった端末のもの）。";
    }
    if (look.plain > 0) {
        text += "暗号化していないファイルが " + count(look.plain) + " 個あります（ほかの端末のもの）。";
    }
    return text;
}

} // namespace aster
