#include "update.h"

#include "json.h"
#include "utf8.h"

#include <cctype>
#include <filesystem>
#include <fstream>

#ifndef ASTER_VERSION_STRING
#define ASTER_VERSION_STRING "0.0.0"
#endif

namespace aster::update {

namespace {

constexpr const char *kLatest = "https://api.github.com/repos/katabame/aster/releases/latest";
constexpr const char *kReleasePage = "https://github.com/katabame/aster/releases/tag/";

} // namespace

const char *currentVersion() { return ASTER_VERSION_STRING; }

std::optional<Release> parseLatestRelease(std::string_view answer) {
    const auto latest = json::parse(answer);
    const std::string tag = latest ? (*latest)["tag_name"].string() : std::string();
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
    return release;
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

std::optional<Release> Fetcher::fetchLatest() {
    HttpRequest request;
    request.url = kLatest;
    request.agent = std::string("Aster/") + currentVersion();
    request.headers = {"Accept: application/vnd.github+json"};
    const auto answer = http_.send(request);
    return answer && answer->status == 200 ? parseLatestRelease(answer->body) : std::nullopt;
}

} // namespace aster::update
