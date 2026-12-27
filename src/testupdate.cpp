// Unit tests: new releases, what is written about them, and fetching their installers.
#include "tests.h"

#include "usage.h"

namespace up = aster::update;

void updateTests() {
    {
        const char *json = R"({"url":"x","html_url":"https://github.com/katabame/aster/releases/tag/v0.2.0",
            "author":{"html_url":"https://github.com/someone"},"tag_name" : "v0.2.0","name":"Aster 0.2.0"})";
        const auto release = up::parseLatestRelease(json);
        expect("update-parse", release ? release->version + " " + release->url : "",
               "0.2.0 https://github.com/katabame/aster/releases/tag/v0.2.0");
        expect("update-parse-bad-tag",
               up::parseLatestRelease(R"({"tag_name":"v1/../x"})") ? "y" : "n", "n");
        expect("update-parse-none", up::parseLatestRelease(R"({"message":"Not Found"})") ? "y" : "n",
               "n");
        expect("update-compare", std::to_string(up::compareVersions("0.10.0", "0.9.1")), "1");
        expect("update-compare-equal", std::to_string(up::compareVersions("1.0", "1.0.0")), "0");
        expect("update-compare-less", std::to_string(up::compareVersions("0.1.0", "0.2.0")), "-1");
        expect("update-compare-huge",
               std::to_string(up::compareVersions("99999999999999999999999.0", "1.0")), "1");
        up::Release r{"0.2.0", "u"};
        expect("update-notify", up::shouldNotify(r, "0.1.0", "") ? "y" : "n", "y");
        expect("update-notify-same", up::shouldNotify(r, "0.2.0", "") ? "y" : "n", "n");
        expect("update-notify-told", up::shouldNotify(r, "0.1.0", "0.2.0") ? "y" : "n", "n");
        expect("update-notify-newer", up::shouldNotify({"0.3.0", "u"}, "0.1.0", "0.2.0") ? "y" : "n",
               "y");
        const auto path = std::filesystem::temp_directory_path() / "aster-test-update" / "notified";
        up::writeNotified(path.string(), "0.2.0");
        expect("update-notified-file", up::readNotified(path.string()), "0.2.0");
        expect("update-notified-none",
               up::readNotified((path.parent_path() / "missing").string()), "");
        std::error_code ec;
        std::filesystem::remove_all(path.parent_path(), ec);
    }

    // The installer for this computer, once all of it is there.
    const std::string digest = "sha256:" + std::string(60, '0') + "12af";
    auto asset = [&](const std::string &name, const std::string &size = "107601061",
                     const std::string &state = "uploaded", const std::string &sum = "") {
        return R"({"name":")" + name + R"(","state":")" + state + R"(","size":)" + size + R"(,"digest":)" +
               (sum == "null" ? sum : "\"" + (sum.empty() ? digest : sum) + "\"") +
               R"(,"browser_download_url":"https://example.com/other.exe"})";
    };
    auto release = [&](const std::string &tag, const std::string &assets, const std::string &more = "") {
        return R"({"tag_name":")" + tag + R"(","draft":false,"prerelease":false,"body":"## )" + tag +
               R"(\r\n- あ","published_at":"2026-12-26T00:58:49Z","assets":[)" + assets + "]" + more + "}";
    };
    {
        const std::string both = asset("aster-1.2.3-windows-arm64-setup.exe", "5") + "," +
                                 asset("aster-1.2.3-windows-x64-setup.exe");
        auto installer = [](const std::string &json, const char *kind) {
            const auto found = up::parseLatestRelease(json, {}, kind);
            return !found ? "?" : !found->installer ? "-" : found->installer->url + " " +
                                                               std::to_string(found->installer->size) + " " +
                                                               found->installer->sha256.substr(58);
        };
        expect("update-installer", installer(release("v1.2.3", both), "x64"),
               "https://github.com/katabame/aster/releases/download/v1.2.3/"
               "aster-1.2.3-windows-x64-setup.exe 107601061 0012af");
        expect("update-installer-arm", installer(release("v1.2.3", both), "arm64"),
               "https://github.com/katabame/aster/releases/download/v1.2.3/"
               "aster-1.2.3-windows-arm64-setup.exe 5 0012af");
        const std::string name = "aster-1.2.3-windows-x64-setup.exe";
        std::string none;
        for (const std::string &assets :
             {std::string(), asset("aster-1.2.2-windows-x64-setup.exe"), asset(name, "0"),
              asset(name, "\"12\""), asset(name, "-5"), asset(name, "99999999999"), asset(name, "5", "starter"),
              asset(name, "5", "uploaded", "null"), asset(name, "5", "uploaded", "sha256:12"),
              asset(name, "5", "uploaded", "sha512:" + digest.substr(7)),
              asset(name, "5", "uploaded", "sha256:" + std::string(63, '0') + "G")}) {
            none += installer(release("v1.2.3", assets), "x64");
        }
        none += installer(release("v1.2.3", both), ""); // (Linux)
        expect("update-installer-none", none, "------------");
        const auto test = up::testSource("http://127.0.0.1:8437");
        const auto from = up::parseLatestRelease(release("v1.2.3", both), test.value_or(up::Source()), "x64");
        expect("update-installer-test", from && from->installer ? from->installer->url : "",
               "http://127.0.0.1:8437/v1.2.3/aster-1.2.3-windows-x64-setup.exe");
        std::string others;
        for (const char *address : {"", "http://127.0.0.1", "http://127.0.0.1:", "http://127.0.0.1:0",
                                    "http://127.0.0.1:65536", "http://127.0.0.1:80/x", "http://127.0.0.1:80@a.b",
                                    "http://localhost:80", "https://127.0.0.1:80", "http://example.com:80"}) {
            others += up::testSource(address) ? "y" : "n";
        }
        expect("update-test-source", others, "nnnnnnnnnn");
    }
    {
        // All of them.
        auto list = [](const std::string &json) {
            const auto releases = up::parseReleases(json, {}, "x64");
            std::string out = releases ? "" : "?";
            for (const auto &one : releases.value_or(std::vector<up::Release>())) {
                out += one.version + (one.installer ? "+ " : " ");
            }
            return out;
        };
        const std::string all = "[" + release("v0.9.1", "") + "," + release("v0.10.0", "") + "," +
                                release("v0.11.0", "", R"(,"draft":true)") + "," + release("x", "") + "," +
                                release("v0.9.2", asset("aster-0.9.2-windows-x64-setup.exe")) + "]";
        // (The first "draft" of a release is the one that counts: here, that it is none.)
        expect("update-releases", list(all), "0.11.0 0.10.0 0.9.2+ 0.9.1 ");
        const std::string kept = R"([{"tag_name":"v3","draft":true},{"tag_name":"v2","prerelease":true},{"tag_name":"v1"}])";
        expect("update-releases-drafts", list(kept), "1 ");
        expect("update-releases-bad", list("") + list("{}") + list(R"({"message":"rate limit"})") + list("[]") +
                                          list("[1,null,{}]"),
               "???");
        const auto one = up::parseReleases("[" + release("v1.0", "") + "]", {}, "x64");
        const auto when = std::chrono::sys_days(std::chrono::year(2026) / 12 / 26) + std::chrono::hours(0) +
                          std::chrono::minutes(58) + std::chrono::seconds(49);
        expect("update-release-notes", one && one->size() == 1 ? one->front().notes : "", "## v1.0\r\n- あ");
        expect("update-release-day", one && one->size() == 1 && one->front().day == aster::localDay(when) ? "y" : "n",
               "y");
        std::string unknown;
        for (const char *time : {"", "2026-12-26", "2026-13-26T00:58:49Z", "2026-02-30T00:58:49Z",
                                 "2026-12-26T00:58:49+", "2026-12-xxT00:58:49Z", "2026/12/26T00:58:49Z"}) {
            const auto read = up::parseLatestRelease(R"({"tag_name":"v1","published_at":")" + std::string(time) + "\"}");
            unknown += read && read->day == std::chrono::sys_days() ? "-" : "?";
        }
        expect("update-release-no-day", unknown, "-------");
    }
}

// What the notes of a release are taken apart into, on one line each.
static std::string notes(std::string_view markdown) {
    using Kind = aster::NoteLine::Kind;
    std::string out;
    for (const auto &line : aster::readNotes(markdown)) {
        out += line.kind == Kind::Heading ? "H" + std::to_string(line.depth)
               : line.kind == Kind::Item  ? "I" + std::to_string(line.depth)
               : line.kind == Kind::Row   ? "R"
               : line.kind == Kind::Code  ? "C"
                                          : "T";
        for (const auto &run : line.runs) {
            out += "[" + std::string(run.bold ? "b:" : "") + (run.code ? "c:" : "") + run.text +
                   (run.url.empty() ? "" : "→" + run.url) + "]";
        }
        out += "\n";
    }
    return out;
}

void releaseNotesTests() {
    expect("notes-lines", notes("はじめ。\r\n\r\n## 新しい機能\r\n\r\n- 1 つ目\r\n  - その中\r\n  - もう 1 つ\r\n- 2 つ目\r\n### 小さな\n終わり  \n"),
           "T[はじめ。]\nH2[新しい機能]\nI0[1 つ目]\nI1[その中]\nI1[もう 1 つ]\nI0[2 つ目]\nH3[小さな]\nT[終わり]\n");
    // (Moved in by four, or not evenly.)
    expect("notes-within", notes("- a\n    - b\n        - c\n   - d\n- e\nx\n  - f\n"),
           "I0[a]\nI1[b]\nI2[c]\nI1[d]\nI0[e]\nT[x]\nI0[f]\n");
    expect("notes-runs", notes("- **英文を打つ**: `push`、Space で「push it」。[くわしい説明](https://github.com/a/b#英文)。"),
           "I0[b:英文を打つ][: ][c:push][、Space で「push it」。][くわしい説明→https://github.com/a/b#%E8%8B%B1%E6%96%87][。]\n");
    expect("notes-link", notes("**[A `c`](https://a.b/c_(d))** [`x]`](https://a.b) [y](docs/z.md) [z] [w](http://a.b)"),
           "T[b:A →https://a.b/c_(d)][b:c:c→https://a.b/c_(d)][ ][c:x]→https://a.b][ y [z] w]\n");
    expect("notes-link-strange", notes("[a](https://a.b/\" --x|y) [b](javascript:x) [c](file:///c:/x)"),
           "T[a→https://a.b/%22%20--x%7Cy][ b c]\n");
    expect("notes-address", notes("https://aster.kataba.me から。（https://a.b/c）、<https://a.b>. xhttps://a.b https://"),
           "T[https://aster.kataba.me→https://aster.kataba.me][ から。（][https://a.b/c→https://a.b/c][）、<]"
           "[https://a.b→https://a.b][>. xhttps://a.b https://]\n");
    expect("notes-address-end", notes("See https://a.b/c, https://a.b/日本 and `https://a.b`."),
           "T[See ][https://a.b/c→https://a.b/c][, ][https://a.b/→https://a.b/][日本 and ][c:https://a.b][.]\n");
    expect("notes-code", notes("`` ` `` `a **b**` ` c ` \\`d\\` `<ruby>` ``x`"),
           "T[c:`][ ][c:a **b**][ ][c:c][ `d` ][c:<ruby>][ ``x`]\n");
    expect("notes-stars", notes("2 * 3 ** 4\n\\*\\*a\\*\\*\n**a\n- * b\n****"),
           "T[2 * 3 ** 4]\nT[**a**]\nT[**a]\nI0[* b]\nT\n");
    expect("notes-block", notes("```sh\nsudo dnf **x**\n  - y\n\n```\n- z\n```\nw"),
           "C[sudo dnf **x**]\nC[  - y]\nC[]\nI0[z]\nC[w]\n");
    expect("notes-table", notes("| | 0.24.1 | **0.25** |\n|---|:-:|---|\n| `a|b` を使う | 106 ms | 5 \\| 6 |\n| c |\n"),
           "R[b: ｜ 0.24.1 ｜ ][b:0.25]\nR[c:a|b][ を使う ｜ 106 ms ｜ 5 | 6]\nR[c]\n");
    expect("notes-nothing", notes("") + notes("\n \r\n") + notes("-") + notes("#x") + notes("|"), "T[-]\nT[#x]\n");
}

// A file that is too large to be kept in memory.
void downloadTests() {
    if (!haveCurl()) {
        std::cout << "no curl: downloads are not tested\n";
        return;
    }
    using aster::TestServer;
    std::string file(3'000'000, '\0');
    std::mt19937 random(1);
    for (auto &byte : file) {
        byte = static_cast<char>(random());
    }
    std::mutex mutex; // (the server answers on a thread of its own)
    TestServer::Reply reply{200, file};
    auto set = [&](const TestServer::Reply &to) {
        std::lock_guard lock(mutex);
        reply = to;
    };
    TestServer server([&](const TestServer::Request &) {
        std::lock_guard lock(mutex);
        return reply;
    });
    struct Got {
        std::string bytes;
        size_t pieces = 0, longest = 0;
    };
    auto get = [&](Got &got, aster::Http &http, size_t most = std::string::npos, int seconds = 30) {
        aster::HttpRequest request;
        request.url = server.address() + "/file";
        request.direct = true;
        request.seconds = seconds;
        request.take = [&](std::string_view piece) {
            got.bytes += piece;
            ++got.pieces;
            got.longest = std::max(got.longest, piece.size());
            return got.bytes.size() < most;
        };
        const auto answer = http.send(request);
        return answer ? std::to_string(answer->status) + (answer->body.empty() ? "" : " with a body") : "none";
    };
    {
        Got got;
        aster::Http http;
        expect("download", get(got, http), "200");
        expect("download-bytes", got.bytes == file ? "y" : "n", "y");
        expect("download-pieces", got.pieces > 10 && got.longest < file.size() / 2 ? "y" : "n", "y");
    }
    for (const size_t size : {0, 1, 31, 32, 33, 64}) { // (about as long as what curl adds)
        set({200, file.substr(0, size)});
        Got got;
        aster::Http http;
        const std::string answer = get(got, http);
        expect("download-short " + std::to_string(size),
               answer + (got.bytes == file.substr(0, size) ? "" : " other bytes"), "200");
    }
    {
        set({404, "Not Found"});
        Got got;
        aster::Http http;
        const std::string answer = get(got, http);
        expect("download-error", answer + " " + got.bytes, "404 Not Found");
    }
    {
        TestServer::Reply cut{200, file};
        cut.missing = 1000;
        set(cut);
        Got got;
        aster::Http http;
        const std::string answer = get(got, http);
        // (Windows may take it for all there is: the updater looks at the size.)
        expect("download-cut", answer == "none" || got.bytes.size() == file.size() - 1000 ? "y" : answer, "y");
    }
    {
        // Enough of it, and stopped from another thread.
        TestServer::Reply slow{200, file};
        slow.milliseconds = 4000;
        set(slow);
        const auto began = std::chrono::steady_clock::now();
        Got got;
        aster::Http http;
        expect("download-enough", get(got, http, 100'000), "none");
        expect("download-enough-bytes", got.bytes.size() >= 100'000 && got.bytes.size() < 1'500'000 ? "y" : "n", "y");
        if (!aster::underWine()) {
            Got some;
            aster::Http stopped;
            std::thread stop([&] {
                std::this_thread::sleep_for(std::chrono::milliseconds(300));
                stopped.cancel();
            });
            expect("download-stopped", get(some, stopped), "none");
            stop.join();
            const auto took = std::chrono::steady_clock::now() - began;
            expect("download-stops", took < std::chrono::milliseconds(3000) ? "y" : "n", "y");
        }
    }
    {
        // As the settings windows ask.
        const auto source = up::testSource(server.address());
        expect("download-source", source ? "y" : "n", "y");
        set({200, R"([{"tag_name":"v1.2.3","body":"a"},{"tag_name":"v1.3"}])"});
        up::Fetcher fetcher(source.value_or(up::Source()));
        const auto releases = fetcher.fetchReleases();
        expect("download-releases", releases && releases->size() == 2 ? releases->front().version : "", "1.3");
        const auto asked = server.requests().back();
        expect("download-asked", asked.line, "GET /releases?per_page=30 HTTP/1.1");
        expect("download-agent",
               asked.headers.find(std::string("user-agent: aster/") + up::currentVersion()) != std::string::npos ? "y" : "n",
               "y");
        set({200, R"({"tag_name":"v1.2.3"})"});
        const auto latest = fetcher.fetchLatest();
        expect("download-latest", (latest ? latest->version : "") + " " + server.requests().back().line,
               "1.2.3 GET /releases/latest HTTP/1.1");
        set({403, R"({"message":"API rate limit exceeded"})"});
        expect("download-refused", fetcher.fetchReleases() || fetcher.fetchLatest() ? "y" : "n", "n");
        size_t got = 0;
        auto count = [&](std::string_view piece) {
            got += piece.size();
            return true;
        };
        expect("download-installer-refused",
               fetcher.fetch({server.address() + "/v1/a.exe", "", 5}, count) ? "y" : "n", "n");
        set({200, file});
        got = 0;
        expect("download-installer", fetcher.fetch({server.address() + "/v1/a.exe", "", 5}, count) ? "y" : "n", "y");
        expect("download-installer-asked", std::to_string(got) + " " + server.requests().back().line,
               "3000000 GET /v1/a.exe HTTP/1.1");
    }
}
