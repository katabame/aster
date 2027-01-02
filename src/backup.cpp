#include "backup.h"

#include "blocklist.h"
#include "chord.h"
#include "dictionaries.h"
#include "filecheck.h"
#include "history.h"
#include "kanachords.h"
#include "ownnotation.h"
#include "romajiedit.h"
#include "secret.h"
#include "userdictionary.h"
#include "utf8.h"

#include <algorithm>
#include <charconv>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace aster::backup {

namespace {

namespace fs = std::filesystem;

constexpr std::string_view kName = "Aster backup ";
constexpr std::string_view kVersion = "1";

struct File {
    std::string kind;
    std::string name;
    std::string contents;
};

// The user's own tables. They are saved, and put in place, only if Aster can
// use them.
struct Table {
    const char *kind;
    const char *key;  // the setting that names the table in use
    const char *name; // what the setting says for this one
    std::string Paths::*path;
    bool Restored::*done;
    bool (*usable)(const std::string &text);
};

const Table kTables[] = {
    {"romaji", "RomajiTable", kOwnRomajiTable, &Paths::romaji, &Restored::romaji,
     [](const std::string &text) { return RomajiTable::parse(text) != nullptr; }},
    {"chords", "ChordTable", kOwnChordTable, &Paths::chords, &Restored::chords,
     [](const std::string &text) { return ChordTable::parse(text) != nullptr; }},
    {"layout", "KanaLayout", kOwnKanaLayout, &Paths::layout, &Restored::layout,
     [](const std::string &text) { return KanaLayout::parse(text) != nullptr; }},
    // (No setting names it: it is used when it is there.)
    {"notation", "", kOwnNotation, &Paths::notation, &Restored::notation,
     [](const std::string &text) {
         OwnNotation own;
         own.assign(text);
         return !own.empty();
     }},
    {"ignored", "", kIgnoredFindings, &Paths::ignored, &Restored::ignored,
     [](const std::string &text) { return !text.empty() && checkUtf8(text) == Utf8State::Valid; }},
};

// nullopt: cannot be read. A file that is not there is empty.
std::optional<std::string> read(const fs::path &path) {
    std::error_code ec;
    if (!fs::exists(path, ec)) {
        return ec ? std::nullopt : std::optional<std::string>("");
    }
    return fileContents(path);
}

// `secret`: only for the user to read.
bool write(const fs::path &path, const std::string &text, bool secret = false) {
    const fs::path target = linkTarget(path);
    std::error_code ec;
    fs::create_directories(target.parent_path(), ec);
    fs::path tmp = target;
    tmp += ".tmp";
    {
        std::ofstream out(tmp, std::ios::trunc | std::ios::binary);
        if (secret) {
            fs::permissions(tmp, fs::perms::owner_read | fs::perms::owner_write, ec);
        }
        if (!out || !out.write(text.data(), static_cast<std::streamsize>(text.size())) ||
            !out.flush()) {
            out.close();
            fs::remove(tmp, ec);
            return false;
        }
    }
    if (!replaceFile(tmp, target)) {
        fs::remove(tmp, ec);
        return false;
    }
    return true;
}

// FNV-1a: to notice a file that was cut off or changed on its way.
std::string checksum(std::string_view text) {
    uint64_t hash = 0xcbf29ce484222325;
    for (const char c : text) {
        hash = (hash ^ static_cast<unsigned char>(c)) * 0x100000001b3;
    }
    char digits[16];
    const auto [end, error] = std::to_chars(digits, digits + sizeof(digits), hash, 16);
    return std::string(digits, end);
}

// The name of a file for a dictionary, on every system, and nothing else: no
// path to somewhere else.
bool isPlainName(const std::string &name) {
    if (name.empty() || name.size() > 200 || name.front() == '.' || name.back() == '.' ||
        name.back() == ' ' || checkUtf8(name) != Utf8State::Valid ||
        std::any_of(name.begin(), name.end(), [](char c) {
            return static_cast<unsigned char>(c) < 0x20 ||
                   std::string_view("<>:\"/\\|?*").find(c) != std::string_view::npos;
        })) {
        return false;
    }
    std::string stem = name.substr(0, name.find('.'));
    while (!stem.empty() && stem.back() == ' ') {
        stem.pop_back();
    }
    std::transform(stem.begin(), stem.end(), stem.begin(),
                   [](char c) { return c >= 'a' && c <= 'z' ? static_cast<char>(c - 32) : c; });
    if (stem == "CON" || stem == "PRN" || stem == "AUX" || stem == "NUL") {
        return false; // devices on Windows
    }
    return !(stem.size() == 4 && (stem.compare(0, 3, "COM") == 0 || stem.compare(0, 3, "LPT") == 0) &&
             stem[3] >= '0' && stem[3] <= '9');
}

Error parse(std::string_view text, std::vector<File> &files) {
    const std::string_view all = text;
    auto line = [&text]() -> std::optional<std::string_view> {
        const size_t end = text.find('\n');
        if (end == std::string_view::npos) {
            return std::nullopt;
        }
        const std::string_view out = text.substr(0, end);
        text.remove_prefix(end + 1);
        return out;
    };
    const auto first = line();
    if (!first || first->substr(0, kName.size()) != kName) {
        return Error::Damaged;
    }
    if (first->substr(kName.size()) != kVersion) {
        return Error::Newer;
    }
    while (true) {
        const size_t before = all.size() - text.size();
        const auto header = line();
        if (!header) {
            return Error::Damaged;
        }
        std::vector<std::string_view> fields;
        for (std::string_view rest = *header;;) {
            const size_t tab = rest.find('\t');
            fields.push_back(rest.substr(0, tab));
            if (tab == std::string_view::npos) {
                break;
            }
            rest.remove_prefix(tab + 1);
        }
        if (fields[0] == "end") {
            return fields.size() == 2 && text.empty() &&
                           fields[1] == checksum(all.substr(0, before))
                       ? Error::None
                       : Error::Damaged;
        }
        size_t size = 0;
        if (fields.size() != 4 || fields[0] != "file") {
            return Error::Damaged;
        }
        const char *end = fields[3].data() + fields[3].size();
        if (const auto [at, error] = std::from_chars(fields[3].data(), end, size);
            error != std::errc() || at != end || size >= text.size() || text[size] != '\n') {
            return Error::Damaged;
        }
        files.push_back({std::string(fields[1]), std::string(fields[2]),
                         std::string(text.substr(0, size))});
        text.remove_prefix(size + 1);
    }
}

// The same the other way.
std::string together(const std::vector<File> &files) {
    std::string text = std::string(kName) + std::string(kVersion) + '\n';
    for (const auto &f : files) {
        text += "file\t" + f.kind + '\t' + f.name + '\t' + std::to_string(f.contents.size()) + '\n' +
                f.contents + '\n';
    }
    return text + "end\t" + checksum(text) + '\n';
}

// Settings that are only for one computer.
bool isLocal(std::string_view key, std::string_view value) {
    for (const auto &table : kTables) {
        if (key == table.key) { // a file of this computer, or one in the backup
            return value != table.name && value.find_first_of("./\\") != std::string_view::npos;
        }
    }
    for (const std::string_view local : {"ModelPath", "DictionaryPath", "ExtrasPath", "SyncFolder",
                                         "Threads", "UseGpu", "UseLanguageModel", "AssistantUrl", "AssistantModel"}) {
        if (key == local) {
            return true;
        }
    }
    return false;
}

std::string_view trim(std::string_view s) {
    const size_t first = s.find_first_not_of(" \t\r");
    return first == std::string_view::npos
               ? std::string_view()
               : s.substr(first, s.find_last_not_of(" \t\r") - first + 1);
}

// Splits the lines of a settings file into those only for one computer and
// the others; `keys` gets the settings of the latter.
void splitSettings(std::string_view text, std::string &local, std::string &others,
                   std::set<std::string> &keys) {
    if (text.substr(0, 3) == "\xEF\xBB\xBF") {
        text.remove_prefix(3);
    }
    while (!text.empty()) {
        const size_t end = text.find('\n');
        const std::string_view line = text.substr(0, end);
        text.remove_prefix(end == std::string_view::npos ? text.size() : end + 1);
        const std::string_view content = trim(line);
        const size_t equals = content.find('=');
        const bool setting = equals != std::string_view::npos && content[0] != '#' &&
                             content[0] != ';' && content[0] != '[';
        const std::string_view key = setting ? trim(content.substr(0, equals)) : std::string_view();
        const bool isLocalLine = setting && isLocal(key, trim(content.substr(equals + 1)));
        std::string &out = isLocalLine ? local : others;
        out += line;
        out += '\n';
        if (setting && !isLocalLine) {
            keys.insert(std::string(key));
        }
    }
}

// All that was learned, with the changes the input method has yet to take.
// nullopt: it cannot be read.
std::optional<std::string> historyText(const std::string &path) {
    if (!read(pathFromUtf8(path))) {
        return std::nullopt;
    }
    UserHistory history;
    history.load(path);
    HistoryChanges::find(path).apply(history);
    return history.text();
}

} // namespace

std::string settingsFor(std::string_view backup, std::string_view current) {
    std::string local, others, unused, ignored;
    std::set<std::string> keys, currentKeys;
    splitSettings(backup, unused, others, keys);
    splitSettings(current, local, ignored, currentKeys);
    // (Both systems read settings before the first section as those of Aster.)
    std::string out;
    for (std::string_view rest = local; !rest.empty();) {
        const size_t end = rest.find('\n') + 1;
        const std::string_view line = rest.substr(0, end);
        rest.remove_prefix(end);
        if (!keys.count(std::string(trim(line.substr(0, line.find('=')))))) {
            out += line;
        }
    }
    return out + others;
}

#ifndef _WIN32
Paths pathsHere() {
    auto directory = [](const char *variable, const char *under) {
        const char *set = std::getenv(variable), *home = std::getenv("HOME");
        return set && *set     ? std::string(set)
               : home && *home ? std::string(home) + under
                               : std::string();
    };
    const std::string config = directory("XDG_CONFIG_HOME", "/.config");
    const std::string data = directory("XDG_DATA_HOME", "/.local/share");
    if (config.empty() || data.empty()) {
        return {};
    }
    return {"linux", config + "/fcitx5/conf/aster.conf", data + "/aster/user-dictionary.tsv",
            data + "/aster/history.tsv", data + "/aster/blocked.tsv",
            data + "/aster/" + kOwnRomajiTable, data + "/aster/" + kOwnChordTable,
            data + "/aster/" + kOwnNotation, data + "/aster/" + kOwnKanaLayout,
            data + "/aster/" + kIgnoredFindings};
}
#endif

bool isEncrypted(const std::string &file) {
    std::ifstream in(pathFromUtf8(file), std::ios::binary);
    char begin[64] = {};
    in.read(begin, sizeof(begin));
    return secret::isEncrypted({begin, static_cast<size_t>(in.gcount())});
}

Error save(const Paths &paths, const std::string &file, const std::string &passphrase) {
    std::vector<File> files;
    const auto settings = read(pathFromUtf8(paths.settings));
    const auto words = read(pathFromUtf8(paths.userDictionary));
    const auto blocked = read(pathFromUtf8(paths.blocked));
    const auto history = historyText(paths.history);
    if (!settings || !words || !blocked || !history) {
        return Error::CannotRead;
    }
    std::string local, others;
    std::set<std::string> keys;
    splitSettings(*settings, local, others, keys);
    files.push_back({"settings", paths.system, others});
    files.push_back({"words", "", *words});
    for (const auto &path : dictionaryFiles(paths.userDictionary)) {
        const std::string name = toU8Path(path.filename());
        auto contents = read(path);
        if (!contents) {
            return Error::CannotRead;
        }
        if (UserDictionary check; isPlainName(name) && check.assign(*contents)) {
            files.push_back({"dictionary", name, std::move(*contents)});
        } // (else Aster does not use it either)
    }
    files.push_back({"history", "", *history});
    files.push_back({"blocked", "", *blocked});
    for (const auto &table : kTables) {
        const std::string &path = paths.*table.path;
        const auto contents = path.empty() ? std::optional<std::string>("") : read(pathFromUtf8(path));
        if (!contents) {
            return Error::CannotRead;
        }
        if (table.usable(*contents)) { // (else Aster does not use it either)
            files.push_back({table.kind, "", *contents});
        }
    }
    std::string text = together(files);
    if (!passphrase.empty()) {
        const auto key = secret::newKey(passphrase);
        auto encrypted = key ? secret::encrypt(text, *key) : std::nullopt;
        if (!encrypted) {
            return Error::CannotWrite;
        }
        text = std::move(*encrypted);
    }
    return write(pathFromUtf8(file), text, true) ? Error::None : Error::CannotWrite;
}

bool changeHistory(const std::string &file, const std::function<std::string(const std::string &history)> &change) {
    const fs::path path = pathFromUtf8(file);
    const auto text = fileContents(path);
    std::vector<File> files;
    if (!text || parse(*text, files) != Error::None) {
        return false;
    }
    bool changed = false;
    for (File &f : files) {
        if (f.kind == "history") {
            std::string now = change(f.contents);
            changed = changed || now != f.contents;
            f.contents = std::move(now);
        }
    }
    if (!changed) {
        return true;
    }
    // (It is no newer for that.)
    std::error_code ec;
    const auto time = fs::last_write_time(path, ec);
    const bool put = write(path, together(files), true);
    if (put && !ec) {
        fs::last_write_time(path, time, ec);
    }
    return put;
}

Error restore(const Paths &paths, const std::string &file, Restored *restored,
              const std::string &passphrase) {
    Restored done;
    std::error_code ec;
    if (!fs::exists(pathFromUtf8(file), ec)) {
        return Error::CannotRead;
    }
    auto text = read(pathFromUtf8(file));
    if (!text) {
        return Error::CannotRead;
    }
    if (secret::isEncrypted(*text)) {
        const auto head = secret::keyOf(*text);
        if (!head) {
            return secret::isOfLaterVersion(*text) ? Error::Newer : Error::Damaged;
        }
        if (passphrase.empty()) {
            return Error::Encrypted;
        }
        const auto key = secret::keyFor(passphrase, head->salt, head->cost);
        text = key ? secret::decrypt(*text, *key) : std::nullopt;
        if (!text) {
            return Error::WrongPassphrase;
        }
    }
    std::vector<File> files;
    if (const Error error = parse(*text, files); error != Error::None) {
        return error;
    }
    // Everything is read before anything is written.
    std::vector<UserWord> words;
    std::vector<std::pair<std::string, UserDictionary>> dictionaries; // by file name
    std::vector<const File *> dictionarySources;
    std::set<BlockList::Entry> blocked;
    HistoryChanges changes;
    std::optional<std::string> settings;
    std::map<const Table *, std::string> tables;
    for (const auto &f : files) {
        if (f.kind == "words" || f.kind == "dictionary") {
            UserDictionary dictionary;
            if (!dictionary.assign(f.contents) || (f.kind == "dictionary" && !isPlainName(f.name))) {
                return Error::Damaged;
            }
            if (f.kind == "words") {
                words = dictionary.words();
            } else {
                dictionaries.emplace_back(f.name, std::move(dictionary));
                dictionarySources.push_back(&f);
            }
            continue;
        }
        const Table *table = std::find_if(std::begin(kTables), std::end(kTables),
                                          [&](const Table &one) { return f.kind == one.kind; });
        if (f.kind != "settings" && f.kind != "history" && f.kind != "blocked" &&
            table == std::end(kTables)) {
            continue; // of a later version
        }
        if (checkUtf8(f.contents) != Utf8State::Valid) {
            return Error::Damaged;
        }
        if (f.kind == "history") {
            changes.learned = UserHistory::parse(f.contents);
        } else if (f.kind == "blocked") {
            BlockList list;
            list.assign(f.contents);
            blocked = list.entries();
        } else if (table != std::end(kTables)) {
            if (!table->usable(f.contents)) {
                return Error::Damaged;
            }
            tables[table] = f.contents;
        } else if (f.name == paths.system) {
            settings = f.contents;
        } else {
            done.otherSettings = true;
        }
    }
    const auto current = read(pathFromUtf8(paths.settings));
    BlockList list;
    list.setPath(paths.blocked);
    {
        // What is there must be readable, too: it is added to.
        UserDictionary existing;
        const auto there = read(pathFromUtf8(paths.userDictionary));
        if (!current || !there || !existing.assign(*there) || !list.refresh()) {
            return Error::CannotRead;
        }
    }
    std::map<const Table *, std::string> tablesThere;
    for (const auto &[table, contents] : tables) {
        const std::string &path = paths.*table->path;
        const auto there = path.empty() ? std::optional<std::string>("") : read(pathFromUtf8(path));
        if (!there) {
            return Error::CannotRead;
        }
        tablesThere[table] = *there;
    }

    bool written = true;
    // (First: the settings name them.)
    for (const auto &[table, contents] : tables) {
        const std::string &path = paths.*table->path, &there = tablesThere[table];
        if (!path.empty() && contents != there && (settings || there.empty())) {
            const bool put = (there.empty() || write(pathFromUtf8(path + ".bak"), there)) &&
                             write(pathFromUtf8(path), contents);
            done.*table->done = put;
            written = written && put;
        }
    }
    if (settings) {
        const std::string now = settingsFor(*settings, *current);
        if (now != *current) {
            done.settings =
                (current->empty() || write(pathFromUtf8(paths.settings + ".bak"), *current)) &&
                write(pathFromUtf8(paths.settings), now);
        } else {
            done.settings = true;
        }
        written = written && done.settings;
    }
    const int added = addUserWords(paths.userDictionary, words);
    written = written && added >= 0;
    done.words = std::max(added, 0);
    const fs::path folder = pathFromUtf8(paths.userDictionary).parent_path() / "dictionaries";
    for (size_t i = 0; i < dictionaries.size(); ++i) {
        const fs::path path = folder / pathFromUtf8(dictionaries[i].first);
        bool changed = false;
        if (!fs::exists(path, ec)) {
            changed = write(path, dictionarySources[i]->contents); // (with its comments)
            written = written && changed;
        } else {
            const int more = addUserWords(toU8Path(path), dictionaries[i].second.words());
            written = written && more >= 0;
            changed = more > 0;
        }
        done.dictionaries += changed;
    }
    if (!changes.learned.empty()) {
        const bool left = changes.leave(paths.history);
        written = written && left;
        done.learned = left ? static_cast<int>(changes.learned.size()) : 0;
    }
    const size_t before = list.entries().size();
    written = list.change(blocked, {}) && written;
    done.blocked = static_cast<int>(list.entries().size() - before);
    if (restored) {
        *restored = done;
    }
    return written ? Error::None : Error::CannotWrite;
}

} // namespace aster::backup
