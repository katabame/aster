// The encryption of the backup and of what devices share.

#include "tests.h"

#include <mutex>
#include <numeric>

namespace fs = std::filesystem;
namespace secret = aster::secret;

namespace {

// (As little work as there can be: what it is worth is not tested.)
constexpr secret::Cost kLittle{64, 1};

std::string yes(bool b) { return b ? "y" : "n"; }

std::string contentsOf(const fs::path &path) {
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), {}};
}

void write(const fs::path &path, const std::string &text) {
    std::ofstream(path, std::ios::binary) << text;
}

std::string fromHex(std::string_view digits) {
    std::string out;
    for (size_t i = 0; i + 1 < digits.size(); i += 2) {
        out += static_cast<char>(std::stoi(std::string(digits.substr(i, 2)), nullptr, 16));
    }
    return out;
}

} // namespace

void secretTests() {
    const std::string text = std::string("きょう\t今日\n\0x\n", 21);
    const auto key = secret::newKey("correct horse", kLittle);
    const auto file = secret::encrypt(text, *key);
    expect("secret", secret::decrypt(*file, *key).value_or("-"), text);
    expect("secret-empty", secret::decrypt(*secret::encrypt("", *key), *key).value_or("-"), "");
    expect("secret-hidden", yes(file->find("今日") != std::string::npos), "n");
    expect("secret-again", yes(*secret::encrypt(text, *key) == *file), "n");
    expect("secret-kind", yes(secret::isEncrypted(*file)) + yes(secret::isEncrypted(text)) +
                              yes(secret::isEncrypted("")) + yes(secret::isOfLaterVersion(*file)),
           "ynnn");
    // On another computer the key is made of the passphrase and of the file.
    const auto head = secret::keyOf(*file);
    const auto same = secret::keyFor("correct horse", head->salt, head->cost);
    expect("secret-elsewhere", secret::decrypt(*file, *same).value_or("-"), text);
    const auto other = secret::keyFor("correct Horse", head->salt, head->cost);
    expect("secret-wrong", secret::decrypt(*file, *other).value_or("-"), "-");
    expect("secret-other-salt", secret::decrypt(*file, *secret::newKey("correct horse", kLittle)).value_or("-"),
           "-");
    // Whatever is changed or missing is noticed, also in its first line.
    size_t accepted = 0;
    for (size_t i = 0; i < file->size(); ++i) {
        std::string changed = *file;
        changed[i] = static_cast<char>(changed[i] ^ 1);
        accepted += secret::decrypt(changed, *key).has_value();
        const auto made = secret::keyOf(changed);
        accepted += made && made->cost.memory <= 1024 && made->cost.passes < 4 &&
                    secret::decrypt(changed, *secret::keyFor("correct horse", made->salt, made->cost));
        accepted += secret::decrypt(file->substr(0, i), *key).has_value();
    }
    expect("secret-changed", std::to_string(accepted) + yes(secret::decrypt(*file + "x", *key).has_value()), "0n");
    std::string bad;
    const std::string salt(32, 'a'), nonce(48, 'b');
    for (const std::string &line : std::vector<std::string>{
          "1\t64\t1\t" + salt + "\t" + nonce, "2\t64\t1\t" + salt + "\t" + nonce, "1\t7\t1\t" + salt + "\t" + nonce,
          "1\t99999999\t1\t" + salt + "\t" + nonce, "1\t64\t0\t" + salt + "\t" + nonce,
          "1\t64\t21\t" + salt + "\t" + nonce, "1\t64\t1\t" + salt, "1\t64\t1\t" + salt + "a\t" + nonce,
          "1\t64\t1\t" + salt + "\t" + nonce + "\tx", "1\t-64\t1\t" + salt + "\t" + nonce,
          "1\t64\t1\t" + salt + "\t" + std::string(48, 'g')}) {
        const std::string made = "Aster encrypted " + line + "\n" + std::string(16, 'x');
        bad += yes(secret::keyOf(made).has_value()) + (secret::isOfLaterVersion(made) ? "+" : "");
    }
    expect("secret-heads", bad, "yn+nnnnnnnnn");

    // What another implementation of the same (OpenSSL and Python) made.
    const std::string made =
        "Aster encrypted 1\t1024\t2\t000102030405060708090a0b0c0d0e0f\t"
        "6465666768696a6b6c6d6e6f707172737475767778797a7b\n" +
        fromHex("3d3fa26c27067e1de1916507d2f6feb77a759b9e78351019845b15e914d9298479");
    const auto its = secret::keyOf(made);
    expect("secret-other-program",
           secret::decrypt(made, *secret::keyFor("合言葉 1", its->salt, its->cost)).value_or("-"), "きょう\t今日\n");
    secret::Salt counting{};
    std::iota(counting.begin(), counting.end(), uint8_t{0});
    const auto usual = secret::keyFor("password", counting, {});
    expect("secret-key", secret::keyText(*usual),
           "Aster key 1\t65536\t3\t000102030405060708090a0b0c0d0e0f\t"
           "def6fd068289b9a0cf1114f8e978a2c4dab6faef377d895b9c2d59fc93fc5653\n");
    expect("secret-key-read", yes(secret::parseKey(secret::keyText(*usual)) == usual) +
                                  yes(secret::parseKey("").has_value()) +
                                  yes(secret::parseKey("Aster key 2\t64\t1\t" + salt + "\t" + salt + salt).has_value()) +
                                  yes(secret::parseKey("Aster key 1\t64\t1\t" + salt + "\t" + salt + salt).has_value()) +
                                  yes(secret::parseKey("Aster key 1\t64\t1\t" + salt + "\t" + salt).has_value()),
           "ynnyn");

    const std::string one = secret::newPassphrase(), two = secret::newPassphrase();
    expect("passphrase-new", std::to_string(one.size()) + yes(one != two) + yes(secret::passphraseOf(one) == one) +
                                 std::to_string(std::count(one.begin(), one.end(), '-')) +
                                 yes(one.find_first_of("lo01 ") != std::string::npos),
           "24yy4n");
    expect("passphrase-copied", secret::passphraseOf(" \t合 言葉\r\n") + "|" + secret::passphraseOf(" \n") + "|", "合 言葉||");
}

// Devices that share a folder with encrypted files.
void encryptedSyncTests() {
    using namespace std::chrono_literals;
    using aster::SyncJoin;
    using aster::toU8Path;
    const fs::path dir = fs::temp_directory_path() / "aster-test-secret", shared = dir / "shared";
    fs::remove_all(dir);
    fs::create_directories(shared);
    struct Device {
        std::string history;
        std::unique_ptr<aster::LocalBackend> backend;
        std::vector<std::string> errors;
        std::mutex mutex;
        const std::string folder;
        Device(const fs::path &at, const fs::path &shared) : folder(toU8Path(shared)) {
            fs::create_directories(at);
            history = toU8Path(at / "history.tsv");
        }
        void start() {
            backend = std::make_unique<aster::LocalBackend>(
                [](aster::ConversionResult) {},
                [this](const std::string &error) {
                    std::lock_guard lock(mutex);
                    errors.push_back(error);
                });
            backend->setHistoryPath(history);
            configure();
        }
        void configure() { backend->setSyncFolder(folder, 10ms); }
        bool knows(const std::string &text) { // (as it is on the disk)
            aster::UserHistory now;
            now.load(history);
            return std::any_of(now.entries().begin(), now.entries().end(),
                               [&](const auto &entry) { return entry.text == text; });
        }
        std::string told() {
            std::lock_guard lock(mutex);
            return errors.empty() ? "" : errors.back();
        }
        // What came of it, and how it looks then.
        std::string join(const std::string &passphrase, bool anyway = false) {
            switch (aster::joinSync(history, folder, passphrase, anyway, kLittle)) {
            case SyncJoin::Done: return "done " + look();
            case SyncJoin::Wrong: return "wrong " + look();
            case SyncJoin::NoFolder: return "no folder " + look();
            case SyncJoin::Failed: break;
            }
            return "failed";
        }
        std::string look() {
            const auto look = aster::lookAtSync(history, folder);
            return (look.folder ? "" : "none ") + std::string(look.encrypted ? "key " : "- ") +
                   std::to_string(look.readable) + "/" + std::to_string(look.locked) + "/" +
                   std::to_string(look.plain);
        }
    };
    auto wait = [](const std::function<bool()> &until) {
        bool done = false; // (not asked once more: a file may be written again just then)
        for (int i = 0; i < 1000 && !(done = until()); ++i) {
            std::this_thread::sleep_for(5ms);
        }
        return yes(done);
    };
    auto files = [&] { // how many of each kind, and whether they tell anything
        int encrypted = 0, plain = 0, tells = 0;
        for (const auto &entry : fs::directory_iterator(shared)) {
            const std::string name = toU8Path(entry.path().filename());
            encrypted += name.ends_with(".enc");
            plain += name.ends_with(".tsv");
            tells += contentsOf(entry.path()).find("牛") != std::string::npos;
        }
        return std::to_string(encrypted) + "/" + std::to_string(plain) + "/" + std::to_string(tells);
    };
    Device a(dir / "a", shared), b(dir / "b", shared);
    a.start();
    a.backend->record("うし", "牛");
    expect("sync-plain", wait([&] { return files() == "0/1/1"; }), "y");
    expect("sync-look-none", a.look() + aster::syncLookText(aster::lookAtSync(a.history, a.folder)),
           "- 0/0/0共有するファイルは、暗号化していません。");
    // Encrypted from now on: the file that anybody can read goes.
    expect("sync-join", a.join("correct horse"), "done key 0/0/0");
    a.configure();
    expect("sync-encrypted", wait([&] { return files() == "1/0/0"; }), "y");
    expect("sync-look", a.look() + aster::syncLookText(aster::lookAtSync(a.history, a.folder)),
           "key 0/0/0共有するファイルを暗号化しています。");
#ifndef _WIN32
    expect("sync-key-private",
           yes(fs::status(aster::pathFromUtf8(aster::syncKeyPath(a.history))).permissions() ==
               (fs::perms::owner_read | fs::perms::owner_write)),
           "y");
#endif
    // The file that anybody can read is there again, and cannot be taken away at once (here it is a
    // folder with something in it): it is tried until it is gone.
    fs::path plain;
    for (const auto &entry : fs::directory_iterator(shared)) {
        plain = entry.path();
    }
    plain.replace_extension(".tsv");
    fs::create_directories(plain);
    write(plain / "x", "x");
    a.backend->record("うま", "馬");
    expect("sync-plain-stays", wait([&] { return a.told().find("failed to write") != std::string::npos; }), "y");
    fs::remove(plain / "x");
    expect("sync-plain-goes", wait([&] { return !fs::exists(plain); }), "y");
    // A key that cannot be read is not the same as none.
    const fs::path keyFile = aster::pathFromUtf8(aster::syncKeyPath(a.history));
    const std::string key = contentsOf(keyFile);
    write(keyFile, "?");
    a.backend->record("さる", "猿");
    expect("sync-key-lost", wait([&] { return a.told().find("cannot read") != std::string::npos; }), "y");
    std::this_thread::sleep_for(50ms);
    expect("sync-key-lost-files", files(), "1/0/0");
    write(keyFile, key);
    a.backend->record("さる", "猿");
    // As long as nothing is new the file stays as it is. (There is nothing to copy.)
    const auto only = [&] {
        for (const auto &entry : fs::directory_iterator(shared)) {
            if (entry.path().extension() == ".enc") return contentsOf(entry.path());
        }
        return std::string();
    };
    auto telling = [&](const std::string &text) {
        const auto now = secret::decrypt(only(), *aster::readSyncKey(a.history));
        return now && now->find(text) != std::string::npos;
    };
    expect("sync-key-again", wait([&] { return telling("猿"); }), "y");
    // (The key may have been read before the word was learned once more: then there is one more
    // to write.)
    std::string before;
    expect("sync-settled", wait([&] {
               before = only();
               std::this_thread::sleep_for(100ms);
               return only() == before;
           }), "y");
    a.backend->preload();
    std::this_thread::sleep_for(100ms);
    expect("sync-same", yes(only() == before), "y");
    // Another device without the passphrase writes nothing, and says why.
    b.start();
    b.backend->record("うま", "馬");
    expect("sync-needs-key", wait([&] { return b.told().find("passphrase") != std::string::npos; }), "y");
    std::this_thread::sleep_for(50ms);
    expect("sync-nothing-told", files() + " " + yes(b.knows("牛")), "1/0/0 n");
    expect("sync-look-locked", b.look() + aster::syncLookText(aster::lookAtSync(b.history, b.folder)),
           "- 0/1/0ほかの端末のファイルが暗号化されています。合言葉を入れるまで、この端末は共有しません。");
    expect("sync-join-wrong", b.join("correct house"), "wrong - 0/1/0");
    expect("sync-join-right", b.join("correct horse"), "done key 1/0/0");
    expect("sync-same-key", yes(aster::readSyncKey(a.history) == aster::readSyncKey(b.history)), "y");
    b.configure();
    expect("sync-shared", wait([&] { return a.knows("馬") && b.knows("牛") && files() == "2/0/0"; }), "y");
    // What a version before writes is read, too.
    const fs::path old = shared / "aster-0123456789ab.tsv";
    write(old, "# aster-sync 1\nlearned\tひつじ\t羊\t100\t1\n");
    expect("sync-older", wait([&] { return a.knows("羊") && b.knows("羊"); }), "y");
    expect("sync-older-look", a.look(), "key 1/0/1");
    expect("sync-look-plain", aster::syncLookText(aster::lookAtSync(a.history, a.folder)),
           "共有するファイルを暗号化しています。暗号化していないファイルが 1 個あります（ほかの端末のもの）。");
    expect("sync-older-gone", wait([&] { return aster::removeFile(old); }), "y"); // (it is being read)
    // Another passphrase: the other device needs it, too.
    expect("sync-change-asks", a.join("battery staple"), "wrong key 1/0/0");
    expect("sync-change", a.join("battery staple", true), "done key 0/1/0");
    expect("sync-look-other", aster::syncLookText(aster::lookAtSync(a.history, a.folder)),
           "共有するファイルを暗号化しています。読めないファイルが 1 個あります（合言葉の違う端末か、使わなくなった"
           "端末のもの）。");
    a.configure();
    a.backend->record("とり", "鳥");
    expect("sync-changed", wait([&] { return b.look() == "key 0/1/0"; }), "y");
    expect("sync-changed-too", b.join("battery staple"), "done key 1/0/0");
    b.configure();
    expect("sync-shared-again", wait([&] { return b.knows("鳥") && a.look() == "key 1/0/0"; }), "y");
    // No more encryption: once it is so on all of them.
    // (A file that is there after the key went goes as well, whenever it was written.)
    const fs::path own = shared / aster::Sync::encryptedName(
                                      aster::Sync(aster::toU8Path(dir / "a/sync-state.tsv")).fileName());
    const std::string late = contentsOf(own);
    expect("sync-leave", yes(!late.empty() && aster::leaveSync(a.history, a.folder)), "y");
    std::this_thread::sleep_for(100ms);
    write(own, late);
    a.configure();
    a.backend->record("いぬ", "犬");
    const auto left = [&] { return files() + " " + a.look(); };
    expect("sync-left", wait([&] { return left() == "1/0/0 - 0/1/0"; }), "y");
    std::this_thread::sleep_for(100ms);
    expect("sync-left-alone", left(), "1/0/0 - 0/1/0");
    expect("sync-leave-too", yes(aster::leaveSync(b.history, b.folder)), "y");
    b.configure();
    expect("sync-plain-again", wait([&] { return files() == "0/2/2" && b.knows("犬"); }), "y");
    a.backend.reset();
    b.backend.reset();

    // Two that begin at the same time have two keys; with the passphrase once more, one.
    const fs::path apart = dir / "apart";
    fs::create_directories(apart);
    Device c(dir / "c", dir / "later"), d(dir / "d", apart), e(dir / "e", apart);
    auto oneKey = [&] { return yes(aster::readSyncKey(d.history) == aster::readSyncKey(e.history)); };
    expect("sync-no-folder", c.join("correct horse") +
                                 aster::syncLookText(aster::lookAtSync(c.history, c.folder)).substr(0, 18),
           "no folder none - 0/0/0暗号化すると");
    expect("sync-one", d.join("correct horse"), "done key 0/0/0");
    expect("sync-other", e.join("correct horse"), "done key 0/0/0");
    expect("sync-two-keys", oneKey(), "n");
    d.start();
    e.start();
    expect("sync-both-locked", wait([&] { return d.look() == "key 0/1/0" && e.look() == "key 0/1/0"; }), "y");
    e.join("correct horse");
    d.join("correct horse");
    expect("sync-both-again", oneKey(), "y");
    d.configure();
    e.configure();
    expect("sync-both-shared", wait([&] { return d.look() == "key 1/0/0" && e.look() == "key 1/0/0"; }), "y");
    d.backend.reset();
    e.backend.reset();

    // What cannot be read for a moment (another program has it) is not a file with another
    // passphrase, nor one of another device.
    const auto during = [](const fs::path &file, const std::function<std::string()> &what) {
        auto now = std::make_unique<Unreadable>(file);
        std::thread later([&now] {
            std::this_thread::sleep_for(60ms);
            now.reset();
        });
        const std::string got = what();
        later.join();
        return got;
    };
    for (const auto &entry : fs::directory_iterator(apart)) {
        expect("sync-busy", during(entry.path(), [&] { return d.look(); }), "key 1/0/0");
        expect("sync-busy-join", during(entry.path(), [&] { return d.join("correct horse"); }),
               "done key 1/0/0");
    }
    for (const char *name : {"sync-state.tsv", "sync-key"}) {
        expect("sync-busy-own", during(dir / "d" / name, [&] { return d.look(); }), "key 1/0/0");
    }
#ifdef _WIN32 // (elsewhere a file can be taken away while it is read)
    expect("sync-busy-leave", during(dir / "d/sync-key", [&] {
               const std::string left = yes(aster::leaveSync(d.history, d.folder));
               return left + d.look();
           }), "y- 0/1/0");
#endif
    fs::remove_all(dir);
}

void encryptedBackupTests() {
    namespace backup = aster::backup;
    const fs::path dir = fs::temp_directory_path() / "aster-test-secret-backup";
    fs::remove_all(dir);
    auto pathsOf = [&](const char *name) {
        const auto at = dir / name;
        fs::create_directories(at);
        return backup::Paths{"linux", aster::toU8Path(at / "settings.ini"), aster::toU8Path(at / "user-dictionary.tsv"),
                             aster::toU8Path(at / "history.tsv"), aster::toU8Path(at / "blocked.tsv"),
                             aster::toU8Path(at / "romaji.tsv"), aster::toU8Path(at / "chords.txt")};
    };
    const auto a = pathsOf("a"), b = pathsOf("b");
    write(dir / "a/settings.ini", "PageSize=5\n");
    write(dir / "a/user-dictionary.tsv", "あすた\tAster\t名詞\tIME\n");
    write(dir / "a/history.tsv", "きょう\t今日\t100\t3\t、\n");
    const std::string file = aster::toU8Path(dir / "backup"), plain = aster::toU8Path(dir / "plain");
    auto code = [](backup::Error error) { return std::to_string(static_cast<int>(error)); };
    expect("backup-encrypted", code(backup::save(a, file, "correct horse")) + code(backup::save(a, plain)), "00");
    expect("backup-is-encrypted", yes(backup::isEncrypted(file)) + yes(backup::isEncrypted(plain)) +
                                      yes(backup::isEncrypted(aster::toU8Path(dir / "none"))),
           "ynn");
    expect("backup-hidden", yes(contentsOf(dir / "backup").find("今日") != std::string::npos) +
                                yes(contentsOf(dir / "plain").find("今日") != std::string::npos),
           "ny");
    backup::Restored done;
    expect("backup-passphrase", code(backup::restore(b, file, &done)) + code(backup::restore(b, file, &done, "wrong one")),
           std::to_string(static_cast<int>(backup::Error::Encrypted)) +
               std::to_string(static_cast<int>(backup::Error::WrongPassphrase)));
    const std::string good = contentsOf(dir / "backup");
    std::string codes;
    for (const std::string &text : {good.substr(0, good.size() - 1), "Aster encrypted 2\tx\n" + good,
                                    "Aster encrypted 1\tx\n" + good}) {
        write(dir / "bad", text);
        codes += code(backup::restore(b, aster::toU8Path(dir / "bad"), nullptr, "correct horse"));
    }
    expect("backup-encrypted-bad", codes, code(backup::Error::WrongPassphrase) + code(backup::Error::Newer) +
                                              code(backup::Error::Damaged));
    expect("backup-nothing-changed", yes(fs::is_empty(dir / "b")), "y");
    expect("backup-decrypted", code(backup::restore(b, file, &done, "correct horse")), "0");
    expect("backup-restored", std::to_string(done.words) + std::to_string(done.learned) + yes(done.settings) +
                                  contentsOf(dir / "b/settings.ini"),
           "11yPageSize=5\n");
    fs::remove_all(dir);
}
