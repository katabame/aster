// Unit tests: what is kept: dictionaries, learning, backups and sharing.
#include "rephrase.h"
#include "diagnosis.h"
#include "settingfields.h"
#include "tests.h"

// How much is written on each day.
void usageTests() {
    using namespace std::chrono_literals;
    using aster::UsageDay;
    using aster::UsageLog;
    namespace fs = std::filesystem;
    using std::chrono::sys_days;
    const sys_days christmas = 2026y / 12 / 24;
    auto told = [](const std::vector<UsageDay> &days) {
        std::string out;
        for (const auto &day : days) {
            out += aster::shortDate(day.day) + "=" + std::to_string(day.characters) + "/" +
                   std::to_string(day.conversions) + " ";
        }
        return out;
    };
    {
        const std::string text = "2026-02-28\t12\t3\n2026-12-24\t1234\t56\n";
        const auto days = aster::parseUsage(text);
        expect("usage-parse", told(days), "2/28=12/3 12/24=1234/56 ");
        expect("usage-text", aster::usageText(days), text);
        expect("usage-parse-order", told(aster::parseUsage("2026-12-24\t1\t1\n2025-01-02\t2\t2\n"
                                                           "2026-12-24\t10\t5\n2026-01-01\t3\t0")),
               "1/2=2/2 1/1=3/0 12/24=11/6 ");
        std::string bad;
        for (const char *line :
             {"", "x", "2026-12-24", "2026-12-24\t5", "2026-12-24\t5\t", "2026-12-24\t-5\t1", "2026-12-24\t5 \t1",
              "2026-12-24\t5\t1x", "2026-13-24\t5\t1", "2026-02-30\t5\t1", "2026/12/24\t5\t1", "26-12-24\t5\t1",
              "+026-12-24\t5\t1", "2026-12-24\t99999999999999999999\t1", "2026-12-24\t5\t2000000000"}) {
            bad += told(aster::parseUsage(line));
        }
        expect("usage-parse-bad", bad, "");
        // (Written by hand on Windows, or by a later version.)
        expect("usage-parse-lenient", told(aster::parseUsage("2026-12-24\t5\t1\r\n2026-12-25\t6\t2\t7\r\n")),
               "12/24=5/1 12/25=6/2 ");
        // How it was typed, where that is known.
        const std::string paced = "2026-12-23\t9\t1\n2026-12-24\t1234\t56\t1200\t720000\t4000\t200\n";
        const auto known = aster::parseUsage(paced);
        expect("usage-pace", aster::usageText(known) + aster::paceText(known[1].pace) + "/" +
                                 aster::paceText(known[0].pace),
               paced + "1200 720000 4000 200/0 0 0 0");
        expect("usage-pace-added", aster::usageText(aster::parseUsage(paced + "2026-12-24\t6\t4\t10\t20\t30\t40\n" +
                                                                      "2026-12-24\t1\t1\n")),
               "2026-12-23\t9\t1\n2026-12-24\t1241\t61\t1210\t720020\t4030\t240\n");
        std::string paces;
        for (const char *numbers : {"1 2 3 4", "1 2 3", "1 2 3 x", "", "1 2 3 -4", "1  2 3 4"}) {
            const auto pace = aster::parsePace(numbers);
            paces += (pace ? aster::paceText(*pace) : "-") + "/";
        }
        expect("usage-pace-parse", paces, "1 2 3 4/-/-/-/-/-/");
        auto lines = [](const UsageDay &day, aster::UsageMeasure measure) {
            std::string out;
            for (const auto &line : aster::usageLines(day, measure)) {
                out += line + "|";
            }
            return out;
        };
        using Measure = aster::UsageMeasure;
        expect("usage-lines", lines(known[1], Measure::Characters),
               "1,234 文字|変換 56 回|毎分 100 文字・打ち直し 5%|2026年12月24日（木）|");
        expect("usage-lines-speed", lines(known[1], Measure::Speed),
               "毎分 100 文字|打ち直し 5%|1,234 文字・変換 56 回|2026年12月24日（木）|");
        expect("usage-lines-unknown", lines(known[0], Measure::Characters) + lines(known[0], Measure::Speed),
               "9 文字|変換 1 回|2026年12月23日（水）|速さの記録なし|9 文字・変換 1 回|2026年12月23日（水）|");
        expect("usage-values", std::to_string(aster::valueOf(known[1], Measure::Characters)) + " " +
                                   std::to_string(aster::valueOf(known[1], Measure::Speed)) + " " +
                                   std::to_string(aster::valueOf(known[0], Measure::Speed)),
               "1234 100 0");
        // (Too little to tell; and what is not there is not said.)
        expect("usage-pace-little", aster::paceLine({100, 9999, 49, 5}) + "/" + aster::paceLine({100, 60000, 49, 5}) +
                                        "/" + aster::paceLine({100, 9999, 50, 5}) + "/" + aster::paceLine({1, 999999, 0, 0}),
               "/毎分 100 文字/打ち直し 10%/毎分 1 文字");
        const auto last = aster::lastDays(aster::parseUsage("2026-11-24\t9\t9\n2026-11-25\t5\t1\n2026-12-24\t7\t2\n"
                                                            "2026-12-25\t8\t8\n"),
                                          christmas, 30);
        expect("usage-last-days", std::to_string(last.size()) + " " + told({last[0], last[1], last[28], last[29]}),
               "30 11/25=5/1 11/26=0/0 12/23=0/0 12/24=7/2 ");
    }
    {
        std::string steps;
        for (const uint64_t most : {0u, 1u, 3u, 4u, 5u, 8u, 9u, 40u, 41u, 1234u, 2000u, 2001u, 20000u, 99999u}) {
            steps += std::to_string(aster::gridStep(most, 4)) + " ";
        }
        expect("usage-grid", steps, "1 1 1 1 2 2 5 10 20 500 500 1000 5000 50000 ");
        expect("usage-grid-most", std::to_string(aster::gridStep(UINT64_MAX, 4) > 0), "1");
        expect("usage-dates", aster::shortDate(2026y / 1 / 2) + " " + aster::longDate(christmas) + " " +
                                  aster::longDate(2028y / 2 / 29),
               "1/2 2026年12月24日（木） 2028年2月29日（火）");
        const auto now = std::time(nullptr);
        const std::chrono::sys_days utc = std::chrono::floor<std::chrono::days>(std::chrono::system_clock::from_time_t(now));
        expect("usage-today", std::chrono::abs(aster::localToday() - utc) <= std::chrono::days(1) ? "y" : "n", "y");
    }

    const fs::path dir = fs::temp_directory_path() / ("aster-usage-" + std::to_string(std::random_device{}()));
    fs::remove_all(dir);
    const std::string path = aster::toU8Path(dir / "sub" / "usage.tsv");
    auto file = [&] {
        std::ifstream in(aster::pathFromUtf8(path), std::ios::binary);
        return in ? std::string(std::istreambuf_iterator<char>(in), {}) : std::string("<none>");
    };
    auto put = [&](const std::string &text) {
        std::ofstream(aster::pathFromUtf8(path), std::ios::binary | std::ios::trunc) << text;
    };
    // (The writer has a thread of its own.)
    auto becomes = [&](const std::string &want) {
        for (int i = 0; i < 1000 && file() != want; ++i) {
            std::this_thread::sleep_for(5ms);
        }
        return file();
    };
    std::atomic<sys_days> clock{christmas}; // (the writer never looks at it, but others may)
    const auto now = [&clock] { return clock.load(); };
    auto today = [](UsageLog &log) {
        const UsageDay day = log.today();
        return aster::shortDate(day.day) + "=" + std::to_string(day.characters) + "/" +
               std::to_string(day.conversions);
    };
    {
        // Without a file: today's numbers, as long as the program runs.
        UsageLog log(now, 1ms);
        expect("usage-memory-none", today(log), "12/24=0/0");
        log.note(10, 2);
        log.note(5, 0);
        expect("usage-memory", today(log), "12/24=15/2");
        clock = christmas + std::chrono::days(1);
        expect("usage-memory-tomorrow", today(log), "12/25=0/0");
        log.note(1, 1);
        expect("usage-memory-day", today(log), "12/25=1/1");
        clock = christmas;
    }
    expect("usage-memory-file", file(), "<none>");
    {
        // Kept: what was counted before never gets into the file.
        UsageLog log(now, 1ms);
        log.note(100, 10);
        log.setPath(path);
        expect("usage-kept-before", today(log) + " " + file(), "12/24=100/10 <none>");
        log.note(10, 2);
        expect("usage-kept", becomes("2026-12-24\t10\t2\n"), "2026-12-24\t10\t2\n");
        expect("usage-kept-today", today(log), "12/24=110/12");
        log.note(5, 1);
        expect("usage-kept-more", becomes("2026-12-24\t15\t3\n"), "2026-12-24\t15\t3\n");
        clock = christmas + std::chrono::days(1);
        log.note(7, 0);
        expect("usage-kept-tomorrow", becomes("2026-12-24\t15\t3\n2026-12-25\t7\t0\n"),
               "2026-12-24\t15\t3\n2026-12-25\t7\t0\n");
        expect("usage-kept-day", today(log), "12/25=7/0");
        // Another program has written meanwhile, or deleted it.
        put("2026-12-20\t1\t1\n2026-12-25\t1000\t100\n");
        expect("usage-kept-other", today(log), "12/25=1000/100");
        log.note(1, 1);
        expect("usage-kept-together", becomes("2026-12-20\t1\t1\n2026-12-25\t1001\t101\n"),
               "2026-12-20\t1\t1\n2026-12-25\t1001\t101\n");
        fs::remove(aster::pathFromUtf8(path));
        expect("usage-kept-deleted", today(log), "12/25=0/0");
        log.note(2, 1);
        expect("usage-kept-anew", becomes("2026-12-25\t2\t1\n"), "2026-12-25\t2\t1\n");
        // No longer kept: the numbers of today go on, the file stays as it is.
        log.setPath("");
        log.note(3, 1);
        expect("usage-kept-off", today(log), "12/25=5/2");
        log.setPath(path);
        expect("usage-kept-on-again", today(log), "12/25=5/2");
        log.note(1, 0);
        expect("usage-kept-on-file", becomes("2026-12-25\t3\t1\n"), "2026-12-25\t3\t1\n");
        expect("usage-kept-on-today", today(log), "12/25=6/2");
        clock = christmas;
    }
    {
        // Written at the end, and when it is turned off, without waiting. The next program goes on.
        put("2026-12-24\t40\t4\n");
        {
            UsageLog log(now, 1h);
            log.setPath(path);
            log.note(2, 1);
            expect("usage-end-waits", today(log) + " " + file(), "12/24=42/5 2026-12-24\t40\t4\n");
        }
        expect("usage-end", file(), "2026-12-24\t42\t5\n");
        UsageLog log(now, 1h);
        log.setPath(path);
        expect("usage-restarted", today(log), "12/24=42/5");
        log.note(1, 1);
        log.setPath("");
        expect("usage-off-writes", file() + today(log), "2026-12-24\t43\t6\n12/24=43/6");
        // Two at the same time add up.
        {
            UsageLog one(now, 1h), two(now, 1h);
            one.setPath(path);
            two.setPath(path);
            one.note(10, 1);
            two.note(100, 1);
            one.setPath("");
            two.setPath("");
            expect("usage-two", file(), "2026-12-24\t153\t8\n");
        }
        // Nothing was written: no line for the day.
        put("");
        UsageLog nothing(now, 1ms);
        nothing.setPath(path);
        nothing.note(0, 0);
        nothing.setPath("");
        expect("usage-nothing", file(), "");
    }
    {
        // The file cannot be read or written (a directory has its name): nothing is lost, and it
        // is there once that is over.
        fs::remove(aster::pathFromUtf8(path));
        fs::create_directories(aster::pathFromUtf8(path) / "x");
        UsageLog log(now, 1ms);
        log.setPath(path);
        log.note(8, 2);
        std::this_thread::sleep_for(40ms);
        expect("usage-cannot", today(log), "12/24=8/2");
        fs::remove_all(aster::pathFromUtf8(path));
        expect("usage-can-again", becomes("2026-12-24\t8\t2\n"), "2026-12-24\t8\t2\n");
    }
    // It is a link to a file that can be read, but not written: with its name, that of the
    // temporary file is too long. (Windows does not allow all of that.)
    fs::remove(aster::pathFromUtf8(path));
    std::ofstream(dir / std::string(250, 'u'), std::ios::binary) << "2026-12-24\t1\t1\n";
    std::error_code noLink;
    fs::create_symlink(dir / std::string(250, 'u'), aster::pathFromUtf8(path), noLink);
    if (file() != "<none>") {
        UsageLog log(now, 1ms);
        log.setPath(path);
        log.note(9, 3);
        std::this_thread::sleep_for(40ms);
        expect("usage-cannot-write", file() + today(log), "2026-12-24\t1\t1\n12/24=10/4");
        fs::remove(aster::pathFromUtf8(path));
        expect("usage-can-write", becomes("2026-12-24\t9\t3\n"), "2026-12-24\t9\t3\n");
    }
    {
        // From several threads at once.
        fs::remove(aster::pathFromUtf8(path));
        {
            UsageLog log(now, 0ms);
            log.setPath(path);
            std::vector<std::thread> threads;
            for (int i = 0; i < 4; ++i) {
                threads.emplace_back([&log, i] {
                    for (int j = 0; j < 200; ++j) {
                        log.note(3, 1);
                        if (j % 50 == i) {
                            log.today();
                        }
                    }
                });
            }
            for (auto &thread : threads) {
                thread.join();
            }
            expect("usage-threads-today", today(log), "12/24=2400/800");
        }
        expect("usage-threads", file(), "2026-12-24\t2400\t800\n");
    }
    {
        // The pace is kept with them.
        fs::remove(path);
        {
            UsageLog log(now, 1h);
            log.setPath(path);
            log.note(10, 2);
            log.note(aster::Pace{10, 12000, 60, 3});
            log.note(aster::Pace{});
            expect("usage-pace-today", aster::paceLine(log.today().pace), "毎分 50 文字・打ち直し 5%");
        }
        expect("usage-pace-file", file(), "2026-12-24\t10\t2\t10\t12000\t60\t3\n");
        UsageLog log(now, 1h);
        log.note(aster::Pace{5, 12000, 60, 0});
        expect("usage-pace-unkept", aster::paceLine(log.today().pace), "毎分 25 文字・打ち直し 0%");
    }
    fs::remove_all(dir);
}

void discordTests() {
    using aster::Key;
    using S = aster::Key::Sym;
    expect("discord-digits", aster::groupDigits(1234567), "1,234,567");
    expect("discord-digits-small", aster::groupDigits(12) + " " + aster::groupDigits(999) + " " +
                                       aster::groupDigits(1000) + " " + aster::groupDigits(123456),
           "12 999 1,000 123,456");
    expect("discord-digits-zero", aster::groupDigits(0), "0");
    aster::discord::Activity activity{"0.7.0", 1234, 56, 1700000000};
    aster::discord::Activity idle = activity;
    idle.typing = false;
    expect("discord-command-idle",
           aster::discord::setActivityCommand(idle, 42, 7).find("\"details\":\"待機中\"") !=
                   std::string::npos
               ? "y"
               : "n",
           "y");
    expect("discord-command", aster::discord::setActivityCommand(activity, 42, 7),
           "{\"cmd\":\"SET_ACTIVITY\",\"args\":{\"pid\":42,\"activity\":{\"details\":"
           "\"日本語を入力中\",\"state\":\"今日 1,234 文字・56 回変換\",\"timestamps\":{"
           "\"start\":1700000000},\"assets\":{\"large_image\":\"aster\",\"large_text\":"
           "\"Aster 0.7.0\"},\"buttons\":[{\"label\":\"Asterを使ってみる\",\"url\":"
           "\"https://aster.kataba.me\"},{\"label\":\"GitHub\",\"url\":"
           "\"https://github.com/katabame/aster\"}]}},\"nonce\":\"7\"}");
    activity.speed = 98;
    expect("discord-command-speed",
           aster::discord::setActivityCommand(activity, 42, 7).find("今日 1,234 文字・56 回変換・毎分 98 文字\"") !=
                   std::string::npos
               ? "y"
               : "n",
           "y");
    activity.speed = 0;
    activity.system = {"fedora", "Fedora"};
    expect("discord-command-system",
           aster::discord::setActivityCommand(activity, 42, 7)
                       .find("\"large_text\":\"Aster 0.7.0\",\"small_image\":\"fedora\","
                             "\"small_text\":\"Fedora\"},\"buttons\"") != std::string::npos
               ? "y"
               : "n",
           "y");
    auto system = [](const char *text) {
        const auto s = aster::discord::systemFromOsRelease(text);
        return s.image + "/" + s.name;
    };
    expect("discord-system-fedora", system("NAME=\"Fedora Linux\"\nVERSION_ID=45\nID=fedora\n"),
           "fedora/Fedora");
    expect("discord-system-arch", system("ID=arch"), "arch/Arch");
    expect("discord-system-quoted", system("ID=\"ubuntu\"\nID_LIKE=debian\n"), "ubuntu/Ubuntu");
    expect("discord-system-derived", system("ID=linuxmint\nID_LIKE=\"ubuntu debian\"\n"), "/");
    expect("discord-system-none", system(""), "/");

    {
        // What the session counts: characters committed, and conversions.
        aster::SessionConfig config;
        config.enablePrediction = false;
        FakeBackend backend;
        FakeHost host;
        aster::Session session(backend, host, config);
        typeKeys(session, "kana");
        session.processKey(Key::special(S::Return)); // かな: not a conversion
        typeKeys(session, "kanji");
        session.processKey(Key::special(S::Space));
        auto result = resultFor(backend.submitted.back(), {"漢字"});
        session.onResult(result);
        session.processKey(Key::special(S::Return));
        expect("usage-counts", std::to_string(backend.characters) + "/" +
                                   std::to_string(backend.conversions),
               "4/1");
        // Nothing from a password field.
        host.isSensitive = true;
        typeKeys(session, "himitsu");
        session.processKey(Key::special(S::Return));
        expect("usage-sensitive", std::to_string(backend.characters), "4");
    }

#ifndef _WIN32
    {
        // A stand-in for the Discord app: the presence connects to its
        // socket, shakes hands and sets the activity; idle, it goes away.
        namespace fs = std::filesystem;
        const fs::path dir = fs::temp_directory_path() / ("aster-discord-" + std::to_string(getpid()));
        fs::remove_all(dir);
        fs::create_directories(dir);
        const std::string path = (dir / "discord-ipc-0").string();
        const int server = socket(AF_UNIX, SOCK_STREAM, 0);
        sockaddr_un addr{};
        addr.sun_family = AF_UNIX;
        std::memcpy(addr.sun_path, path.c_str(), path.size() + 1);
        bind(server, reinterpret_cast<sockaddr *>(&addr), sizeof addr);
        listen(server, 1);
        const char *oldRuntime = std::getenv("XDG_RUNTIME_DIR");
        const std::string savedRuntime = oldRuntime ? oldRuntime : "";
        setenv("XDG_RUNTIME_DIR", dir.c_str(), 1);

        auto readFrame = [](int fd, uint32_t &op) {
            unsigned char header[8];
            size_t got = 0;
            while (got < 8) {
                pollfd p{fd, POLLIN, 0};
                if (poll(&p, 1, 5000) <= 0) return std::string("<timeout>");
                const ssize_t n = recv(fd, header + got, 8 - got, 0);
                if (n <= 0) return std::string("<closed>");
                got += static_cast<size_t>(n);
            }
            op = header[0] | header[1] << 8 | header[2] << 16 | static_cast<uint32_t>(header[3]) << 24;
            const uint32_t length = header[4] | header[5] << 8 | header[6] << 16 |
                                    static_cast<uint32_t>(header[7]) << 24;
            std::string body(length, '\0');
            got = 0;
            while (got < length) {
                const ssize_t n = recv(fd, body.data() + got, length - got, 0);
                if (n <= 0) return std::string("<closed>");
                got += static_cast<size_t>(n);
            }
            return body;
        };
        auto writeFrame = [](int fd, uint32_t op, const std::string &body) {
            std::string frame(8, '\0');
            for (int i = 0; i < 4; ++i) {
                frame[i] = static_cast<char>(op >> (8 * i));
                frame[4 + i] = static_cast<char>(body.size() >> (8 * i));
            }
            frame += body;
            send(fd, frame.data(), frame.size(), MSG_NOSIGNAL);
        };

        aster::UsageLog usage;
        aster::discord::Presence presence("9.9.9", usage);
        presence.configure(true, "123456");
        usage.note(10, 2);
        presence.note(); // typing starts: shown right away
        pollfd p{server, POLLIN, 0};
        const bool connected = poll(&p, 1, 5000) > 0;
        expect("discord-connects", connected ? "y" : "n", "y");
        if (connected) {
            const int client = accept(server, nullptr, nullptr);
            uint32_t op = 99;
            const std::string hello = readFrame(client, op);
            expect("discord-handshake", std::to_string(op) + " " + hello,
                   "0 {\"v\":1,\"client_id\":\"123456\"}");
            writeFrame(client, 1, "{\"cmd\":\"DISPATCH\",\"evt\":\"READY\"}");
            const std::string set = readFrame(client, op);
            expect("discord-activity", set.find("今日 10 文字・2 回変換") != std::string::npos &&
                                           set.find("\"Aster 9.9.9\"") != std::string::npos
                                       ? "y"
                                       : set,
                   "y");
            writeFrame(client, 1, "{\"cmd\":\"SET_ACTIVITY\",\"evt\":null}");
            // Turned off: the connection closes, which takes the presence away.
            presence.configure(false, "");
            expect("discord-off-closes", readFrame(client, op), "<closed>");
            close(client);
        }
        {
            // Shown always: up without typing, waiting.
            aster::discord::Presence always("9.9.9", usage);
            always.configure(true, "123456", true);
            pollfd q{server, POLLIN, 0};
            const bool up = poll(&q, 1, 5000) > 0;
            expect("discord-always-connects", up ? "y" : "n", "y");
            if (up) {
                const int client = accept(server, nullptr, nullptr);
                uint32_t op = 99;
                readFrame(client, op);
                writeFrame(client, 1, "{\"cmd\":\"DISPATCH\",\"evt\":\"READY\"}");
                const std::string set = readFrame(client, op);
                expect("discord-always-idle",
                       set.find("\"details\":\"待機中\"") != std::string::npos ? "y" : set, "y");
                writeFrame(client, 1, "{\"cmd\":\"SET_ACTIVITY\",\"evt\":null}");
                // Discord restarts: the presence comes back by itself.
                close(client);
                std::this_thread::sleep_for(std::chrono::milliseconds(200));
                always.configure(true, "123456", true); // looks again now
                const bool again = poll(&q, 1, 3000) > 0;
                expect("discord-always-reconnects", again ? "y" : "n", "y");
            }
            if (const int client = poll(&q, 1, 0) > 0 ? accept(server, nullptr, nullptr) : -1;
                client >= 0) {
                uint32_t op = 99;
                readFrame(client, op);
                writeFrame(client, 1, "{\"cmd\":\"DISPATCH\",\"evt\":\"READY\"}");
                expect("discord-always-again",
                       readFrame(client, op).find("待機中") != std::string::npos ? "y" : "n", "y");
                writeFrame(client, 1, "{\"cmd\":\"SET_ACTIVITY\",\"evt\":null}");
                always.configure(true, "123456", false); // back to while typing: goes away
                expect("discord-always-off", readFrame(client, op), "<closed>");
                close(client);
            }
        }
        close(server);
        if (savedRuntime.empty()) {
            unsetenv("XDG_RUNTIME_DIR");
        } else {
            setenv("XDG_RUNTIME_DIR", savedRuntime.c_str(), 1);
        }
        fs::remove_all(dir);
    }
#endif
}

void userDictionaryTests() {
    namespace fs = std::filesystem;
    auto join = [](const std::vector<std::string> &list) {
        std::string out;
        for (const auto &s : list) out += s + ",";
        return out;
    };
    const std::string text = "# comment\r\n!Microsoft IME Dictionary Tool\r\n"
                             "アスタ\tAster\t固有名詞\tこのIME\r\nあすたー\tAster\r\n"
                             "あすた\tasta\t名詞\n\nこわれた行\n"
                             "きんし\t禁止語\t抑制単語\nめあど\tme@example.com\t短縮よみ\n"
                             "よそく\t予測だけ\tサジェストのみ\n";
    {
        aster::UserDictionary user;
        expect("userdict-utf8", user.assign("\xEF\xBB\xBF" + text) ? "y" : "n", "y");
        expect("userdict-count", std::to_string(user.size()), "5");
        expect("userdict-lookup", join(user.lookup("あすた")), "Aster,asta,");
        expect("userdict-predict", join(user.predict("あす", 9)), "Aster,asta,");
        expect("userdict-predict-limit", join(user.predict("あす", 1)), "Aster,");
        expect("userdict-suppressed", join(user.lookup("きんし")), "");
        expect("userdict-suggest-only", join(user.lookup("よそく")) + join(user.predict("よそ", 9)),
               "予測だけ,");
        expect("userdict-alone", std::to_string(user.inSentence("めあど").size()) +
                                     std::to_string(user.inSentence("あすた").size()),
               "02");
        expect("userdict-comment", user.words()[0].comment, "このIME");
        expect("userdict-longest", std::to_string(user.longestReading()), "4");
    }
    {
        // UTF-16, both byte orders, with a surrogate pair (𠮷).
        std::u32string wide = U"よしだ\t𠮷田\t姓\r\n";
        std::string little = "\xFF\xFE", big = "\xFE\xFF";
        auto unit = [&](unsigned u) {
            little += static_cast<char>(u & 0xff);
            little += static_cast<char>(u >> 8);
            big += static_cast<char>(u >> 8);
            big += static_cast<char>(u & 0xff);
        };
        for (const char32_t c : wide) {
            if (c >= 0x10000) {
                unit(static_cast<unsigned>(0xD800 + ((c - 0x10000) >> 10)));
                unit(static_cast<unsigned>(0xDC00 + ((c - 0x10000) & 0x3ff)));
            } else {
                unit(static_cast<unsigned>(c));
            }
        }
        for (const auto &bytes : {little, big}) {
            aster::UserDictionary user;
            expect("userdict-utf16", user.assign(bytes) ? join(user.lookup("よしだ")) : "-",
                   "𠮷田,");
        }
        aster::UserDictionary sjis;
        expect("userdict-sjis", sjis.assign("\x82\xa0\t\x88\xbf\n") ? "y" : "n", "n");
    }
    const fs::path dir = fs::temp_directory_path() / "aster-test-userdict";
    fs::remove_all(dir);
    const std::string path = (dir / "user-dictionary.tsv").string();
    {
        // A prediction is learned for the kana typed so far: not how it reads.
        aster::UserHistory history;
        history.record("きょう", "今日");
        history.record("きょ", "今日");
        history.record("めあど", "メールアドレス");
        expect("reading-learned", history.readingOf("今日"), "きょう");
        history.forget("きょう", "今日");
        expect("reading-learned-part", history.readingOf("今日", "きょう"), "");
        expect("reading-learned-short", history.readingOf("メールアドレス", "めーるあどれす"),
               "めあど");
    }
#ifndef _WIN32
    {
        // Files that are symbolic links stay so.
        fs::create_directories(dir / "dotfiles");
        std::ofstream(dir / "dotfiles" / "words") << "いぬ\t犬\n";
        std::ofstream(dir / "dotfiles" / "history") << "いぬ\t犬\n";
        const std::string words = (dir / "words").string(), learned = (dir / "learned").string();
        fs::create_symlink("dotfiles/words", words);
        fs::create_symlink("dotfiles/history", learned);
        aster::addUserWords(words, {{"ねこ", "猫", "", ""}});
        aster::UserHistory history;
        history.load(learned);
        history.record("ねこ", "猫");
        history.save(learned);
        aster::UserDictionary dictionary;
        dictionary.load((dir / "dotfiles" / "words").string());
        aster::UserHistory linked;
        linked.load((dir / "dotfiles" / "history").string());
        expect("keeps-links",
               std::to_string(fs::is_symlink(words)) + std::to_string(fs::is_symlink(learned)) +
                   std::to_string(dictionary.contains("ねこ", "猫")) + linked.readingOf("猫"),
               "111ねこ");
    }
#endif
    {
        expect("userdict-add", std::to_string(aster::addUserWords(
                                   path, {{"アスタ", "Aster", "", ""},
                                          {"あすた", "Aster", "", ""},
                                          {"", "x", "", ""},
                                          {"たぶ", "a\tb", "名詞", "c\nd"}})),
               "2");
        expect("userdict-add-again",
               std::to_string(aster::addUserWords(path, {{"あすた", "Aster", "", ""}})), "0");
        aster::UserDictionary user;
        user.load(path);
        expect("userdict-add-read", join(user.lookup("あすた")) + join(user.lookup("たぶ")),
               "Aster,a b,");
        // Spaces around a word are a part of it; a word of spaces is none.
        expect("userdict-add-spaces",
               std::to_string(aster::addUserWords(path, {{" さま", " 様", "", ""},
                                                         {"えーい", "A ", "", ""},
                                                         {"かっこ", "　（）", "", ""},
                                                         {"から", " 　", "", ""}})),
               "3");
        expect("userdict-add-spaces-again",
               std::to_string(aster::addUserWords(path, {{"さま", " 様", "", ""}, {"さま", "様", "", ""}})), "1");
        user.load(path);
        expect("userdict-spaces", join(user.lookup("さま")) + join(user.lookup("えーい")) +
                                      join(user.lookup("かっこ")) + join(user.lookup("から")),
               " 様,様,A ,　（）,");
        aster::UserDictionary crlf;
        crlf.assign("す\t 素 \r\nす2\t素\t名詞 \r\n");
        expect("userdict-spaces-crlf", join(crlf.lookup("す")) + join(crlf.lookup("す2")), " 素 ,素,");
        expect("userdict-spaces-remove",
               std::to_string(aster::removeUserWords(path, {{"さま", "様", "", ""}})) +
                   std::to_string(aster::removeUserWords(path, {{"さま", " 様", "", ""}})),
               "11");
    }
    {
        // Editing: the other lines stay as they are.
        const std::string file = path + ".edit";
        auto write = [&file](const std::string &text) {
            std::ofstream(file, std::ios::binary) << text;
        };
        auto readEdited = [&file] {
            std::ifstream in(file, std::ios::binary);
            return std::string((std::istreambuf_iterator<char>(in)),
                               std::istreambuf_iterator<char>());
        };
        write("# 私の辞書\nアスタ\tAster\t人名\tx\ty\nいぬ\t犬\r\nあすた\tAster\n"
              "いぬ\t戌\nねこ\t猫\t抑制単語\n");
        expect("userdict-replace",
               aster::replaceUserWord(file, {"あすた", "Aster", "", ""},
                                      {"あすたー", "ASTER", "組織", ""}) ? "y" : "n", "y");
        expect("userdict-replaced", readEdited(),
               "# 私の辞書\nあすたー\tASTER\t組織\nいぬ\t犬\r\nいぬ\t戌\nねこ\t猫\t抑制単語\n");
        expect("userdict-replace-duplicate",
               aster::replaceUserWord(file, {"いぬ", "戌", "", ""}, {"いぬ", "犬", "", ""}) ? "y" : "n",
               "n");
        expect("userdict-replace-empty",
               aster::replaceUserWord(file, {"いぬ", "戌", "", ""}, {"いぬ", " ", "", ""}) ? "y" : "n",
               "n");
        expect("userdict-remove",
               std::to_string(aster::removeUserWords(
                   file, {{"いぬ", "犬", "", ""}, {"ねこ", "猫", "", ""}, {"とり", "鳥", "", ""}})),
               "1");
        expect("userdict-removed", readEdited(),
               "# 私の辞書\nあすたー\tASTER\t組織\nいぬ\t戌\nねこ\t猫\t抑制単語\n");
        // A file that cannot be read is left alone.
        write("\x82\xA0\t\x82\xA0\n");
        expect("userdict-not-utf8",
               std::to_string(aster::removeUserWords(file, {{"あ", "あ", "", ""}})) + "/" +
                   std::to_string(aster::addUserWords(file, {{"あ", "亜", "", ""}})) + "/" +
                   (readEdited() == "\x82\xA0\t\x82\xA0\n" ? "same" : "changed"),
               "-1/-1/same");
    }
    {
        // Without a model: the words of the reading, and a changed file.
        std::mutex mutex;
        std::condition_variable arrived;
        std::vector<aster::ConversionResult> results;
        aster::LocalBackend backend(
            [&](aster::ConversionResult r) {
                std::lock_guard lock(mutex);
                results.push_back(std::move(r));
                arrived.notify_all();
            },
            [](const std::string &) {});
        backend.setUserDictionaryPath(path);
        auto convert = [&](uint64_t id, const std::u32string &kana, aster::RequestKind kind,
                           bool history) {
            aster::ConversionRequest request;
            request.id = id;
            request.kind = kind;
            request.kana = kana;
            request.length = kana.size();
            request.useHistory = history;
            backend.submit(request);
            std::unique_lock lock(mutex);
            if (!arrived.wait_for(lock, std::chrono::seconds(10), [&] {
                    return !results.empty() && results.back().id == id;
                })) {
                return std::string("<timeout>");
            }
            return join(results.back().learned) + "/" + join(results.back().candidates);
        };
        using K = aster::RequestKind;
        expect("userdict-backend", convert(1, U"あすた", K::Conversion, true), "/Aster,");
        {
            // The phrases among them.
            const std::string before = aster::fileContents(aster::pathFromUtf8(path)).value_or("");
            std::ofstream(aster::pathFromUtf8(path), std::ios::binary | std::ios::app)
                << "にっぽう\t{date}の日報\nたんしゅく\t短い\t短縮よみ\nじゅうしょ\t東京都千代田区千代田一丁目一番地一号\n"
                   "かっこ\t{x}\n";
            expect("userdict-phrases", convert(90, std::u32string(1, aster::kSegmentsSeparator), K::Phrases, true),
                   "じゅうしょ,たんしゅく,にっぽう,/東京都千代田区千代田一丁目一番地一号,短い,{date}の日報,");
            std::ofstream(aster::pathFromUtf8(path), std::ios::binary) << before;
        }
        expect("userdict-backend-prediction", convert(2, U"あす", K::Prediction, true), "/Aster,");
        expect("userdict-backend-private", convert(3, U"あすた", K::Conversion, false), "/Aster,");
        // Of no other kind: it would be taken for the answer (a text in another
        // style, say) and put in the place of what is selected.
        for (const K kind : {K::Correction, K::Segments, K::Next, K::Review, K::Proofread,
                             K::Restyle, K::English, K::Respell}) {
            const auto id = 100 + static_cast<uint64_t>(kind);
            expect("userdict-backend-kind-" + std::to_string(id - 100),
                   convert(id, U"あすた", kind, false), "/");
        }
        backend.record("あすた", "明日他");
        aster::addUserWords(path, {{"あすた", "ASTER", "", ""}});
        expect("userdict-backend-reload", convert(4, U"あすた", K::Conversion, true),
               "明日他,/Aster,ASTER,");
        backend.forget("あすた", "明日他");
        backend.record("あすた", "明日太");
        backend.clearHistory();
        expect("history-clear", convert(7, U"あすた", K::Conversion, true), "/Aster,ASTER,");
        expect("history-forget", convert(5, U"あすた", K::Conversion, true), "/Aster,ASTER,");
        {
            // Those for a purpose, next to the user's.
            const auto folder = aster::pathFromUtf8(path).parent_path() / "dictionaries";
            std::filesystem::remove_all(folder);
            std::filesystem::create_directories(folder);
            auto write = [&](const char *name, const char *text) {
                std::ofstream(folder / name, std::ios::binary) << text;
            };
            write("Programming.txt", "ぶんき\t分岐\t名詞\nあすた\tAster\t名詞\n");
            write("medicine.tsv", "ぶんき\t分機\t名詞\n");
            write("always.tsv", "ぶんき\t文樹\t名詞\n");
            write("always.tsv.bak", "ぶんき\t古\t名詞\n");
            write("broken.tsv", "\x82\xa0\t\x82\xa0\n");
            auto in = [&](uint64_t id, const char *program) {
                aster::ConversionRequest request;
                request.id = id;
                request.kana = U"ぶんき";
                request.length = 3;
                request.program = program;
                backend.submit(request);
                std::unique_lock lock(mutex);
                arrived.wait_for(lock, std::chrono::seconds(10),
                                 [&] { return results.back().id == id; });
                return join(results.back().candidates);
            };
            expect("dictionaries-all", in(20, "code"), "分岐,文樹,分機,");
            backend.setAppDictionaries("Code.exe, foot = programming; gimp=medicine , missing;x");
            expect("dictionaries-program", in(21, "/usr/bin/code"), "分岐,文樹,");
            expect("dictionaries-other", in(22, "gimp"), "文樹,分機,");
            expect("dictionaries-unlisted", in(23, "") + in(24, "firefox"), "文樹,文樹,");
            write("medicine.tsv", "ぶんき\t分期\t名詞\tchanged\n");
            std::filesystem::remove(folder / "always.tsv");
            expect("dictionaries-changed", in(25, "gimp"), "分期,");
            expect("dictionaries-user", convert(26, U"あすた", K::Conversion, false),
                   "/Aster,ASTER,");
            std::filesystem::remove_all(folder);
            expect("dictionaries-gone", in(27, "gimp"), "");
        }
        // Learned after the context of the request it was chosen from.
        aster::ConversionRequest after;
        after.id = 8;
        after.kana = U"はしを";
        after.length = 2;
        after.condition.leftContext = "ご飯を";
        backend.submit(after);
        backend.record("はし", "箸");
        expect("context-backend", convert(9, U"はし", K::Conversion, true), "箸,/");
        after.id = 10;
        after.condition.leftContext = "川の";
        after.kana = U"はし";
        backend.submit(after);
        {
            std::unique_lock lock(mutex);
            arrived.wait_for(lock, std::chrono::seconds(10),
                             [&] { return results.back().id == 10; });
            expect("context-backend-other",
                   join(results.back().learned) + "/" + join(results.back().candidates),
                   "箸,/箸,箸,");
        }
        fs::remove(path);
        expect("userdict-backend-removed", convert(6, U"あすた", K::Conversion, true), "/");
    }
    fs::remove_all(dir);
    {
        aster::UserHistory history;
        history.record("きしゃ", "記者");
        history.record("きしゃかい", "記者会");
        history.record("きかい", "記者");
        expect("history-forget-prefix", history.forget("きし", "記者") ? "y" : "n", "y");
        expect("history-forget-rest", std::to_string(history.size()), "2");
        expect("history-forget-unknown", history.forget("き", "汽車") ? "y" : "n", "n");
    }
}

// Adding words to the user's dictionary while converting and after it, and
// profiles by application.
void backupTests() {
    namespace fs = std::filesystem;
    namespace backup = aster::backup;
    const auto dir = fs::temp_directory_path() / "aster-test-backup";
    fs::remove_all(dir);
    auto pathsOf = [&](const char *name, const char *system) {
        const auto at = dir / name;
        fs::create_directories(at / "dictionaries");
        return backup::Paths{system, aster::toU8Path(at / "settings.ini"),
                             aster::toU8Path(at / "user-dictionary.tsv"),
                             aster::toU8Path(at / "history.tsv"), aster::toU8Path(at / "blocked.tsv"),
                             aster::toU8Path(at / "romaji.tsv"), aster::toU8Path(at / "chords.txt")};
    };
    auto write = [](const fs::path &path, const std::string &text) {
        std::ofstream(path, std::ios::binary) << text;
    };
    auto read = [](const fs::path &path) {
        std::ifstream in(path, std::ios::binary);
        return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    };
    const auto file = aster::toU8Path(dir / "backup.txt");
    const auto a = pathsOf("a", "linux"), b = pathsOf("b", "linux"), w = pathsOf("w", "windows");
    write(dir / "a/settings.ini", "# ModelPath=\nModelPath=/a/m.gguf\nPageSize=5\nSyncFolder=/a/s\n"
                                  "RomajiTable=/a/t.tsv\n\n[Keys/Convert]\n0=space\n");
    write(dir / "a/user-dictionary.tsv", "# mine\nあすた\tAster\t名詞\tIME\nくも\t雲\t名詞\n");
    write(dir / "a/dictionaries/programming.txt", "ぶんき\t分岐\t名詞\n");
    write(dir / "a/dictionaries" / u8"医療.tsv", "# x\nぶんき\t分機\t名詞\n");
    write(dir / "a/history.tsv", "きょう\t今日\t100\t3\t、\nはし\t橋\t50\t1\n");
    write(dir / "a/blocked.tsv", "\t💩\nはし\t端\n");
    aster::HistoryChanges pending; // not yet taken by the input method
    pending.forgotten = {{"はし", "橋", 60}};
    pending.leave(a.history);
    expect("backup-save", std::to_string(static_cast<int>(backup::save(a, file))), "0");
    {
        auto unreadable = a;
        unreadable.history = aster::toU8Path(dir / "a/dictionaries"); // (not a file)
        expect("backup-unreadable-history",
               std::to_string(static_cast<int>(
                   backup::save(unreadable, aster::toU8Path(dir / "none.txt")))) +
                   (fs::exists(dir / "none.txt") ? "y" : "n"),
               "1n");
    }

    write(dir / "b/settings.ini", "\xEF\xBB\xBFPageSize=9\nSyncFolder=/b/s\nUseGpu=True\n"
                                  "RomajiTable=/b/t.tsv\n[Keys/Commit]\n0=Return\n");
    write(dir / "b/user-dictionary.tsv", "くも\t蜘蛛\t名詞\nくも\t雲\t名詞\tb\n");
    write(dir / "b/dictionaries/programming.txt", "へんすう\t変数\t名詞\n");
    write(dir / "b/history.tsv", "きょう\t京\t200\t1\n");
    auto snapshot = [&](const char *name) {
        std::map<std::string, std::string> all;
        for (const auto &entry : fs::recursive_directory_iterator(dir / name)) {
            if (entry.is_regular_file()) {
                all[aster::toU8Path(entry.path())] = read(entry.path());
            }
        }
        return all;
    };

    // Whatever is wrong with it, nothing changes.
    const auto before = snapshot("b");
    const std::string good = read(dir / "backup.txt");
    const auto broken = dir / "broken.txt";
    auto restoreText = [&](const std::string &text) {
        write(broken, text);
        return static_cast<int>(backup::restore(b, aster::toU8Path(broken)));
    };
    size_t accepted = 0;
    for (size_t length = 0; length < good.size(); length += length < 200 ? 1 : 7) {
        accepted += restoreText(good.substr(0, length)) == 0;
        std::string changed = good;
        changed[length] = static_cast<char>(changed[length] ^ 1);
        accepted += restoreText(changed) == 0;
    }
    expect("backup-broken", std::to_string(accepted), "0");
    expect("backup-longer", std::to_string(restoreText(good + "\n")), "2");
    expect("backup-not-one", std::to_string(restoreText("きょう\t今日\n")), "2");
    expect("backup-newer", std::to_string(restoreText("Aster backup 2\nx\n")), "3");
    expect("backup-missing",
           std::to_string(static_cast<int>(backup::restore(b, aster::toU8Path(dir / "none")))), "1");
    // (A checksum that fits, of a file made by hand.)
    auto made = [](const std::string &kind, const std::string &name, const std::string &contents) {
        std::string text = "Aster backup 1\nfile\t" + kind + "\t" + name + "\t" +
                           std::to_string(contents.size()) + "\n" + contents + "\n";
        uint64_t hash = 0xcbf29ce484222325;
        for (const char c : text) {
            hash = (hash ^ static_cast<unsigned char>(c)) * 0x100000001b3;
        }
        std::ostringstream hex;
        hex << std::hex << hash;
        return text + "end\t" + hex.str() + "\n";
    };
    std::string names;
    for (const char *name : {"../user-dictionary.tsv", "a/b.tsv", "c:\\x.tsv", "..", "", ".x", "NUL.txt",
                             "com1", "x.", "a:b"}) {
        names += std::to_string(restoreText(made("dictionary", name, "あ\t亜\n")));
    }
    expect("backup-names", names, "2222222222");
    expect("backup-encoding", std::to_string(restoreText(made("history", "", "\x82\xa0\t\x82\n"))), "2");
    expect("backup-unknown-kind", std::to_string(restoreText(made("later", "x", "y"))), "0");
    expect("backup-untouched", snapshot("b") == before ? "y" : "n", "y");
    // What is there cannot be read: not overwritten.
    write(dir / "b/user-dictionary.tsv", "\x82\xa0\t\x82\xa0\n");
    expect("backup-unreadable", std::to_string(static_cast<int>(backup::restore(b, file))), "1");
    expect("backup-unreadable-settings", read(dir / "b/settings.ini"),
           before.at(aster::toU8Path(dir / "b" / "settings.ini")));
    write(dir / "b/user-dictionary.tsv", "くも\t蜘蛛\t名詞\nくも\t雲\t名詞\tb\n");

    backup::Restored done;
    expect("backup-restore", std::to_string(static_cast<int>(backup::restore(b, file, &done))), "0");
    expect("backup-counts",
           std::to_string(done.words) + std::to_string(done.dictionaries) +
               std::to_string(done.learned) + std::to_string(done.blocked) +
               (done.settings ? "y" : "n") + (done.otherSettings ? "y" : "n"),
           "1212yn");
    expect("backup-settings", read(dir / "b/settings.ini"),
           "SyncFolder=/b/s\nUseGpu=True\nRomajiTable=/b/t.tsv\n# ModelPath=\nPageSize=5\n\n"
           "[Keys/Convert]\n0=space\n");
    expect("backup-settings-kept", read(dir / "b/settings.ini.bak"),
           before.at(aster::toU8Path(dir / "b" / "settings.ini")));
    expect("backup-words", read(dir / "b/user-dictionary.tsv"),
           "くも\t蜘蛛\t名詞\nくも\t雲\t名詞\tb\nあすた\tAster\t名詞\tIME\n");
    expect("backup-dictionaries",
           read(dir / "b/dictionaries/programming.txt") + read(dir / "b/dictionaries" / u8"医療.tsv"),
           "へんすう\t変数\t名詞\nぶんき\t分岐\t名詞\n# x\nぶんき\t分機\t名詞\n");
    {
        aster::LocalBackend backend([](aster::ConversionResult) {}, [](const std::string &) {});
        backend.setHistoryPath(b.history);
        backend.preload();
    }
    expect("backup-history", read(dir / "b/history.tsv"),
           "きょう\t京\t200\t1\nきょう\t今日\t100\t3\t、\n");
    // Again: nothing more.
    backup::restore(b, file, &done);
    expect("backup-again",
           std::to_string(done.words) + std::to_string(done.dictionaries) +
               std::to_string(done.blocked), "000");

    // Another system: not its settings.
    write(dir / "w/settings.ini", "[Aster]\r\nPageSize=3\r\n");
    expect("backup-other-system", std::to_string(static_cast<int>(backup::restore(w, file, &done))), "0");
    expect("backup-other-settings", read(dir / "w/settings.ini") + (done.otherSettings ? "y" : "n"),
           "[Aster]\r\nPageSize=3\r\ny");
    expect("backup-other-words", read(dir / "w/user-dictionary.tsv"),
           "あすた\tAster\t名詞\tIME\nくも\t雲\t名詞\n");
    expect("backup-settings-azik", backup::settingsFor("RomajiTable=azik\n", "RomajiTable=C:\\t.tsv\n"),
           "RomajiTable=azik\n");
    // (The language model is of the computer; what it is asked to do is not.)
    expect("backup-settings-assistant",
           backup::settingsFor("AssistantUrl=http://localhost:1\nAssistantModel=a\n"
                               "AssistantCommands=敬語 = 敬語にする\n",
                               "AssistantUrl=http://localhost:2\nAssistantCommands=要約 = 要約する\n"),
           "AssistantUrl=http://localhost:2\nAssistantCommands=敬語 = 敬語にする\n");
    // The user's own romaji table goes with the settings that name it.
    expect("backup-settings-own-table",
           backup::settingsFor("RomajiTable=romaji.tsv\n", "RomajiTable=/b/t.tsv\n"),
           "RomajiTable=romaji.tsv\n");
    expect("backup-romaji-damaged", std::to_string(restoreText(made("romaji", "", "nothing\n"))), "2");
    write(dir / "a/settings.ini", "RomajiTable=romaji.tsv\n");
    write(dir / "a/romaji.tsv", "kq\tかい\n");
    write(dir / "b/romaji.tsv", "kq\tかう\n");
    write(dir / "b/settings.ini", "RomajiTable=azik\n");
    backup::save(a, file);
    backup::restore(b, file, &done);
    expect("backup-romaji",
           read(dir / "b/romaji.tsv") + read(dir / "b/romaji.tsv.bak") + read(dir / "b/settings.ini") +
               (done.romaji ? "y" : "n"),
           "kq\tかい\nkq\tかう\nRomajiTable=romaji.tsv\ny");
    backup::restore(w, file, &done);
    expect("backup-romaji-other-new", read(dir / "w/romaji.tsv"), "kq\tかい\n");
    write(dir / "w/romaji.tsv", "kq\tかう\n");
    backup::restore(w, file, &done);
    expect("backup-romaji-other-kept", read(dir / "w/romaji.tsv") + (done.romaji ? "y" : "n"),
           "kq\tかう\nn");
    // The same for the table of chords.
    expect("backup-settings-own-chords",
           backup::settingsFor("ChordTable=chords.txt\n", "ChordTable=/b/c.tsv\n") +
               backup::settingsFor("ChordTable=/a/c.tsv\n", "ChordTable=standard\n"),
           "ChordTable=chords.txt\n");
    expect("backup-chords-damaged", std::to_string(restoreText(made("chords", "", "ky\tきょ\n"))), "2");
    write(dir / "a/settings.ini", "ChordTable=chords.txt\n");
    write(dir / "a/chords.txt", "# mine\nds\tです\n");
    write(dir / "b/chords.txt", "ds\tでした\n");
    backup::save(a, file);
    backup::restore(b, file, &done);
    expect("backup-chords",
           read(dir / "b/chords.txt") + read(dir / "b/chords.txt.bak") + read(dir / "b/settings.ini") +
               (done.chords ? "y" : "n") + (done.romaji ? "y" : "n"),
           "# mine\nds\tです\nds\tでした\nChordTable=chords.txt\nyn");
    fs::remove(dir / "w/romaji.tsv");
    backup::restore(w, file, &done);
    expect("backup-chords-other-new",
           read(dir / "w/chords.txt") + (done.chords ? "y" : "n") + (done.romaji ? "y" : "n"),
           "# mine\nds\tです\nyy");
    fs::remove_all(dir);
}

// What is kept when there is too much, and the file it is in.
void longHistoryTests() {
    namespace fs = std::filesystem;
    using aster::UserHistory;
    constexpr int64_t kDay = 24 * 60 * 60;
    {
        // Of what was chosen long ago, a sentence goes before a name, and that
        // before what was chosen again and again; the latest 1000 all stay.
        std::vector<UserHistory::Entry> entries;
        const int64_t now = 1000 * kDay;
        for (int i = 0; i < 1000; ++i) {
            entries.push_back({"よみがながとてもながいぶんしょう" + std::to_string(i), "文" + std::to_string(i),
                               now - i, 1, {}});
        }
        entries.push_back({"いちどだけえらんだぶんしょう", "一度だけ選んだ文章", now - 100 * kDay, 1, {}});
        entries.push_back({"さいとう", "齋藤", now - 300 * kDay, 1, {}});
        entries.push_back({"しどう", "志道", now - 500 * kDay, 2, {}});
        entries.push_back({"むかし", "昔", 0, 1, {}}); // (before 0.12.0)
        std::string told;
        for (size_t capacity = 1004; capacity >= 1000; --capacity) {
            UserHistory history(capacity);
            history.assign(entries);
            told += std::to_string(history.size()) + ":";
            for (const char *reading : {"いちどだけえらんだぶんしょう", "さいとう", "しどう", "むかし"}) {
                for (const auto &text : history.lookup(reading)) told += text.substr(0, 3);
            }
            told += " ";
        }
        expect("history-what-stays", told, "1004:一齋志昔 1003:一齋志 1002:齋志 1001:志 1000: ");
        // One at a time it is the same.
        UserHistory history(1002);
        for (auto it = entries.rbegin(); it != entries.rend(); ++it) {
            for (int i = 0; i < it->count; ++i) history.record(it->reading, it->text, "", it->time);
        }
        expect("history-what-stays-one-by-one",
               std::to_string(history.size()) + (history.lookup("さいとう").empty() ? "" : "齋") +
                   (history.lookup("しどう").empty() ? "" : "志") +
                   (history.lookup("いちどだけえらんだぶんしょう").empty() ? "" : "一"),
               "1002齋志");
        // After a long break: the latest 1000 stay, however long ago they were
        // chosen, and of those without a time the ones that were chosen first go.
        entries.clear();
        entries.push_back({"きょう", "今日", now, 1, {}});
        for (int i = 1; i < 1000; ++i) {
            entries.push_back({"よみがながとてもながいぶんしょう" + std::to_string(i), "文" + std::to_string(i),
                               now - 700 * kDay, 1, {}});
        }
        entries.push_back({"さいとう", "齋藤", now - 701 * kDay, 1, {}});
        for (const char *text : {"甲", "乙", "丙"}) entries.push_back({"おなじ", text, 0, 1, {}});
        told.clear();
        for (size_t capacity : {1003, 1001, 1000}) {
            UserHistory after(capacity);
            after.assign(entries);
            for (const char *reading : {"さいとう", "おなじ"}) {
                for (const auto &text : after.lookup(reading)) told += text.substr(0, 3);
            }
            told += after.lookup("よみがながとてもながいぶんしょう999").empty() ? "- " : "文 ";
        }
        expect("history-after-a-break", told, "齋甲乙文 齋文 文 ");
    }
    {
        // What is told about an installation.
        const fs::path root = fs::temp_directory_path() / "aster-test-diagnosis";
        fs::remove_all(root);
        fs::create_directories(root / "data");
        const std::string home = root.string();
        std::map<std::string, std::string> settings;
        aster::Installed what;
        what.system = "Test OS";
        what.data = [&](const std::string &name) { return home + "/data/" + name; };
        what.fetch = "取得";
        what.setting = [&](const std::string &key) { return settings[key]; };
        what.table = [&](const std::string &, const std::string &name) { return home + "/" + name; };
        what.gpuState = home + "/gpu";
        what.history = home + "/history.tsv";
        what.userDictionary = home + "/words.tsv";
        what.home = home;
        auto bad = [&] {
            std::string names;
            for (const auto &one : aster::diagnose(what)) {
                if (one.kind != aster::Finding::Kind::Good && one.name != "CPU") {
                    names += one.name + "=" + one.state + " ";
                }
            }
            return names;
        };
        expect("diagnosis-nothing", bad(),
               "変換モデル=ありません 単語辞書=ありません 単語のつながり=ありません 品詞の名前=ありません "
               "英単語=ありません 意味=ありません 記号と絵文字=ありません 固有名詞=ありません（なくても変換できます） ");
        for (const char *name : {"dictionary.tsv", "mozc-connection.txt", "mozc-pos.txt", "english.txt",
                                 "meanings.tsv", "mozc-extras.tsv"}) {
            std::ofstream(root / "data" / name) << "x";
        }
        std::ofstream(root / "data" / "zenz-v3.2-small.gguf") << "<html>";
        expect("diagnosis-broken", bad(), "変換モデル=ファイルが壊れています 固有名詞=ありません（なくても変換できます） ");
        std::ofstream(root / "data" / "zenz-v3.2-small.gguf") << std::string(2'400'000, 'x');
        std::ofstream(root / "history.tsv", std::ios::binary) << "ひみつ\t秘密\n";
        expect("diagnosis-good", bad(), "固有名詞=ありません（なくても変換できます） ");
        std::ofstream(root / "data" / "names.tsv") << "x";
        expect("diagnosis-names", bad(), "");
        fs::remove(root / "data" / "names.tsv");
        settings = {{"SyncFolder", home + "/共有"}, {"ChordTable", "none.txt"},
                    {"LiveConversion", "True"}, {"EnableLearning", "True"}, {"BeamWidth", "x"},
                    {"OffApps", "私のアプリ"}, {"UseLanguageModel", "True"}};
        expect("diagnosis-settings", bad(),
               "固有名詞=ありません（なくても変換できます） 言語モデル=使う設定ですが、まだ取得していません " + aster::settingLabel("ChordTable") +
                   "=読み込めません 共有するフォルダー=見つかりません 設定 BeamWidth=値に誤りがあります ");
        const auto findings = aster::diagnose(what);
        const std::string report = aster::reportOf(findings, what);
        auto has = [&report](const std::string &text) {
            return report.find(text) != std::string::npos ? "y" : "n";
        };
        expect("diagnosis-report", std::string(has("Test OS")) + has("（2 MB）") + has("LiveConversion = True") +
                                       has("OffApps（値は省略）") + has("→ 取得"), "yyyyy");
        // Neither what is theirs, nor what is as it comes.
        expect("diagnosis-private", std::string(has("秘密")) + has("私のアプリ") + has("共有\n") + has(home) +
                                        has("EnableLearning"), "nnnnn");
        expect("diagnosis-history", aster::fileContents(root / "history.tsv").value_or(""), "ひみつ\t秘密\n");
        fs::remove_all(root);
    }
    {
        // Those that may not be wanted any more.
        using Kind = aster::UserHistory::Unused;
        constexpr int64_t kNow = 1800000000, kDay = 24 * 60 * 60;
        std::string got;
        for (const auto &[days, count] : {std::pair{0, 1}, {89, 1}, {90, 1}, {90, 2}, {364, 2}, {365, 9}}) {
            const aster::UserHistory::Entry entry{"r", "t", kNow - days * kDay, count, {}};
            for (const auto &[kind, name] : aster::UserHistory::unusedKinds()) {
                got += aster::UserHistory::isUnused(entry, kind, kNow) ? "y" : "n";
            }
            got += " ";
        }
        expect("unused", got, "ynn ynn yny ynn ynn yyn ");
        const aster::UserHistory::Entry unknown{"r", "t", 0, 1, {}};
        expect("unused-unknown", aster::UserHistory::isUnused(unknown, Kind::Year, kNow) ? "y" : "n", "y");
        expect("unused-day", aster::UserHistory::lastChosen(unknown) + "/" +
                                 std::to_string(aster::UserHistory::lastChosen({"r", "t", kNow, 1, {}}).size()),
               "/10");
    }
    const fs::path dir = fs::temp_directory_path() / "aster-test-long-history";
    fs::remove_all(dir);
    fs::create_directories(dir);
    const std::string path = aster::toU8Path(dir / "history.tsv");
    auto contents = [&] { return aster::fileContents(dir / "history.tsv").value_or("none"); };
    auto same = [&](const UserHistory &history) {
        UserHistory loaded;
        return loaded.load(path) && loaded.entries() == history.entries();
    };
    {
        // Only what was chosen is added to the file.
        UserHistory history;
        history.record("はし", "橋", "川の", 100);
        history.saveLatest(path);
        const std::string first = contents();
        history.record("いぬ", "犬", "", 101);
        history.saveLatest(path);
        history.record("はし", "橋", "長い", 102);
        history.saveLatest(path);
        expect("history-added", contents(),
               first + "# later\nいぬ\t犬\t101\t1\nはし\t橋\t102\t2\t長い\t川の\n");
        expect("history-added-loaded", same(history) ? "y" : "n", "y");
        // A line that was cut off (the power failed) is not there at all, and
        // nothing is written behind it.
        std::ofstream(dir / "history.tsv", std::ios::app | std::ios::binary) << "ねこ\t猫";
        UserHistory after;
        after.load(path);
        expect("history-cut-off", std::to_string(after.size()) + after.entries().front().text, "2橋");
        after.record("うし", "牛", "", 103);
        after.saveLatest(path);
        expect("history-cut-off-written", contents(),
               "うし\t牛\t103\t1\nはし\t橋\t102\t2\t長い\t川の\nいぬ\t犬\t101\t1\n");
        // Emptied by hand while it runs: as if nothing had happened.
        std::ofstream(dir / "history.tsv", std::ios::trunc).close();
        after.record("うま", "馬", "", 104);
        after.saveLatest(path);
        expect("history-emptied", (same(after) ? "y" : "n") + std::to_string(after.size()), "y4");
        // The same before anything was written or read here.
        std::ofstream(dir / "history.tsv", std::ios::trunc).close();
        UserHistory unsaved;
        unsaved.record("うま", "馬", "", 104);
        unsaved.record("とり", "鳥", "", 105);
        unsaved.saveLatest(path);
        expect("history-emptied-before", same(unsaved) ? "y" : "n", "y");
        after.save(path);
        // After 500 of them, everything is written anew.
        std::string sizes;
        uintmax_t last = 0;
        for (int i = 0; i < 1200; ++i) {
            after.record("うま", "馬", "", 104);
            after.saveLatest(path);
            const auto size = fs::file_size(dir / "history.tsv");
            if (size < last) sizes += std::to_string(i) + " ";
            last = size;
        }
        expect("history-all-anew", sizes + (same(after) ? "y" : "n"), "500 1001 y");
    }
    {
        // Two input methods with one file: neither loses what it learned.
        UserHistory one, other;
        one.load(path);
        other.load(path);
        one.record("とり", "鳥", "", 105);
        one.saveLatest(path);
        other.record("さる", "猿", "", 106);
        other.saveLatest(path);
        one.record("しか", "鹿", "", 107);
        one.saveLatest(path);
        UserHistory loaded;
        loaded.load(path);
        std::string told;
        for (const auto &entry : loaded.entries()) told += entry.text;
        expect("history-two-programs", told, "鹿猿鳥馬牛橋犬");
    }
    {
        // As an older version writes a file it does not know the last part of.
        std::ofstream(dir / "history.tsv", std::ios::trunc | std::ios::binary)
            << "はし\t橋\t100\t1\nいぬ\t犬\t90\t1\nはし\t箸\t110\t1\nはし\t橋\t120\t2\n";
        UserHistory loaded;
        loaded.load(path);
        std::string told;
        for (const auto &e : loaded.entries()) told += e.text + std::to_string(e.count);
        expect("history-older-version", told, "橋2箸1犬1");
    }
    {
        // Whatever is done, the file says the same as what is in memory.
        std::mt19937 random(11);
        UserHistory history(1100);
        history.save(path);
        std::string wrong;
        size_t whole = 0, last = 0;
        for (int i = 0; i < 2600 && wrong.empty(); ++i) {
            const std::string reading = "よみ" + std::to_string(random() % 1500);
            if (random() % 40 == 0) {
                history.forget(reading, "語");
                history.save(path);
            } else {
                history.record(reading, "語", random() % 2 ? "前の文" + std::to_string(random() % 9) : "",
                               1000 + i);
                history.saveLatest(path);
            }
            const size_t size = fs::file_size(dir / "history.tsv");
            whole += size < last;
            last = size;
            if (i % 50 == 0 || i > 2550) {
                // (What was dropped is still in the file until all is written.)
                UserHistory loaded(1100);
                loaded.load(path);
                if (history.size() < 1100 && !(loaded.entries() == history.entries())) {
                    wrong = std::to_string(i);
                }
                if (loaded.size() != history.size() ||
                    !std::equal(loaded.entries().begin(), std::next(loaded.entries().begin(), 1000 < loaded.size() ? 1000 : 0),
                                history.entries().begin())) {
                    wrong = std::to_string(i) + " latest";
                }
            }
        }
        expect("history-file", wrong, "");
        expect("history-file-whole", whole > 3 && whole < 120 ? "now and then" : std::to_string(whole),
               "now and then");
    }
    fs::remove_all(dir);
}

// Files that cannot be read, for a moment or at all: nothing of them is lost, and nothing
// goes down.
void unreadableTests() {
    namespace fs = std::filesystem;
    using aster::toU8Path;
    const fs::path dir =
        fs::temp_directory_path() / ("aster-unreadable-" + std::to_string(std::random_device{}()));
    fs::create_directories(dir);
    const fs::path file = dir / "history.tsv";
    const std::string path = toU8Path(file);
    const std::string old = "きょう\t今日\t100\t3\nはし\t橋\t50\t1\n";
    auto write = [](const fs::path &to, const std::string &text) {
        std::ofstream(to, std::ios::binary | std::ios::trunc) << text;
    };
    auto read = [](const fs::path &from) {
        std::ostringstream out;
        out << std::ifstream(from, std::ios::binary).rdbuf();
        return out.str();
    };
    auto texts = [&path] {
        aster::UserHistory history;
        history.load(path);
        std::string out;
        for (const auto &entry : history.entries()) {
            out += entry.text;
        }
        return out;
    };
    auto yes = [](bool is) { return std::string(is ? "y" : "n"); };
    {
        // What was learned cannot be read when it is loaded. What is chosen since then is
        // added to it, once it can.
        write(file, old);
        aster::UserHistory history;
        {
            const Unreadable now(file);
            expect("unreadable-load", yes(history.load(path)), "n");
            history.record("あめ", "雨", "", 200);
            expect("unreadable-save", yes(history.saveLatest(path)), "n");
        }
        expect("unreadable-kept", read(file), old);
        history.record("かさ", "傘", "", 300);
        expect("unreadable-saved", yes(history.saveLatest(path)), "y");
        expect("unreadable-saved-all", texts(), "傘雨今日橋");
        history.record("くも", "雲", "", 400);
        expect("unreadable-added", yes(history.saveLatest(path)), "y");
        expect("unreadable-added-all", texts(), "雲傘雨今日橋");
    }
    {
        // Cleared: nothing of it is wanted any more.
        write(file, old);
        aster::UserHistory history;
        {
            const Unreadable now(file);
            history.load(path);
        }
        history.clear();
        expect("unreadable-cleared", yes(history.save(path)), "y");
        expect("unreadable-cleared-all", read(file), "");
    }
    {
        // There was none, and one is put there: from another computer, say.
        fs::remove(file);
        aster::UserHistory history;
        expect("unreadable-none", yes(history.load(path)), "n");
        write(file, old);
        history.record("あめ", "雨", "", 200);
        expect("unreadable-put-there", yes(history.saveLatest(path)), "y");
        expect("unreadable-put-there-all", texts(), "雨今日橋");
    }
    {
        // The same as it is used, with what another program wants to have forgotten.
        write(file, old);
        aster::HistoryChanges changes;
        changes.forgotten = {{"はし", "橋", 60}};
        changes.leave(path);
        std::atomic<int> failed{0};
        aster::LocalBackend backend([](aster::ConversionResult) {},
                                    [&](const std::string &error) { failed += error == "failed to save " + path; });
        {
            const Unreadable now(file);
            backend.setHistoryPath(path);
            backend.record("あめ", "雨");
            backend.preload();
        }
        expect("unreadable-told", std::to_string(failed), "1");
        expect("unreadable-backend-kept", read(file), old);
        backend.preload();
        backend.record("かさ", "傘");
        expect("unreadable-backend", texts(), "傘雨今日");
    }
    {
        // A dictionary: its words stay until it can be read again.
        const fs::path words = dir / "user-dictionary.tsv";
        write(words, "あすたー\tAster\t名詞\n");
        aster::Dictionaries dictionaries;
        dictionaries.setPath(toU8Path(words));
        std::vector<std::string> errors;
        auto found = [&] {
            dictionaries.refresh(errors);
            const auto all = dictionaries.forProgram("");
            std::string out;
            for (const char *reading : {"あすたー", "ほし"}) {
                for (const auto &text : all ? all->lookup(reading) : std::vector<std::string>{}) {
                    out += text + " ";
                }
            }
            return out + std::to_string(errors.size());
        };
        expect("unreadable-words-before", found(), "Aster 0");
        write(words, "あすたー\tAster\t名詞\nほし\t星\t名詞\n");
        {
            const Unreadable now(words);
            expect("unreadable-words", found(), "Aster 1");
            expect("unreadable-words-still", found(), "Aster 1"); // (told once)
        }
        expect("unreadable-words-again", found(), "Aster 星 1");
        write(words, "\x82\xa0\t\x82\n"); // (it can be read, but is no dictionary)
        expect("unreadable-words-broken", found(), "2");
        fs::remove(words);
        expect("unreadable-words-none", found(), "2");
    }
    {
        // The small files that are written again as a whole.
        const fs::path blocked = dir / "blocked.tsv", counts = dir / "word-counts.tsv";
        write(blocked, "きょう\t凶\n");
        write(counts, "きょうと\t京都\t2\t100\n");
        aster::BlockList list;
        list.setPath(toU8Path(blocked));
        aster::WordCounts words;
        {
            const Unreadable one(blocked);
            expect("unreadable-blocked", yes(list.refresh()), "n");
            expect("unreadable-blocked-add", yes(list.add("あ", "亜")), "n");
        }
        {
            const Unreadable one(counts);
            words.setPath(toU8Path(counts));
        }
        expect("unreadable-counts", yes(words.count("おおさか", "大阪", 200)), "n");
        expect("unreadable-blocked-kept", read(blocked), "きょう\t凶\n");
        expect("unreadable-counts-kept", read(counts), "きょうと\t京都\t2\t100\n");
        expect("unreadable-blocked-again", yes(list.add("あ", "亜")), "y");
        expect("unreadable-blocked-all", yes(list.blocks("きょう", "凶")), "y");
    }
    {
        // What is known of the sharing: it goes on as the same device.
        const fs::path shared = dir / "shared", device = dir / "device";
        fs::create_directories(shared);
        fs::create_directories(device);
        auto start = [&] {
            auto backend = std::make_unique<aster::LocalBackend>([](aster::ConversionResult) {},
                                                                 [](const std::string &) {});
            backend->setHistoryPath(toU8Path(device / "history.tsv"));
            backend->setSyncFolder(toU8Path(shared), std::chrono::milliseconds(5));
            return backend;
        };
        auto told = [&](const std::string &text) { // by how many devices
            size_t devices = 0;
            for (const auto &entry : fs::directory_iterator(shared)) { // (not one being written)
                devices += entry.path().extension() == ".tsv" &&
                           read(entry.path()).find(text) != std::string::npos;
            }
            return devices;
        };
        auto wait = [&](const std::string &text) {
            // (Not asked once more: it may be written again just then.)
            size_t devices = 0;
            for (int i = 0; i < 1000 && (devices = told(text)) == 0; ++i) {
                std::this_thread::sleep_for(std::chrono::milliseconds(5));
            }
            return std::to_string(devices);
        };
        auto backend = start();
        backend->record("うし", "牛");
        expect("unreadable-shared", wait("牛"), "1");
        backend.reset();
        {
            const Unreadable now(device / "sync-state.tsv");
            backend = start();
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
        }
        backend->record("うま", "馬");
        expect("unreadable-shared-again", wait("馬"), "1");
        backend.reset();
        expect("unreadable-shared-device", std::to_string(told("牛")), "1");
    }
    {
        // A folder in the place of a file. (On Linux it is opened like one.)
        const std::string folder = toU8Path(dir);
        auto tried = [](const std::function<bool()> &load) {
            try {
                return load() ? "read" : "no";
            } catch (const std::exception &) {
                return "threw";
            }
        };
        expect("folder-contents", tried([&] { return aster::fileContents(dir).has_value(); }), "no");
        expect("folder-romaji", tried([&] { return aster::RomajiTable::load(folder) != nullptr; }), "no");
        expect("folder-chords", tried([&] { return aster::ChordTable::load(folder) != nullptr; }), "no");
        expect("folder-words", tried([&] { return aster::UserDictionary().load(folder); }), "no");
        expect("folder-add-word", tried([&] { return aster::addUserWords(folder, {{"あ", "亜", "", ""}}) > 0; }), "no");
        expect("folder-notation", tried([&] { return aster::Notation().load(folder); }), "no");
        expect("folder-history", tried([&] { return aster::UserHistory().load(folder); }), "no");
        expect("folder-dictionary", tried([&] { return aster::Dictionary().load(folder); }), "no");
        std::string long_;
        for (int i = 0; i < 40000; ++i) {
            long_ += std::to_string(i) + "\r\n";
        }
        write(dir / "long", long_);
        write(dir / "empty", "");
        expect("file-contents", yes(aster::fileContents(dir / "long") == long_) +
                                    yes(aster::fileContents(dir / "empty") == "") +
                                    yes(aster::fileContents(dir / "none").has_value()),
               "yyn");
    }
    fs::remove_all(dir);
}

void historyChangesTests() {
    namespace fs = std::filesystem;
    const fs::path dir = fs::temp_directory_path() / "aster-test-changes";
    fs::remove_all(dir);
    fs::create_directories(dir);
    {
        // The text before a choice is kept only if the user wants that.
        const std::string path = aster::toU8Path(dir / "contexts.tsv");
        aster::LocalBackend backend([](aster::ConversionResult) {}, [](const std::string &) {});
        backend.setHistoryPath(path);
        backend.record("はし", "橋", "川の");
        backend.setKeepContexts(false);
        backend.record("はな", "花", "赤い");
        aster::UserHistory history;
        history.load(path);
        std::string kept;
        for (const auto &e : history.entries()) {
            kept += e.text + std::to_string(e.contexts.size());
        }
        expect("history-keep-contexts", kept, "花0橋1");
    }
    const std::string path = aster::toU8Path(dir / "history.tsv");
    auto shown = [](const aster::UserHistory &history) {
        std::string out;
        for (const auto &e : history.entries()) {
            out += e.reading + "/" + e.text + "/" + std::to_string(e.count) + ";";
        }
        return out;
    };
    auto saved = [&] {
        aster::UserHistory history;
        history.load(path);
        return shown(history);
    };
    {
        std::ofstream out(path, std::ios::binary);
        out << "きょう\t今日\t100\t3\nきょ\t今日\t90\t1\nはし\t橋\t80\t2\t川の\n";
    }
    aster::HistoryChanges changes;
    changes.forgotten = {{"きょ", "今日", 200}, {"きょ", "今日", 10}, // (twice: the later one counts)
                         {"はし", "橋", 70}};                         // (learned again after that)
    changes.learned = {{"はし", "橋", 300, 1, {"長い"}}, {"ねこ", "猫", 50, 4, {}}};
    expect("changes-leave", changes.leave(path) ? "y" : "n", "y");
    {
        // Shown as they will be, and left for the input method.
        aster::UserHistory history;
        history.load(path);
        aster::HistoryChanges::find(path).apply(history);
        expect("changes-shown", shown(history), "はし/橋/2;きょう/今日/3;ねこ/猫/4;");
        expect("changes-contexts", std::to_string(history.entries().front().contexts.size()), "2");
        expect("changes-not-taken", saved(), "きょう/今日/3;きょ/今日/1;はし/橋/2;");
    }
    auto files = [&] {
        std::vector<fs::path> found;
        aster::HistoryChanges::find(path, &found);
        return std::to_string(found.size());
    };
    {
        aster::LocalBackend backend([](aster::ConversionResult) {}, [](const std::string &) {});
        backend.setHistoryPath(path);
        backend.preload();
        expect("changes-taken", saved() + files(), "はし/橋/2;きょう/今日/3;ねこ/猫/4;0");
        // While it runs, and what it has learned meanwhile stays.
        backend.record("いぬ", "犬");
        aster::HistoryChanges more;
        more.forgotten = {{"ねこ", "猫", 60}};
        more.leave(path);
        aster::ConversionRequest request;
        request.id = 1;
        request.kana = U"あ";
        request.length = 1;
        backend.submit(request);
        expect("changes-taken-running", saved() + files(), "いぬ/犬/1;はし/橋/2;きょう/今日/3;0");
        // Files that are not changes are left alone.
        std::ofstream(dir / "history-changes-1.tsv") << "forget\tいぬ\t犬\t999999999999\n";
        backend.preload();
        expect("changes-other-file", saved().substr(0, 12), "いぬ/犬/1");
        fs::remove(dir / "history-changes-1.tsv");
    }
    {
        // With a shared folder: deleted on the others as well, and what comes
        // back from a copy is newer than its deletion.
        fs::create_directories(dir / "shared");
        aster::LocalBackend backend([](aster::ConversionResult) {}, [](const std::string &) {});
        backend.setHistoryPath(path);
        backend.setSyncFolder(aster::toU8Path(dir / "shared"), std::chrono::milliseconds(20));
        auto shared = [&] {
            const auto all = aster::SyncFolder().read(dir / "shared");
            return all ? std::to_string(all->learned.count({"いぬ", "犬"})) +
                             std::to_string(all->forgotten.count({"いぬ", "犬"}))
                       : std::string();
        };
        auto wait = [&](const std::string &want) {
            for (int i = 0; i < 200 && shared() != want; ++i) {
                std::this_thread::sleep_for(std::chrono::milliseconds(20));
            }
            return shared();
        };
        expect("changes-sync-before", wait("10"), "10");
        aster::HistoryChanges gone;
        gone.forgotten = {{"いぬ", "犬", int64_t{1} << 40}};
        gone.leave(path);
        backend.preload();
        expect("changes-sync-forgotten", wait("01"), "01");
        aster::HistoryChanges back;
        back.learned = {{"いぬ", "犬", 5, 1, {}}};
        back.leave(path);
        backend.preload();
        expect("changes-sync-back", wait("10"), "10");
    }
    {
        // What was chosen just before the program ends is shared, too, without
        // waiting for more.
        const auto shared = [&] {
            const auto all = aster::SyncFolder().read(dir / "last");
            return all ? std::to_string(all->learned.size()) : std::string();
        };
        fs::create_directories(dir / "last");
        const auto begin = std::chrono::steady_clock::now();
        {
            aster::LocalBackend backend([](aster::ConversionResult) {}, [](const std::string &) {});
            backend.setHistoryPath(aster::toU8Path(dir / "last.tsv"));
            backend.record("うし", "牛");
            backend.setSyncFolder(aster::toU8Path(dir / "last"), std::chrono::seconds(60));
            for (int i = 0; i < 200 && shared() != "1"; ++i) {
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
            }
            backend.record("うま", "馬");
        }
        const auto took = std::chrono::steady_clock::now() - begin;
        expect("sync-at-the-end", shared() + (took < std::chrono::seconds(2) ? " at once" : " late"),
               "2 at once");
    }
    fs::remove_all(dir);
}

// Two devices that share a folder.
void syncTests() {
    namespace fs = std::filesystem;
    using aster::SyncData;
    using aster::UserHistory;
    const fs::path dir = fs::temp_directory_path() / "aster-test-sync";
    fs::remove_all(dir);
    fs::create_directories(dir / "shared");
    struct Device {
        fs::path dir, shared;
        UserHistory history;
        aster::Sync sync;
        aster::SyncFolder folder;
        Device(const fs::path &root, const std::string &name)
            : dir(root / name), shared(root / "shared"),
              sync((fs::create_directories(dir), aster::toU8Path(dir / "sync-state.tsv"))) {}
        std::string words() const { return aster::toU8Path(dir / "user-dictionary.tsv"); }
        void learn(const std::string &reading, const std::string &text, int64_t now,
                   const std::string &context = {}) {
            history.record(reading, text, context, sync.timeFor(reading, text, now));
        }
        void forget(const std::string &reading, const std::string &text, int64_t now) {
            for (const auto &e : history.entries()) {
                if (e.reading == reading && e.text == text) sync.forgot(e, now);
            }
            history.forget(reading, text);
        }
        void clear(int64_t now) {
            sync.clearedAll(history, now);
            history.clear();
        }
        bool run(int64_t now) {
            const bool changed = sync.update(history, words(), *folder.read(shared), now);
            return sync.save() && aster::SyncFolder::write(shared / sync.fileName(), sync.contents(history)) &&
                   changed;
        }
        std::string learned() const {
            std::string out;
            for (const auto &e : history.entries()) out += e.text + ";";
            return out;
        }
        std::string dictionary() const {
            aster::UserDictionary d;
            d.load(words());
            std::string out;
            for (const auto &w : d.words()) out += w.text + "/" + w.comment + ";";
            return out;
        }
    };
    auto word = [](const std::string &reading, const std::string &text,
                   const std::string &comment = {}) {
        return std::vector<aster::UserWord>{{reading, text, "", comment}};
    };
    {
        Device a(dir, "a"), b(dir, "b");
        a.learn("はし", "橋", 100, "川の");
        a.learn("はし", "橋", 101, "長い");
        b.learn("はし", "箸", 200);
        for (const int64_t time : {80, 85, 90}) b.learn("はし", "橋", time, "石の");
        aster::addUserWords(a.words(), word("あすた", "Aster", "ime"));
        aster::addUserWords(b.words(), word("べえ", "B"));
        a.run(300);
        b.run(301);
        a.run(302);
        expect("sync-learned", a.learned() + " " + b.learned(), "箸;橋; 箸;橋;");
        expect("sync-merged", std::to_string(a.history.entries().back().count) + "," +
                                  std::to_string(a.history.entries().back().contexts.size()),
               "3,3");
        expect("sync-words", a.dictionary() + " " + b.dictionary(), "Aster/ime;B/; Aster/ime;B/;");
        expect("sync-settled", a.run(303) || b.run(304) || a.run(305) ? "changed" : "same", "same");
        expect("sync-same-file", a.sync.contents(a.history) == b.sync.contents(b.history) ? "y" : "n", "y");
        {
            // Deleted and chosen again here, and there later still: what is
            // known of the deletion goes. (Texts too long for a string to keep
            // in itself.)
            fs::create_directories(dir / "long" / "shared");
            Device c(dir / "long", "c"), d(dir / "long", "d");
            const std::string reading = "しんぶんきしゃのさいとうさん", text = "新聞記者の齋藤さん";
            c.learn(reading, text, 100);
            c.run(100);
            d.run(101);
            d.learn(reading, text, 200);
            d.run(200);
            c.forget(reading, text, 150);
            c.learn(reading, text, 160);
            c.run(210);
            d.run(211);
            const std::string file = c.sync.contents(c.history);
            expect("sync-long-learned-again",
                   std::to_string(c.history.entries().front().time) +
                       (file.find(reading) == file.rfind(reading) ? " once" : " twice") +
                       (file == d.sync.contents(d.history) ? " same" : " other"),
                   "200 once same");
            // A device that joins adds what it has, though it was deleted on
            // the others.
            c.forget(reading, text, 300);
            c.run(300);
            d.run(301);
            Device e(dir / "long", "e");
            e.learn(reading, text, 100);
            expect("sync-joined-before", c.learned() + d.learned(), "");
            e.run(302);
            c.run(303);
            expect("sync-joined", c.learned() + e.learned(), text + ";" + text + ";");
            // After more than a year nobody has to know of a deletion.
            c.forget(reading, text, 400);
            for (Device *device : {&c, &d, &e}) device->run(401);
            std::string known;
            for (const int64_t now : {int64_t{402}, int64_t{402} + 401 * 24 * 60 * 60}) {
                c.run(now);
                known += c.sync.contents(c.history).find(reading) != std::string::npos ? "y" : "n";
            }
            expect("sync-deletion-forgotten", known + e.learned(), "yn");
        }

        // Deletions stay, and what is learned again comes back.
        a.forget("はし", "箸", 400);
        a.run(400);
        b.run(401);
        a.run(402);
        expect("sync-forget", a.learned() + " " + b.learned(), "橋; 橋;");
        b.learn("はし", "箸", 350); // the clock of b is behind
        b.run(403);
        a.run(404);
        expect("sync-again", a.learned(), "箸;橋;");

        // Words: changed here, deleted there, comments of the file kept.
        std::ofstream(a.words(), std::ios::app | std::ios::binary) << "# mine\n";
        aster::removeUserWords(b.words(), word("あすた", "Aster"));
        b.run(500);
        a.run(501);
        expect("sync-word-removed", a.dictionary(), "B/;");
        {
            std::ifstream in(a.words());
            const std::string text((std::istreambuf_iterator<char>(in)), {});
            expect("sync-comment", text.find("# mine\n") != std::string::npos ? "y" : "n", "y");
        }
        aster::replaceUserWord(a.words(), word("べえ", "B")[0], word("べえ", "B", "new")[0]);
        a.run(510);
        b.run(511);
        a.run(512);
        expect("sync-word-changed", a.dictionary() + b.dictionary(), "B/new;B/new;");
        // A dictionary that is gone is not a deletion; one that cannot be
        // read is left alone.
        fs::remove(b.words());
        b.run(520);
        a.run(521);
        expect("sync-word-file-gone", a.dictionary() + b.dictionary(), "B/new;B/new;");
        std::ofstream(b.words(), std::ios::binary | std::ios::trunc) << "\x82\xA0\tA\n";
        b.run(530);
        a.run(531);
        expect("sync-word-unreadable",
               a.dictionary() + std::to_string(fs::file_size(b.words())), "B/new;5");

        // Clearing: on every device that took part, not on a new one.
        a.clear(600);
        a.run(600);
        Device c(dir, "c");
        c.learn("あ", "亜", 50);
        c.run(601);
        b.run(602);
        a.run(603);
        expect("sync-clear", a.learned() + b.learned() + c.learned(), "亜;亜;亜;");
        b.learn("い", "位", 610);
        b.run(610);
        expect("sync-after-clear", b.learned(), "位;亜;");
        expect("sync-cleared-text",
               a.sync.contents(a.history).find("箸") == std::string::npos ? "y" : "n", "y");
    }
    {
        // The state is kept; emptying the file clears, its absence does not.
        Device a(dir, "a");
        a.run(700);
        expect("sync-file-gone", a.learned(), "位;亜;");
        Device again(dir, "a");
        expect("sync-id", again.sync.id() == a.sync.id() ? "y" : "n", "y");
        again.sync.foundEmpty(710);
        again.run(710);
        Device once(dir, "a");
        once.sync.foundEmpty(720); // still empty: not cleared again
        Device b(dir, "b");
        b.learn("う", "鵜", 715);
        b.run(716);
        once.run(720);
        expect("sync-emptied", once.learned() + b.learned(), "鵜;鵜;");
    }
    {
        // Nothing to do when nothing changed: what this device wrote itself is
        // no change, what another one wrote is.
        const fs::path shared = dir / "quiet";
        fs::create_directories(shared);
        aster::SyncFolder folder;
        const std::string head = "# aster-sync 1\n";
        folder.read(shared);
        folder.writeOwn(shared / "aster-own.tsv", head);
        folder.read(shared);
        expect("sync-own-unchanged", folder.changed() ? "y" : "n", "n");
        aster::SyncFolder::write(shared / "aster-other.tsv", head + "cleared\t5\n");
        folder.read(shared);
        expect("sync-other-changed", folder.changed() ? "y" : "n", "y");
        folder.read(shared);
        expect("sync-other-read", folder.changed() ? "y" : "n", "n");
        // (The same size, the same moment.)
        aster::SyncFolder::write(shared / "aster-other.tsv", head + "cleared\t6\n");
        folder.read(shared);
        expect("sync-other-again", folder.changed() ? "y" : "n", "y");
        // The dictionary too.
        Device d(dir, "quiet-device");
        aster::addUserWords(d.words(), word("あ", "A"));
        d.sync.update(d.history, d.words(), SyncData(), 1);
        expect("sync-dictionary-same", d.sync.dictionaryChanged(d.words()) ? "y" : "n", "n");
        aster::addUserWords(d.words(), word("い", "B"));
        expect("sync-dictionary-changed", d.sync.dictionaryChanged(d.words()) ? "y" : "n", "y");
        d.sync.update(d.history, d.words(), SyncData(), 2, false);
        expect("sync-words-kept", d.sync.contents(d.history).find("word\tあ\tA") != std::string::npos ? "y" : "n",
               "y");
    }
    {
        // The candidates not to show.
        const fs::path root = dir / "blocking";
        fs::create_directories(root / "shared");
        Device a(root, "a"), b(root, "b");
        auto use = [](Device &d) { d.sync.setBlockedPath(aster::toU8Path(d.dir / "blocked.tsv")); };
        auto list = [](const Device &d) {
            aster::BlockList blocked;
            blocked.setPath(aster::toU8Path(d.dir / "blocked.tsv"));
            return blocked;
        };
        auto shown = [&](const Device &d) {
            aster::BlockList blocked = list(d);
            blocked.refresh();
            std::string out;
            for (const auto &[reading, text] : blocked.entries()) out += reading + "/" + text + ";";
            return out;
        };
        use(a);
        use(b);
        list(a).add("はし", "🥢");
        list(b).add("", "💩");
        a.run(100);
        b.run(101);
        a.run(102);
        expect("sync-blocked", shown(a) + " " + shown(b), "/💩;はし/🥢; /💩;はし/🥢;");
        expect("sync-blocked-settled",
               (a.run(103), b.run(104), a.sync.contents(a.history) == b.sync.contents(b.history)) ? "y" : "n", "y");
        // Shown again on one, then blocked again on the other.
        list(b).remove("はし", "🥢");
        expect("sync-blocked-changed", b.sync.blockedChanged() ? "y" : "n", "y");
        b.run(110);
        a.run(111);
        expect("sync-unblocked", shown(a) + " " + shown(b), "/💩; /💩;");
        list(a).add("はし", "🥢");
        a.run(105); // (its clock is behind)
        b.run(112);
        a.run(113);
        expect("sync-blocked-again", shown(a) + " " + shown(b), "/💩;はし/🥢; /💩;はし/🥢;");
        // A file that is gone is no change of the user's, an empty one is.
        fs::remove(a.dir / "blocked.tsv");
        a.run(120);
        b.run(121);
        expect("sync-blocked-file-gone", shown(a) + " " + shown(b),
               "/💩;はし/🥢; /💩;はし/🥢;");
        std::ofstream(a.dir / "blocked.tsv", std::ios::trunc).close();
        a.run(130);
        b.run(131);
        expect("sync-blocked-emptied", shown(a) + shown(b), "");
        // The order of merging does not matter.
        const auto one = SyncData::parse("# aster-sync 1\nblocked\tあ\tA\t5\nunblocked\t\tB\t7\n");
        const auto two = SyncData::parse("# aster-sync 1\nunblocked\tあ\tA\t5\nblocked\t\tB\t8\n");
        SyncData x = *one, y = *two;
        x.merge(*two);
        y.merge(*one);
        expect("sync-blocked-order", x.format() == y.format() ? x.format() : "differs",
               "# aster-sync 1\nblocked\t\tB\t8\nunblocked\tあ\tA\t5\n");
    }
    // Files that are broken, or not meant for this.
    expect("sync-parse-other", SyncData::parse("はし\t橋\n") ? "y" : "n", "n");
    expect("sync-parse-encoding", SyncData::parse("# aster-sync 1\nlearned\t\x82\t") ? "y" : "n",
           "n");
    const auto parsed = SyncData::parse("# aster-sync 1\nlearned\tあ\t亜\t5\t-3\nfuture\t1\n"
                                        "learned\t\t亜\t5\t1\nword\tあ\tA\t1\t抑制単語\t\n"
                                        "word\tア\tA\t1\t名詞\t\nlearned\tい\t位\t5");
    expect("sync-parse", std::to_string(parsed->learned.size()) + std::to_string(parsed->words.size()),
           "10");

    // The whole, with its thread.
    {
        fs::remove_all(dir);
        fs::create_directories(dir / "shared");
        std::atomic<int> errors = 0;
        auto make = [&](const std::string &name) {
            auto backend = std::make_unique<aster::LocalBackend>(
                [](aster::ConversionResult) {}, [&](const std::string &) { ++errors; });
            backend->setUserDictionaryPath(aster::toU8Path(dir / name / "user-dictionary.tsv"));
            backend->setHistoryPath(aster::toU8Path(dir / name / "history.tsv"));
            backend->setSyncFolder(aster::toU8Path(dir / "shared"), std::chrono::milliseconds(20));
            return backend;
        };
        auto waitFor = [&](const std::string &name, const std::string &text, bool there) {
            for (int i = 0; i < 250; ++i) {
                UserHistory h;
                h.load(aster::toU8Path(dir / name / "history.tsv"));
                if ((h.readingOf(text) != "") == there) return "y";
                std::this_thread::sleep_for(std::chrono::milliseconds(20));
            }
            return "n";
        };
        auto a = make("a"), b = make("b");
        a->record("はし", "橋");
        expect("sync-backend", waitFor("b", "橋", true), "y");
        b->forget("はし", "橋");
        expect("sync-backend-forget", waitFor("a", "橋", false), "y");
        b->record("はし", "箸");
        expect("sync-backend-again", waitFor("a", "箸", true), "y");
        a->clearHistory();
        expect("sync-backend-clear", waitFor("b", "箸", false), "y");
        expect("sync-backend-errors", std::to_string(errors), "0");
        // A folder that is not there is told about once, and not made. (On a busy computer
        // it takes longer until the first time.)
        a->setSyncFolder(aster::toU8Path(dir / "none"), std::chrono::milliseconds(20));
        for (int i = 0; i < 250 && errors == 0; ++i) {
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
        a.reset();
        expect("sync-no-folder", std::to_string(errors) + (fs::exists(dir / "none") ? "y" : "n"),
               "1n");
    }
    fs::remove_all(dir);
}

// Days told by their distance or week, units, phrases with the date in them
// and meanings next to the candidates.
void phraseTests() {
    FakeHost host;
    auto first = [](const std::vector<aster::Computed> &list) {
        return list.empty() ? std::string("-") : list[0].text + " " + list[0].comment;
    };
    auto day = [&](const char32_t *reading, std::optional<std::tm> at = {}) {
        return first(aster::relativeDateCandidates(reading, at.value_or(host.now())));
    };
    expect("day-after", day(U"3にちご"), "2026/12/19 3日後");
    expect("day-kana", day(U"みっかまえ"), "2026/12/13 3日前");
    expect("day-week", day(U"にしゅうかんご"), "2026/12/30 2週間後");
    expect("day-month", day(U"いっかげつご"), "2027/01/16 1か月後");
    expect("day-year", day(U"10ねんまえ"), "2016/12/16 10年前");
    expect("day-next-week", day(U"らいしゅうのげつようび"), "2026/12/21 来週の月曜日");
    expect("day-next-sunday", day(U"らいしゅうのにちよう"), "2026/12/27 来週の日曜日");
    expect("day-this-sunday", day(U"こんしゅうのにちようび"), "2026/12/20 今週の日曜日");
    expect("day-last-week", day(U"せんしゅうのすいようび"), "2026/12/09 先週の水曜日");
    expect("day-month-end", day(U"らいげつまつ"), "2027/01/31 来月末");
    expect("day-not", day(U"らいしゅう") + day(U"みっか") + day(U"にちようび") + day(U"ご"), "----");
    std::tm leap{};
    leap.tm_year = 124, leap.tm_mon = 1, leap.tm_mday = 29;
    expect("day-leap-year", day(U"1ねんご", leap), "2025/02/28 1年後");
    leap.tm_mon = 0, leap.tm_mday = 31;
    expect("day-leap-month", day(U"1かげつご", leap), "2024/02/29 1か月後");
    leap.tm_mon = 11, leap.tm_mday = 29; // a Sunday
    expect("day-sunday-week", day(U"こんしゅうのげつようび", leap), "2024/12/23 今週の月曜日");
    expect("year-era", day(U"2026ねん") + "," + day(U"2019ねん") + "," + day(U"1989ねん"),
           "令和8年 2026年,令和元年 2019年,平成元年 1989年");
    expect("year-western", day(U"れいわ8ねん") + "," + day(U"しょうわがんねん") + "," +
                               day(U"へいせい40ねん"),
           "2026年 令和8年,1926年 昭和元年,-");

    // Working days: not weekends and holidays, nor December 29 to January 3.
    auto on = [](int y, int m, int d) {
        std::tm t{};
        t.tm_year = y - 1900, t.tm_mon = m - 1, t.tm_mday = d;
        return t;
    };
    expect("working-day", day(U"3えいぎょうびご", on(2026, 12, 22)), "2026/12/25 3営業日後");
    expect("working-day-kana", day(U"さんえいぎょうびまえ", on(2026, 12, 22)), "2026/12/17 3営業日前");
    expect("working-day-wide", day(U"１０えいぎょうびまえ", on(2026, 11, 30)), "2026/11/13 10営業日前");
    expect("working-day-five", day(U"ごえいぎょうびご", on(2026, 9, 18)), "2026/09/30 5営業日後");
    expect("working-day-next", day(U"よくえいぎょうび", on(2026, 5, 1)), "2026/05/07 翌営業日");
    expect("working-day-weekend", day(U"1えいぎょうびご", on(2026, 12, 19)), "2026/12/21 1営業日後");
    expect("working-day-before", day(U"ぜんえいぎょうび", on(2026, 9, 24)), "2026/09/18 前営業日");
    expect("working-day-new-year", day(U"よくえいぎょうび", on(2026, 12, 28)),
           "2027/01/04 翌営業日（12/29〜1/3 も除く）");
    expect("working-day-new-year-before", day(U"1えいぎょうびまえ", on(2027, 1, 4)),
           "2026/12/28 1営業日前（12/29〜1/3 も除く）");
    // (January 2 of 2023 was a holiday too, and the 3rd is left out.)
    expect("working-day-2023", day(U"よくえいぎょうび", on(2022, 12, 28)),
           "2023/01/04 翌営業日（12/29〜1/3 も除く）");
    expect("working-day-not", day(U"えいぎょうびご") + day(U"3えいぎょうび") + day(U"0えいぎょうびご") +
                                  day(U"99999えいぎょうびご") + day(U"3えいぎょうびまえに"),
           "-----");
    expect("day-holiday", day(U"いっしゅうかんご", on(2026, 11, 16)), "2026/11/23 1週間後（勤労感謝の日）");

    auto units = [](const char *text) {
        std::string out;
        for (const auto &c : aster::unitCandidates(text)) out += c.text + " ";
        return out;
    };
    expect("unit-km", units("5km"), "5000m 3.107mi ");
    expect("unit-point", units("2.5kg"), "2500g 5.512lb ");
    expect("unit-temperature", units("100F") + units("36.5c"), "37.78℃ 97.7°F ");
    expect("unit-data", units("2GB"), "2000MB 2048MB ");
    expect("unit-tsubo", units("30つぼ"), "99.17㎡ ");
    expect("unit-none", units("km") + units("5") + units("5x") + units("5.km"), "");

    expect("relative-huge",
           std::to_string(aster::relativeDateCandidates(U"65000ねんご", host.now()).size() +
                          aster::relativeDateCandidates(U"99999かげつまえ", host.now()).size()), "0");
    auto written = [&](const std::string &text) {
        std::string out;
        for (const auto &one : aster::rewritings(text, host.now())) {
            out += (out.empty() ? "" : " ") + one.text;
        }
        return out;
    };
    expect("rewrite-date", written("2026年12月27日（日）"),
           "2026年12月27日 2026/12/27 2026-12-27 12月27日（日） 令和8年12月27日 12月27日");
    expect("rewrite-date-era", written("平成元年1月8日").substr(0, 15), "1989年1月8日");
    expect("rewrite-date-letter", written("R8.12.27").substr(0, 17), "2026年12月27日");
    expect("rewrite-date-wide", written("２０２６／１２／２７").substr(0, 17), "2026年12月27日");
    // (Without a year: the nearest, or the one that has the weekday.)
    expect("rewrite-date-near", written("1/5").substr(0, 15), "2027年1月5日");
    expect("rewrite-date-weekday", written("12月27日(金)").substr(0, 17), "2024年12月27日");
    expect("rewrite-date-wrong", aster::rewritings("2026/12/27(月)", host.now())[0].comment, "本当は日曜日");
    expect("rewrite-date-none", written("2026/13/1") + written("2月30日") + written("12/27に"), "");
    expect("rewrite-time", written("14:05") + "|" + written("午後2時半") + "|" + written("9時"),
           "14時5分 午後2時5分|14:30 14時30分 午後2時30分|09:00 9時0分 午前9時0分");
    expect("rewrite-year", written("2026年") + "|" + written("令和元年"),
           "令和8年 2026年（令和8年）|2019年 令和元年（2019年）");
    expect("rewrite-number", written("1234円") + "|" + written("1,234") + "|" + written("三人"),
           "1,234円 千二百三十四円 一二三四円|1234 千二百三十四 一二三四|3人");
    expect("rewrite-number-large", written("1億2000万円"),
           "120,000,000円 120000000円 1億2,000万円 一億二千万円 一二〇〇〇〇〇〇〇円");
    expect("rewrite-number-kanji", written("二〇五〇") + "|" + written("¥1500") + "|" + written("千"),
           "2,050 2050 二千五十|¥1,500|1,000 1000 一〇〇〇");
    expect("rewrite-number-none", written("0120") + written("1二") + written("百千") + written("一生") +
           written("千葉") + written("12,34") + written("万") + written("1,23") + written("二十三百"), "");
    // Of several numbers, their sum and their mean.
    expect("rewrite-sum", written("120\n80") + "|" + written("1,200円、3,400円") + "|" + written("3 4 5"),
           "200 100 120\n80\n合計 200|4,600円 2,300円 1,200円、3,400円 合計 4,600円|12 4 3 4 5 合計 12");
    expect("rewrite-sum-lines", written("¥1,500\r\n¥2,000\r\n¥1,000\r\n"),
           "¥4,500 ¥1,500 ¥1,500\r\n¥2,000\r\n¥1,000\n合計 ¥4,500\r\n");
    expect("rewrite-sum-row", written("1.5\t2.25\t-0.5") + "|" + written("1,2,3") + "|" + written("10人, 3人"),
           "3.25 1.08 1.5\t2.25\t-0.5\t3.25|6 2 1,2,3 合計 6|13人 6.5人 10人, 3人 合計 13人");
    expect("rewrite-sum-wide", written("１２０　８０"), "200 100 １２０　８０ 合計 200");
    expect("rewrite-sum-none", written("090 1234 5678") + written("10円 3人") + written("12 あ") + written("5 ") +
                                   written("1,200") .substr(0, 0) + written("2026/12/16 2026/12/17"), "");
    expect("rewrite-unit", written("5km") + "|" + written("30坪") + "|" + written("20℃"),
           "5000m 3.107mi|99.17㎡|68°F");
    expect("rewrite-none", written("") + written("かな") + written("ABC") + written("円"), "");
    // The words in a text, of a few that are known.
    auto forms = [](const std::string &text) {
        static const std::set<std::string> words = {"見る", "見直す", "見直し", "考える", "行く", "行う",
                                                    "重要", "美しい", "走る", "検討する", "検討", "食べる", "食べ"};
        std::string out;
        for (const auto &word : aster::dictionaryForms(
                 aster::toU32(text), [&](const std::string &w) { return words.count(w) > 0; })) {
            out += (out.empty() ? "" : " ") + word;
        }
        return out;
    };
    expect("forms", forms("見直した") + "|" + forms("見直し") + "|" + forms("考えました") + "|" +
                        forms("重要な") + "|" + forms("美しかった") + "|" + forms("走っている") + "|" +
                        forms("検討しない") + "|" + forms("食べて"),
           "見直す|見直し|考える|重要|美しい|走る|検討する|食べる");
    expect("forms-both", forms("行った"), "行く 行う");
    expect("forms-none", forms("した") + forms("") + forms("登った"), "");
    expect("template", aster::expandTemplate("日報 {date:年}（{weekday}）{br}{x}", host.now()).value_or("-"),
           "日報 2026年12月16日（水）\n{x}");
    for (const auto &[text, want] : std::vector<std::pair<std::string, std::string>>{
             {"「{cursor}」と{day}", "「」と16 4"}, {"{cursor}様{br}{cursor}敬具", "様\n敬具 4"},
             {"以上{cursor}", "以上 0"}, {"{date}", "2026/12/16 0"}, {"{cursor}", " 0"}}) {
        size_t behind = 9;
        const std::string got = aster::expandTemplate(text, host.now(), &behind).value_or("-");
        expect("template-caret " + text, got + " " + std::to_string(behind), want);
    }
    expect("template-none", aster::expandTemplate("{^o^}", host.now()).value_or("-"), "-");
    // Other days than today (December 16, a Wednesday).
    for (const auto &[mark, want] : std::vector<std::pair<std::string, std::string>>{
             {"{date+7}", "2026/12/23"}, {"{date+7:年}", "2026年12月23日"}, {"{date-1:月}", "12月15日"},
             {"{date+3営業日:曜}", "12月21日（月）"}, {"{date+2週:-}", "2026-12-30"}, {"{date+1か月}", "2027/01/16"},
             {"{date+20:和}", "令和9年1月5日"}, {"{month+1}", "1"}, {"{month-12}", "12"}, {"{year+1}", "2027"},
             {"{weekday+1}", "木"}, {"{day+20日}", "5"}, {"{date:曜}", "12月16日（水）"}, {"{clipboard}", "〔クリップボード〕"},
             {"{?敬称=様|さん}", "〔敬称〕"}, {"{?敬称＝様｜さん}", "〔敬称〕"}, {"{dates}", "-"}, {"{date+}", "-"}, {"{date+7x}", "-"}, {"{day:年}", "-"},
             {"{date+99999}", "-"}, {"{date:?}", "-"}}) {
        expect("template-date " + mark, aster::expandTemplate(mark, host.now()).value_or("-"), want);
    }

    using S = aster::Key::Sym;
    using aster::Key;
    FakeBackend backend;
    aster::SessionConfig config;
    config.enablePrediction = false;
    aster::Session session(backend, host, config);
    auto convert = [&](const char *keys, std::vector<std::string> candidates,
                       std::vector<std::string> learned = {}) {
        for (const char *c = keys; *c; ++c) session.processKey(Key::character(*c));
        session.processKey(Key::special(S::Space));
        auto result = resultFor(backend.submitted.back(), std::move(candidates), std::move(learned));
        session.onResult(result);
    };
    convert("nippou", {"{date} 日報{br}以上", "日報"});
    expect("template-shown", host.view.preeditText() + " " + host.view.candidates[0].comment,
           "2026/12/16 日報⏎以上 定型文");
    expect("template-cursor", std::to_string(host.view.cursor),
           std::to_string(host.view.preeditText().size()));
    session.processKey(Key::special(S::Return));
    expect("template-commit", host.committed, "2026/12/16 日報\n以上");
    expect("template-learned", backend.recorded.back().second, "{date} 日報{br}以上");
    {
        Key add = Key::character('d', true);
        add.ctrl = true;
        session.processKey(add);
        expect("template-add-word", backend.added.empty() ? "-" : backend.added.back().second,
               "{date} 日報{br}以上");
        Key undo = Key::special(S::BackSpace);
        undo.ctrl = true;
        host.tells = host.tellsSigns = true;
        session.processKey(undo);
        expect("template-undo", host.committed + host.view.preeditText(), "2026/12/16 日報⏎以上");
        host.tells = host.tellsSigns = false;
        session.processKey(Key::special(S::Return));
    }
    host.committed.clear();
    convert("nippou", {"日報"}, {"{date} 日報{br}以上"});
    expect("template-recalled", host.view.preeditText(), "2026/12/16 日報⏎以上");
    session.processKey(Key::special(S::Escape));
    session.processKey(Key::special(S::Escape));
    // No old form of a phrase: it would be learned with the date of today.
    host.extras["学"] = {{aster::Extra::Kind::Variant, "學", "旧字体"}};
    convert("gakkou", {"{date} 学校"});
    expect("template-old-form", candidateTexts(host.view).find("學") == std::string::npos ? "n" : "y",
           "n");
    session.processKey(Key::special(S::Escape));
    session.processKey(Key::special(S::Escape));

    // The unit as typed: romaji makes 5み of 5mi.
    convert("5mi", {"5み"});
    expect("unit-typed", host.view.candidates[1].text, "8.047km");
    session.processKey(Key::special(S::Escape));
    session.processKey(Key::special(S::Escape));

    host.meanings = {{"意思", "何かをしようとする考え"}, {"意志", "物事を成し遂げようとする積極的な心の働き"}};
    convert("isi", {"意思", "石", "意志"});
    expect("meaning-list", host.view.candidates[0].comment + "," + host.view.candidates[1].comment +
                               "," + host.view.candidates[2].comment,
           "何かをしようとする考え,,物事を成し遂げようとする積極的…");
    session.processKey(Key::special(S::Escape));
    session.processKey(Key::special(S::Escape));
    convert("isi", {"意思", "石"});
    expect("meaning-list-one", host.view.candidates[0].comment, "");
}

// What was chosen after some text comes first after that text only.
void historyContextTests() {
    auto show = [](const std::vector<aster::UserHistory::Found> &found) {
        std::string out;
        for (const auto &f : found) out += f.text + (f.fits ? "+" : "-");
        return out;
    };
    aster::UserHistory h;
    h.record("はし", "橋", "川にかかる", 100);
    expect("context-other", show(h.find("はし", "ご飯を")), "橋-");
    expect("context-same", show(h.find("はし", "海にかかる")), "橋+");
    expect("context-none", show(h.find("はし", "")), "橋+");
    expect("context-sentence", show(h.find("はし", "食べた。")), "橋+");
    h.record("はし", "橋", "長い", 101);
    expect("context-always", show(h.find("はし", "ご飯を")), "橋+");
    h.record("はし", "箸", "ご飯を", 102);
    expect("context-two", show(h.find("はし", "昨日ご飯を")), "箸+橋-");
    expect("context-two-back", show(h.find("はし", "川にかかる")), "橋+箸-");
    expect("context-two-neither", show(h.find("はし", "端の")), "箸-橋-");
    expect("context-predict", h.predict("は", 1, "川にかかる").front(), "橋");
    expect("context-kept", aster::UserHistory::contextOf("昨日は雨。あいうえおかきくけこさ"),
           "いうえおかきくけこさ");

    const std::string path =
        (std::filesystem::temp_directory_path() / "aster-context-test.tsv").string();
    h.save(path);
    aster::UserHistory loaded;
    loaded.load(path);
    expect("context-loaded", show(loaded.find("はし", "川にかかる")), "橋+箸-");
    std::ofstream(path, std::ios::binary) << "はし\t橋\r\nいぬ\t犬\n"; // before 0.12.0
    loaded.load(path);
    expect("context-old-file", show(loaded.find("はし", "ご飯を")) + show(loaded.find("いぬ", "")),
           "橋+犬+");
    std::filesystem::remove(path);

    // The backend gives them to the session in a way older ones understand.
    using S = aster::Key::Sym;
    using aster::Key;
    FakeBackend backend;
    FakeHost host;
    aster::SessionConfig config;
    config.enablePrediction = false;
    aster::Session session(backend, host, config);
    for (char c : std::string("hasi")) session.processKey(Key::character(c));
    session.processKey(Key::special(S::Space));
    auto result = resultFor(backend.submitted.back(), {"箸", "橋", "端", "橋"}, {"橋"});
    session.onResult(result);
    auto first = [&] {
        std::string out;
        for (size_t i = 0; i < 3; ++i) out += host.view.candidates[i].text;
        return out;
    };
    expect("context-session", first(), "箸橋端");
    session.processKey(Key::special(S::Space));
    Key ctrlDelete = Key::special(S::Delete);
    ctrlDelete.ctrl = true;
    session.processKey(ctrlDelete);
    expect("context-session-forget",
           backend.forgotten.size() == 1 ? backend.forgotten[0].second + first() : "", "橋箸橋端");
}

// Forgetting what was learned, and not learning for a while.
void learningTests() {
    using aster::Key;
    using S = aster::Key::Sym;
    Key ctrlDelete = Key::special(S::Delete);
    ctrlDelete.ctrl = true;
    aster::SessionConfig config;
    config.enablePrediction = false;
    {
        FakeBackend backend;
        FakeHost host;
        aster::Session session(backend, host, config);
        typeKeys(session, "kisha");
        session.processKey(Key::special(S::Space));
        auto result = resultFor(backend.submitted.back(), {"記者", "汽車", "貴社"},
                                {"貴社", "帰社"});
        session.onResult(result);
        expect("forget-before", candidateTexts(host.view).substr(0, 28), "貴社,帰社,記者,汽車,");
        session.processKey(ctrlDelete);
        // Back where the model has it.
        expect("forget-after", candidateTexts(host.view).substr(0, 28), "帰社,記者,汽車,貴社,");
        expect("forget-backend", backend.forgotten.size() == 1 ? backend.forgotten[0].first + "/" +
                                                                     backend.forgotten[0].second
                                                               : "",
               "きしゃ/貴社");
        expect("forget-notice",
               host.view.aux.find("学習を削除しました") != std::string::npos ? "y" : "n", "y");
        session.processKey(Key::special(S::Space)); // 記者: not learned
        expect("forget-notice-once",
               host.view.aux.find("学習を削除しました") == std::string::npos ? "y" : "n", "y");
        session.processKey(ctrlDelete);
        expect("forget-not-learned", std::to_string(backend.forgotten.size()) +
                                         host.view.preeditText(),
               "1記者");
        session.processKey(Key::special(S::Up));
        session.processKey(ctrlDelete); // 帰社: only learned, so it goes
        expect("forget-gone", candidateTexts(host.view).substr(0, 21), "記者,汽車,貴社,");
    }
    {
        // Among predictions.
        aster::SessionConfig predicting;
        FakeBackend backend;
        FakeHost host;
        aster::Session session(backend, host, predicting);
        typeKeys(session, "ohayo");
        auto result = resultFor(backend.submitted.back(), {"おはよう"}, {"お早うさん"});
        session.onResult(result);
        session.processKey(Key::special(S::Tab));
        session.processKey(ctrlDelete);
        expect("forget-prediction", candidateTexts(host.view), "おはよう,おはよ,");
        expect("forget-prediction-backend",
               backend.forgotten.empty() ? "" : backend.forgotten[0].first, "おはよ");
    }
    {
        // Paused: nothing is learned or asked of what was learned.
        aster::SessionConfig keyed = config;
        keyed.keymap.set(aster::KeyAction::PauseLearning, aster::parseKeyBindings("Control+q"));
        FakeBackend backend;
        FakeHost host;
        aster::Session session(backend, host, keyed);
        Key ctrlQ = Key::character('q');
        ctrlQ.ctrl = true;
        Key ctrlW = Key::character('w');
        ctrlW.ctrl = true;
        expect("pause-wants", std::string(session.wantsKey(ctrlQ) ? "y" : "n") +
                                  (session.wantsKey(ctrlW) ? "y" : "n"),
               "yn");
        expect("pause-key", session.processKey(ctrlQ) && host.paused ? "y" : "n", "y");
        typeKeys(session, "kisha");
        expect("pause-shown", host.view.aux, "学習停止中");
        session.processKey(Key::special(S::Space));
        expect("pause-history", backend.submitted.back().useHistory ? "y" : "n", "n");
        auto result = resultFor(backend.submitted.back(), {"記者"});
        session.onResult(result);
        session.processKey(Key::special(S::Return));
        expect("pause-committed", host.committed, "記者");
        expect("pause-not-recorded", std::to_string(backend.recorded.size()), "0");
        session.processKey(ctrlQ);
        typeKeys(session, "kisha");
        expect("pause-over", host.view.aux, "");
        session.processKey(Key::special(S::Space));
        result = resultFor(backend.submitted.back(), {"記者"});
        session.onResult(result);
        session.processKey(Key::special(S::Return));
        expect("pause-recorded", std::to_string(backend.recorded.size()), "1");
    }
}

// Words to learn in texts of the user's.
void textWordTests() {
    namespace fs = std::filesystem;
    // What one program tells the other.
    {
        const aster::TextWord word{"さいとう", "齋藤", "斎藤", "齋藤さんに", 12, 5};
        const std::string all = aster::TextWordsReport::progressLine(120) +
                                aster::TextWordsReport::wordLine(word) + "word\tあ\tい\n\nnew\tkind\n" +
                                aster::TextWordsReport::unreadableLine("/a\tb\nc.txt") +
                                aster::TextWordsReport::endLine(34);
        for (const size_t step : {size_t{1}, size_t{7}, all.size()}) {
            aster::TextWordsReport report;
            for (size_t at = 0; at < all.size(); at += step) {
                report.read(std::string_view(all).substr(at, step));
                if (at + step < all.size() && report.clauses) {
                    report.clauses = 0; // (too early)
                }
            }
            expect("text-report", report.words == std::vector{word} && report.progress == 120 &&
                                          report.unreadable == std::vector<std::string>{"/a b c.txt"} &&
                                          report.clauses == 34u
                                      ? "y"
                                      : "n",
                   "y");
        }
    }
    {
        auto decoded = [](const std::string &bytes) { return aster::decodeText(bytes).value_or("-"); };
        expect("decode-utf8", decoded("\xEF\xBB\xBF" "日本") + decoded("") + decoded("a"), "日本a");
        expect("decode-sjis", decoded("\x93\xFA\x96\x7B"), "-");
        expect("decode-utf16", decoded(std::string("\xFF\xFE\xE5\x65\x42\xD8\xB7\xDF\x0A\x00", 10)) +
                                   decoded(std::string("\xFE\xFF\x65\xE5", 4)),
               "日𠮷\n日");
    }

    const fs::path dir = fs::temp_directory_path() / "aster-test-texts";
    fs::remove_all(dir);
    fs::create_directories(dir);
    const std::string pos = "0 BOS/EOS,*,*,*,*,*,*\n1 名詞,一般,*,*,*,*,*\n2 助詞,格助詞,一般,*,*,*,*\n"
                            "3 名詞,固有名詞,人名,姓,*,*,*\n4 名詞,サ変接続,*,*,*,*,*\n"
                            "5 名詞,接尾,人名,*,*,*,*\n6 動詞,自立,*,*,五段・ラ行,基本形,*\n"
                            "7 動詞,自立,*,*,五段・ラ行,連用タ接続,*\n8 助動詞,*,*,*,特殊・タ,基本形,た\n"
                            "9 記号,一般,*,*,*,*,*\n";
    std::string costs = "10\n";
    for (int i = 0; i < 100; ++i) costs += "100\n";
    std::ofstream(dir / "mozc-connection.txt", std::ios::binary) << costs;
    std::ofstream(dir / "mozc-pos.txt", std::ios::binary) << pos;
    std::ofstream(dir / "dictionary.tsv", std::ios::binary)
        << "いちば\t一場\t2900\t1\t1\nいちば\t市場\t3000\t1\t1\nかわふね\t川舩\t6000\t3\t3\n"
           "くち\t口\t3000\t1\t1\nこうえん\t公園\t3000\t1\t1\nこうえん\t講演\t3400\t4\t4\n"
           "さいとう\t斎藤\t3300\t3\t3\nさいとう\t齋藤\t3600\t3\t3\n"
           "さいとうさん\t斉藤さん\t3000\t3\t5\nさいとうさん\t齋藤さん\t3600\t3\t5\nさん\tさん\t500\t5\t5\n"
           "しじょう\t市場\t3100\t1\t1\nしりょう\t資料\t3000\t1\t1\n"
           "すべて\t全て\t3000\t1\t1\nすべて\tすべて\t3100\t1\t1\nた\tた\t100\t8\t8\n"
           "と\tと\t100\t2\t2\nに\tに\t100\t2\t2\nの\tの\t100\t2\t2\nは\tは\t100\t2\t2\n"
           "はし\t箸\t3000\t1\t1\nはし\t橋\t3400\t1\t1\n"
           "はなす\t話す\t3000\t6\t6\nはなす\t離す\t3400\t6\t6\n"
           "むすびつく\t結び付く\t3000\t6\t6\nむすびつく\t結びつく\t3200\t6\t6\n"
           "わかっ\tわかっ\t3000\t7\t7\nわかっ\t分かっ\t3200\t7\t7\nわかる\tわかる\t3000\t6\t6\n"
           "わかる\t分かる\t3200\t6\t6\n";
    { // (the files are in use until it ends)
        aster::Dictionary dictionary;
        aster::Connection connection;
        aster::KanjiReadings readings;
        dictionary.load(aster::toU8Path(dir / "dictionary.tsv"));
        connection.assign(costs, pos);
        readings.assign("いま\t今\t1\tkanji\t\nひ\t日\t1\tkanji\t\n");
        const aster::LatticeConverter lattice(dictionary, connection);
        aster::ConversionData data;
        data.dictionary = &dictionary;
        data.readings = &readings;
        data.lattice = &lattice;
        data.connection = &connection;

        // How sure the readings are.
        std::string sure;
        const auto read =
            aster::findWords(U"市場の講演、ん", {&dictionary, &connection, &readings, nullptr});
        for (const auto &word : *read) {
            sure += word.otherwise == std::numeric_limits<int>::max() ? "- "
                                                                      : std::to_string(word.otherwise) + " ";
        }
        expect("reading-otherwise", sure, "100 - - 0 0 ");

        aster::LearnedWords::Choices chosen;
        auto foundIn = [&](const std::vector<std::u32string> &texts, aster::Zenz *zenz = nullptr) {
            const auto found = aster::findTextWords(texts, zenz, data, chosen);
            std::string out = std::to_string(found.clauses);
            for (const auto &word : found.words) {
                out += " " + word.reading + "/" + word.text + "/" + word.instead + "/" +
                       std::to_string(word.count) + "/" + std::to_string(word.mended) + "/" + word.example;
            }
            return out;
        };
        for (const auto &[text, want] : {
                 // A name, once, without its title.
                 std::pair(U"齋藤さんの資料", "1 さいとう/齋藤/斉藤/1/1/齋藤さんの資料"),
                 std::pair(U"齋藤と斎藤", "1"),       // (written in two ways)
                 std::pair(U"川舩の資料", "1"),       // (comes out right)
                 // Another word: only if it is there twice.
                 std::pair(U"講演の資料", "1"),
                 std::pair(U"講演の資料、\nABC講演は1、2", "2 こうえん/講演/公園/2/2/講演の資料"),
                 std::pair(U"講演と講演に", "1 こうえん/講演/公園/2/1/講演と講演に"),
                 std::pair(U"講演と講演と公園と", "1"),
                 std::pair(U"すべてはすべての", "1"), // (in kana)
                 std::pair(U"市場の資料、市場に", "2"), // (しじょう?)
                 std::pair(U"齋藤口に", "1"), std::pair(U"口齋藤に", "1"), // (a longer name, perhaps)
                 std::pair(U"橋は、橋に", "2"),       // (one kanji)
                 std::pair(U"分かる、分かるとは", "2 わかる/分かる/わかる/2/1/分かる"),
                 std::pair(U"結びつくと、結びつくのは", "2 むすびつく/結びつく/結び付く/2/1/結びつくと"),
                 std::pair(U"分かった、分かったとは", "2"), // (a part of a verb)
                 std::pair(U"離す、離すと", "2"),     // (another verb)
                 std::pair(U"ABC, 123", "0"), std::pair(U"", "0")}) {
            expect("texts-words " + aster::toU8(text), foundIn({text}), want);
        }
        expect("texts-order", foundIn({U"齋藤の資料", U"講演は。講演に", U"講演の"}),
               "4 こうえん/講演/公園/3/2/講演は さいとう/齋藤/斎藤/1/1/齋藤の資料");
        chosen = {{"さいとうさん", "齋藤さん"}};
        expect("texts-known", foundIn({U"齋藤の資料"}), "1");
        chosen.clear();
        // Written as the user prefers to anyway, or not written as they say.
        aster::Notation notation;
        notation.load(ASTER_SOURCE_DIR "/data/notation.tsv");
        data.notation = &notation;
        std::string preferred;
        for (const char *form : {"分かる", "わかる", ""}) {
            notation.prefer(form);
            preferred += foundIn({U"分かる、分かるとは"}) == "2" ? "-" : "y";
        }
        expect("texts-notation", preferred, "--y");
        data.notation = nullptr;
        // It can be stopped, and works with nothing to look words up in.
        for (const int most : {0, 1, 2}) {
            int told = 0;
            const auto found = aster::findTextWords({U"講演は、講演に"}, nullptr, data, {},
                                                    [&](double) { return told++ < most; });
            expect("texts-stopped", (found.stopped ? "y" : "n") + std::to_string(found.words.size()), "y0");
        }
        expect("texts-no-data", std::to_string(aster::findTextWords({U"講演は、講演に"}, nullptr, {}, {}).clauses),
               "2");

        // The files.
        std::ofstream(dir / "a.txt", std::ios::binary) << "\xEF\xBB\xBF講演は、講演に";
        std::ofstream(dir / "b.txt", std::ios::binary) << "\x93\xFA\x96\x7B";
        std::vector<std::string> files;
        for (const char *name : {"a.txt", "b.txt", "none.txt"}) {
            files.push_back(aster::toU8Path(dir / name));
        }
        aster::TextWordsReport report;
        int lines = 0;
        std::set<std::string> different;
        const bool finished =
            aster::reportTextWords(files, {}, nullptr, data, {}, [&](const std::string &line) {
                report.read(line);
                different.insert(line);
                return ++lines > 0;
            });
        expect("texts-files-lines", std::to_string(lines - static_cast<int>(different.size())), "0");
        expect("texts-files", std::to_string(finished) + std::to_string(report.words.size()) +
                                  std::to_string(report.unreadable.size()) +
                                  std::to_string(report.clauses.value_or(0)),
               "1122");
        expect("texts-files-read", std::to_string(report.files.size()) + (report.files[0].path == files[0] ? "y" : report.files[0].path) +
                                       std::to_string(report.files[0].size), "1y24");
        expect("texts-files-told", report.told(), "");
        // A folder: those that were looked at are not looked at again until they change.
        std::filesystem::create_directories(dir / "in" / "node_modules");
        std::ofstream(dir / "in" / "c.md", std::ios::binary) << "講演は、講演に";
        std::ofstream(dir / "in" / "node_modules" / "d.md", std::ios::binary) << "講演は、講演に";
        std::ofstream(dir / "in" / "e.cpp", std::ios::binary) << "講演は、講演に";
        const std::string folder = aster::toU8Path(dir / "in"), seenPath = aster::seenDocumentsPath(aster::toU8Path(dir / "history.tsv"));
        auto look = [&] {
            aster::SeenDocuments seen;
            seen.load(seenPath);
            aster::TextWordsReport made;
            aster::reportTextWords({folder}, seen, nullptr, data, {}, [&](const std::string &line) {
                made.read(line);
                return true;
            });
            made.remember(seenPath, folder);
            return std::to_string(made.files.size()) + std::to_string(made.words.size()) + made.told();
        };
        expect("texts-folder", look(), "11");
        expect("texts-folder-again", look(), "00前に調べてから変わった文書はありません。");
        std::ofstream(dir / "in" / "c.md", std::ios::binary) << "講演は、講演に、講演を";
        expect("texts-folder-changed", look(), "11");
        aster::SeenDocuments seen;
        seen.load(seenPath);
        expect("texts-folder-kept", seen.folder == folder ? "y" : seen.folder, "y");
        aster::TextWordsReport many;
        many.read(aster::TextWordsReport::fileLine({"/x/a b", -5, 7}) + aster::TextWordsReport::fileLine({"/y", 1, 2}) +
                  aster::TextWordsReport::leftLine(12) + aster::TextWordsReport::endLine(3));
        expect("texts-folder-left", many.told() + (many.files[0] == aster::SeenDocument{"/x/a b", -5, 7} ? "" : " ?"),
               "2 個のファイルを調べました。まだ 12 個あります（もう一度フォルダーを選ぶと、続きを調べます）。");
        expect("texts-files-named", report.unreadable == std::vector(files.begin() + 1, files.end()) ? "y" : "n",
               "y");
        std::string stopped;
        for (int most = 0; most < lines; ++most) { // (nobody reads them any more)
            int written = 0;
            stopped += aster::reportTextWords(files, {}, nullptr, data, {},
                                              [&](const std::string &) { return written++ < most; })
                           ? "?"
                           : written == most + 1 ? "" : "!";
        }
        expect("texts-files-stopped", stopped, "");

        if (const char *path = std::getenv("ASTER_MODEL"); path && *path) {
            aster::ZenzOptions options;
            options.modelPath = path;
            aster::Zenz zenz;
            expect("texts-model", zenz.load(options) ? "y" : "n", "y");
            auto sum = [&](const char *reading, const char *text) {
                const auto scores = zenz.scoreCharacters(reading, {}, text);
                return std::pair(scores.size(), std::accumulate(scores.begin(), scores.end(), 0.0f));
            };
            const auto [size, right] = sum("にほんご", "日本語");
            const auto [otherSize, wrong] = sum("にほんご", "二本後");
            expect("score-characters", size == 3 && otherSize == 3 && right > -1.0f && wrong < right - 5.0f
                                           ? "y"
                                           : "n",
                   "y");
            // (A character of several tokens, and the probability of the whole.)
            const auto [rareSize, rare] = sum("よしのや", "𠮷野家");
            const float whole = zenz.score("よしのや", {}, {"𠮷野家"}).front();
            expect("score-characters-rare",
                   std::to_string(rareSize) + (std::abs(rare - whole) < 1.0f ? "y" : "n"), "3y");
            expect("score-characters-none",
                   std::to_string(sum("あ", "").first) +
                       std::to_string(zenz.scoreCharacters(std::string(3000, 'a'), {}, "あ").size()),
                   "00");
            // (The same when several are scored at once.)
            std::vector<std::vector<float>> each;
            const std::vector<std::string> texts = {"𠮷野家", "", "吉野屋"};
            const auto totals = zenz.score("よしのや", {}, texts, {}, &each);
            std::string together = std::to_string(each.size());
            for (const size_t i : {0, 2}) {
                const auto alone = zenz.scoreCharacters("よしのや", {}, texts[i]);
                bool same = i < each.size() && each[i].size() == alone.size() &&
                            std::accumulate(each[i].begin(), each[i].end(), 0.0f) >= totals[i];
                for (size_t c = 0; same && c < alone.size(); ++c) {
                    same = std::abs(each[i][c] - alone[c]) < 0.2f;
                }
                together += same ? "y" : "n";
            }
            expect("score-characters-together", together, "3yy");
            const std::string found = foundIn({U"齋藤さんの資料", U"資料は公園に"}, &zenz);
            expect("texts-words-model",
                   found.starts_with("2 さいとう/齋藤/") && found.ends_with("/1/1/齋藤さんの資料") ? "y" : found,
                   "y");
            // After it in the same line, the model takes the word from there: only
            // the first one of a line tells what comes out.
            expect("texts-words-lines", foundIn({U"齋藤の資料。齋藤さんに。齋藤は\n齋藤と"}, &zenz),
                   "4 さいとう/齋藤/斎藤/4/2/齋藤の資料");
            // (No word of the dictionary: only the model can tell that it fits.)
            const std::string unknown = foundIn({U"フィグマの、フィグマに"}, &zenz);
            expect("texts-words-katakana", unknown.starts_with("2 ふぃぐま/フィグマ/") ? "y" : unknown, "y");
        }
    }
    std::error_code ec;
    fs::remove_all(dir, ec);
}

// The words in what was chosen, in other sentences.
void learnedWordTests() {
    namespace fs = std::filesystem;
    using aster::LearnedWords;
    const fs::path dir = fs::temp_directory_path() / "aster-test-learned";
    fs::remove_all(dir);
    fs::create_directories(dir);
    // 0 BOS, 1 noun, 2 particle, 3 surname, 4 sahen, 5 suffix, 6 verb, 7 symbol
    const std::string pos = "0 BOS/EOS,*,*,*,*,*,*\n1 名詞,一般,*,*,*,*,*\n"
                            "2 助詞,格助詞,一般,*,*,*,*\n3 名詞,固有名詞,人名,姓,*,*,*\n"
                            "4 名詞,サ変接続,*,*,*,*,*\n5 名詞,接尾,人名,*,*,*,*\n"
                            "6 動詞,自立,*,*,サ変・スル,基本形,*\n7 記号,一般,*,*,*,*,*\n";
    std::string costs = "8\n";
    for (int i = 0; i < 64; ++i) costs += "100\n";
    std::vector<std::string> rows = {
        "さいとう\t斎藤\t3300\t3\t3", "さいとう\t齋藤\t3600\t3\t3",
        "さいとう\t再登\t7500\t4\t4", // (too rare to matter)
        "さいとうさん\t斉藤さん\t3000\t3\t5", "さいとうさん\t齋藤さん\t3600\t3\t5",
        "しどう\t指導\t3400\t4\t4", "しどう\t志道\t5000\t3\t3",
        "こうえん\t公園\t3000\t1\t1", "こうえん\t講演\t3400\t4\t4",
        "はし\t橋\t3000\t1\t1", "はし\t箸\t3400\t1\t1", "すべて\t全て\t3000\t1\t1",
        "すべて\tすべて\t3100\t1\t1", "しりょう\t資料\t3000\t1\t1", "さん\tさん\t500\t5\t5",
        "れんらく\t連絡\t3000\t4\t4", "する\tする\t500\t6\t6", "に\tに\t100\t2\t2",
        "の\tの\t100\t2\t2", "は\tは\t100\t2\t2", "きょ\t居\t6000\t1\t1",
        "けっか\t結果\t3000\t1\t1", "ひょう\t表\t3000\t1\t1", "ひょう\t票\t3200\t1\t1",
        "けい\t計\t3000\t1\t1", "けい\t渓\t5000\t3\t3",
        "さいたま\t埼玉\t3500\t3\t3", "みき\t美樹\t4000\t3\t3", "かわふね\t川舩\t6000\t3\t3", "ください\tください\t2900\t6\t6", "ください\t下さい\t3000\t6\t6"};
    std::sort(rows.begin(), rows.end(), [](const std::string &a, const std::string &b) {
        const auto reading = [](const std::string &row) { return row.substr(0, row.find('\t')); };
        const auto cost = [](const std::string &row) {
            const size_t at = row.find('\t', row.find('\t') + 1) + 1;
            return std::stoi(row.substr(at));
        };
        return std::pair(reading(a), cost(a)) < std::pair(reading(b), cost(b));
    });
    {
        std::ofstream out(dir / "dictionary.tsv", std::ios::binary);
        for (const auto &row : rows) out << row << '\n';
        std::ofstream(dir / "mozc-connection.txt", std::ios::binary) << costs;
        std::ofstream(dir / "mozc-pos.txt", std::ios::binary) << pos;
    }
    const std::string kanji = "いま\t今\t1\tkanji\t\nひ\t日\t1\tkanji\t\nけつ\t結\t1\tkanji\t\n"
                              "か\t果\t1\tkanji\t\nひょう\t票\t1\tkanji\t\n";
    std::ofstream(dir / "extras.tsv", std::ios::binary) << kanji;
    { // (the files are in use until it ends)
        aster::Dictionary dictionary;
        aster::Connection connection;
        aster::KanjiReadings readings;
        dictionary.load(aster::toU8Path(dir / "dictionary.tsv"));
        connection.assign(costs, pos);
        readings.assign(kanji);
        const aster::LatticeConverter lattice(dictionary, connection);
        aster::UserDictionary user;
        user.assign("さいとう\t西藤\t姓\n");
        const aster::SegmentData data{&dictionary, &connection, &lattice, nullptr};
        const aster::SegmentData withUser{&dictionary, &connection, &lattice, &user};
        for (const auto &[reading, text, want] : {
                 std::tuple("さいとうさんに", "齋藤さんに", "さいとう 齋藤 7"),
                 std::tuple("さいとう", "齋藤", "さいとう 齋藤 7"),
                 std::tuple("しどうの", "志道の", "しどう 志道 5"), // (指導 is in use, too)
                 std::tuple("けい", "渓", "けい 渓 2"),             // (a name, but one of many)
                 std::tuple("こうえんしています", "講演しています", "こうえん 講演 2"),
                 std::tuple("すべての", "すべての", "すべて すべて 2"),
                 // Not in the dictionary, but it reads as that.
                 std::tuple("けっかひょうを", "結果票を", "けっかひょう 結果票 7"),
                 std::tuple("きょ", "今日", "-"),              // (a prediction chosen early)
                 std::tuple("しりょうのけっか", "資料の結果", "-"), // two words
                 std::tuple("こうえんで", "講演に", "-"), std::tuple("に", "に", "-"),
                 std::tuple("はし", "🥢", "-"), std::tuple("githubに", "GitHubに", "-"),
                 std::tuple("", "", "-")}) {
            const auto word = LearnedWords::wordIn({reading, text}, data, &readings);
            expect(std::string("learned-word-") + text,
                   word ? aster::toU8(word->reading) + " " + aster::toU8(word->text) + " " +
                              std::to_string(static_cast<int>(word->allowance))
                        : "-",
                   want);
        }
        LearnedWords learned;
        auto found = [&](std::u32string_view reading) {
            const auto *word = learned.find(reading);
            return word ? aster::toU8(word->text) + std::to_string(static_cast<int>(word->allowance))
                        : std::string("-");
        };
        LearnedWords::Choices chosen = {
            {"さいとうさんに", "齋藤さんに"}, {"こうえんの", "講演の"}, {"はしを", "橋を"},
            {"はし", "箸"},                 {"すべて", "すべて"},      {"こうえん", "講演"}};
        auto assign = [&] {
            learned.assign(std::make_shared<const LearnedWords::Choices>(chosen), data, &readings);
        };
        assign();
        expect("learned-find", found(U"さいとう") + found(U"こうえん") + found(U"はし") +
                                   found(U"すべて") + found(U"しりょう"),
               "齋藤7講演2---");
        // What was chosen long ago counts less, but a name does not, and it does
        // not contradict what was chosen lately.
        chosen.clear();
        for (int i = 0; i < 200; ++i) chosen.push_back({"に", "に"});
        chosen.push_back({"こうえん", "講演"});
        chosen.push_back({"さいとう", "齋藤"});
        chosen.push_back({"はし", "橋"}); // (one of many: not if it was long ago)
        assign();
        std::string told = found(U"こうえん") + found(U"さいとう") + found(U"はし");
        chosen.front() = {"はし", "箸"};
        chosen[1] = {"こうえん", "公園"};
        assign();
        told += found(U"はし") + found(U"こうえん");
        chosen[1] = {"に", "に"};
        chosen.push_back({"こうえん", "公園"}); // (now it is not known which one is meant)
        assign();
        told += found(U"こうえん");
        expect("learned-older", told, "講演1齋藤7-箸2公園2-");
        // Of what was chosen very long ago only the names count, but not one of
        // the many ways to write something as short as けい.
        chosen.assign(2000, {"に", "に"});
        chosen.insert(chosen.end(), {{"さいとうさんに", "齋藤さんに"}, {"こうえん", "講演"},
                                     {"しどう", "志道"}, {"けい", "渓"}});
        assign();
        told = found(U"こうえん") + found(U"さいとう") + found(U"しどう") + found(U"けい");
        // Another one since then, or both long ago.
        chosen[1000] = {"さいとう", "斎藤"};
        assign();
        told += " " + found(U"さいとう") + std::to_string(learned.size());
        chosen[1000] = {"に", "に"};
        chosen.push_back({"さいとう", "斎藤"});
        assign();
        told += " " + found(U"さいとう") + " " + std::to_string(learned.size());
        expect("learned-oldest", told, "-齋藤7志道5- 斎藤72 - 2");
        // The words of the latest sentences count, too: 公園 there is a reason
        // not to write 講演.
        chosen = {{"こうえんのしりょう", "公園の資料"}, {"さいとうにれんらくする", "齋藤に連絡する"}};
        assign();
        told = found(U"こうえん") + found(U"さいとう") + found(U"れんらく") + " ";
        chosen.push_back({"こうえん", "講演"});
        assign();
        told += found(U"こうえん") + found(U"しりょう") + " ";
        // (Older ones are not taken apart.)
        chosen.insert(chosen.begin(), 200, {"に", "に"});
        assign();
        told += found(U"こうえん") + found(U"さいとう");
        expect("learned-sentence", told, "公園2齋藤7連絡2 -資料2 講演1-");

        // Only what changed is looked at: the same as looking at everything.
        {
            const LearnedWords::Choices words = {
                {"こうえん", "講演"}, {"こうえん", "公園"},       {"こうえんの", "講演の"},
                {"はし", "橋"},       {"はし", "箸"},             {"はしを", "橋を"},
                {"しりょう", "資料"}, {"さいとうさんに", "齋藤さんに"}, {"さいとう", "斉藤"},
                {"すべて", "すべて"}, {"れんらく", "連絡"},       {"に", "に"},
                {"しどう", "指導"},   {"しどうの", "志道の"},     {"けい", "渓"}};
            std::mt19937 random(7);
            std::string wrong;
            size_t behind = 200; // how many others are later (with nothing to learn in them)
            chosen.clear();
            for (int round = 0; round < 1200 && wrong.empty(); ++round) {
                const size_t kind = random() % 10;
                if (random() % 40 == 0) {
                    behind = std::array{size_t{0}, size_t{200}, size_t{1980}}[random() % 3];
                }
                if (kind == 0) { // many at once
                    for (size_t n = random() % 90; n > 0; --n) {
                        chosen.insert(chosen.begin() + static_cast<std::ptrdiff_t>(
                                                           random() % (chosen.size() + 1)),
                                      words[random() % words.size()]);
                    }
                } else if (kind < 4 && !chosen.empty()) { // forgotten
                    chosen.erase(chosen.begin() +
                                 static_cast<std::ptrdiff_t>(random() % chosen.size()));
                } else { // chosen, perhaps again
                    const auto &word = words[random() % words.size()];
                    if (const auto at = std::find(chosen.begin(), chosen.end(), word);
                        at != chosen.end() && kind < 8) {
                        chosen.erase(at);
                    }
                    chosen.insert(chosen.begin(), word);
                }
                if (chosen.size() > (behind > 0 ? 60 : 400)) {
                    chosen.resize(behind > 0 ? 5 : 230);
                }
                LearnedWords::Choices all(behind, {"に", "に"});
                all.insert(all.end(), chosen.begin(), chosen.end());
                learned.assign(std::make_shared<const LearnedWords::Choices>(all), data, &readings);
                LearnedWords fresh;
                fresh.assign(std::make_shared<const LearnedWords::Choices>(all), data, &readings);
                for (const auto reading :
                     {U"こうえん", U"はし", U"しりょう", U"さいとう", U"すべて", U"れんらく", U"に",
                      U"しどう", U"けい"}) {
                    const auto *one = learned.find(reading), *other = fresh.find(reading);
                    if ((one == nullptr) != (other == nullptr) || (one && !(*one == *other))) {
                        wrong = std::to_string(round) + aster::toU8(reading);
                    }
                }
                if (learned.size() != fresh.size()) {
                    wrong += " size";
                }
            }
            expect("learned-changes", wrong, "");
        }

        chosen = {{"さいとうさんに", "齋藤さんに"}, {"こうえんの", "講演の"}};
        assign();
        auto variants = [&](const char *text, const char *reading, const aster::SegmentData &with) {
            std::string out;
            for (const auto &v : learned.variantsOf(aster::toU32(text), aster::toU32(reading), with)) {
                out += v.text + std::to_string(static_cast<int>(v.allowance)) + " ";
            }
            return out;
        };
        expect("learned-variants", variants("斎藤さんに連絡する", "さいとうさんにれんらくする", data),
               "齋藤さんに連絡する7 ");
        // 斉藤さん is one word of the dictionary.
        expect("learned-variants-within",
               variants("斉藤さんに連絡する", "さいとうさんにれんらくする", data),
               "齋藤さんに連絡する7 ");
        expect("learned-variants-all",
               variants("斎藤の公園の資料", "さいとうのこうえんのしりょう", data),
               "齋藤の公園の資料7 斎藤の講演の資料2 齋藤の講演の資料9 ");
        expect("learned-variants-katakana", variants("公園の資料", "コウエンのしりょう", data),
               "講演の資料2 ");
        expect("learned-variants-none",
               variants("齋藤さんに連絡する", "さいとうさんにれんらくする", data) +
                   variants("資料の結果", "しりょうのけっか", data),
               "");
        // The words of the user's dictionary stay.
        expect("learned-variants-user", variants("西藤に連絡する", "さいとうにれんらくする", withUser),
               "");

        // While a learned word is being typed: half of it, or more, at the end.
        {
            auto begun = [&](const char *text, const char *reading) {
                const auto found = learned.begunIn(aster::toU32(text), aster::toU32(reading), data);
                return found.empty() ? std::string("-") : found;
            };
            const auto before = chosen;
            chosen = {{"しりょう", "資料"}, {"しどうの", "志道の"}, {"さいとうさんに", "齋藤さんに"},
                      {"さいとうけい", "齋藤渓"}, {"けっかひょうを", "結果票を"}, {"みき", "美樹"}};
            assign();
            expect("learned-begun",
                   begun("公園の再と", "こうえんのさいと") + " " + begun("公園の再", "こうえんのさい") +
                       " " + begun("さ射", "さい") + " " + begun("公園の知ど", "コウエンノシド") + " " +
                       begun("公園のしりょ", "こうえんのしりょ") + " " +
                       begun("公園の斎藤", "こうえんのさいとう") + " " +
                       begun("斎藤け", "さいとうけ"),
                   "公園の齋藤 公園の齋藤 齋藤 公園の志道 公園の資料 公園の齋藤渓 齋藤渓");
            // Too little of it, a word like any other of which there are only two
            // kana (知り), or all of it.
            expect("learned-begun-not",
                   begun("公園の見", "こうえんのみ") + begun("公園のけっ", "こうえんのけっ") +
                       begun("公園の知り", "こうえんのしり") +
                       begun("公園の志道", "こうえんのしどう") + begun("さ", "さ") + begun("", ""),
                   "------");
            // Of those chosen before the latest 200 only names, and before the
            // latest 2,000 not for two kana. Always the one chosen last.
            std::string told;
            for (const size_t others : {10, 199, 200, 2000}) {
                chosen.assign(others, {"に", "に"});
                chosen.insert(chosen.end(), {{"しりょう", "資料"}, {"さいたま", "埼玉"},
                                             {"さいとう", "齋藤"}});
                assign();
                told += begun("しりょ", "しりょ") + begun("再", "さい") + begun("再と", "さいと");
                std::swap(chosen[others + 1], chosen[others + 2]);
                assign();
                told += begun("再", "さい") + " ";
            }
            expect("learned-begun-older", told,
                   "資料埼玉齋藤齋藤 資料埼玉齋藤齋藤 -埼玉齋藤齋藤 --齋藤- ");
            // The same when they were chosen one after the other.
            told.clear();
            chosen.clear();
            for (const auto &word : LearnedWords::Choices{
                     {"さいとう", "齋藤"}, {"さいたま", "埼玉"}, {"さいとう", "齋藤"}}) {
                std::erase(chosen, word);
                chosen.insert(chosen.begin(), word);
                assign();
                told += begun("再", "さい");
                for (int i = 0; i < 201; ++i) {
                    chosen.insert(chosen.begin(), {"に", "に"});
                    assign();
                }
                told += begun("再", "さい") + " ";
            }
            expect("learned-begun-again", told, "齋藤齋藤 埼玉埼玉 齋藤齋藤 ");
            chosen = before;
            assign();
        }

        // Where such a variant goes tells how likely it is.
        aster::ConversionData with{&dictionary, &readings, &lattice, nullptr, &connection};
        with.learned = &learned;
        auto placed = [&](float variant) {
            std::vector<std::string> candidates = {"公園の資料", "公演の資料", "講演の資料"};
            aster::ConversionWorker::preferLearned(
                candidates, U"こうえんのしりょう", with, [&](const std::vector<std::string> &texts) {
                    std::vector<float> scores(texts.size(), variant);
                    scores[0] = -1.0f;
                    return scores;
                });
            std::string out;
            for (const auto &c : candidates) out += c.substr(0, 6) + " ";
            return out;
        };
        expect("learned-first", placed(-2.9f), "講演 公園 公演 ");
        expect("learned-second", placed(-3.1f), "公園 講演 公演 ");
        expect("learned-not-likely", placed(-5.1f), "公園 公演 講演 ");
        {
            std::vector<std::string> candidates = {"公園の資料", "公演の資料", "講演の資料"};
            aster::ConversionWorker::preferLearned(
                candidates, U"こうえんのしりょう", with,
                [&](const std::vector<std::string> &texts) {
                    return std::vector<float>(texts.size(),
                                              -std::numeric_limits<float>::infinity());
                });
            expect("learned-not-scored", candidates[0] + candidates[2], "公園の資料講演の資料");
        }
        {
            // Without the model, Mozc's costs tell: as much as ever, however long the reading is.
            const auto before = chosen;
            chosen = {{"けい", "渓"}, {"さいとう", "再登"}};
            assign();
            std::string places;
            for (const auto kana : {U"けい", U"しりょうのけい", U"さいとう", U"しりょうのけっかはさいとう"}) {
                aster::ConversionRequest alone;
                alone.kana = kana;
                alone.length = alone.kana.size();
                const auto list = aster::ConversionWorker::convert(nullptr, with, alone);
                const auto at = std::find_if(list.begin(), list.end(), [](const std::string &text) {
                    return text.ends_with("渓") || text.ends_with("再登");
                });
                places += std::to_string(at - list.begin()) + " ";
            }
            expect("learned-costs-alone", places, "0 0 1 1 ");
            chosen = before;
            assign();
        }
        // Without the model the costs of the words tell.
        aster::ConversionRequest request;
        request.kana = U"こうえんのしりょう";
        request.length = request.kana.size();
        std::string first;
        for (const auto *words : {static_cast<const LearnedWords *>(nullptr), &std::as_const(learned)}) {
            with.learned = words;
            const auto candidates = aster::ConversionWorker::convert(nullptr, with, request);
            first += candidates.empty() ? "-" : candidates[0] + "/" + candidates[1] + " ";
        }
        expect("learned-lattice", first, "公園の資料/講演の資料 講演の資料/公園の資料 ");

        // With the model (as in CI) the predictions have them, too.
        if (const char *path = std::getenv("ASTER_MODEL"); path && *path) {
            aster::ZenzOptions options;
            options.modelPath = path;
            aster::Zenz zenz;
            std::string error;
            expect("learned-model", zenz.load(options, &error) ? "ok" : error, "ok");
            chosen = {{"かわふねさんに", "川舩さんに"}, {"ください", "下さい"}};
            assign();
            const LearnedWords nothing;
            std::string predicted, next;
            std::vector<std::vector<std::string>> lists;
            for (const auto *words :
                 {static_cast<const LearnedWords *>(nullptr), &nothing, &std::as_const(learned)}) {
                with.learned = words;
                for (const auto kana : {U"しりょうはかわふねさん", U"しりょうはかわ"}) {
                    request.kind = aster::RequestKind::Prediction;
                    request.kana = kana;
                    request.length = request.kana.size();
                    request.numCandidates = 4;
                    lists.push_back(aster::ConversionWorker::predict(zenz, request, {}, with));
                    const auto &list = lists.back();
                    predicted += list.size() > 4 ? "?"
                                 : std::any_of(list.begin(), list.end(),
                                               [](const std::string &text) {
                                                   return text.starts_with("資料は川舩");
                                               })
                                     ? "y"
                                     : "n";
                }
                aster::ConversionRequest after;
                after.kind = aster::RequestKind::Next;
                after.condition.leftContext = "何かあればご連絡";
                after.numCandidates = 3;
                const auto found = aster::ConversionWorker::next(zenz, after, {}, with);
                next += (found.empty() ? "-" : found.front().first) + " ";
            }
            expect("learned-predict", predicted, "nnnnyy");
            expect("learned-predict-none", lists[0] == lists[2] && lists[1] == lists[3] ? "y" : "n",
                   "y");
            expect("learned-next", next, "ください ください 下さい ");
        }
    }
    {
        // From choice to conversion, through the backend.
        std::mutex mutex;
        std::condition_variable arrived;
        std::map<uint64_t, aster::ConversionResult> results;
        aster::LocalBackend backend(
            [&](aster::ConversionResult r) {
                std::lock_guard lock(mutex);
                const uint64_t id = r.id;
                results[id] = std::move(r);
                arrived.notify_all();
            },
            [](const std::string &) {});
        aster::ZenzOptions options;
        options.dictionaryPath = aster::toU8Path(dir / "dictionary.tsv");
        options.extrasPath = aster::toU8Path(dir / "extras.tsv");
        backend.setOptions(options);
        backend.setHistoryPath(aster::toU8Path(dir / "history.tsv"));
        uint64_t id = 0;
        auto first = [&](bool useHistory = true) {
            aster::ConversionRequest r;
            r.id = ++id;
            r.kana = U"こうえんのしりょう";
            r.length = r.kana.size();
            r.useHistory = useHistory;
            backend.submit(r);
            std::unique_lock lock(mutex);
            if (!arrived.wait_for(lock, std::chrono::seconds(10),
                                  [&] { return results.count(id) > 0; })) {
                return std::string("<timeout>");
            }
            const auto &result = results[id];
            return result.candidates.empty() ? std::string("-") : result.candidates[0];
        };
        std::string told = first() + " ";
        backend.record("こうえん", "講演", "");
        told += first() + " ";
        told += first(false) + " "; // (as in a password field)
        backend.forget("こうえん", "講演");
        told += first() + " ";
        backend.record("こうえん", "講演", "");
        told += first() + " ";
        backend.clearHistory();
        told += first();
        expect("learned-backend", told,
               "公園の資料 講演の資料 公園の資料 公園の資料 講演の資料 公園の資料");
        if (const char *path = std::getenv("ASTER_MODEL"); path && *path) {
            options.modelPath = path;
            backend.setOptions(options);
            backend.record("かわふねさんに", "川舩さんに", "");
            backend.record("ください", "下さい", "");
            auto answered = [&](aster::RequestKind kind, const char32_t *kana, const char *left,
                                const std::string &want, bool useHistory) {
                aster::ConversionRequest r;
                r.id = ++id;
                r.kind = kind;
                r.kana = kana;
                r.length = r.kana.size();
                r.numCandidates = 4;
                r.condition.leftContext = left;
                r.useHistory = useHistory;
                backend.submit(r);
                std::unique_lock lock(mutex);
                if (!arrived.wait_for(lock, std::chrono::seconds(60),
                                      [&] { return results.count(id) > 0; })) {
                    return std::string("<timeout>");
                }
                const auto &found = results[id].candidates;
                return std::string(std::find(found.begin(), found.end(), want) != found.end()
                                       ? "y"
                                       : "n");
            };
            told.clear();
            for (const bool useHistory : {true, false}) {
                told += answered(aster::RequestKind::Prediction, U"しりょうはかわ", "", "資料は川舩",
                                 useHistory);
                told += answered(aster::RequestKind::Next, U"\uEE01", "何かあればご連絡", "下さい",
                                 useHistory);
            }
            expect("learned-backend-predict", told, "yynn");
        }
    }
    std::error_code ec;
    fs::remove_all(dir, ec);
}

// The backups that are made by themselves, and what is forgotten in them.
void autoBackupTests() {
    namespace backup = aster::backup;
    namespace fs = std::filesystem;
    const fs::path dir = fs::temp_directory_path() / "aster-test-auto-backup";
    fs::remove_all(dir);
    fs::create_directories(dir);
    auto at = [&](const char *name) { return aster::toU8Path(dir / name); };
    auto put = [&](const char *name, const std::string &text) { std::ofstream(dir / name, std::ios::binary) << text; };
    backup::Paths paths;
    paths.system = "linux";
    paths.settings = at("aster.conf");
    paths.userDictionary = at("user-dictionary.tsv");
    paths.history = at("history.tsv");
    paths.blocked = at("blocked.tsv");
    paths.ignored = at("proofread-ignored.txt");
    const std::string folder = backup::autoFolder(paths.history);
    constexpr int64_t kDay = 24 * 3600;
    std::tm noon{};
    noon.tm_year = 126, noon.tm_mon = 11, noon.tm_mday = 16, noon.tm_hour = 12;
    const int64_t now = std::mktime(&noon);
    auto made = [&] {
        std::string out;
        for (const auto &one : backup::madeBackups(folder)) out += std::to_string(one.day) + ",";
        return out;
    };
    auto older = [&](int days) { // the last one was made so long ago
        fs::last_write_time(aster::pathFromUtf8(backup::madeBackups(folder).at(0).file),
                            fs::file_time_type::clock::now() - std::chrono::hours(24 * days));
    };
    auto learned = [&](const std::string &file) {
        std::string out;
        backup::changeHistory(file, [&](const std::string &text) {
            for (const auto &entry : aster::UserHistory::parse(text)) out += entry.text + ",";
            return text;
        });
        return out;
    };
    put("aster.conf", "PageSize=5\n");
    std::string good = backup::backUpIfDue(paths, folder, now) ? "y" : "n";
    expect("auto-backup-nothing", good + made(), "y");
    put("history.tsv", "かわふね\t川舩\t100\t2\nかわ\t川\t90\t1\n");
    put("user-dictionary.tsv", "ずんだ\tズンダ\t名詞\n");
    put("proofread-ignored.txt", "既定\n");
    good = backup::backUpIfDue(paths, folder, now) ? "y" : "n";
    expect("auto-backup", good + made(), "y20261216,");
#ifndef _WIN32
    expect("auto-backup-own", std::to_string(static_cast<int>(fs::status(dir / "backups" / "aster-20261216.txt").permissions() &
                                                              fs::perms::all)), std::to_string(0600));
#endif
    put("history.tsv", "あした\t明日\t200\t1\nかわふね\t川舩\t100\t2\nかわ\t川\t90\t1\n");
    backup::backUpIfDue(paths, folder, now + 3 * kDay);
    older(6);
    backup::backUpIfDue(paths, folder, now + 6 * kDay);
    expect("auto-backup-not-due", made(), "20261216,");
    older(8);
    backup::backUpIfDue(paths, folder, now + 8 * kDay);
    expect("auto-backup-due", made() + learned(backup::madeBackups(folder).at(0).file) + learned(backup::madeBackups(folder).at(1).file),
           "20261224,20261216,明日,川舩,川,川舩,川,");
    // One that would be the same is not made; the last counts as one of today.
    older(8);
    backup::backUpIfDue(paths, folder, now + 16 * kDay);
    put("blocked.tsv", "\t凶\n");
    backup::backUpIfDue(paths, folder, now + 17 * kDay);
    expect("auto-backup-same", made(), "20261224,20261216,");
    put("backups/other.txt", "x");
    put("backups/aster-2026122x.txt", "x");
    for (int i = 3; i < 8; ++i) {
        older(8);
        put("user-dictionary.tsv", "ずんだ\tズンダ\t名詞\nよみ\t語" + std::to_string(i) + "\n");
        backup::backUpIfDue(paths, folder, now + i * 8 * kDay);
    }
    expect("auto-backup-kept", made() + (fs::exists(dir / "backups" / "other.txt") ? "y" : "n"),
           "20270210,20270202,20270125,20270117,20270109,y");
    expect("auto-backup-name", backup::nameOf({"", 20270102, 1'234'567}) + backup::nameOf({"", 20261216, 1}),
           "2027年1月2日（1.2 MB）2026年12月16日（1 KB）");

    // What is forgotten goes from all of them, and the rest stays as it was.
    {
        const std::string first = backup::madeBackups(folder).at(0).file;
        const auto before = fs::last_write_time(aster::pathFromUtf8(first));
        aster::LocalBackend backend([](aster::ConversionResult) {}, [](const std::string &) {});
        backend.setUserDictionaryPath(paths.userDictionary);
        backend.setHistoryPath(paths.history);
        backend.forget("かわ", "川舩");
        aster::HistoryChanges changes;
        changes.forgotten.push_back({"あした", "明日", 1'000'000'000'000});
        expect("auto-backup-changes", changes.leave(paths.history) ? "y" : "n", "y");
        backend.preload();
        backend.finishBackups();
        std::string all;
        for (const auto &one : backup::madeBackups(folder)) all += learned(one.file);
        expect("auto-backup-forgotten", all, "川,川,川,川,川,");
        expect("auto-backup-time", fs::last_write_time(aster::pathFromUtf8(first)) == before ? "y" : "n", "y");
        backend.clearHistory();
        backend.finishBackups();
        all.clear();
        for (const auto &one : backup::madeBackups(folder)) all += learned(one.file);
        expect("auto-backup-cleared", all + std::to_string(backup::madeBackups(folder).size()), "5");
        backup::Paths other = paths;
        for (std::string *path : {&other.settings, &other.userDictionary, &other.history, &other.blocked, &other.ignored}) {
            *path += ".other";
        }
        backup::Restored done;
        const int error = static_cast<int>(backup::restore(other, first, &done));
        expect("auto-backup-restored", std::to_string(error) + std::to_string(done.words) +
                                           std::to_string(done.learned) + (done.settings ? "y" : "n") + (done.ignored ? "y" : "n") +
                                           aster::fileContents(aster::pathFromUtf8(other.ignored)).value_or(""), "020yy既定\n");
    }
    // (A broken one is left alone.)
    put("broken.txt", "Aster backup 1\nfile\thistory\t\t3\nabc\nend\t0\n");
    expect("auto-backup-broken", backup::changeHistory(at("broken.txt"), [](const std::string &) { return std::string(); }) ? "y" : "n", "n");
    fs::remove_all(dir);
}
