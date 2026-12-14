#pragma once

#include <mutex>
#include <optional>
#include <string>
#include <string_view>

namespace aster::update {

// Releases are checked at most this often.
constexpr int kCheckIntervalSeconds = 60 * 60;
// The first check, after the input method starts (not to slow its start).
constexpr int kFirstCheckDelaySeconds = 60;

// The version this build is (ASTER_VERSION).
const char *currentVersion();

struct Release {
    std::string version; // without the leading "v"
    std::string url;     // the release's page
};

// The latest release from the GitHub API's JSON (releases/latest).
std::optional<Release> parseLatestRelease(std::string_view json);

// Compares dotted versions numerically (0.10.0 > 0.9.1): <0, 0 or >0.
int compareVersions(std::string_view a, std::string_view b);

// Whether to tell about `latest`: newer than this build and than the version
// told about before (empty: none).
bool shouldNotify(const Release &latest, std::string_view current, std::string_view notified);

// The version told about before, kept in a one-line file.
std::string readNotified(const std::string &path);
void writeNotified(const std::string &path, const std::string &version);

// Fetches the latest release over HTTPS (the curl program on Linux, WinHTTP on
// Windows). cancel() from another thread makes a running fetch return.
class Fetcher {
public:
    std::optional<Release> fetchLatest();
    void cancel();

private:
    std::mutex mutex_;
    bool cancelled_ = false;
    long long running_ = 0; // curl's pid / the WinHTTP request handle
};

} // namespace aster::update
