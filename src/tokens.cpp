#include "tokens.h"

#include "keyshift.h"
#include "romaji.h"
#include "typedkeys.h"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <utility>

namespace aster {

namespace {

using sv = std::string_view;

bool isDigit(char c) { return c >= '0' && c <= '9'; }
bool isLetter(char c) { return c >= 'a' && c <= 'z'; }
bool isWord(char c) { return isLetter(c) || isDigit(c); }

constexpr sv kSchemes[] = {"http", "https", "ftp",    "ftps",     "sftp",  "ssh",   "git",  "svn",
                           "file", "ws",    "wss",    "smb",      "imap",  "smtp",  "ldap", "redis",
                           "data", "blob",  "chrome", "obsidian", "slack", "steam", "vscode",
                           "mysql", "postgres", "postgresql", "mongodb"};

// The ends of domains. Those of the second list read as Japanese (。いお).
constexpr sv kDomains[] = {
    "com", "net",  "org",  "jp",   "dev",   "app",    "edu",  "gov",  "info", "biz",   "xyz",
    "uk",  "us",   "eu",   "cn",   "kr",    "tw",     "hk",   "sg",   "de",   "fr",    "it",
    "es",  "nl",   "ch",   "at",   "au",    "ca",     "br",   "ru",   "pl",   "tv",    "cc",
    "gg",  "fm",   "ly",   "rs",   "gl",    "am",     "cloud", "online", "site", "shop", "store",
    "blog", "page", "tech", "wiki", "game", "games",  "club", "live", "news", "design", "tokyo",
    "io",  "co",   "ai",   "me",   "sh",    "gle",    "social", "world", "local", "test", "example"};
constexpr sv kDomainsInKana[] = {"to", "so", "be", "is", "in", "mu", "ne", "id", "no", "link"};
constexpr sv kSecondLevel[] = {"co", "ne", "or", "ac", "go", "ed", "gr", "lg"}; // (co.jp)

// The ends of files that are no kana.
constexpr sv kExtensions[] = {
    "c",    "h",    "cc",    "cpp",  "cxx",  "hpp",   "hh",   "cs",    "py",   "js",    "mjs",
    "cjs",  "ts",   "jsx",   "tsx",  "json", "jsonl", "yaml", "yml",   "toml", "ini",   "conf",
    "cfg",  "xml",  "html",  "htm",  "css",  "scss",  "sass", "md",    "mdx",  "txt",   "csv",
    "tsv",  "log",  "sh",    "bash", "zsh",  "fish",  "bat",  "cmd",   "ps1",  "exe",   "dll",
    "so",   "lib",  "zip",   "gz",   "tar",  "tgz",   "xz",   "bz2",   "zst",  "rar",   "rpm",
    "deb",  "msi",  "dmg",   "apk",  "iso",  "img",   "bin",  "dat",   "db",   "sql",   "sqlite",
    "png",  "jpg",  "jpeg",  "gif",  "svg",  "webp",  "avif", "bmp",   "ico",  "psd",   "mp3",
    "mp4",  "wav",  "flac",  "ogg",  "opus", "m4a",   "mov",  "avi",   "mkv",  "webm",  "pdf",
    "doc",  "docx", "docm",  "xls",  "xlsx", "xlsm",  "ppt",  "pptx",  "odt",  "ods",   "odp",
    "rtf",  "tex",  "bib",   "epub", "java", "kt",    "go",   "rs",    "rb",   "php",   "pl",
    "lua",  "swift", "dart", "vue",  "svelte", "r",   "mm",   "asm",   "s",    "ipynb", "lock",
    "env",  "service", "desktop", "gguf", "onnx", "pem", "crt", "key", "pub",  "diff",  "patch",
    "bak",  "tmp",  "old",   "cmake", "gradle", "sln", "in",  "am",    "ac",   "spec",  "d",
    "lnk",  "ttf",  "otf",   "woff", "woff2", "wasm", "map",  "ics",   "vcf",  "eml",   "plist"};
// Those that follow a name in Japanese, too (会議.docx).
constexpr sv kDocuments[] = {"txt", "md",  "pdf",  "csv", "tsv", "doc",  "docx", "xls", "xlsx",
                             "ppt", "pptx", "zip", "png", "jpg", "jpeg", "gif",  "svg", "webp",
                             "mp3", "mp4", "wav",  "mov", "html", "json", "xml",  "exe", "log"};

// The first of a path, from the root and not.
constexpr sv kRoots[] = {"usr", "etc",  "home", "var", "bin", "opt",  "dev",   "proc", "sys",
                         "tmp", "root", "mnt",  "lib", "run", "boot", "sbin",  "srv",  "media",
                         "lib64", "users", "applications", "library", "volumes", "api"};
constexpr sv kDirectories[] = {
    "src",   "docs", "doc",  "lib",  "bin",   "test",   "tests", "include", "build",  "scripts",
    "script", "assets", "public", "app", "apps", "origin", "upstream", "feature", "release",
    "hotfix", "bugfix", "fix", "refs", "node_modules", "vendor", "dist", "target", "packaging",
    "packages", "static", "images", "img", "css", "js", "config", "data", "tools", "examples",
    "www",   "etc",  "usr",  "var",  "tmp",   "home",   "common", "components", "pages", "cmd",
    "internal", "pkg", "resources", "templates", "views", "models", "utils", "linux", "windows"};

// What makes natural kana, and with the ・ and ー after it no Japanese.
constexpr sv kBranches[] = {"origin", "feature", "release"};
constexpr sv kBeforeNumbers[] = {"sha", "iso", "ubuntu", "fedora"};
constexpr sv kEndsInKana[] = {"go", "so", "ico", "io", "ai", "me"}; // main.go

// Names that would be Japanese with the ・ and ー of their symbols.
constexpr sv kNames[] = {"and/or", "tcp/ip", "i/o",   "n/a",   "km/h",   "m/s",    "w/o", "on/off",
                         "yes/no", "c/c++",  "ui/ux", "ci/cd", "http/2", "http/3", "a/b", "r/w",
                         "kg/m",   "mb/s",   "gb/s",  "tcp/udp", "input/output", "read/write",
                         "wi-fi",  "e-mail", "c++",   "g++",   "notepad++"};

constexpr sv kHidden[] = {"gitignore", "gitattributes", "gitmodules", "github", "bashrc", "zshrc",
                          "vimrc", "profile", "env", "config", "ssh", "npmrc", "dockerignore",
                          "editorconfig", "vscode", "claude", "cache", "local", "net"};
// The first words of options, that follow kana too (its ー would be long: ーー).
constexpr sv kOptions[] = {
    "help",  "version", "verbose", "force", "no",     "all",    "config", "output", "dry",   "recursive",
    "user",  "global",  "save",    "rebase", "amend", "hard",   "soft",   "cached", "name",  "port",
    "watch", "release", "debug",   "quiet", "yes",    "depth",  "build",  "install", "enable", "disable",
    "with",  "without", "list",    "color", "prefix", "path",   "file",   "input",  "format", "json",
    "exclude", "include", "delete", "update", "upgrade", "branch", "tags", "stat",  "graph", "oneline"};
constexpr sv kDirectives[] = {"define", "undef", "include", "ifdef", "ifndef", "endif", "pragma"};

// Parts of tokens that are no words of English, or rare ones.
constexpr sv kParts[] = {
    "admin", "api",  "app",  "assets", "auth", "aur",  "bin",   "cdn",  "cfg",    "conf",  "config",
    "css",   "ctrl", "db",   "dev",    "dir",  "dist", "doc",   "docs", "env",    "etc",   "faq",
    "ftp",   "git",  "gpt",  "gpu",    "cpu",  "html", "http",  "https", "id",    "img",   "index",
    "init",  "io",   "js",   "json",   "lib",  "localhost", "login", "mail", "misc", "npm", "num",
    "pkg",   "png",  "py",   "readme", "repo", "sha",  "sql",   "src",  "ssh",    "ssl",   "std",
    "str",   "svg",  "sys",  "tcp",    "tmp",  "todo", "ts",    "ui",   "url",    "usr",   "utf",
    "util",  "utils", "uuid", "var",   "vscode", "web", "wiki", "www",  "xml",    "yaml",
    "bashrc", "zshrc", "vimrc", "gitignore", "makefile", "cmakelists", "dockerfile", "tsconfig",
    "eslintrc", "webpack", "changelog", "param", "params", "args", "argv", "argc", "impl", "ctx",
    "tmpl", "cmd", "exe", "gcc", "linux", "ubuntu", "debian", "fedora", "nginx", "sqlite", "iso"};

// Words that are more likely the end of a sentence in Japanese (…/までの).
constexpr sv kSpeltAsKana[] = {"made", "nado", "dake", "kara", "yori", "desu", "sore", "kore",
                               "koto", "mono", "toki", "node", "noni", "demo", "yaro"};

template <size_t N>
bool isOneOf(sv word, const sv (&list)[N]) {
    return std::find(std::begin(list), std::end(list), word) != std::end(list);
}

// Whether one of them goes on after this.
template <size_t N>
bool beginsOne(sv part, const sv (&list)[N]) {
    return std::any_of(std::begin(list), std::end(list), [part](sv word) {
        return word.size() > part.size() && word.starts_with(part);
    });
}

// What the end of a domain costs. nullopt: it is none.
std::optional<int> costOfDomain(sv word) {
    return isOneOf(word, kDomains) ? std::optional(200)
           : isOneOf(word, kDomainsInKana) ? std::optional(2500)
                                           : std::nullopt;
}

// 192.168.0.1
bool isIpAddress(sv piece) {
    return std::count(piece.begin(), piece.end(), '.') == 3 &&
           std::none_of(piece.begin(), piece.end(), isLetter);
}

// Whether the keys from there on begin with a particle or the like, as they do
// after what is no Japanese (wohiraku).
// How many of them it has. (0: they do not.)
size_t particleAt(sv keys) {
    constexpr sv kParticles[] = {"wo", "ha",  "ga",   "ni",   "no",   "de", "he", "to",
                                 "mo", "ya",  "kara", "made", "yori", "da", "na", "ka",
                                 "nn", "nado", "tte",  "dake"};
    size_t length = 0;
    for (const sv particle : kParticles) {
        length = keys.starts_with(particle) ? std::max(length, particle.size()) : length;
    }
    return length;
}
bool isParticleAt(sv keys) { return particleAt(keys) > 0; }

// The keys from some place on as Japanese has them: the romaji of chords.
constexpr size_t kLongestAfter = 12; // (more than any particle)
std::string romajiAfter(const PressedKeys &pressed, size_t begin) {
    return pressed.romaji(begin, std::min(begin + kLongestAfter, pressed.keys().size()));
}

// Whether they begin with the name of an option, and nothing more, such as no-cache.
// `after` has the keys from some place on.
template <typename After> bool beginsWithOption(sv keys, const After &after) {
    return std::any_of(std::begin(kOptions), std::end(kOptions), [&](sv option) {
        const sv rest = keys.substr(std::min(option.size(), keys.size()));
        const bool ends = rest.empty() || !isLetter(rest.front());
        return keys.starts_with(option) &&
               (option == "no" ? !rest.empty() && rest.front() == '-'
                               : ends || isParticleAt(after(option.size())));
    });
}

constexpr size_t kLongestWord = 20;
constexpr int kNoWord = 1500;      // letters that are none cost so much,
constexpr int kEachLetter = 700;   // and this for each,
constexpr int kKanaLetter = 1500;  // or this, if it may be Japanese
constexpr int kKanaWord = 2000;    // more for a word that may be
constexpr int kShortWord = 500;    // and for one of three letters,
constexpr int kOneLetter = 800;    // or of one: usb-c
constexpr int kShortName = 1500;   // what is go or no elsewhere: go_to
constexpr int kJoined = 1500;      // a word right after another
constexpr int kAfterKana = 1500;   // and more after what is all kana (ima, konna)
constexpr int kParticle = 8000;    // or for a particle after what is none (githubno)
constexpr int kCutLetters = 3000;  // where letters that are no word are cut
constexpr int kAllKana = 3000;     // a name and its end in kana, within a word (せいこ。そ)
constexpr int kNever = 1 << 28;
constexpr size_t kCommonWord = 10000; // as its place in the list

// The letters that might be of a kana: Japanese has it, and it is typed so.
std::vector<bool> kanaLettersIn(sv typed) {
    const RomajiTable &table = RomajiTable::standard();
    std::vector<bool> out(typed.size(), false);
    for (size_t begin = 0; begin < typed.size(); ++begin) {
        const char first = typed[begin];
        const char second = begin + 1 < typed.size() ? typed[begin + 1] : '\0';
        if (sv("lxqv").find(first) != sv::npos || (first == 'c' && second != 'h')) {
            continue; // (ca is typed for か by few)
        }
        std::string pending;
        std::u32string made;
        size_t end = begin;
        while (end < typed.size() && isLetter(typed[end]) && made.empty()) {
            made = table.feed(pending, typed[end++]);
        }
        if (!made.empty() && pending.empty() && isNaturalReading(made)) {
            std::fill(out.begin() + static_cast<std::ptrdiff_t>(begin),
                      out.begin() + static_cast<std::ptrdiff_t>(end), true);
        }
    }
    for (size_t i = typed.size(); i-- > 1;) { // ん, っ
        const bool before = out[i - 1], after = i + 1 < typed.size() && out[i + 1];
        out[i] = out[i] || (before && (typed[i] == 'n' || (after && typed[i] == typed[i + 1])));
    }
    return out;
}

} // namespace

bool isNumberKey(char key) { return isDigit(key) || sv(".,/-:").find(key) != sv::npos; }

std::vector<bool> symbolsOfNumber(std::string_view keys) {
    std::vector<bool> of(keys.size(), false);
    auto digits = [&keys](size_t from) { // how many there are
        size_t end = from;
        while (end < keys.size() && isDigit(keys[end])) {
            ++end;
        }
        return end - std::min(from, end);
    };
    if (keys.starts_with('-') && digits(1) > 0) {
        of[0] = true;
    }
    bool fraction = false; // after the point of one: no groups of three
    for (size_t i = 0; i < keys.size(); ++i) {
        const size_t count = digits(i);
        if (count == 0) {
            fraction = false;
            continue;
        }
        size_t end = i + count;
        while (!fraction && count <= 3 && end < keys.size() && keys[end] == ',' &&
               digits(end + 1) == 3) {
            of[end] = true;
            end += 4;
        }
        if (end < keys.size()) {
            of[end] = keys[end] != ',' && digits(end + 1) > 0;
            fraction = of[end] && keys[end] == '.';
        }
        i = end;
    }
    return of;
}

std::optional<size_t> beginOfToken(std::string_view keys, bool first) {
    if (keys.ends_with("~/")) {
        return keys.size() - 2;
    }
    if (keys.ends_with("://")) {
        const sv before = keys.substr(0, keys.size() - 3);
        size_t length = 0; // of the longest that it ends in (http, https)
        for (const sv scheme : kSchemes) {
            length = before.ends_with(scheme) ? std::max(length, scheme.size()) : length;
        }
        return length > 0 ? std::optional(before.size() - length) : std::nullopt;
    }
    if (first && (keys == "./" || keys == "../" ||
                  (keys.size() == 3 && ((keys.starts_with("--") && isLetter(keys[2])) ||
                                        (isLetter(keys[0]) && keys.ends_with(":\\")))))) {
        return 0;
    }
    return std::nullopt;
}

std::optional<size_t> tokenWithin(std::string_view text, bool first) {
    for (size_t length = 2; length <= text.size(); ++length) {
        if (const auto begin = beginOfToken(text.substr(0, length), first)) {
            return begin;
        }
    }
    return std::nullopt;
}

std::optional<size_t> directoryAtEnd(std::string_view keys) {
    if (!keys.ends_with('/')) {
        return std::nullopt;
    }
    keys.remove_suffix(1);
    size_t length = 0;
    for (const sv name : kDirectories) {
        length = keys.ends_with(name) ? std::max(length, name.size()) : length;
    }
    return length > 0 ? std::optional(keys.size() - length) : std::nullopt;
}

bool isToken(std::string_view word) { return !std::all_of(word.begin(), word.end(), isLetter); }

namespace {

template <typename After> bool showsTokenIn(sv typed, const After &after) {
    if (typed.starts_with("./") || typed.starts_with("../") || typed.find("~/") != sv::npos) {
        return true;
    }
    auto at = [typed](size_t i) { return i < typed.size() ? typed[i] : '\0'; };
    // Whether a name ends there: no letters follow it, or a particle.
    auto ends = [&](size_t i) { return !isLetter(at(i)) || isParticleAt(after(i)); };
    for (size_t i = 0; i < typed.size(); ++i) {
        const sv before = typed.substr(0, i), rest = typed.substr(i + 1);
        const bool joins = i > 0 && isLetter(typed[i - 1]);
        auto endsIn = [before](const auto &names) {
            return std::any_of(std::begin(names), std::end(names),
                               [before](sv name) { return before.ends_with(name); });
        };
        auto afterOption = [&](size_t length) { return after(i + 2 + length); };
        if ((typed[i] == '-' &&
             ((isDigit(at(i + 1)) && endsIn(kBeforeNumbers)) || // sha-256
              (at(i + 1) == '-' && isLetter(at(i + 2)) &&
               (i == 0 || beginsWithOption(rest.substr(1), afterOption))))) || // --user
            (typed[i] == '.' && joins && rest.starts_with("com")) ||           // openai.com
            (typed[i] == '.' && joins &&
             std::any_of(std::begin(kEndsInKana), std::end(kEndsInKana),
                         [&](sv name) { return rest.starts_with(name) && ends(i + 1 + name.size()); })) ||
            (typed[i] == '#' && std::any_of(std::begin(kDirectives), std::end(kDirectives),
                                            [rest](sv name) { return rest.starts_with(name); })) ||
            (typed[i] == '/' && isLetter(at(i + 1)) && endsIn(kBranches))) { // origin/main
            return true;
        }
    }
    return std::any_of(std::begin(kNames), std::end(kNames), [&](sv name) {
        const size_t begin = typed.find(name);
        return begin != sv::npos && ends(begin + name.size());
    });
}

} // namespace

bool showsToken(std::string_view typed) {
    return showsTokenIn(typed, [typed](size_t i) { return typed.substr(std::min(i, typed.size())); });
}

bool showsToken(const PressedKeys &pressed) {
    return showsTokenIn(pressed.keys(), [&pressed](size_t i) { return romajiAfter(pressed, i); });
}

bool mayHaveToken(std::string_view typed) {
    for (size_t i = 0; i < typed.size(); ++i) {
        const char next = i + 1 < typed.size() ? typed[i + 1] : '\0';
        if (typed[i] == 'v' && isDigit(next)) {
            return true;
        }
        const char before = i > 0 ? typed[i - 1] : '\0';
        if (typed[i] == '_' && isWord(before) && isWord(next)) { // x86_64
            return true;
        }
        if (sv("./:@_-~#\\").find(typed[i]) != sv::npos && next != '\0' &&
            (isLetter(before) || isLetter(next) || next == '/' || next == '-')) {
            return true;
        }
    }
    return false;
}

bool isWholeToken(std::string_view typed, const RankOf &rankOf) {
    if (!mayHaveToken(typed)) {
        return false;
    }
    TokenFinder finder(typed, rankOf, false);
    const auto &tokens = finder.at(0);
    return std::any_of(tokens.begin(), tokens.end(),
                       [typed](const Token &token) { return token.end == typed.size(); });
}

TokenFinder::TokenFinder(std::string_view typed, RankOf rankOf, bool typing,
                         const PressedKeys *pressed)
    : typed_(typed), rankOf_(std::move(rankOf)), typing_(typing), words_(typed.size()) {
    if (pressed && !pressed->chords().empty()) {
        // Those of a chord are of its kana, or not, in whatever order they are; but
        // not if they were pressed one after the other.
        const std::vector<bool> kana = kanaLettersIn(pressed->romajiFrom(0));
        const std::vector<bool> letters = kanaLettersIn(typed);
        auto chord = pressed->chords().begin();
        for (size_t i = 0; i < typed.size(); ++i) {
            after_.push_back(romajiAfter(*pressed, i));
            while (chord != pressed->chords().end() && chord->end <= i) {
                ++chord;
            }
            if (chord != pressed->chords().end() && chord->begin <= i) {
                bool all = !chord->apart || letters[i];
                for (size_t at = chord->romajiBegin; at < chord->romajiEnd; ++at) {
                    all = all && kana[at];
                }
                kana_.push_back(all);
            } else {
                kana_.push_back(kana[*pressed->romajiAt(i)]);
            }
        }
    } else {
        kana_ = kanaLettersIn(typed);
    }
    for (size_t begin = 0; begin < typed.size(); ++begin) {
        bool kana = true; // so far
        for (size_t length = 1; length <= kLongestWord && begin + length <= typed.size() &&
                                isLetter(typed[begin + length - 1]);
             ++length) {
            const sv word = typed.substr(begin, length);
            const char next = begin + length < typed.size() ? typed[begin + length] : '\0';
            kana = kana && kana_[begin + length - 1];
            const char before = begin > 0 ? typed[begin - 1] : '\0';
            const bool alone = !isWord(before) && !isWord(next);
            if (length == 1) {
                if (alone || next == '-' || // e-mail, usb-c
                    (before == '-' && isParticleAt(after(begin + 1)))) {
                    words_[begin].push_back({length, kOneLetter, true});
                } else if ((word == "v" || word == "x") && isDigit(next)) { // v0, x86
                    words_[begin].push_back({length, 100, true});
                }
            } else if (isOneOf(word, kParts) ||
                       (before == '.' && (isOneOf(word, kExtensions) || isOneOf(word, kDomains)))) {
                words_[begin].push_back({length, 300, true});
            } else if (kana && length == 2 && !isWord(next) && (before == '_' || next == '_')) {
                // on_click (but node_modules is no の and de_modules)
                words_[begin].push_back({length, kShortName + (isLetter(before) ? kAllKana : 0), true});
            } else if (kana && (length == 2 || (isWord(next) && isOneOf(word, kSpeltAsKana)))) {
                continue; // go, no
            } else if (const auto rank = rankOf_(std::string(word))) {
                const double cost = 100.0 * std::log(static_cast<double>(*rank) + 1.0);
                words_[begin].push_back({length,
                                         200 + static_cast<int>(cost) +
                                             (length == 3 ? kShortWord : 0) + (kana ? kKanaWord : 0),
                                         *rank < kCommonWord});
            }
        }
    }
}

size_t TokenFinder::endOfPiece(size_t begin) const {
    size_t end = begin;
    while (end < typed_.size() &&
           (isWord(typed_[end]) || (typed_[end] == '.' && end > begin && isDigit(typed_[end - 1]) &&
                                    end + 1 < typed_.size() && isDigit(typed_[end + 1])))) {
        ++end;
    }
    return end;
}

int TokenFinder::Costs::of(size_t length) const { return std::min(word[length], other[length]); }

const TokenFinder::Costs &TokenFinder::costsFrom(size_t begin) {
    Costs &costs = costs_[begin];
    if (!costs.word.empty()) {
        return costs;
    }
    const size_t n = endOfPiece(begin) - begin;
    costs.word.assign(n + 1, kNever);
    costs.other.assign(n + 1, kNever);
    costs.word[0] = 0;
    bool kana = true; // so far
    for (size_t i = 0; i < n; ++i) {
        kana = kana && (i == 0 || kana_[begin + i - 1]);
        const int after = i > 1 && kana ? kAfterKana : 0;
        const int here = costs.of(i);
        for (const Word &found : words_[begin + i]) {
            // (Two letters are one only by themselves: io.)
            if (i + found.length <= n && (found.length != 2 || (i == 0 && found.length == n))) {
                int &word = costs.word[i + found.length];
                word = std::min(word, here + found.cost + (i > 0 ? kJoined + after : 0));
            }
        }
        if (isLetter(typed_[begin + i])) {
            costs.other[i + 1] = std::min(costs.other[i], costs.word[i] + kNoWord + after) +
                                 (kana_[begin + i] ? kKanaLetter : kEachLetter);
        } else {
            costs.word[i + 1] = std::min(costs.word[i + 1], here);
        }
    }
    for (size_t i = 1; i < n; ++i) {
        if (endsBeforeParticle(begin, begin + i)) {
            for (size_t longer = i + 1; longer <= n; ++longer) {
                costs.word[longer] += kParticle;
                costs.other[longer] += kParticle;
            }
            break;
        }
    }
    return costs;
}

bool TokenFinder::isKnown(size_t begin, size_t end) {
    const Costs &costs = costsFrom(begin);
    return costs.word[end - begin] < costs.other[end - begin];
}

void TokenFinder::add(size_t end, int cost, bool open) {
    open = open || (end < typed_.size() && isLetter(typed_[end]) && isLetter(typed_[end - 1]));
    for (auto &token : tokens_) {
        if (token.end == end) {
            if (cost < token.cost) {
                token.cost = cost;
                token.open = open;
            }
            return;
        }
    }
    tokens_.push_back({end, cost, known_, open});
}

const std::vector<Token> &TokenFinder::at(size_t begin) {
    tokens_.clear();
    known_ = false;
    if (isWord(typed_[begin])) {
        fromLetters(begin);
        if (cutsWord(begin)) {
            for (auto &token : tokens_) {
                token.cost += kParticle;
            }
        }
    } else {
        fromSymbol(begin);
    }
    return tokens_;
}

size_t TokenFinder::longestWordAt(size_t begin) const {
    size_t length = 0;
    for (const Word &word : begin < typed_.size() ? words_[begin] : std::vector<Word>()) {
        length = std::max(length, word.length);
    }
    return length;
}

// Whether a word that is no kana ends there and a particle is likely to follow it:
// githubnomain.cpp is the main.cpp of github, but textdecoder.js is one name.
bool TokenFinder::endsBeforeParticle(size_t begin, size_t end) const {
    const size_t particle = kana_[end] ? particleAt(after(end)) : 0;
    if (particle == 0 || longestWordAt(end + particle) + particle <= longestWordAt(end)) {
        return false;
    }
    size_t first = end; // of the longest word that ends there,
    size_t over = end;  // and of one that goes on (anaconda)
    for (size_t from = end; from-- > begin && isLetter(typed_[from]) && end - from < kLongestWord;) {
        for (const Word &word : words_[from]) {
            if (from + word.length > end) {
                over = from;
            } else if (from + word.length == end && word.common && !isKana(from, end) &&
                       word.length > (from == begin ? size_t{2} : size_t{3})) {
                first = from;
            }
        }
    }
    return first < over;
}

// Whether a word begins before it and ends after it, and no longer one goes on:
// the て of testnomain.cpp is of test.
bool TokenFinder::cutsWord(size_t begin) const {
    for (size_t from = begin; from-- > 0 && isLetter(typed_[from]) && begin - from < kLongestWord;) {
        for (const Word &found : words_[from]) {
            const size_t end = from + found.length;
            if (found.common && found.length > 2 && end > begin && !isKana(from, end) &&
                found.length > longestWordAt(begin) &&
                (end == typed_.size() || !isWord(typed_[end]) || isParticleAt(after(end)))) {
                return true;
            }
        }
    }
    return false;
}

std::string_view TokenFinder::after(size_t begin) const {
    return begin < after_.size() ? sv(after_[begin]) : typed_.substr(std::min(begin, typed_.size()));
}

bool TokenFinder::isKana(size_t begin, size_t end) const {
    return std::all_of(kana_.begin() + static_cast<std::ptrdiff_t>(begin),
                       kana_.begin() + static_cast<std::ptrdiff_t>(end), [](bool is) { return is; });
}

void TokenFinder::rest(size_t from, int cost) {
    const size_t n = typed_.size();
    int open = 0; // brackets
    for (size_t i = from; i < n;) {
        const char c = typed_[i];
        if (isWord(c)) {
            const size_t end = endOfPiece(i);
            for (size_t e = i + 1; e < end; ++e) {
                if (isLetter(typed_[e]) && isParticleAt(after(e))) {
                    add(e, cost + costOf(i, e) +
                               (isKnown(i, e) || after(e).starts_with("wo") ? 0 : kCutLetters), true);
                }
            }
            cost += costOf(i, end);
            i = end;
            // (It does not end where it goes on.)
            const bool more = i < n && sv("/:?#&=%@_~-+\\").find(typed_[i]) != sv::npos;
            add(i, cost + (more ? 5000 : 0), true);
            continue;
        }
        if (sv("/._-~:?#&=%@+$*;!',()[]\\").find(c) == sv::npos) {
            return;
        }
        open += c == '(' || c == '[' ? 1 : c == ')' || c == ']' ? -1 : 0;
        if (open < 0) {
            return; // of one before the address
        }
        ++i;
        // The points and marks at the end are those of the sentence.
        if (c == '/' || c == '\\' || (typing_ && i == n && sv(".,:;!?'").find(c) == sv::npos)) {
            add(i, cost, true);
        }
    }
}

void TokenFinder::afterHost(size_t at, int cost) {
    const size_t n = typed_.size();
    if (at < n && typed_[at] == ':') { // the port
        size_t end = at + 1;
        while (end < n && isDigit(typed_[end])) {
            ++end;
        }
        if (end == at + 1 && !(typing_ && end == n)) {
            return;
        }
        add(end, cost);
        at = end;
    }
    if (at < n && typed_[at] == '/') {
        rest(at, cost);
    }
}

void TokenFinder::fromLetters(size_t begin) {
    const size_t n = typed_.size();
    size_t at = endOfPiece(begin);
    const sv head = typed_.substr(begin, at - begin);
    known_ = isKnown(begin, at);
    auto follows = [this](size_t i, sv text) { return typed_.substr(std::min(i, typed_.size())).starts_with(text); };
    if (follows(at, ":/") && isOneOf(head, kSchemes)) {
        known_ = true;
        if (at + 2 == n || typed_.substr(at) == "://") {
            if (typing_) {
                add(n, 0);
            }
        } else if (typed_[at + 2] == '/') {
            rest(at + 3, 0);
        }
        return;
    }
    if (head.size() == 1 && isLetter(head.front()) && follows(at, ":\\")) { // c:\users
        known_ = true;
        rest(at + 1, 1000);
        return;
    }
    if (head.size() > 1 && head.front() == 'v' && isDigit(head[1])) { // v0.21.1
        const size_t end = std::min(head.find_first_not_of("0123456789.", 1), head.size());
        if (end == head.size() || isParticleAt(after(begin + end))) {
            known_ = true;
            add(begin + end, 1500);
        }
    }
    if (head == "localhost" || isIpAddress(head)) {
        known_ = true;
        afterHost(at, 1000);
    }
    for (const sv name : kNames) {
        if (follows(begin, name)) { // (はい・おやすみ has i/o in it)
            const bool within = begin > 0 && isLetter(typed_[begin - 1]) && kana_[begin];
            add(begin + name.size(), within ? 8000 : 3000);
        }
    }
    bool directory = false; // it goes on after the "/" of one
    // Whether a piece may be joined to others with hyphens (utf-8, read-only):
    // a word, a letter, or a number, and one at least that is no kana. Letters
    // that are no word are so with a number (covid-19).
    enum class Part { None, Number, Letter, Kana, Foreign, Unknown };
    auto partAt = [this](size_t from, size_t to) {
        const sv piece = typed_.substr(from, to - from);
        if (std::none_of(piece.begin(), piece.end(), isLetter)) {
            return Part::Number;
        }
        const bool natural = isKana(from, to);
        for (const Word &word : words_[from]) {
            if (word.length == piece.size() && word.common) {
                return piece.size() == 1                    ? Part::Letter
                       : natural && !isOneOf(piece, kParts) ? Part::Kana
                                                            : Part::Foreign;
            }
        }
        return natural || piece.size() > 6 || !std::all_of(piece.begin(), piece.end(), isLetter)
                   ? Part::None
                   : Part::Unknown;
    };
    bool numbered = false; // one of them so far
    auto joins = [&numbered](Part left, Part right) {
        if (left == Part::None || right == Part::None) {
            return false;
        }
        const bool number = numbered || right == Part::Number;
        const bool unknown = left == Part::Unknown || right == Part::Unknown;
        return unknown ? number
                       : left == Part::Foreign || right == Part::Foreign ||
                             (number && (left == Part::Letter || right == Part::Letter));
    };
    // (Neither is Japanese.)
    auto isForeign = [this](Part part, size_t from) {
        return part == Part::Foreign ||
               ((part == Part::Unknown || part == Part::Letter) && !kana_[from]);
    };
    // Within a word, such as that before 。そ, that may as well be all kana.
    const bool within = begin > 0 && isLetter(typed_[begin - 1]) && isKana(begin, at);
    int cost = costOf(begin, at);
    Part part = partAt(begin, at); // so far
    numbered = part == Part::Number;
    std::string marks; // between the pieces
    while (at < n) {
        const char mark = typed_[at];
        const size_t next = at + (follows(at, "::") ? 2 : 1);
        if (mark == '/' && isOneOf(typed_.substr(begin, at - begin), kDirectories)) {
            directory = true;
            add(next, 2500 + cost, true);
        }
        if (typing_ && next == n && (mark == '_' || mark == '@')) {
            add(n, 3000 + cost);
        }
        if (next >= n || !isWord(typed_[next]) || sv("._-/@:+").find(mark) == sv::npos ||
            (mark == ':' && next == at + 1)) {
            return;
        }
        marks += mark;
        auto only = [&marks](sv allowed) { return marks.find_first_not_of(allowed) == std::string::npos; };
        const size_t sign = marks.find('@');
        const bool mail = sign != std::string::npos &&
                          marks.find_first_not_of("._-+") == sign &&
                          marks.find_first_not_of(".-", sign + 1) == std::string::npos;
        const size_t end = endOfPiece(next);
        for (size_t e = next + 1; e <= end; ++e) {
            const sv last = typed_.substr(next, e - next);
            const bool unfinished = typing_ && e == n;
            // (What follows a slip in ha.sa might be the end of a name: s.)
            const int doubt = e < n && isLetter(typed_[e]) && last.size() <= 2
                                  ? (kana_[e - 1] || kana_[e] ? 2000 : 0) + (known_ ? 0 : 1500)
                                  : 0;
            const bool inKana = isOneOf(last, kDomainsInKana) || isOneOf(last, kEndsInKana);
            const int all = !mail && within && inKana ? kAllKana : 0;
            if ((mail && sign + 1 < marks.size() && mark == '.') || (mark == '.' && only(".-"))) {
                const int host = (mail ? 500 : 2000 + doubt + all) + cost;
                if (const auto domain = costOfDomain(last)) {
                    add(e, host + *domain);
                    if (e == end && !mail) {
                        afterHost(e, host + *domain);
                    }
                } else if (unfinished && beginsOne(last, kDomains)) {
                    add(e, host + 1500);
                }
            } else if (mail && unfinished) {
                add(e, 3000 + cost + costOf(next, e));
            }
            if (mark == '.' && only("._-+/")) {
                if (isOneOf(last, kExtensions)) {
                    add(e, 2500 + doubt + all + cost);
                } else if (unfinished && beginsOne(last, kExtensions)) {
                    add(e, 4000 + cost);
                } else if (only(".") && !unfinished && isForeign(part, begin) &&
                           (e == end || isParticleAt(after(e))) &&
                           isForeign(partAt(next, e), next)) {
                    add(e, 3500 + cost + costOf(next, e)); // console.log, parser.y
                }
            }
            if (only("_-") && marks.find('_') != std::string::npos) {
                add(e, 1500 + cost + costOf(next, e));
            } else if (only(":")) {
                add(e, 2500 + cost + costOf(next, e));
            } else if (only("-") && joins(part, partAt(next, e))) {
                add(e, 5000 + cost + costOf(next, e));
            }
            if (directory && only("/._-")) {
                add(e, 2500 + cost + costOf(next, e), true);
            }
        }
        const bool second = mark == '.' && isOneOf(typed_.substr(next, end - next), kSecondLevel);
        cost += second ? 200 : costOf(next, end);
        const Part last = partAt(next, end);
        part = joins(part, last) ? Part::Foreign : last == Part::None ? Part::None : part;
        numbered = numbered || last == Part::Number;
        at = end;
    }
}

void TokenFinder::fromSymbol(size_t begin) {
    const size_t n = typed_.size();
    const bool start = begin == 0 || typed_[begin - 1] == ' ';
    const sv keys = typed_.substr(begin);
    known_ = true;
    if (keys.starts_with("~/") || (start && (keys.starts_with("./") || keys.starts_with("../")))) {
        rest(begin + keys.find('/'), 1000); // ~/.config
        return;
    }
    const size_t name = begin + 1;
    if (keys.starts_with('/') && name < n) { // /usr/bin
        const size_t end = endOfPiece(name);
        if (isOneOf(typed_.substr(name, end - name), kRoots)) {
            if (end < n && typed_[end] == '/') {
                rest(end, 2500);
            } else if (end == n && start) {
                add(n, 2500);
            }
        }
        return;
    }
    if (keys.starts_with("--") && keys.size() > 2 && isLetter(keys[2]) &&
        (begin == 0 || typed_[begin - 1] != '-')) { // --no-verify
        int cost = start || !isLetter(typed_[begin - 1])           ? 1500
                   : beginsWithOption(typed_.substr(begin + 2),
                                      [&](size_t length) { return after(begin + 2 + length); })
                       ? 3000
                       : 8000; // (or すごーーい)
        for (size_t at = begin + 2; at < n && isWord(typed_[at]);) {
            const size_t end = endOfPiece(at);
            for (size_t e = at + 1; e <= end; ++e) {
                if (e > begin + 3) {
                    add(e, cost + costOf(at, e) + (e < end && !isKnown(at, e) ? kCutLetters : 0));
                }
            }
            const bool no = typed_.substr(at, end - at) == "no";
            cost += no ? 300 : costOf(at, end);
            if (end + 1 < n && typed_[end] == '=' && !isWord(typed_[end + 1])) {
                rest(end + 1, cost); // --prefix=/usr
                return;
            }
            at = end < n && (typed_[end] == '-' || typed_[end] == '=') ? end + 1 : n;
        }
        return;
    }
    if (keys.starts_with('-') && start && keys.size() > 1 && isLetter(keys[1])) { // -rf
        const size_t end = endOfPiece(name);
        if (end - name <= 3) {
            add(end, 2000 + costOf(name, end));
        }
        return;
    }
    if (keys.starts_with('.') && name < n) {
        const size_t end = endOfPiece(name);
        for (size_t e = name + 1; e <= end; ++e) {
            const sv last = typed_.substr(name, e - name);
            if (begin > 0 && isLetter(typed_[begin - 1]) && isOneOf(last, kDocuments)) {
                add(e, 4000); // 会議.docx
            } else if (start && isOneOf(last, kHidden)) {
                add(e, 2000); // .gitignore
                if (e < n && typed_[e] == '/') {
                    rest(e, 2000);
                }
            }
        }
        return;
    }
    if (keys.starts_with('#')) {
        const size_t end = endOfPiece(name);
        for (size_t e = name + 1; e <= end; ++e) {
            if (isOneOf(typed_.substr(name, e - name), kDirectives)) {
                add(e, 2000);
            }
        }
    }
}

} // namespace aster
