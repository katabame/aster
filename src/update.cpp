#include "update.h"

#include "json.h"
#include "usage.h"
#include "utf8.h"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <filesystem>
#include <fstream>
#include <utility>

#ifndef ASTER_VERSION_STRING
#define ASTER_VERSION_STRING "0.0.0"
#endif

namespace aster::update {

namespace {

constexpr const char *kReleasePage = "https://github.com/katabame/aster/releases/tag/";
constexpr size_t kDigits = 64; // of a SHA-256
constexpr uint64_t kLargest = 1 << 30; // (an installer has 110 MB)

// Digits alone, all of them. nullopt: it is not that.
std::optional<uint64_t> number(std::string_view text) {
    uint64_t n = 0;
    const auto end = std::from_chars(text.data(), text.data() + text.size(), n);
    return !text.empty() && end.ec == std::errc() && end.ptr == text.data() + text.size()
               ? std::optional(n)
               : std::nullopt;
}

// 2026-12-26T00:58:49Z: the day it was then by the local clock.
std::chrono::sys_days dayOf(std::string_view time) {
    namespace chrono = std::chrono;
    if (time.size() != 20 || time[4] != '-' || time[7] != '-' || time[10] != 'T' || time[13] != ':' ||
        time[16] != ':' || time[19] != 'Z') {
        return {};
    }
    const auto year = number(time.substr(0, 4)), month = number(time.substr(5, 2)),
               day = number(time.substr(8, 2)), hour = number(time.substr(11, 2)),
               minute = number(time.substr(14, 2)), second = number(time.substr(17, 2));
    if (!year || !month || !day || !hour || !minute || !second) {
        return {};
    }
    const chrono::year_month_day date{chrono::year(static_cast<int>(*year)),
                                      chrono::month(static_cast<unsigned>(*month)),
                                      chrono::day(static_cast<unsigned>(*day))};
    return date.ok() ? localDay(chrono::sys_days(date) + chrono::hours(*hour) + chrono::minutes(*minute) +
                                chrono::seconds(*second))
                     : chrono::sys_days{};
}

// The one with this name, once all of it is there. (Its address is not taken from the answer:
// it is where the files of this version are.)
std::optional<Installer> installerIn(const json::Value &assets, const std::string &name,
                                     const std::string &directory) {
    for (const auto &asset : assets.items) {
        if (asset["name"].string() != name || asset["state"].string() != "uploaded") {
            continue;
        }
        constexpr std::string_view kKind = "sha256:";
        const std::string digest = asset["digest"].string();
        const auto &bytes = asset["size"];
        const auto size = bytes.type == json::Value::Type::Number ? number(bytes.text) : std::nullopt;
        if (digest.size() != kKind.size() + kDigits || digest.substr(0, kKind.size()) != kKind ||
            digest.find_first_not_of("0123456789abcdef", kKind.size()) != std::string::npos || !size ||
            *size == 0 || *size > kLargest) {
            return std::nullopt;
        }
        return Installer{directory + "/" + name, digest.substr(kKind.size()), *size};
    }
    return std::nullopt;
}

std::optional<Release> releaseIn(const json::Value &answer, const Source &source, std::string_view kind) {
    const std::string tag = answer["tag_name"].string();
    if (tag.empty()) {
        return std::nullopt;
    }
    // The tag goes into a URL: only plain version characters.
    for (const char c : tag) {
        if (!std::isalnum(static_cast<unsigned char>(c)) && c != '.' && c != '-' && c != '_') {
            return std::nullopt;
        }
    }
    Release release;
    release.version = tag[0] == 'v' || tag[0] == 'V' ? tag.substr(1) : tag;
    release.url = kReleasePage + tag;
    if (release.version.empty() || !std::isdigit(static_cast<unsigned char>(release.version[0]))) {
        return std::nullopt;
    }
    release.notes = answer["body"].string();
    release.day = dayOf(answer["published_at"].string());
    if (!kind.empty()) {
        release.installer =
            installerIn(answer["assets"], "aster-" + release.version + "-windows-" + std::string(kind) + "-setup.exe",
                        source.files + "/" + tag);
    }
    return release;
}

} // namespace

const char *currentVersion() { return ASTER_VERSION_STRING; }

const char *installerKind() {
#if !defined(_WIN32)
    return "";
#elif defined(_M_ARM64) || defined(__aarch64__)
    return "arm64";
#else
    return "x64";
#endif
}

std::optional<Source> testSource(std::string_view address) {
    constexpr std::string_view kHere = "http://127.0.0.1:";
    const auto port = address.substr(0, kHere.size()) == kHere ? number(address.substr(kHere.size()))
                                                               : std::nullopt;
    if (!port || *port == 0 || *port > 65535) {
        return std::nullopt;
    }
    const std::string server = std::string(kHere) + std::to_string(*port);
    return Source{server + "/releases", server, true};
}

std::optional<Release> parseLatestRelease(std::string_view answer, const Source &source,
                                          std::string_view kind) {
    const auto latest = json::parse(answer);
    return latest ? releaseIn(*latest, source, kind) : std::nullopt;
}

std::optional<std::vector<Release>> parseReleases(std::string_view answer, const Source &source,
                                                  std::string_view kind) {
    const auto all = json::parse(answer);
    if (!all || all->type != json::Value::Type::Array) {
        return std::nullopt;
    }
    std::vector<Release> releases;
    for (const auto &item : all->items) {
        auto release = releaseIn(item, source, kind);
        if (release && item["draft"].text != "true" && item["prerelease"].text != "true") {
            releases.push_back(std::move(*release));
        }
    }
    std::stable_sort(releases.begin(), releases.end(), [](const Release &a, const Release &b) {
        return compareVersions(a.version, b.version) > 0;
    });
    return releases;
}

int compareVersions(std::string_view a, std::string_view b) {
    // Numbers separated by dots; anything after a part's digits (-rc1) is ignored.
    auto next = [](std::string_view &s) {
        long long n = 0;
        size_t i = 0;
        while (i < s.size() && std::isdigit(static_cast<unsigned char>(s[i]))) {
            if (n < 100000000000LL) { // saturates instead of overflowing
                n = n * 10 + (s[i] - '0');
            }
            ++i;
        }
        const size_t dot = s.find('.');
        s = dot == std::string_view::npos ? std::string_view() : s.substr(dot + 1);
        return n;
    };
    while (!a.empty() || !b.empty()) {
        const long long x = next(a);
        const long long y = next(b);
        if (x != y) {
            return x < y ? -1 : 1;
        }
    }
    return 0;
}

bool shouldNotify(const Release &latest, std::string_view current, std::string_view notified) {
    return compareVersions(latest.version, current) > 0 &&
           (notified.empty() || compareVersions(latest.version, notified) > 0);
}

std::string readNotified(const std::string &path) {
    std::ifstream in(pathFromUtf8(path));
    std::string version;
    std::getline(in, version);
    while (!version.empty() && (version.back() == '\r' || version.back() == ' ')) {
        version.pop_back();
    }
    return version;
}

void writeNotified(const std::string &path, const std::string &version) {
    std::error_code ec;
    std::filesystem::create_directories(pathFromUtf8(path).parent_path(), ec);
    std::ofstream out(pathFromUtf8(path), std::ios::trunc);
    out << version << "\n";
}

std::optional<std::string> Fetcher::ask(const std::string &path) {
    HttpRequest request;
    request.url = source_.releases + path;
    request.agent = std::string("Aster/") + currentVersion();
    request.headers = {"Accept: application/vnd.github+json"};
    request.direct = source_.direct;
    auto answer = http_.send(request);
    return answer && answer->status == 200 ? std::optional(std::move(answer->body)) : std::nullopt;
}

std::optional<Release> Fetcher::fetchLatest() {
    const auto answer = ask("/latest");
    return answer ? parseLatestRelease(*answer, source_) : std::nullopt;
}

std::optional<std::vector<Release>> Fetcher::fetchReleases() {
    const auto answer = ask("?per_page=30");
    return answer ? parseReleases(*answer, source_) : std::nullopt;
}

bool Fetcher::fetch(const Installer &installer, std::function<bool(std::string_view piece)> take) {
    HttpRequest request;
    request.url = installer.url;
    request.agent = std::string("Aster/") + currentVersion();
    request.direct = source_.direct;
    request.take = std::move(take);
    const auto answer = http_.send(request);
    return answer && answer->status == 200;
}

} // namespace aster::update
