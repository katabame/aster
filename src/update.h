#pragma once

#include "http.h"

#include <chrono>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace aster::update {

// Releases are checked at most this often.
constexpr int kCheckIntervalSeconds = 60 * 60;
// The first check, after the input method starts (not to slow its start).
constexpr int kFirstCheckDelaySeconds = 60;

// The version this build is (ASTER_VERSION).
const char *currentVersion();

// The installer of a release for this computer.
struct Installer {
    std::string url;
    std::string sha256; // in hexadecimal digits, lower case
    uint64_t size = 0;
};

struct Release {
    std::string version;            // without the leading "v"
    std::string url;                // the release's page
    std::string notes{};            // what is new in it, in Markdown
    std::chrono::sys_days day{};    // it was published, by the local clock (1970: not known)
    // None on Linux, and as long as it has not been attached to the release.
    std::optional<Installer> installer{};
};

// Where to ask for the releases, and where their files are.
struct Source {
    std::string releases = "https://api.github.com/repos/katabame/aster/releases";
    std::string files = "https://github.com/katabame/aster/releases/download";
    bool direct = false; // a program on this computer (HttpRequest::direct)
};
// A server of the tests, http://127.0.0.1:<port>, that has both. nullopt: it is none.
std::optional<Source> testSource(std::string_view address);

// What the installers for this computer have in their names: "x64", "arm64", or "" on Linux.
const char *installerKind();

// The latest release from the GitHub API's JSON (releases/latest).
std::optional<Release> parseLatestRelease(std::string_view answer, const Source &source = {},
                                          std::string_view kind = installerKind());
// The releases from that of the whole list, the newest first: without drafts, and without
// those that are only to be tried.
std::optional<std::vector<Release>> parseReleases(std::string_view answer, const Source &source = {},
                                                  std::string_view kind = installerKind());

// Compares dotted versions numerically (0.10.0 > 0.9.1): <0, 0 or >0.
int compareVersions(std::string_view a, std::string_view b);

// Whether to tell about `latest`: newer than this build and than the version
// told about before (empty: none).
bool shouldNotify(const Release &latest, std::string_view current, std::string_view notified);

// The version told about before, kept in a one-line file.
std::string readNotified(const std::string &path);
void writeNotified(const std::string &path, const std::string &version);

// Asks GitHub. cancel() from another thread makes a running fetch return.
class Fetcher {
public:
    explicit Fetcher(Source source = {}) : source_(std::move(source)) {}
    std::optional<Release> fetchLatest();
    // The newest thirty.
    std::optional<std::vector<Release>> fetchReleases();
    // Gives an installer to `take`, piece by piece. False: not all of it came.
    bool fetch(const Installer &installer, std::function<bool(std::string_view piece)> take);
    void cancel() { http_.cancel(); }

private:
    std::optional<std::string> ask(const std::string &path);

    const Source source_;
    Http http_;
};

} // namespace aster::update
