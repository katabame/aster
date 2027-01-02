// Tests of the Windows parts that need no TSF: the settings file, and the
// conversion server through the pipe.
//
//   aster-win-test [path\to\aster-server.exe]
//
// With a server path, starts a private server (it needs the model: data\ next
// to the server, or $ASTER_MODEL) and converts through it.

#include "assistanttext.h"
#include "colors.h"
#include "common.h"
#include "gpustate.h"
#include "keys.h"
#include "discord.h"
#include "documents.h"
#include "pipe.h"
#include "pipebackend.h"
#include "segments.h"
#include "settingsearch.h"
#include "testserver.h"
#include "utf8.h"

#include <windows.h>
#include <shellapi.h>
#include <objbase.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <deque>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

using namespace aster;
using namespace aster::win;

namespace {

int failures = 0;

void expect(const std::string &name, bool ok, const std::string &detail = {}) {
    if (!ok) {
        std::cerr << "FAIL " << name << (detail.empty() ? "" : ": " + detail) << "\n";
        ++failures;
    }
}

std::string join(const std::vector<std::string> &list) {
    std::string out;
    for (const auto &s : list) {
        out += (out.empty() ? "" : ",") + s;
    }
    return out;
}

void lineFeedTests() {
    expect("line-feeds", withLineFeeds(L"a\r\nb\rc\nd\r\n\r\n\r") == L"a\nb\nc\nd\n\n\n");
    expect("line-feeds-sign", withLineFeeds(L"a\u23CEb\r\n") == L"a\u23CEb\n");
    expect("line-break", lineBreakOf(L"a\r\nb") == L"\r\n" && lineBreakOf(L"a\rb\n") == L"\r" &&
                             lineBreakOf(L"a\nb") == L"\n" && lineBreakOf(L"ab").empty());
    expect("line-break-cut", lineBreakOf(L"\na").empty() && lineBreakOf(L"a\r").empty() &&
                                 lineBreakOf(L"\na\r\nb") == L"\r\n");
}

void colorTests() {
    expect("color-parse", parseColor("#12aBfF") == RGB(0x12, 0xab, 0xff));
    expect("color-parse-bare", parseColor("000001") == RGB(0, 0, 1));
    for (const char *bad : {"", "#", "#fff", "#12345g", "#1234567", "red", "+12345", "##12345"}) {
        expect(std::string("color-bad ") + bad, !parseColor(bad));
    }
    expect("color-format", formatColor(RGB(0x12, 0xab, 0)) == "#12AB00");

    std::vector<std::string> unknown;
    auto read = [&unknown](const char *text) {
        unknown.clear();
        const Settings s = Settings::parse(text);
        return ColorSettings::read([&s](const char *key) { return s.get(key); }, &unknown);
    };
    const CandidateColors light = resolveColors(read(""), false);
    const CandidateColors dark = resolveColors(read(""), true);
    expect("color-light", light.background == RGB(0xff, 0xff, 0xff) &&
                              light.selected == RGB(0xe4, 0xda, 0xf6) &&
                              light.text == RGB(0x1f, 0x1f, 0x1f) && light.text == light.selectedText &&
                              light.comment == light.selectedComment);
    expect("color-scheme-light",
           resolveColors(read("ColorScheme=light"), true).background == light.background);
    expect("color-scheme-dark",
           resolveColors(read("ColorScheme=Dark"), false).background == dark.background);
    expect("color-dark", dark.background != light.background);

    CandidateColors c = resolveColors(read("ColorSelected=#000080\nColorSelectedText=#FFFF00"), false);
    expect("search", findsSetting("ライブ変換 LiveConversion", "らいぶ") &&
                         findsSetting("ライブ変換 LiveConversion", "ＬＩＶＥ　変換") &&
                         !findsSetting("ライブ変換 LiveConversion", "live かな") &&
                         !findsSetting("ライブ変換", "　"));
    expect("color-selected", c.selected == RGB(0, 0, 0x80) && c.selectedText == RGB(0xff, 0xff, 0) &&
                                 c.selectedComment == c.selectedText && c.text == light.text &&
                                 c.comment == light.comment);
    c = resolveColors(read("ColorText=#010203\nColorComment=#040506"), true);
    expect("color-selected-follows", c.selectedText == RGB(1, 2, 3) && c.selectedComment == RGB(4, 5, 6));
    // The rest goes with a background of the user's...
    c = resolveColors(read("ColorBackground=#FFFFE0"), true);
    expect("color-on-light", c.background == RGB(0xff, 0xff, 0xe0) && c.text == light.text);
    c = resolveColors(read("ColorBackground=#000000"), false);
    expect("color-on-dark", c.text == dark.text);
    // ...but not against a scheme the user chose.
    c = resolveColors(read("ColorScheme=dark\nColorBackground=#FFFFE0"), false);
    expect("color-scheme-chosen", c.text == dark.text);

    c = resolveColors(read("ColorScheme=blue\nColorText=red"), false);
    expect("color-unknown", c.text == light.text && join(unknown) == "ColorScheme=blue,ColorText=red",
           join(unknown));
}

void settingsTests() {
    const Settings s = Settings::parse("\xEF\xBB\xBF; comment\r\n"
                                       "[Other]\r\nProfile=wrong\r\n"
                                       "[Aster]\r\n"
                                       "Profile = 東京の会社員 \r\n"
                                       "NumCandidates=99\r\n"
                                       "PageSize=abc\r\n"
                                       "EnableEmoji=false\r\n"
                                       "UseContext=On\r\n");
    expect("settings-string", s.get("Profile") == "東京の会社員", s.get("Profile"));
    expect("settings-clamp", s.getInt("NumCandidates", 6, 1, 16) == 16);
    expect("settings-invalid", s.getInt("PageSize", 9, 1, 10) == 9);
    expect("settings-missing", s.getInt("Threads", 0, 0, 64) == 0);
    expect("settings-false", !s.getBool("EnableEmoji", true));
    expect("settings-true", s.getBool("UseContext", false));
    expect("settings-default", s.getBool("EnableLearning", true));

    // Writing: what is there stays.
    using Changes = std::map<std::string, std::string>;
    auto change = [](const char *text, const Changes &changes) {
        return Settings::change(text, changes);
    };
    expect("settings-write-new", change("", {{"A", "1"}}) == "[Aster]\r\nA=1\r\n");
    expect("settings-write-nothing", change("[Aster]\nx=1\n", {{"y", ""}}) == "[Aster]\nx=1\n");
    const std::string written =
        change("\xEF\xBB\xBF; A=0\r\n[Aster]\r\n A = 1\r\nB=2\r\nA=3\r\n\r\n[Other]\r\nA=4",
               {{"A", "9"}, {"B", ""}, {"C", "東京"}, {"D", ""}});
    expect("settings-write",
           written == "\xEF\xBB\xBF; A=0\r\n[Aster]\r\nA=9\r\nC=東京\r\n\r\n[Other]\r\nA=4",
           written);
    expect("settings-write-first-line",
           change("\xEF\xBB\xBF" "A=1\n", {{"A", "2"}}).substr(0, 8) == "\xEF\xBB\xBF" "A=2\r\n");
    const std::string other = change("[Other]\nA=4", {{"A", "1"}});
    expect("settings-write-other-section", other == "[Other]\nA=4\r\n[Aster]\r\nA=1\r\n", other);
    expect("settings-write-read", Settings::parse(other).get("A") == "1");

    // On/off keys.
    std::vector<std::string> unknown;
    const auto keys = parseHotkeys("Zenkaku_Hankaku, Alt+grave Control+space F13 none bogus",
                                   &unknown);
    expect("hotkey-count", keys.size() == 4);
    expect("hotkey-unknown", unknown.size() == 1 && unknown[0] == "bogus");
    expect("hotkey-zenkaku", matchHotkey(keys, 0xF3, false, false, false));
    expect("hotkey-zenkaku-any", matchHotkey(keys, VK_KANJI, false, false, true));
    expect("hotkey-alt-grave", matchHotkey(keys, VK_OEM_3, false, false, true));
    expect("hotkey-grave-alone", !matchHotkey(keys, VK_OEM_3, false, false, false));
    expect("hotkey-ctrl-space", matchHotkey(keys, VK_SPACE, true, false, false));
    expect("hotkey-space", !matchHotkey(keys, VK_SPACE, false, false, false));
    expect("hotkey-f13", matchHotkey(keys, VK_F13, false, false, false));
    expect("hotkey-none", parseHotkeys("none").empty());

    // The keys that TSF gives only to those that registered them.
    const HKL layout = GetKeyboardLayout(0);
    auto holds = [](const std::vector<TF_PRESERVEDKEY> &keys, UINT vk, UINT modifiers) {
        return std::count_if(keys.begin(), keys.end(), [&](const TF_PRESERVEDKEY &key) {
                   return key.uVKey == vk && key.uModifiers == modifiers;
               }) == 1;
    };
    auto on = [&](const char *key) {
        const auto binding = parseKeyBinding(key);
        return binding ? preservedKey(*binding, layout) : std::nullopt;
    };
    const UINT semicolon = LOBYTE(VkKeyScanExW(L';', layout));
    const UINT exclam = LOBYTE(VkKeyScanExW(L'!', layout));
    const auto defaults = keysToPreserve(Keymap(), layout, "C:\\Windows\\notepad.exe");
    expect("preserve-default", defaults.size() == 1 && holds(defaults, semicolon, TF_MOD_ALT));
    expect("preserve-excel", keysToPreserve(Keymap(), layout, "C:\\Office\\EXCEL.EXE").empty());
    Keymap keymap;
    keymap.set(KeyAction::Convert, parseKeyBindings("space Alt+Return Alt+Shift+k Super+Alt+k"));
    keymap.set(KeyAction::HalfAlpha, parseKeyBindings("F10 Alt+Return"));
    keymap.set(KeyAction::EditSelection, {});
    const auto chosen = keysToPreserve(keymap, layout);
    expect("preserve-chosen", chosen.size() == 2 && holds(chosen, VK_RETURN, TF_MOD_ALT) &&
                                  holds(chosen, 'K', TF_MOD_ALT | TF_MOD_SHIFT));
    const auto shifted = on("Alt+exclam"); // (the character needs Shift)
    expect("preserve-shifted", shifted && shifted->uVKey == exclam &&
                                   shifted->uModifiers == (TF_MOD_ALT | TF_MOD_SHIFT));
    expect("preserve-super", !on("Super+semicolon"));
    const auto toggles =
        keysToPreserve(parseHotkeys("Zenkaku_Hankaku Alt+grave Control+space Control+Alt+j"));
    expect("preserve-toggle",
           toggles.size() == 1 && holds(toggles, 'J', TF_MOD_CONTROL | TF_MOD_ALT));
    // The arrows are not those of the keypad, which type a character code.
    for (const UINT vk : {VK_LEFT, VK_UP, VK_RIGHT, VK_DOWN, VK_HOME, VK_END, VK_PRIOR, VK_NEXT,
                          VK_INSERT, VK_DELETE}) {
        expect("preserved-beside-keypad", (preservedLParam(vk) >> 24) & 1);
    }
    for (const UINT vk : {UINT{'H'}, semicolon, UINT{VK_RETURN}, UINT{VK_F6}, UINT{VK_NUMPAD8}}) {
        expect("preserved-others", !((preservedLParam(vk) >> 24) & 1));
    }
    expect("preserved-up", preservedLParam(VK_UP) == 0x21480001);
    // A key that waited for a conversion, with what was held then.
    auto again = [](const Key &key, std::vector<int> held, size_t times = 1) {
        std::string keys;
        for (const INPUT &input : pressAgain(
                 key,
                 [&held](int vk) { return std::find(held.begin(), held.end(), vk) != held.end(); },
                 times)) {
            keys += (keys.empty() ? "" : " ") + std::string(input.ki.dwFlags & KEYEVENTF_KEYUP ? "-" : "+") +
                    std::to_string(input.ki.wVk) +
                    (input.ki.dwFlags & KEYEVENTF_EXTENDEDKEY ? "e" : "");
        }
        return keys;
    };
    Key waited;
    waited.native = 'S';
    waited.nativeState = 0x1f0001;
    expect("press-again", again(waited, {}) == "+83 -83");
    waited.ctrl = waited.shift = true;
    expect("press-again-modifiers", again(waited, {}) == "+17 +16 +83 -83 -16 -17");
    expect("press-again-held", again(waited, {VK_CONTROL}) == "+16 +83 -83 -16");
    // Shift went down since: Return that waited is not Shift+Return.
    Key plain;
    plain.native = VK_RETURN;
    plain.nativeState = 0x1c0001;
    expect("press-again-shift-since", again(plain, {VK_SHIFT, VK_LSHIFT}) == "-160 +13 -13 +160");
    expect("press-again-control-since",
           again(plain, {VK_CONTROL, VK_RCONTROL, VK_SHIFT, VK_RSHIFT}) ==
               "-161 -163e +13 -13 +161 +163e");
    expect("press-again-alt-since",
           again(plain, {VK_CONTROL, VK_LCONTROL, VK_MENU, VK_RMENU}) == "+13 -13");
    waited = {};
    waited.native = VK_LEFT;
    waited.nativeState = 0x14b0001;
    waited.alt = true;
    expect("press-again-arrow", again(waited, {}) == "+18 +37e -37e -18");
    expect("press-again-twice", again(waited, {}, 2) == "+18 +37e -37e +37e -37e -18");
    // BackSpaces while Control is held, which they are pressed with.
    Key back;
    back.native = VK_BACK;
    expect("press-again-backspaces", again(back, {VK_CONTROL, VK_LCONTROL}, 3) ==
                                         "-162 +8 -8 +8 -8 +8 -8 +162");
    expect("key-names", symOf(VK_NONCONVERT) == Key::Sym::Muhenkan &&
                            symOf('A') == Key::Sym::Other);
}

// Another program has the file with the settings, for a moment or for longer.
void heldSettingsTests() {
    const auto busy = std::filesystem::temp_directory_path() / "aster-win-test-busy.ini";
    std::ofstream(busy, std::ios::binary) << "[Aster]\r\nProfile=先生\r\n";
    SetEnvironmentVariableW(L"ASTER_CONFIG", busy.c_str());
    auto hold = [&busy] {
        return CreateFileW(busy.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr);
    };
    HANDLE held = hold();
    expect("settings-held", held != INVALID_HANDLE_VALUE);
    std::thread later([&held] {
        Sleep(60);
        CloseHandle(held);
    });
    const Settings waited = Settings::load();
    later.join();
    expect("settings-busy", !waited.unreadable() && waited.get("Profile") == "先生");
    held = hold();
    const Settings none = Settings::load();
    expect("settings-unreadable", none.unreadable() && none.get("Profile").empty());
    expect("settings-not-lost", !Settings::save({{"PageSize", "5"}}));
    CloseHandle(held);
    const Settings after = Settings::load();
    expect("settings-again", !after.unreadable() && after.get("Profile") == "先生");
    std::filesystem::remove(busy);
    expect("settings-no-file", !Settings::load().unreadable());
    SetEnvironmentVariableW(L"ASTER_CONFIG", nullptr);
}

// Collects results from the backend's thread.
class Results {
public:
    void push(ConversionResult result) {
        std::lock_guard lock(mutex_);
        results_.push_back(std::move(result));
        cv_.notify_all();
    }
    bool waitFor(uint64_t id, ConversionResult &out, int seconds) {
        std::unique_lock lock(mutex_);
        const bool found = cv_.wait_for(lock, std::chrono::seconds(seconds), [&] {
            return std::any_of(results_.begin(), results_.end(),
                               [id](const ConversionResult &r) { return r.id == id; });
        });
        if (found) {
            const auto it = std::find_if(results_.begin(), results_.end(),
                                         [id](const ConversionResult &r) { return r.id == id; });
            out = *it;
            results_.erase(it);
        }
        return found;
    }

private:
    std::mutex mutex_;
    std::condition_variable cv_;
    std::deque<ConversionResult> results_;
};

ConversionRequest request(uint64_t id, const std::u32string &kana,
                          RequestKind kind = RequestKind::Conversion) {
    ConversionRequest r;
    r.id = id;
    r.kind = kind;
    r.kana = kana;
    r.length = kana.size();
    r.numCandidates = 6;
    return r;
}

void runServerCommand(const std::wstring &server, const wchar_t *argument) {
    std::wstring commandLine = L"\"" + server + L"\" " + argument;
    STARTUPINFOW si{sizeof(si)};
    PROCESS_INFORMATION pi{};
    if (CreateProcessW(server.c_str(), commandLine.data(), nullptr, nullptr, FALSE, 0, nullptr,
                       nullptr, &si, &pi)) {
        WaitForSingleObject(pi.hProcess, 30000);
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
    }
}

// What the user taught while there was no server reaches the next one.
void keptTests() {
    SetEnvironmentVariableW(L"ASTER_INSTANCE", (L"kept" + std::to_wstring(GetCurrentProcessId())).c_str());
    PipeBackend backend(L"", [](ConversionResult) {});
    backend.addWord("ゆみずばし", "弓水橋");
    backend.record("きしゃ", "記者");
    backend.forget("きしゃ", "汽車");
    HANDLE pipe = createServerPipe(true);
    expect("kept-pipe", pipe != nullptr);
    if (!pipe) {
        return;
    }
    OVERLAPPED ov{};
    ov.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    const bool connected = ConnectNamedPipe(pipe, &ov) || GetLastError() == ERROR_PIPE_CONNECTED ||
                           WaitForSingleObject(ov.hEvent, 10000) == WAIT_OBJECT_0;
    expect("kept-connect", connected);
    if (connected) {
        PipeConnection server(pipe);
        // (Does not wait for ever when nothing comes.)
        std::thread limit([&] {
            for (int i = 0; i < 100 && !backend.connected(); ++i) {
                Sleep(50);
            }
            Sleep(2000);
            server.close();
        });
        std::string got;
        protocol::Message message;
        while (server.receive(message)) {
            if (message.type == protocol::Type::Hello) {
                server.send(message); // (a server of 0.14.0 or later)
                continue;
            }
            got += std::to_string(static_cast<int>(message.type)) + message.reading + "=" +
                   message.text + " ";
        }
        limit.join();
        const auto number = [](protocol::Type type) {
            return std::to_string(static_cast<int>(type));
        };
        expect("kept-sent",
               got == number(protocol::Type::AddWord) + "ゆみずばし=弓水橋 " +
                          number(protocol::Type::Record) + "きしゃ=記者 " +
                          number(protocol::Type::Forget) + "きしゃ=汽車 ",
               got);
    } else {
        CancelIoEx(pipe, &ov);
        CloseHandle(pipe);
    }
    CloseHandle(ov.hEvent);
}

// A server is asked what it takes (Hello) before anything else is sent. One
// before 0.14.0 closes the connection on the question: it is not asked again,
// and it gets no right context.
void helloTests() {
    for (const bool old : {true, false}) {
        const std::string name = old ? "hello-old" : "hello-new";
        SetEnvironmentVariableW(L"ASTER_INSTANCE",
                                (L"hello" + std::to_wstring(old) + std::to_wstring(GetCurrentProcessId())).c_str());
        PipeBackend backend(L"", [](ConversionResult) {});
        backend.record("きしゃ", "記者");
        ConversionRequest asked = request(1, U"てんき");
        asked.condition.rightContext = "が良い";
        backend.submit(asked);
        std::string got;
        for (int round = 0; round < (old ? 2 : 1); ++round) {
            HANDLE pipe = createServerPipe(true);
            if (!pipe) {
                expect(name + "-pipe", false);
                return;
            }
            OVERLAPPED ov{};
            ov.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
            const bool connected = ConnectNamedPipe(pipe, &ov) ||
                                   GetLastError() == ERROR_PIPE_CONNECTED ||
                                   WaitForSingleObject(ov.hEvent, 10000) == WAIT_OBJECT_0;
            CloseHandle(ov.hEvent);
            if (!connected) {
                expect(name + "-connect", false);
                CancelIoEx(pipe, nullptr);
                CloseHandle(pipe);
                return;
            }
            PipeConnection server(pipe);
            std::thread limit([&] {
                Sleep(3000);
                server.close();
            });
            protocol::Message message;
            while (server.receive(message)) {
                got += std::to_string(static_cast<int>(message.type));
                if (message.type == protocol::Type::Hello) {
                    if (old) {
                        break; // (an unknown message: the connection goes)
                    }
                    server.send(message);
                } else if (message.type == protocol::Type::Submit) {
                    got += "[" + message.request.condition.rightContext + "]";
                }
                got += " ";
            }
            server.close();
            limit.join();
        }
        const auto number = [](protocol::Type type) {
            return std::to_string(static_cast<int>(type));
        };
        const std::string record = number(protocol::Type::Record) + " ";
        expect(name, got == (old ? number(protocol::Type::Hello) + record + number(protocol::Type::Submit) + "[] "
                                 : number(protocol::Type::Hello) + " " + record +
                                       number(protocol::Type::Submit) + "[が良い] "),
               got);
    }
}

void serverTests(const std::wstring &server) {
    // A server of our own, with its own history.
    SetEnvironmentVariableW(L"ASTER_INSTANCE", (L"test" + std::to_wstring(GetCurrentProcessId())).c_str());
    const auto history = std::filesystem::temp_directory_path() / "aster-win-test-history.tsv";
    std::filesystem::remove(history);
    SetEnvironmentVariableW(L"ASTER_HISTORY", history.wstring().c_str());

    const auto words = std::filesystem::temp_directory_path() / "aster-win-test-words.tsv";
    {
        std::ofstream out(words, std::ios::binary);
        out << "ゆみずばし\t弓水橋\t地名\nおうと\t嘔吐\t名詞\n";
    }
    SetEnvironmentVariableW(L"ASTER_USER_DICTIONARY", words.wstring().c_str());
    // Dictionaries for this program and for another.
    const auto dictionaries = words.parent_path() / "dictionaries";
    const auto config = words.parent_path() / "aster-win-test.ini";
    {
        std::filesystem::create_directories(dictionaries);
        std::ofstream(dictionaries / "asterhere.tsv", std::ios::binary) << "ゆみずばし\t湯水橋\n";
        std::ofstream(dictionaries / "asterthere.tsv", std::ios::binary) << "ゆみずばし\t他所橋\n";
        std::ofstream(config, std::ios::binary)
            << "[Aster]\r\nAppDictionaries=aster-win-test.exe = asterhere; other.exe = asterthere\r\n";
    }
    SetEnvironmentVariableW(L"ASTER_CONFIG", config.wstring().c_str());
    const std::filesystem::path translator = config.parent_path() / L"aster-test-translator.gguf";
    SetEnvironmentVariableW(L"ASTER_TRANSLATOR", translator.wstring().c_str());
    const auto gpuState = words.parent_path() / "aster-win-test-gpu.txt";
    std::filesystem::remove(gpuState);
    SetEnvironmentVariableW(L"ASTER_GPU_STATE", gpuState.wstring().c_str());
    const auto usage = words.parent_path() / "aster-win-test-usage.tsv";
    std::filesystem::remove(usage);
    SetEnvironmentVariableW(L"ASTER_USAGE", usage.wstring().c_str());

    Results results;
    {
        // The backend starts the server itself.
        PipeBackend backend(server, [&](ConversionResult r) { results.push(std::move(r)); });
        expect("server-connect", backend.waitConnected(20000), "no server");
        backend.preload();

        ConversionResult result;
        backend.submit(request(1, U"にほんご"));
        expect("server-result", results.waitFor(1, result, 60), "no result");
        expect("server-model", result.modelAvailable, "model not loaded (data\\ or ASTER_MODEL)");
        expect("server-candidates",
               std::find(result.candidates.begin(), result.candidates.end(), "日本語") !=
                   result.candidates.end(),
               join(result.candidates));
        expect("server-kana", result.kana == U"にほんご");

        // Learning goes through the server and comes back with the results.
        backend.record("にほんご", "二本語");
        backend.submit(request(2, U"にほんご"));
        expect("server-learned-result", results.waitFor(2, result, 30));
        expect("server-learned", !result.learned.empty() && result.learned[0] == "二本語",
               join(result.learned));

        // And is forgotten.
        backend.forget("にほんご", "二本語");
        backend.submit(request(20, U"にほんご"));
        expect("server-forget", results.waitFor(20, result, 30) && result.learned.empty(),
               join(result.learned));

        // The user's dictionary.
        backend.submit(request(21, U"ゆみずばし"));
        expect("server-user-word", results.waitFor(21, result, 30) &&
                                       !result.candidates.empty() &&
                                       result.candidates[0] == "弓水橋",
               join(result.candidates));
        expect("server-app-dictionary",
               std::count(result.candidates.begin(), result.candidates.end(), "湯水橋") == 1 &&
                   std::count(result.candidates.begin(), result.candidates.end(), "他所橋") == 0,
               join(result.candidates));

        // The settings cannot be read for a while: it goes on with those it has.
        {
            const HANDLE held = CreateFileW(config.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING,
                                            0, nullptr);
            backend.preload();
            backend.submit(request(1021, U"ゆみずばし"));
            expect("server-settings-held",
                   held != INVALID_HANDLE_VALUE && results.waitFor(1021, result, 30) &&
                       std::count(result.candidates.begin(), result.candidates.end(), "湯水橋") == 1 &&
                       std::count(result.candidates.begin(), result.candidates.end(), "他所橋") == 0,
                   join(result.candidates));
            CloseHandle(held);
        }

        // A word added to it.
        backend.addWord("ずんだもち", "豆打餅");
        backend.submit(request(23, U"ずんだもち"));
        expect("server-add-word", results.waitFor(23, result, 30) &&
                                      !result.candidates.empty() &&
                                      result.candidates[0] == "豆打餅",
               join(result.candidates));

        // How a text is read (by a word of the user's: there may be no other
        // dictionary here).
        {
            auto ask = request(22, U"嘔吐");
            ask.kind = RequestKind::Reading;
            backend.submit(ask);
            const bool answered = results.waitFor(22, result, 30);
            expect("server-reading", answered &&
                                         result.kind == RequestKind::Reading &&
                                         result.candidates.size() == 1 &&
                                         result.candidates[0] == "おうと",
                   join(result.candidates));
        }

        // Predictions.
        backend.submit(request(3, U"ありがと", RequestKind::Prediction));
        expect("server-prediction-result", results.waitFor(3, result, 30));
        expect("server-prediction", result.kind == RequestKind::Prediction &&
                                        !result.candidates.empty(),
               join(result.candidates));

        // A newer request supersedes an older one; the newest is answered.
        backend.submit(request(4, U"きしゃ"));
        backend.submit(request(5, U"きしゃ"));
        expect("server-superseded", results.waitFor(5, result, 30));

        // Two applications: a request superseded by another application's is
        // still answered (empty), and one application's cancel does not stop
        // the other's conversion.
        {
            PipeBackend other(server, [&](ConversionResult r) { results.push(std::move(r)); });
            expect("server-other-connect", other.waitConnected(20000), "no server");
            backend.submit(request(10, U"きょうはいいてんきですねさんぽしたいきもちになります"));
            other.submit(request(11, U"きしゃ"));
            expect("server-other-dropped", results.waitFor(10, result, 30),
                   "the superseded request was never answered");
            expect("server-other-result", results.waitFor(11, result, 30));
            other.submit(request(12, U"にほんご"));
            backend.cancel();
            expect("server-other-not-cancelled", results.waitFor(12, result, 30),
                   "another application's cancel stopped the conversion");
        }

        // A text for a language model on this computer, which works beside the
        // conversions and only for one application at a time.
        {
            const bool wine = underWine();
            std::atomic<int> gone{0}, slow{0};
            TestServer model([&](const TestServer::Request &asked) -> TestServer::Reply {
                if (asked.body.find("slow") != std::string::npos) {
                    ++slow;
                    gone += asked.gone(wine ? 1000 : 20000) || wine ? 1 : 0;
                }
                return {200, R"({"choices":[{"message":{"content":"直した。"},"finish_reason":"stop"}]})", ""};
            });
            const std::string before = [&] {
                std::ifstream in(config, std::ios::binary);
                return std::string(std::istreambuf_iterator<char>(in), {});
            }();
            std::ofstream(config, std::ios::binary)
                << before << "AssistantUrl=" << model.address() << "\r\nAssistantModel=m\r\n";
            backend.preload();
            auto ask = [](PipeBackend &from, uint64_t id, const std::u32string &instruction) {
                from.submit(request(id, instruction.empty() ? instruction
                                                            : instruction + kSegmentsSeparator + U"治した。",
                                    RequestKind::Assist));
            };
            auto within = [](const std::atomic<int> &count, int wanted) {
                for (int i = 0; i < 200 && count < wanted; ++i) {
                    Sleep(50);
                }
                return count == wanted;
            };
            ask(backend, 40, U"直す");
            expect("server-assist", results.waitFor(40, result, 30) &&
                                        result.kind == RequestKind::Assist &&
                                        join(result.candidates) == "直した。" && result.learned.empty(),
                   join(result.candidates) + join(result.learned));
            ask(backend, 41, U"slow");
            expect("server-assist-asked", within(slow, 1));
            backend.submit(request(42, U"にほんご"));
            expect("server-assist-beside", results.waitFor(42, result, 30) && !result.candidates.empty());
            {
                PipeBackend other(server, [&](ConversionResult r) { results.push(std::move(r)); });
                expect("server-assist-connect", other.waitConnected(20000), "no server");
                ask(other, 43, U""); // (it has asked for nothing: the other's goes on)
                other.submit(request(44, U"きしゃ"));
                expect("server-assist-goes-on", results.waitFor(44, result, 30) && (gone == 0 || wine));
                ask(other, 45, U"直す");
                expect("server-assist-dropped", results.waitFor(41, result, 30) &&
                                                    result.kind == RequestKind::Assist &&
                                                    result.candidates.empty(),
                       join(result.candidates));
                expect("server-assist-other", results.waitFor(45, result, 30) &&
                                                  join(result.candidates) == "直した。" && gone == 1,
                       join(result.candidates) + join(result.learned));
                ask(other, 46, U"slow");
                expect("server-assist-again", within(slow, 2));
            }
            // (Its application is gone: the model need not go on.)
            expect("server-assist-left", within(gone, 2));
            ask(backend, 47, U"slow");
            expect("server-assist-third", within(slow, 3));
            ask(backend, 48, U"");
            expect("server-assist-stopped", within(gone, 3));
            std::ofstream(config, std::ios::binary) << before << "AssistantUrl=http://example.com\r\n";
            backend.preload();
            ask(backend, 49, U"直す");
            expect("server-assist-elsewhere", results.waitFor(49, result, 30) && result.candidates.empty() &&
                                                  join(result.learned).find("AssistantUrl") != std::string::npos,
                   join(result.learned));
            std::ofstream(config, std::ios::binary) << before;
            backend.preload();
            // In English: another program does that, once there is a model. (This is none: it says so.)
            ask(backend, 50, toU32(kToEnglish));
            expect("server-translate-none", results.waitFor(50, result, 30) &&
                                                join(result.learned).starts_with("翻訳のモデルがありません"),
                   join(result.learned));
            std::ofstream(translator, std::ios::binary) << "no model";
            backend.preload();
            ask(backend, 51, toU32(kToEnglish));
            expect("server-translate", results.waitFor(51, result, 60) && result.candidates.empty() &&
                                           join(result.learned) == "翻訳のモデルを読み込めません。取得し直してください",
                   join(result.candidates) + join(result.learned));
            std::error_code error;
            std::filesystem::remove(translator, error);
        }

        // How much was written on a day is kept while that is wanted.
        {
            auto contents = [](const std::filesystem::path &path) {
                std::ifstream in(path, std::ios::binary);
                return std::string(std::istreambuf_iterator<char>(in), {});
            };
            const std::string before = contents(config);
            uint64_t asked = 50;
            auto keep = [&](bool wanted) {
                std::ofstream(config, std::ios::binary)
                    << before << (wanted ? "KeepUsage=true\r\n" : "");
                backend.preload();
                backend.submit(request(++asked, U"にほんご")); // (answered: it has read them)
                expect("server-usage-" + std::to_string(asked), results.waitFor(asked, result, 60));
            };
            auto kept = [&](const std::string &wanted) { // (without the date)
                std::string text;
                for (int i = 0; i < 100 && text != wanted; ++i) {
                    Sleep(50);
                    text = contents(usage);
                    text.erase(0, 10);
                }
                expect("server-usage-kept", text == wanted, text);
            };
            backend.setUsageEnabled(true);
            backend.noteUsage(100, 10);
            keep(true);
            backend.noteUsage(5, 1);
            backend.noteUsage(2, 0);
            keep(false); // (writes it at once)
            kept("\t7\t1\n");
            backend.noteUsage(100, 10);
            keep(true);
            backend.noteUsage(3, 1);
            backend.notePace({3, 1500, 12, 1});
            backend.notePace({4, 500, 8, 0});
            // The server ends before it wrote that.
            backend.submit(request(++asked, U"にほんご"));
            expect("server-usage-result", results.waitFor(asked, result, 30));
            runServerCommand(server, L"--shutdown");
            kept("\t10\t2\t7\t2000\t20\t1\n");
            backend.setUsageEnabled(false);
            Sleep(500);
            keep(false);
            expect("server-usage-restart", result.modelAvailable);
        }

        // All that was learned goes (the settings window asks).
        backend.record("きしゃ", "喜捨");
        {
            PipeConnection settings(connectToServer(2000));
            // (Another connection: wait until the first was read.)
            for (int i = 0; i < 100 && std::filesystem::file_size(history) == 0; ++i) {
                Sleep(50);
            }
            protocol::Message message;
            message.type = protocol::Type::ClearHistory;
            expect("server-clear-send", settings.send(message));
        }
        for (int i = 0; i < 100 && std::filesystem::file_size(history) != 0; ++i) {
            Sleep(50);
        }
        expect("server-clear-file", std::filesystem::file_size(history) == 0);
        backend.submit(request(13, U"きしゃ"));
        expect("server-clear", results.waitFor(13, result, 30) && result.learned.empty(),
               join(result.learned));
        backend.record("きしゃ", "記者");

        // The server goes away: the backend notices, starts it again and the
        // next request is answered.
        runServerCommand(server, L"--shutdown");
        Sleep(500);
        backend.submit(request(6, U"にほんご"));
        expect("server-restart-result", results.waitFor(6, result, 60), "no result after restart");
        expect("server-restart-model", result.modelAvailable);

        // The GPU is wanted: the server starts again, and converts on it or,
        // without one, on the CPU.
        auto wantGpu = [&](bool wanted) {
            std::ofstream(config, std::ios::binary)
                << "[Aster]\r\nUseGpu=" << (wanted ? "true" : "false") << "\r\n";
            const HANDLE pipe = connectToServer(2000);
            ULONG before = 0, now = 0;
            GetNamedPipeServerProcessId(pipe, &before);
            CloseHandle(pipe);
            backend.preload();
            for (int i = 0; i < 200; ++i) {
                Sleep(100);
                if (const HANDLE next = connectToServer(200)) {
                    GetNamedPipeServerProcessId(next, &now);
                    CloseHandle(next);
                    if (now != before) {
                        break;
                    }
                }
            }
            return now != before && backend.waitConnected(20000);
        };
        auto state = [&] { return readGpuState(narrow(gpuState.wstring())); };
        expect("server-gpu-off", !std::filesystem::exists(gpuState));
        expect("server-gpu-restart", wantGpu(true), "the same server");
        backend.submit(request(30, U"にほんご"));
        expect("server-gpu-result", results.waitFor(30, result, 120) && result.modelAvailable &&
                                        !result.candidates.empty() &&
                                        result.candidates[0] == "日本語",
               join(result.candidates));
        const GpuState got = state();
        std::cout << "the GPU: " << (got.kind == GpuState::Kind::Gpu ? "used, " : "not used, ")
                  << got.detail << "\n";
        expect("server-gpu-state", got.kind == GpuState::Kind::Gpu ||
                                       (got.kind == GpuState::Kind::Cpu &&
                                        (got.detail == kGpuNotFound || got.detail == kGpuFailed)),
               got.detail);
        // It went down while trying it: the next server leaves it alone.
        runServerCommand(server, L"--shutdown");
        writeGpuState(narrow(gpuState.wstring()), {GpuState::Kind::Trying, {}});
        Sleep(500);
        backend.submit(request(31, U"にほんご"));
        expect("server-gpu-crashed", results.waitFor(31, result, 60) && result.modelAvailable &&
                                         state() == GpuState{GpuState::Kind::Cpu, kGpuCrashed},
               state().detail);
        // Not wanted any more: that is forgotten.
        expect("server-gpu-off-restart", wantGpu(false), "the same server");
        backend.submit(request(32, U"にほんご"));
        expect("server-gpu-off-result", results.waitFor(32, result, 60) && result.modelAvailable);
        expect("server-gpu-forgotten", !std::filesystem::exists(gpuState));
        // The language model: with another file in its place, it converts without it.
        const auto ranker = std::filesystem::temp_directory_path() / "aster-test-ranker.gguf";
        std::ofstream(ranker, std::ios::binary) << "not a model";
        std::ofstream(config, std::ios::binary) << "[Aster]\r\nUseLanguageModel=true\r\n";
        runServerCommand(server, L"--shutdown");
        SetEnvironmentVariableW(L"ASTER_LANGUAGE_MODEL", ranker.wstring().c_str());
        Sleep(500);
        backend.submit(request(33, U"にほんご"));
        expect("server-no-ranker", results.waitFor(33, result, 60) && result.modelAvailable &&
                                       !result.candidates.empty() && result.candidates[0] == "日本語",
               join(result.candidates));
        runServerCommand(server, L"--shutdown");
        SetEnvironmentVariableW(L"ASTER_LANGUAGE_MODEL", nullptr);
        Sleep(500);
        std::error_code gone;
        std::filesystem::remove(ranker, gone);
    }
    std::wifstream check(history);
    expect("server-history-saved", check.good(), "history file not written");
    check.close();

    // No server and none can be started: the request fails instead of hanging.
    runServerCommand(server, L"--shutdown");
    {
        PipeBackend backend(L"", [&](ConversionResult r) { results.push(std::move(r)); });
        ConversionResult result;
        backend.submit(request(7, U"にほんご"));
        expect("server-unavailable", results.waitFor(7, result, 10) && !result.modelAvailable,
               "no failure result");
    }
    std::filesystem::remove(history);
    std::filesystem::remove(words);
    std::filesystem::remove(gpuState);
    std::filesystem::remove(usage);
    SetEnvironmentVariableW(L"ASTER_USAGE", nullptr);
    SetEnvironmentVariableW(L"ASTER_GPU_STATE", nullptr);
    SetEnvironmentVariableW(L"ASTER_CONFIG", nullptr);
    std::filesystem::remove(config);
    std::filesystem::remove_all(dictionaries);
}

} // namespace

// A stand-in for the Discord app on its named pipe: the presence connects,
// shakes hands and sets the activity; turned off, it closes the pipe.
void discordTests() {
    HANDLE pipe = CreateNamedPipeW(L"\\\\.\\pipe\\discord-ipc-0",
                                   PIPE_ACCESS_DUPLEX | FILE_FLAG_FIRST_PIPE_INSTANCE,
                                   PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT, 1, 4096, 4096,
                                   0, nullptr);
    if (pipe == INVALID_HANDLE_VALUE) {
        std::cout << "skipped discord: the pipe is taken (Discord is running)\n";
        return;
    }
    auto readFrame = [pipe](uint32_t &op) {
        unsigned char header[8];
        DWORD got = 0;
        if (!ReadFile(pipe, header, 8, &got, nullptr) || got != 8) {
            return std::string("<closed>");
        }
        op = header[0] | header[1] << 8 | header[2] << 16 | static_cast<uint32_t>(header[3]) << 24;
        const uint32_t length =
            header[4] | header[5] << 8 | header[6] << 16 | static_cast<uint32_t>(header[7]) << 24;
        std::string body(length, '\0');
        if (length > 0 && (!ReadFile(pipe, body.data(), length, &got, nullptr) || got != length)) {
            return std::string("<closed>");
        }
        return body;
    };
    auto writeFrame = [pipe](uint32_t op, const std::string &body) {
        std::string frame(8, '\0');
        for (int i = 0; i < 4; ++i) {
            frame[i] = static_cast<char>(op >> (8 * i));
            frame[4 + i] = static_cast<char>(body.size() >> (8 * i));
        }
        frame += body;
        DWORD written = 0;
        WriteFile(pipe, frame.data(), static_cast<DWORD>(frame.size()), &written, nullptr);
    };

    aster::UsageLog usage;
    aster::discord::Presence presence("9.9.9", usage);
    presence.configure(true, "123456");
    usage.note(10, 2);
    presence.note();
    const bool connected = ConnectNamedPipe(pipe, nullptr) || GetLastError() == ERROR_PIPE_CONNECTED;
    expect("discord-connects", connected);
    if (connected) {
        uint32_t op = 99;
        const std::string hello = readFrame(op);
        expect("discord-handshake", op == 0 && hello == "{\"v\":1,\"client_id\":\"123456\"}", hello);
        writeFrame(1, "{\"cmd\":\"DISPATCH\",\"evt\":\"READY\"}");
        const std::string set = readFrame(op);
        expect("discord-activity",
               op == 1 && set.find("今日 10 文字・2 回変換") != std::string::npos, set);
        writeFrame(1, "{\"cmd\":\"SET_ACTIVITY\",\"evt\":null}");
        presence.configure(false, "");
        expect("discord-off-closes", readFrame(op) == "<closed>");
    }
    CloseHandle(pipe);
}

// A PDF of one page that says this, in Latin letters. (A font for more would have to be in it.)
std::string pdfWith(const std::string &text) {
    const std::string page = "BT /F1 24 Tf 72 700 Td (" + text + ") Tj ET";
    const std::string objects[] = {
        "<< /Type /Catalog /Pages 2 0 R >>",
        "<< /Type /Pages /Kids [3 0 R] /Count 1 >>",
        "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 595 842] /Contents 4 0 R /Resources << /Font << /F1 5 0 R >> >> >>",
        "<< /Length " + std::to_string(page.size()) + " >>\nstream\n" + page + "\nendstream",
        "<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica /Encoding /WinAnsiEncoding >>"};
    std::string out = "%PDF-1.4\n", table;
    int number = 0;
    for (const std::string &object : objects) {
        std::string at = std::to_string(out.size());
        table += std::string(10 - at.size(), '0') + at + " 00000 n \n";
        out += std::to_string(++number) + " 0 obj\n" + object + "\nendobj\n";
    }
    const size_t where = out.size();
    return out + "xref\n0 6\n0000000000 65535 f \n" + table + "trailer\n<< /Size 6 /Root 1 0 R >>\nstartxref\n" +
           std::to_string(where) + "\n%%EOF\n";
}

// A PDF with these lines as Windows makes them, with its own printer for that (which writes to the
// file without asking). False: there is no such printer, or it takes too long.
bool printPdf(const std::filesystem::path &path, const std::vector<std::wstring> &lines) {
    enum { Printing, Printed, Failed };
    auto state = std::make_shared<std::atomic<int>>(Printing);
    std::thread([path, lines, state] { // (by itself: whatever it asks, nobody is there to answer)
        bool done = false;
        if (HDC printer = CreateDCW(L"WINSPOOL", L"Microsoft Print to PDF", nullptr, nullptr)) {
            DOCINFOW job{};
            job.cbSize = sizeof(job);
            job.lpszDocName = L"Aster";
            job.lpszOutput = path.c_str();
            if (StartDocW(printer, &job) > 0) {
                StartPage(printer);
                const int height = GetDeviceCaps(printer, LOGPIXELSY) / 6; // 12 points
                HFONT font = CreateFontW(-height, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, SHIFTJIS_CHARSET, 0, 0, 0, 0,
                                         L"MS Gothic");
                HGDIOBJ old = SelectObject(printer, font);
                for (size_t i = 0; i < lines.size(); ++i) {
                    TextOutW(printer, height * 4, static_cast<int>(i + 2) * height * 3 / 2, lines[i].c_str(),
                             static_cast<int>(lines[i].size()));
                }
                SelectObject(printer, old);
                DeleteObject(font);
                EndPage(printer);
                done = EndDoc(printer) > 0;
            }
            DeleteDC(printer);
        }
        *state = done ? Printed : Failed;
    }).detach();
    for (int i = 0; i < 200 && *state != Failed; ++i) { // (the file is written after that)
        std::error_code ec;
        const auto size = std::filesystem::file_size(path, ec);
        Sleep(100);
        if (*state == Printed && !ec && size > 0 && std::filesystem::file_size(path, ec) == size &&
            std::ofstream(path, std::ios::binary | std::ios::app)) {
            return true;
        }
    }
    return false;
}

// What the filter of Windows makes of a PDF. (It is another program's, and not on every Windows, as
// Wine has none: then this only tells.)
void pdfTests() {
    auto value = [](const std::wstring &key) {
        wchar_t found[300] = L"-";
        DWORD size = sizeof(found);
        RegGetValueW(HKEY_CLASSES_ROOT, key.c_str(), nullptr, RRF_RT_REG_SZ | RRF_RT_REG_EXPAND_SZ | RRF_NOEXPAND,
                     nullptr, found, &size);
        return std::wstring(found);
    };
    const std::wstring handler = value(L".pdf\\PersistentHandler");
    const std::wstring filter =
        value(L"CLSID\\" + handler + L"\\PersistentAddinsRegistered\\{89BCB740-6119-101A-BCB7-00DD010655AF}");
    std::cout << "note pdf filter: " << narrow(handler) << " " << narrow(filter) << " "
              << narrow(value(L"CLSID\\" + filter + L"\\InprocServer32")) << "\n";
    const bool there = filter != L"-";
    const bool initialized = SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED));
    auto tell = [](const char *which, const std::filesystem::path &path) {
        std::string text = aster::documentText(path).value_or("(cannot be read)");
        std::replace(text.begin(), text.end(), '\n', '/');
        std::cout << "note pdf, " << which << ": " << text << "\n" << std::flush;
        std::error_code ec;
        std::filesystem::remove(path, ec);
        return text;
    };
    const auto directory = std::filesystem::temp_directory_path();
    std::ofstream(directory / L"aster-test.pdf", std::ios::binary) << pdfWith("Hello from Aster");
    const std::string made = tell("made here", directory / L"aster-test.pdf");
    expect("pdf", !there || made.rfind("Hello from Aster", 0) == 0, made);
    const auto printed = directory / L"aster-test-printed.pdf";
    if (!underWine() && printPdf(printed, {L"今日はいい天気ですね。資料を送りましたので、", L"確認をお願いします。"})) {
        const std::string text = tell("printed by Windows", printed);
        expect("pdf-japanese",
               !there || text.rfind("今日はいい天気ですね。資料を送りましたので、確認をお願いします。", 0) == 0, text);
    } else {
        std::cout << "note pdf, printed by Windows: (no printer)\n";
    }
    if (initialized) {
        CoUninitialize();
    }
}

int main() {
    int argc = 0;
    LPWSTR *argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    const std::wstring server = argc > 1 ? argv[1] : L"";
    LocalFree(argv);

    settingsTests();
    heldSettingsTests();
    lineFeedTests();
    colorTests();
    discordTests();
    keptTests();
    helloTests();
    pdfTests();
    if (!server.empty()) {
        serverTests(server);
    }
    if (failures == 0) {
        std::cout << "all tests passed\n";
        return 0;
    }
    return 1;
}
