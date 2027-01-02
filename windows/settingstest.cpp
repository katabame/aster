// aster-settings-test: works the settings window and checks what it writes.
//
//   aster-settings-test [directory for screenshots]
//
// Needs aster-settings.exe next to it and a desktop. Uses files of its own,
// not the user's.

#include "backup.h"
#include "common.h"
#include "history.h"
#include "secret.h"
#include "settings/ids.h"
#include "sha256.h"
#include "synckey.h"
#include "testserver.h"
#include "textwords.h"
#include "update.h"
#include "usage.h"
#include "userdictionary.h"

#include <windows.h>
#include <commctrl.h>
#include <richedit.h>

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <iterator>
#include <mutex>
#include <string>

using namespace aster;
using namespace aster::win;

namespace {

int failures = 0;

void expect(const std::string &name, const std::string &got, const std::string &want) {
    if (got != want) {
        std::cerr << "FAIL " << name << ": got '" << got << "' want '" << want << "'\n";
        ++failures;
    } else {
        std::cout << "ok   " << name << "\n";
    }
}

std::string contents(const std::filesystem::path &path) {
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

void write(const std::filesystem::path &path, const std::string &text) {
    std::ofstream(path, std::ios::binary) << text;
}

HWND waitFor(const std::function<HWND()> &find) {
    for (int i = 0; i < 200; ++i) {
        if (HWND found = find()) {
            return found;
        }
        Sleep(50);
    }
    return nullptr;
}

HWND windowOf(const wchar_t *type, DWORD process) {
    for (HWND w = nullptr; (w = FindWindowExW(nullptr, w, type, nullptr)) != nullptr;) {
        DWORD owner = 0;
        GetWindowThreadProcessId(w, &owner);
        if (owner == process && IsWindowVisible(w)) {
            return w;
        }
    }
    return nullptr;
}

void press(HWND window, int id) { // without waiting (a dialog may open)
    PostMessageW(window, WM_COMMAND, MAKEWPARAM(id, BN_CLICKED),
                 reinterpret_cast<LPARAM>(GetDlgItem(window, id)));
}

// Closes a message box that has nothing but OK. (On Windows, but not in Wine, the number of
// that button is the one of Cancel, for the Escape key: IDOK alone does nothing.)
void dismiss(HWND box) {
    press(box, IDOK);
    PostMessageW(box, WM_CLOSE, 0, 0);
}

void setText(HWND window, int id, const wchar_t *text) {
    SendMessageW(GetDlgItem(window, id), WM_SETTEXT, 0, reinterpret_cast<LPARAM>(text));
}

// Shows the page with this name.
void showPage(HWND window, const wchar_t *name) {
    HWND pages = GetDlgItem(window, kIdPages);
    const LRESULT row = SendMessageW(pages, LB_FINDSTRINGEXACT, static_cast<WPARAM>(-1),
                                     reinterpret_cast<LPARAM>(name));
    expect("page " + narrow(name), row >= 0 ? "y" : "n", "y");
    SendMessageW(pages, LB_SETCURSEL, static_cast<WPARAM>(row), 0);
    SendMessageW(window, WM_COMMAND, MAKEWPARAM(kIdPages, LBN_SELCHANGE),
                 reinterpret_cast<LPARAM>(pages));
}

// The field with this label (a check box, or what follows its label).
HWND field(HWND window, const std::wstring &label) {
    for (int i = 0; i < 100; ++i) {
        for (const int base : {static_cast<int>(kIdFirstField), static_cast<int>(kIdFirstLabel)}) {
            HWND control = GetDlgItem(window, base + i);
            wchar_t text[200] = {};
            if (control) {
                SendMessageW(control, WM_GETTEXT, 200, reinterpret_cast<LPARAM>(text));
            }
            if (std::wstring(text).rfind(label, 0) == 0) {
                return GetDlgItem(window, kIdFirstField + i);
            }
        }
    }
    std::cerr << "FAIL no field " << narrow(label) << "\n";
    ++failures;
    return nullptr;
}

// What does not fit where it is shown: words that are cut off, and lists that can be moved
// sideways. (Two names were cut off with the font of Windows, and no one saw it in the pictures.)
std::string cutOff(HWND window) {
    struct Look {
        HDC dc = nullptr;
        std::string found{};
    };
    Look look{GetDC(window)};
    NONCLIENTMETRICSW metrics{};
    metrics.cbSize = sizeof(metrics);
    SystemParametersInfoW(SPI_GETNONCLIENTMETRICS, sizeof(metrics), &metrics, 0);
    HFONT font = CreateFontIndirectW(&metrics.lfMessageFont); // (the same: theirs is of use in their process only)
    HGDIOBJ old = SelectObject(look.dc, font);
    auto see = [](HWND child, LPARAM to) -> BOOL {
        Look &look = *reinterpret_cast<Look *>(to);
        if (!IsWindowVisible(child)) {
            return TRUE;
        }
        wchar_t type[64] = {}, text[2000] = {};
        GetClassNameW(child, type, 64);
        SendMessageW(child, WM_GETTEXT, 2000, reinterpret_cast<LPARAM>(text));
        const auto style = static_cast<DWORD>(GetWindowLongW(child, GWL_STYLE));
        RECT place{};
        GetClientRect(child, &place);
        auto cut = [&](const wchar_t *words, UINT how, LONG beside) {
            RECT needed{0, 0, place.right - beside, 0};
            DrawTextW(look.dc, words, -1, &needed, DT_CALCRECT | DT_EXPANDTABS | how);
            if (*words && (needed.right > place.right - beside || needed.bottom > place.bottom + 2)) {
                look.found += "[" + narrow(words) + "] ";
            }
        };
        if (lstrcmpiW(type, L"Static") == 0) {
            const DWORD kind = style & SS_TYPEMASK;
            if ((kind <= SS_RIGHT || kind == SS_LEFTNOWORDWRAP) && (style & SS_ELLIPSISMASK) == 0) {
                const bool one = kind == SS_LEFTNOWORDWRAP || (style & SS_CENTERIMAGE) != 0;
                cut(text, (one ? DT_SINGLELINE : DT_WORDBREAK) | (style & SS_NOPREFIX ? DT_NOPREFIX : 0), 0);
            }
        } else if (lstrcmpiW(type, L"Button") == 0) {
            const DWORD kind = style & BS_TYPEMASK;
            const bool marked = kind == BS_AUTOCHECKBOX || kind == BS_AUTORADIOBUTTON; // (by a mark in front)
            cut(text, DT_SINGLELINE, marked ? 18 : 6);
        } else if (lstrcmpiW(type, L"ComboBox") == 0 && (style & CBS_SORT) == 0) { // (not the fonts)
            for (LRESULT i = 0; i < SendMessageW(child, CB_GETCOUNT, 0, 0); ++i) {
                if (SendMessageW(child, CB_GETLBTEXTLEN, static_cast<WPARAM>(i), 0) < 2000) {
                    SendMessageW(child, CB_GETLBTEXT, static_cast<WPARAM>(i), reinterpret_cast<LPARAM>(text));
                    cut(text, DT_SINGLELINE | DT_NOPREFIX, 24);
                }
            }
        } else if (lstrcmpiW(type, WC_LISTVIEWW) == 0 && (style & WS_HSCROLL) != 0) {
            look.found += "[a list, sideways] ";
        }
        return TRUE;
    };
    EnumChildWindows(window, see, reinterpret_cast<LPARAM>(&look));
    SelectObject(look.dc, old);
    DeleteObject(font);
    ReleaseDC(window, look.dc);
    return look.found;
}

// What is over another thing in a window, or beyond its edge. (Only what is not there yet, or too
// much of it, is seen in a picture at once.)
std::string overlapping(HWND window) {
    struct Thing {
        HWND window;
        RECT place;
    };
    std::vector<Thing> things;
    auto see = [](HWND child, LPARAM to) -> BOOL {
        auto &things = *reinterpret_cast<std::vector<Thing> *>(to);
        RECT place{};
        const HWND parent = GetParent(child);
        if (IsWindowVisible(child) && (things.empty() || GetParent(things.front().window) == parent) &&
            GetWindowRect(child, &place)) {
            MapWindowPoints(nullptr, parent, reinterpret_cast<POINT *>(&place), 2);
            things.push_back({child, place});
        }
        return TRUE;
    };
    EnumChildWindows(window, see, reinterpret_cast<LPARAM>(&things));
    RECT all{};
    GetClientRect(window, &all);
    auto name = [](const Thing &thing) {
        wchar_t text[40] = {}, type[40] = {};
        SendMessageW(thing.window, WM_GETTEXT, 40, reinterpret_cast<LPARAM>(text));
        GetClassNameW(thing.window, type, 40);
        return "[" + narrow(type) + " " + narrow(text) + "]";
    };
    std::string found;
    for (size_t i = 0; i < things.size(); ++i) {
        RECT shared{};
        if (things[i].place.right > all.right + 1 || things[i].place.bottom > all.bottom + 1) {
            found += name(things[i]) + " beyond the edge ";
        }
        for (size_t k = 0; k < i; ++k) {
            if (IntersectRect(&shared, &things[i].place, &things[k].place) &&
                shared.right - shared.left > 2 && shared.bottom - shared.top > 2) {
                found += name(things[k]) + name(things[i]) + " ";
            }
        }
    }
    return found;
}

void capture(HWND window, const std::filesystem::path &path) {
    RECT rc{};
    GetClientRect(window, &rc);
    UpdateWindow(window);
    Sleep(300);
    HDC screen = GetDC(window);
    HDC memory = CreateCompatibleDC(screen);
    BITMAPINFO info{};
    info.bmiHeader.biSize = sizeof(info.bmiHeader);
    info.bmiHeader.biWidth = rc.right;
    info.bmiHeader.biHeight = -rc.bottom;
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    void *bits = nullptr;
    HBITMAP bitmap = CreateDIBSection(screen, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
    HGDIOBJ old = SelectObject(memory, bitmap);
    BitBlt(memory, 0, 0, rc.right, rc.bottom, screen, 0, 0, SRCCOPY);
    GdiFlush();
    for (LONG i = 0; i < rc.right * rc.bottom; ++i) {
        static_cast<DWORD *>(bits)[i] |= 0xff000000; // GDI leaves text transparent
    }
    BITMAPFILEHEADER header{};
    const DWORD size = static_cast<DWORD>(rc.right) * static_cast<DWORD>(rc.bottom) * 4;
    header.bfType = 0x4D42;
    header.bfOffBits = sizeof(header) + sizeof(info.bmiHeader);
    header.bfSize = header.bfOffBits + size;
    std::ofstream out(path, std::ios::binary);
    out.write(reinterpret_cast<const char *>(&header), sizeof(header));
    out.write(reinterpret_cast<const char *>(&info.bmiHeader), sizeof(info.bmiHeader));
    out.write(static_cast<const char *>(bits), size);
    SelectObject(memory, old);
    DeleteObject(bitmap);
    DeleteDC(memory);
    ReleaseDC(window, screen);

    wchar_t type[64] = {};
    GetClassNameW(window, type, 64);
    if (lstrcmpW(type, L"#32770") != 0) { // (a message box makes itself large enough)
        expect("apart " + narrow(path.stem().wstring()), overlapping(window), "");
        const std::string cut = cutOff(window), name = "fits " + narrow(path.stem().wstring());
        if (underWine()) { // (with another font)
            std::cout << (cut.empty() ? "ok   " : "note ") << name << (cut.empty() ? "" : ": " + cut) << "\n";
        } else {
            expect(name, cut, "");
        }
    }
}

struct Run {
    PROCESS_INFORMATION process{};
    HWND window = nullptr;

    explicit Run(const std::wstring &program, const std::wstring &arguments = {},
                 const wchar_t *type = kSettingsClass) {
        STARTUPINFOW si{sizeof(si)};
        std::wstring commandLine = L"\"" + program + L"\" " + arguments;
        if (CreateProcessW(program.c_str(), commandLine.data(), nullptr, nullptr, FALSE, 0,
                           nullptr, nullptr, &si, &process)) {
            window = waitFor([this, type] { return windowOf(type, process.dwProcessId); });
        }
    }
    // Waits until it has ended (after OK).
    bool ended() {
        const bool done = WaitForSingleObject(process.hProcess, 10000) == WAIT_OBJECT_0;
        if (!done) {
            TerminateProcess(process.hProcess, 1);
        }
        CloseHandle(process.hThread);
        CloseHandle(process.hProcess);
        return done;
    }
    // The message box that is open, or the window of a word.
    HWND dialog(const wchar_t *type = L"#32770") {
        return waitFor([this, type] { return windowOf(type, process.dwProcessId); });
    }
};

// As aster-server, which the settings window has look for words in texts.
int findWordsIn(const std::wstring &file) {
    auto tell = [](const std::string &lines) {
        DWORD written = 0;
        WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), lines.data(), static_cast<DWORD>(lines.size()),
                  &written, nullptr);
    };
    tell(TextWordsReport::progressLine(300));
    if (!file.ends_with(L"bad.txt")) {
        tell(TextWordsReport::fileLine({narrow(file), 5, 6}));
    }
    if (file.ends_with(L"slow.txt")) {
        Sleep(60000);
    } else if (file.ends_with(L"no data.txt")) {
        return 1;
    } else if (file.ends_with(L"words.txt")) {
        tell(TextWordsReport::wordLine({"さいとう", "齋藤", "斎藤", "齋藤さんに連絡する", 12, 5}));
        tell(TextWordsReport::wordLine({"きてい", "既定", "規定", "既定で無効", 8, 4}));
        tell(TextWordsReport::wordLine({"かわふね", "川舩", "川船", "川舩です", 1, 1}));
    } else if (file.ends_with(L"bad.txt")) {
        tell(TextWordsReport::unreadableLine(narrow(file)));
    }
    tell(TextWordsReport::endLine(file.ends_with(L"bad.txt") ? 0 : 40));
    return 0;
}

// Where the installer of a new version, which is this program, tells how it was started, and
// where it reads what it is to return.
std::filesystem::path setupFile(const wchar_t *name) {
    return std::filesystem::temp_directory_path() / L"aster-settings-test" / name;
}

int installAs(const std::wstring &commandLine) {
    write(setupFile(L"setup.txt"), narrow(commandLine));
    return std::atoi(contents(setupFile(L"setup-returns.txt")).c_str());
}

// New versions, from a server that stands in for GitHub.
void updateTests(const std::wstring &program, const std::wstring &self, const std::filesystem::path &config,
                 const std::wstring &pictures) {
    const std::string installer = contents(self);
    std::string sum;
    {
        const HANDLE file = CreateFileW(self.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
        sum = sha256Of(file);
        CloseHandle(file);
    }
    expect("sha256", std::to_string(sum.size()), "64");
    const std::string name = std::string("aster-99.0.0-windows-") + update::installerKind() + "-setup.exe";
    auto release = [](const std::string &version, const std::string &notes, const std::string &assets = "") {
        return R"({"tag_name":"v)" + version + R"(","published_at":"2026-12-26T12:00:00Z","body":")" + notes +
               R"(","assets":[)" + assets + "]}";
    };
    auto asset = [&](const std::string &digest) {
        return R"({"name":")" + name + R"(","state":"uploaded","size":)" + std::to_string(installer.size()) +
               R"(,"digest":"sha256:)" + digest + "\"}";
    };
    const std::string rest = "," + release(update::currentVersion(), "今の版の **説明**。") + "," +
                             release("0.1.0", "## 最初の版\\n\\n- `a`") + "]";
    const std::string notes = "## 新しい機能\\r\\n\\r\\n- **速い変換**: `a b` を [くわしい説明](https://example.com/a)。\\r\\n"
                              "  - その中\\r\\n\\r\\n## 変わること\\r\\n\\r\\nありません。";
    std::mutex mutex; // (the server answers on a thread of its own)
    std::string releases = "[" + release("99.0.0", notes, asset(sum)) + rest;
    TestServer::Reply file{200, installer};
    size_t asked = 0; // for the releases
    TestServer server([&](const TestServer::Request &request) -> TestServer::Reply {
        std::lock_guard lock(mutex);
        if (request.line == "GET /releases?per_page=30 HTTP/1.1") {
            ++asked;
            return {200, releases};
        }
        return request.line == "GET /v99.0.0/" + name + " HTTP/1.1" ? file : TestServer::Reply{404, "Not Found"};
    });
    auto set = [&](auto &what, const auto &to) {
        std::lock_guard lock(mutex);
        what = to;
    };
    const std::wstring updates = L"--updates " + widen(server.address());
    const std::filesystem::path directory = localDirectory() + L"\\update";
    const std::string current = update::currentVersion();
    // (When the releases were published, by the clock of this computer.)
    const std::string day =
        longDate(localDay(std::chrono::sys_days(std::chrono::year(2026) / 12 / 26) + std::chrono::hours(12)));
    auto text = [](HWND window, int id) {
        std::wstring all(4000, L'\0');
        all.resize(static_cast<size_t>(SendMessageW(GetDlgItem(window, id), WM_GETTEXT, all.size(),
                                                    reinterpret_cast<LPARAM>(all.data()))));
        return narrow(all);
    };
    // Waits for the text of the page.
    auto tells = [&](const std::string &what, HWND window, const std::string &want) {
        waitFor([&] { return text(window, kIdUpdateStatus) == want ? window : nullptr; });
        expect(what, text(window, kIdUpdateStatus), want);
    };
    auto button = [&](HWND window) {
        return text(window, kIdUpdate) + (IsWindowEnabled(GetDlgItem(window, kIdUpdate)) ? "" : " -");
    };
    auto close = [&](Run &run) {
        press(run.window, IDCANCEL);
        expect("update-closes", run.ended() ? "y" : "n", "y");
    };
    const std::string megabytes = std::to_string((installer.size() + 500'000) / 1'000'000);
    const std::string there = "新しい版 99.0.0 があります（今の版は " + current + "）。\nダウンロードは " + megabytes +
                              " MB。再起動は要りません。";
    auto plain = [](std::string all) { // (as the control has its lines)
        all.erase(std::remove(all.begin(), all.end(), '\r'), all.end());
        return all;
    };
    write(setupFile(L"setup-returns.txt"), "0");
    {
        Run run(program, updates);
        tells("update-there", run.window, there);
        expect("update-page", IsWindowVisible(GetDlgItem(run.window, kIdReleaseNotes)) ? "y" : "n", "y");
        expect("update-button", button(run.window), "99.0.0 に更新する(&U)");
        HWND list = GetDlgItem(run.window, kIdReleases);
        expect("update-releases", std::to_string(SendMessageW(list, CB_GETCOUNT, 0, 0)), "3");
        expect("update-release", text(run.window, kIdReleases), "99.0.0　" + day + "　新しい版");
        expect("update-notes", plain(text(run.window, kIdReleaseNotes)),
               "新しい機能\n速い変換: a b を くわしい説明。\nその中\n変わること\nありません。");
        // How the letters look, as the control has them: Windows and Wine differ there.
        auto looks = [&](const std::wstring &of) {
            HWND control = GetDlgItem(run.window, kIdReleaseNotes);
            std::wstring all = widen(text(run.window, kIdReleaseNotes));
            all.erase(std::remove(all.begin(), all.end(), L'\n'), all.end()); // (a paragraph ends with \r alone)
            const size_t at = all.find(of);
            if (at == std::wstring::npos) {
                return std::string("missing");
            }
            CHARFORMAT2W format{};
            format.cbSize = sizeof(format);
            void *remote = VirtualAllocEx(run.process.hProcess, nullptr, sizeof(format), MEM_COMMIT, PAGE_READWRITE);
            WriteProcessMemory(run.process.hProcess, remote, &format, sizeof(format), nullptr);
            SendMessageW(control, EM_SETSEL, at, static_cast<LPARAM>(at + of.size()));
            SendMessageW(control, EM_GETCHARFORMAT, SCF_SELECTION, reinterpret_cast<LPARAM>(remote));
            ReadProcessMemory(run.process.hProcess, remote, &format, sizeof(format), nullptr);
            VirtualFreeEx(run.process.hProcess, remote, 0, MEM_RELEASE);
            SendMessageW(control, EM_SETSEL, 0, 0);
            std::string found;
            for (const auto &[mask, name] : {std::pair<DWORD, const char *>{CFM_BOLD, "bold "},
                                             {CFM_UNDERLINE, "underlined "},
                                             {CFM_LINK, "link "}}) { // (effects have the numbers of the masks)
                found += (format.dwMask & mask) == 0 ? std::string("partly ") + name
                         : (format.dwEffects & mask) != 0 ? name
                                                          : "";
            }
            return found + narrow(format.szFaceName == std::wstring(L"Consolas") ? L"code" : L"");
        };
        expect("update-notes-link", looks(L"くわしい説明"), "underlined link ");
        expect("update-notes-bold", looks(L"速い変換"), "bold ");
        expect("update-notes-code", looks(L"a b"), "code");
        expect("update-notes-after-link", looks(L"。"), "");
        expect("update-notes-heading", looks(L"変わること"), "bold ");
        if (!pictures.empty()) {
            capture(run.window, std::filesystem::path(pictures) / "settings-updates.bmp");
        }
        SendMessageW(list, CB_SETCURSEL, 1, 0);
        SendMessageW(run.window, WM_COMMAND, MAKEWPARAM(kIdReleases, CBN_SELCHANGE), reinterpret_cast<LPARAM>(list));
        expect("update-release-now", text(run.window, kIdReleases), current + "　" + day + "　今の版");
        expect("update-notes-now", plain(text(run.window, kIdReleaseNotes)), "今の版の 説明。");
        // Fetched, checked and run; then the window of the new version is opened.
        press(run.window, kIdUpdate);
        const DWORD before = run.process.dwProcessId;
        expect("update-restarts", run.ended() ? "y" : "n", "y");
        HWND next = waitFor([&] {
            HWND found = FindWindowW(kSettingsClass, nullptr);
            DWORD process = 0;
            GetWindowThreadProcessId(found, &process);
            return found && process != before && IsWindowVisible(found) ? found : nullptr;
        });
        expect("update-next-window", next ? "y" : "n", "y");
        tells("update-next-page", next, there);
        const std::string started = contents(setupFile(L"setup.txt"));
        const size_t options = started.find(" /");
        expect("update-started", options == std::string::npos ? started : started.substr(options),
               " /SILENT /SUPPRESSMSGBOXES /NORESTART /NOCANCEL /RESTARTEXITCODE=3010");
        expect("update-started-file", started.find("\\Aster\\update\\" + name + "\"") != std::string::npos ? "y" : started, "y");
        expect("update-tidy", std::filesystem::exists(directory) ? "y" : "n", "n");
        // A second one shows the page of that which is open, and leaves.
        showPage(next, L"入力");
        set(releases, "[" + release("99.0.1", "a") + rest); // (published since it was opened)
        SendMessageW(next, kShowUpdates, 0, 0);
        expect("update-shows-page", IsWindowVisible(GetDlgItem(next, kIdUpdateStatus)) ? "y" : "n", "y");
        tells("update-looks-again", next,
              "新しい版 99.0.1 があります（今の版は " + current + "）。\nインストーラは準備中です。数分後に、もう一度確かめてください。");
        set(releases, "[" + release("99.0.0", notes, asset(sum)) + rest);
        expect("update-no-bar", IsWindowVisible(GetDlgItem(next, kIdUpdateProgress)) ? "y" : "n", "n");
        press(next, IDCANCEL);
        waitFor([&] { return IsWindow(next) ? nullptr : GetDesktopWindow(); });
    }
    {
        // Stopped on the way, and what can go wrong. (The window stays.)
        Run run(program, updates);
        tells("update-there-again", run.window, there);
        TestServer::Reply slow = file;
        slow.milliseconds = 3000;
        set(file, slow);
        press(run.window, kIdUpdate);
        waitFor([&] { return button(run.window) == "中止(&U)" ? run.window : nullptr; });
        expect("update-stop", button(run.window), "中止(&U)");
        expect("update-fetching",
               text(run.window, kIdUpdateStatus).rfind("Aster 99.0.0 をダウンロードしています… ", 0) == 0 ? "y" : "n", "y");
        HWND bar = GetDlgItem(run.window, kIdUpdateProgress);
        waitFor([&] { return SendMessageW(bar, PBM_GETPOS, 0, 0) > 200 ? bar : nullptr; });
        expect("update-bar", IsWindowVisible(bar) && SendMessageW(bar, PBM_GETPOS, 0, 0) > 200 ? "y" : "n", "y");
        if (!pictures.empty()) {
            capture(run.window, std::filesystem::path(pictures) / "settings-updating.bmp");
        }
        showPage(run.window, L"入力"); // (elsewhere meanwhile)
        expect("update-bar-elsewhere", IsWindowVisible(bar) ? "y" : "n", "n");
        Sleep(300);
        expect("update-bar-still", IsWindowVisible(bar) ? "y" : "n", "n");
        showPage(run.window, L"更新");
        press(run.window, kIdUpdate);
        tells("update-stopped", run.window, "ダウンロードを中止しました。");
        expect("update-stopped-button", button(run.window), "99.0.0 に更新する(&U)");
        expect("update-stopped-tidy", std::filesystem::exists(directory) ? "y" : "n", "n");

        TestServer::Reply cut{200, installer};
        cut.missing = 1000;
        set(file, cut);
        press(run.window, kIdUpdate);
        tells("update-cut", run.window,
              "ダウンロードできませんでした。ネットワークの接続を確かめて、もう一度試してください。");
        std::string other = installer;
        other[other.size() / 2] ^= 1;
        write(setupFile(L"setup.txt"), "not started");
        set(file, TestServer::Reply{200, other});
        press(run.window, kIdUpdate);
        tells("update-wrong", run.window,
              "ダウンロードしたファイルが GitHub にあるものと違うので、使わずに消しました。もう一度試してください。");
        expect("update-wrong-not-run", contents(setupFile(L"setup.txt")), "not started");
        set(file, TestServer::Reply{200, installer + "x"});
        press(run.window, kIdUpdate);
        waitFor([&] { return button(run.window) == "99.0.0 に更新する(&U)" ? nullptr : run.window; });
        tells("update-longer", run.window,
              "ダウンロードしたファイルが GitHub にあるものと違うので、使わずに消しました。もう一度試してください。");
        expect("update-longer-not-run", contents(setupFile(L"setup.txt")), "not started");

        set(file, TestServer::Reply{200, installer});
        write(setupFile(L"setup-returns.txt"), "2");
        press(run.window, kIdUpdate);
        tells("update-refused", run.window, "許可されなかったので、更新していません。");
        write(setupFile(L"setup-returns.txt"), "5");
        press(run.window, kIdUpdate);
        tells("update-failed", run.window,
              "インストールできませんでした（コード 5）。「ブラウザーで開く」から、これまでの方法で更新できます。");
        expect("update-failed-button", button(run.window), "99.0.0 に更新する(&U)");
        // With something that has not been saved, the window stays, too.
        SendMessageW(field(run.window, L"ライブ変換"), BM_CLICK, 0, 0);
        write(setupFile(L"setup-returns.txt"), "0");
        press(run.window, kIdUpdate);
        tells("update-unsaved", run.window,
              "更新しました。変えた設定を保存できるように、この画面はそのまま残しています。閉じて開き直すと、"
              "新しい版の画面になります。");
        expect("update-unsaved-button", button(run.window), "更新済み -");
        expect("update-tidy-again", std::filesystem::exists(directory) ? "y" : "n", "n");
        close(run);
    }
    {
        Run run(program, updates);
        tells("update-there-restart", run.window, there);
        write(setupFile(L"setup-returns.txt"), "3010");
        press(run.window, kIdUpdate);
        tells("update-restart", run.window, "更新しました。Windows を再起動すると、新しい版になります。");
        close(run);
    }
    {
        // The installer is not there yet; and nothing newer.
        set(releases, "[" + release("99.0.0", "a") + rest);
        Run run(program, updates);
        tells("update-not-ready", run.window,
              "新しい版 99.0.0 があります（今の版は " + current + "）。\nインストーラは準備中です。数分後に、もう一度確かめてください。");
        expect("update-not-ready-button", button(run.window), "GitHub で確かめる(&U)");
        set(releases, "[" + rest.substr(1));
        press(run.window, kIdUpdate);
        tells("update-newest", run.window, "Aster " + current + " は最新です。");
        set(releases, std::string(R"({"message":"API rate limit exceeded"})"));
        press(run.window, kIdUpdate);
        Sleep(500);
        expect("update-known-stays", text(run.window, kIdUpdateStatus), "Aster " + current + " は最新です。");
        close(run);
    }
    {
        // Who does not want Aster to look for new versions: only when asked to.
        const std::string saved = contents(config);
        write(config, saved + "CheckForUpdates=false\r\n");
        size_t before = 0;
        {
            std::lock_guard lock(mutex);
            before = asked;
        }
        Run run(program, updates);
        Sleep(500);
        expect("update-off", text(run.window, kIdUpdateStatus) + " " + button(run.window),
               "今の版は " + current + " です。 GitHub で確かめる(&U)");
        {
            std::lock_guard lock(mutex);
            expect("update-off-asked", std::to_string(asked - before), "0");
        }
        press(run.window, kIdUpdate);
        tells("update-not-reached", run.window,
              "今の版は " + current + " です。\nGitHub に問い合わせられませんでした。ネットワークの接続を確かめて、もう一度試してください。");
        set(releases, "[" + release("99.0.0", notes, asset(sum)) + rest);
        press(run.window, kIdUpdate);
        tells("update-reached", run.window, there);
        close(run);
        write(config, saved);
    }
    {
        // Only a server on this computer can be named.
        STARTUPINFOW si{sizeof(si)};
        PROCESS_INFORMATION started{};
        std::wstring commandLine = L"\"" + program + L"\" --updates http://example.com:80";
        DWORD code = 0;
        if (CreateProcessW(program.c_str(), commandLine.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si,
                           &started)) {
            WaitForSingleObject(started.hProcess, 10000);
            GetExitCodeProcess(started.hProcess, &code);
            CloseHandle(started.hThread);
            CloseHandle(started.hProcess);
        }
        expect("update-elsewhere", std::to_string(code), "2");
    }
}

} // namespace

int wmain(int argc, wchar_t **argv) {
    if (argc >= 2 && std::wstring(argv[1]) == L"/SILENT") {
        return installAs(GetCommandLineW());
    }
    if (argc == 3 && std::wstring(argv[1]) == L"--learn-from") {
        return findWordsIn(argv[2]);
    }
    if (GetEnvironmentVariableW(L"ASTER_EDITOR", nullptr, 0) > 0 && argc == 2) {
        // As the text editor that the settings window opens: the file is read.
        const std::filesystem::path path(argv[1]);
        write(path.parent_path() / "opened.txt", contents(path));
        return 0;
    }
    const std::filesystem::path dir = std::filesystem::temp_directory_path() / "aster-settings-test";
    std::filesystem::remove_all(dir);
    std::filesystem::create_directories(dir);
    const auto config = dir / "config.ini", words = dir / "words.tsv", history = dir / "history.tsv",
               blocked = dir / "blocked.tsv";
    SetEnvironmentVariableW(L"ASTER_INSTANCE",
                            (L"settingstest" + std::to_wstring(GetCurrentProcessId())).c_str());
    SetEnvironmentVariableW(L"ASTER_CONFIG", config.wstring().c_str());
    SetEnvironmentVariableW(L"ASTER_USER_DICTIONARY", words.wstring().c_str());
    SetEnvironmentVariableW(L"ASTER_HISTORY", history.wstring().c_str());
    {
        const auto spellings = std::filesystem::path(ASTER_SOURCE_DIR) / "data" / "notation.tsv";
        SetEnvironmentVariableW(L"ASTER_NOTATION",
                                std::filesystem::absolute(spellings).wstring().c_str());
    }
    SetEnvironmentVariableW(L"ASTER_BLOCKED", blocked.wstring().c_str());
    const auto romaji = dir / "romaji.tsv";
    SetEnvironmentVariableW(L"ASTER_ROMAJI", romaji.wstring().c_str());
    SetEnvironmentVariableW(
        L"ASTER_AZIK",
        std::filesystem::absolute(std::filesystem::path(ASTER_SOURCE_DIR) / "data" / "romaji-azik.tsv")
            .wstring()
            .c_str());
    const auto chords = dir / "chords.txt", opened = dir / "opened.txt",
               standardChords = std::filesystem::absolute(std::filesystem::path(ASTER_SOURCE_DIR) /
                                                          "data" / "chords-standard.tsv");
    SetEnvironmentVariableW(L"ASTER_OWN_CHORDS", chords.wstring().c_str());
    const auto ownNotation = chords.parent_path() / L"own-notation.tsv";
    std::error_code gone;
    std::filesystem::remove(ownNotation, gone);
    SetEnvironmentVariableW(L"ASTER_OWN_NOTATION", ownNotation.wstring().c_str());
    const auto ownLayout = chords.parent_path() / L"layout.txt", layoutFile = chords.parent_path() / L"layout.yab";
    std::filesystem::remove(ownLayout, gone);
    SetEnvironmentVariableW(L"ASTER_OWN_LAYOUT", ownLayout.wstring().c_str());
    SetEnvironmentVariableW(L"ASTER_LAYOUT_FILE", layoutFile.wstring().c_str());
    SetEnvironmentVariableW(L"ASTER_CHORDS", standardChords.wstring().c_str());
    wchar_t self[MAX_PATH] = {};
    GetModuleFileNameW(nullptr, self, MAX_PATH);
    const auto gpu = dir / "gpu-state.txt";
    SetEnvironmentVariableW(L"ASTER_GPU_STATE", gpu.wstring().c_str());
    write(config, "; my settings\r\n[Aster]\r\nProfile=山田\r\nFuture=1\r\nEnableEmoji=false\r\n"
                  "NumCandidates=8\r\nKeyCommit=Return\r\n");
    write(words, "# mine\nあすた\tAster\t固有名詞\tIME\nとうきょう\t東京\t地名\nやめる\t辞める\t抑制単語\n");
    write(history, "にほんご\t日本語\nきょう\t今日\n");
    write(blocked, "ねこ\t🐈\n\t嘔吐\n");
    const auto usage = dir / "usage.tsv";
    SetEnvironmentVariableW(L"ASTER_USAGE", usage.wstring().c_str());
    std::vector<UsageDay> days; // (some without anything)
    for (int ago = 40; ago >= 0; --ago) {
        if (ago % 7 != 3) {
            const auto characters = static_cast<uint64_t>(ago == 12 ? 6543 : 400 + ago * 731 % 3000);
            days.push_back({localToday() - std::chrono::days(ago), characters,
                            static_cast<uint64_t>(20 + ago),
                            {characters, characters * static_cast<uint64_t>(600 - ago * 97 % 200),
                             characters * 4, characters / 5}});
        }
    }
    write(usage, usageText(days));

    const std::wstring program = moduleDirectory(reinterpret_cast<const void *>(&expect)) +
                                 L"\\aster-settings.exe";
    {
        // Nothing changed: the file stays as it is.
        const std::string before = contents(config);
        Run run(program);
        if (!run.window) {
            std::cerr << "FAIL the settings window did not open\n";
            return 1;
        }
        {
            // A label has the background of the page around it.
            HWND label = GetDlgItem(run.window, kIdFirstLabel);
            RECT rc{};
            GetWindowRect(label, &rc);
            MapWindowPoints(nullptr, run.window, reinterpret_cast<POINT *>(&rc), 2);
            Sleep(500);
            HDC dc = GetDC(run.window);
            const COLORREF inside = GetPixel(dc, rc.right - 3, rc.bottom - 3);
            const COLORREF around = GetPixel(dc, rc.right + 3, rc.bottom - 3);
            ReleaseDC(run.window, dc);
            expect("label-background", std::to_string(inside), std::to_string(around));
        }
        if (argc > 1) {
            HWND pages = GetDlgItem(run.window, kIdPages);
            for (int page = 0; page < static_cast<int>(SendMessageW(pages, LB_GETCOUNT, 0, 0));
                 ++page) {
                if (page == SendMessageW(pages, LB_FINDSTRINGEXACT, static_cast<WPARAM>(-1),
                                         reinterpret_cast<LPARAM>(L"更新"))) {
                    continue; // (it would ask GitHub: see updateTests)
                }
                SendMessageW(pages, LB_SETCURSEL, static_cast<WPARAM>(page), 0);
                SendMessageW(run.window, WM_COMMAND, MAKEWPARAM(kIdPages, LBN_SELCHANGE),
                             reinterpret_cast<LPARAM>(pages));
                capture(run.window, std::filesystem::path(argv[1]) /
                                        ("settings-" + std::to_string(page) + ".bmp"));
            }
        }
        press(run.window, IDOK);
        expect("ok-closes", run.ended() ? "y" : "n", "y");
        expect("unchanged", contents(config), before);
    }
    {
        Run run(program);
        SendMessageW(field(run.window, L"絵文字を候補に出す"), BM_CLICK, 0, 0);
        SendMessageW(field(run.window, L"ライブ変換"), BM_CLICK, 0, 0);
        SendMessageW(field(run.window, L"入力方式"), CB_SETCURSEL, 1, 0);
        SendMessageW(field(run.window, L"ローマ字表"), WM_SETTEXT, 0,
                     reinterpret_cast<LPARAM>(L"AZIK"));
        // A number out of range is told about, and nothing is written.
        HWND number = field(run.window, L"モデルが出す候補の数");
        SendMessageW(number, WM_SETTEXT, 0, reinterpret_cast<LPARAM>(L"99"));
        const std::string before = contents(config);
        press(run.window, kIdApply);
        HWND box = run.dialog();
        expect("out-of-range", box ? "told" : "", "told");
        if (box) {
            dismiss(box);
        }
        waitFor([&] { return IsWindowEnabled(run.window) ? run.window : nullptr; });
        expect("out-of-range-unchanged", contents(config), before);
        SendMessageW(number, WM_SETTEXT, 0, reinterpret_cast<LPARAM>(L"5"));
        // So is a color that is none.
        setText(run.window, GetDlgCtrlID(field(run.window, L"背景")), L"blue");
        press(run.window, kIdApply);
        box = run.dialog();
        expect("bad-color", box ? "told" : "", "told");
        if (box) {
            dismiss(box);
        }
        waitFor([&] { return IsWindowEnabled(run.window) ? run.window : nullptr; });
        expect("bad-color-unchanged", contents(config), before);
        // (The button puts back what was chosen until then.)
        setText(run.window, GetDlgCtrlID(field(run.window, L"枠")), L"#123456");
        SendMessageW(GetDlgItem(run.window, kIdColorReset), BM_CLICK, 0, 0);
        // And a setting that no application has of its own.
        const int apps = GetDlgCtrlID(field(run.window, L"アプリごとの設定"));
        auto refused = [&] { // what is told about it, up to the first が or は
            press(run.window, kIdApply);
            box = run.dialog();
            std::string told;
            if (box) {
                wchar_t text[500] = {};
                SendMessageW(GetDlgItem(box, 0xFFFF), WM_GETTEXT, 500, reinterpret_cast<LPARAM>(text));
                told = narrow(text);
                dismiss(box);
            }
            waitFor([&] { return IsWindowEnabled(run.window) ? run.window : nullptr; });
            return told.substr(0, std::min(told.find("が"), told.find("は")));
        };
        setText(run.window, apps, L"notepad.exe = LiveConversion=false, PageSize=5");
        expect("bad-app-setting", refused(), "「PageSize=5」");
        expect("bad-app-setting-unchanged", contents(config), before);
        // No text goes to another computer.
        const int url = GetDlgCtrlID(field(run.window, L"LLM のサーバー"));
        setText(run.window, url, L"http://example.com:11434");
        expect("bad-assistant", refused(), "「http://example.com:11434」");
        expect("bad-assistant-unchanged", contents(config), before);
        setText(run.window, url, L"localhost:11434");
        const int model = GetDlgCtrlID(field(run.window, L"LLM のモデルの名前"));
        setText(run.window, model, L"glm-4.6:cloud");
        expect("bad-assistant-model", refused(), "「glm-4.6:cloud」");
        setText(run.window, model, L"");
        setText(run.window, apps, L"notepad.exe = LiveConversion=false, Punctuation=，．");
        SendMessageW(field(run.window, L"配色"), CB_SETCURSEL, 2, 0);
        setText(run.window, GetDlgCtrlID(field(run.window, L"選んでいる候補の背景")), L"0a3c78");
        if (argc > 1) {
            showPage(run.window, L"候補ウィンドウ");
            InvalidateRect(run.window, nullptr, TRUE);
            capture(run.window, std::filesystem::path(argv[1]) / "settings-colors.bmp");
        }
        // The spellings: chosen in the list, written in the field.
        setText(run.window, GetDlgCtrlID(field(run.window, L"先に出す表記")), L"いい、できる");
        HWND spellings = GetDlgItem(run.window, kIdNotationList);
        {
            LVITEMW state{};
            state.stateMask = state.state = LVIS_SELECTED | LVIS_FOCUSED;
            void *remote = VirtualAllocEx(run.process.hProcess, nullptr, sizeof(state), MEM_COMMIT,
                                          PAGE_READWRITE);
            WriteProcessMemory(run.process.hProcess, remote, &state, sizeof(state), nullptr);
            SendMessageW(spellings, LVM_SETITEMSTATE, 0, reinterpret_cast<LPARAM>(remote));
        }
        HWND forms = GetDlgItem(run.window, kIdNotationForm);
        SendMessageW(forms, CB_SETCURSEL, 1, 0); // ください
        SendMessageW(run.window, WM_COMMAND, MAKEWPARAM(kIdNotationForm, CBN_SELCHANGE),
                     reinterpret_cast<LPARAM>(forms));
        if (argc > 1) {
            showPage(run.window, L"表記");
            capture(run.window, std::filesystem::path(argv[1]) / "settings-notation.bmp");
        }
        // The key of an action (the fourth row: 変換).
        LVITEMW state{};
        state.stateMask = state.state = LVIS_SELECTED | LVIS_FOCUSED;
        void *remote = VirtualAllocEx(run.process.hProcess, nullptr, sizeof(state), MEM_COMMIT,
                                      PAGE_READWRITE);
        WriteProcessMemory(run.process.hProcess, remote, &state, sizeof(state), nullptr);
        SendMessageW(GetDlgItem(run.window, kIdKeyList), LVM_SETITEMSTATE, 3,
                     reinterpret_cast<LPARAM>(remote));
        setText(run.window, kIdKeyEdit, L"space Control+k");
        // (Not assigned by its button: OK takes it too.)
        press(run.window, IDOK);
        expect("save-closes", run.ended() ? "y" : "n", "y");
        expect("saved", contents(config),
               "; my settings\r\n[Aster]\r\nProfile=山田\r\nFuture=1\r\n"
               "NumCandidates=5\r\nKeyCommit=Return\r\n"
               "AppSettings=notepad.exe = LiveConversion=false, Punctuation=，．\r\n"
               "AssistantUrl=localhost:11434\r\n"
               "ColorScheme=dark\r\n"
               "ColorSelected=#0A3C78\r\nKanaInput=true\r\n"
               "KeyConvert=space Control+k\r\nLiveConversion=true\r\n"
               "Notation=ください, できる, いい\r\nRomajiTable=azik\r\n");
    }
    {
        // The field to try the settings in, and the guide, which saves what was chosen there.
        const std::string kept = contents(config);
        write(config, "[Aster]\r\nProfile=me\r\n");
        Run run(program);
        const auto textOf = [](HWND hwnd) {
            std::wstring text(300, L'\0');
            text.resize(static_cast<size_t>(SendMessageW(hwnd, WM_GETTEXT, text.size(), reinterpret_cast<LPARAM>(text.data()))));
            return narrow(text);
        };
        const auto type = [](HWND to, const char *keys) {
            for (const char *key = keys; *key; ++key) {
                const WPARAM vk = static_cast<WPARAM>(*key);
                const LPARAM scan = static_cast<LPARAM>(MapVirtualKeyW(static_cast<UINT>(vk), MAPVK_VK_TO_VSC)) << 16;
                SendMessageW(to, WM_KEYDOWN, vk, 1 | scan);
                SendMessageW(to, WM_KEYUP, vk, static_cast<LPARAM>(0xC0000001u) | scan);
            }
        };
        HWND commands = field(run.window, L"行の先頭の /");
        HWND trial = GetDlgItem(run.window, kIdTrial);
        type(trial, "KANA");
        expect("trial", textOf(trial), "かな");
        if (argc >= 2) {
            capture(run.window, std::filesystem::path(argv[1]) / "settings-trial.bmp");
        }
        // (What is changed in the window, and not saved, stays there.)
        // (SetWindowTextW does not reach the field of another program.)
        SendMessageW(commands, WM_SETTEXT, 0, reinterpret_cast<LPARAM>(L"none"));
        PostMessageW(GetDlgItem(run.window, kIdGuide), BM_CLICK, 0, 0);
        HWND guide = run.dialog(kGuideClass);
        const auto click = [guide](int id) { SendMessageW(GetDlgItem(guide, id), BM_CLICK, 0, 0); };
        expect("guide-chosen", SendMessageW(GetDlgItem(guide, kIdGuideOption), BM_GETCHECK, 0, 0) == BST_CHECKED ? "y" : "n", "y");
        click(kIdGuideOption + 2); // かな入力
        type(GetDlgItem(guide, kIdGuideTrial), "T");
        expect("guide-trial", textOf(GetDlgItem(guide, kIdGuideTrial)), "か");
        if (argc >= 2) {
            capture(guide, std::filesystem::path(argv[1]) / "settings-guide.bmp");
        }
        for (int i = 0; i < 3; ++i) {
            click(kIdGuideNext);
        }
        click(kIdGuideOption + 1); // numbers
        click(kIdGuideNext);
        click(kIdGuideOption + 2); // the keys of ATOK
        click(kIdGuideNext);
        expect("guide-not-saved", contents(config).find("KanaInput") == std::string::npos ? "y" : "n", "y");
        PostMessageW(GetDlgItem(guide, kIdGuideNext), BM_CLICK, 0, 0);
        expect("guide-saved", waitFor([&] {
                   const std::string now = contents(config);
                   return now.find("KanaInput=true") != std::string::npos &&
                          now.find("NumberStyle=arabic") != std::string::npos && now.find("Profile=me") != std::string::npos &&
                                  now.find("KeyShrink=Left Control+k Control+Shift+Left\r\n") != std::string::npos ? run.window : nullptr;
               }) ? "y" : contents(config), "y");
        expect("guide-others", textOf(commands), "none");
        // The same from the page of the keys, where what would change is shown first.
        showPage(run.window, L"キー");
        for (const int which : {1, 0}) {
            PostMessageW(run.window, WM_COMMAND, MAKEWPARAM(kIdKeyPreset, BN_CLICKED), 0);
            HWND window = run.dialog(kKeyPresetClass);
            expect("preset-window", window ? "y" : "n", "y");
            HWND list = GetDlgItem(window, kIdKeyPresetList);
            expect("preset-used", std::to_string(SendMessageW(GetDlgItem(window, kIdKeyPresetOption + (which == 1 ? 2 : 1)), BM_GETCHECK, 0, 0)) +
                                      std::to_string(SendMessageW(list, LVM_GETITEMCOUNT, 0, 0)) + (IsWindowEnabled(GetDlgItem(window, IDOK)) ? "y" : "n"), "10n");
            SendMessageW(GetDlgItem(window, kIdKeyPresetOption + which), BM_CLICK, 0, 0);
            expect("preset-changes", SendMessageW(list, LVM_GETITEMCOUNT, 0, 0) > 15 && IsWindowEnabled(GetDlgItem(window, IDOK)) ? "y" : "n", "y");
            if (argc >= 2 && which == 1) {
                capture(window, std::filesystem::path(argv[1]) / "settings-keypreset.bmp");
            }
            press(window, IDOK);
            waitFor([&] { return IsWindowEnabled(run.window) ? run.window : nullptr; });
        }
        PostMessageW(run.window, WM_CLOSE, 0, 0);
        run.ended();
        // (The field started the server, which would take in what the windows below leave for it.)
        std::wstring command = L"\"" + moduleDirectory(reinterpret_cast<const void *>(&expect)) +
                               L"\\aster-server.exe\" --shutdown";
        STARTUPINFOW si{};
        si.cb = sizeof(si);
        PROCESS_INFORMATION pi{};
        if (CreateProcessW(nullptr, command.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) {
            WaitForSingleObject(pi.hProcess, 20000);
            CloseHandle(pi.hProcess);
            CloseHandle(pi.hThread);
        }
        write(config, kept);
    }
    {
        // A kanji that is written with the mouse (大), and the one that is chosen.
        const auto data = std::filesystem::absolute(std::filesystem::path(ASTER_SOURCE_DIR) / "data");
        SetEnvironmentVariableW(L"ASTER_STROKES", (data / "strokes.tsv").wstring().c_str());
        SetEnvironmentVariableW(L"ASTER_KANJI_PARTS", (data / "kanji-parts.tsv").wstring().c_str());
        Run run(program, L"--handwriting", kHandwritingClass);
        HWND area = GetDlgItem(run.window, kIdWriting), found = GetDlgItem(run.window, kIdWritingFound);
        auto stroke = [area](std::vector<POINT> points) {
            SendMessageW(area, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(points[0].x, points[0].y));
            for (const POINT &p : points) {
                SendMessageW(area, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(p.x, p.y));
            }
            SendMessageW(area, WM_LBUTTONUP, 0, MAKELPARAM(points.back().x, points.back().y));
        };
        stroke({{40, 100}, {200, 96}});
        stroke({{120, 30}, {118, 100}, {90, 160}, {40, 200}});
        stroke({{122, 102}, {150, 160}, {205, 205}});
        std::wstring three;
        for (WPARAM row = 0; row < 3; ++row) {
            std::wstring text(static_cast<size_t>(std::max<LRESULT>(SendMessageW(found, LB_GETTEXTLEN, row, 0), 0)), L'\0');
            SendMessageW(found, LB_GETTEXT, row, reinterpret_cast<LPARAM>(text.data()));
            three += text.substr(0, 1);
        }
        expect("handwriting", three.find(L"大") != std::wstring::npos ? "y" : narrow(three), "y");
        if (argc >= 2) {
            capture(run.window, std::filesystem::path(argv[1]) / "settings-handwriting.bmp");
        }
        SendMessageW(found, LB_SETCURSEL, 0, 0);
        SendMessageW(run.window, WM_COMMAND, MAKEWPARAM(kIdWritingFound, LBN_SELCHANGE), reinterpret_cast<LPARAM>(found));
        std::wstring status(200, L'\0');
        SendMessageW(GetDlgItem(run.window, kIdWritingStatus), WM_GETTEXT, status.size(), reinterpret_cast<LPARAM>(status.data()));
        expect("handwriting-copied", narrow(status.substr(1, 1)), narrow(three.substr(0, 1)));
        PostMessageW(run.window, WM_CLOSE, 0, 0);
        expect("handwriting-closed", run.ended() ? "y" : "n", "y");
    }
    {
        // The times of keys pressed together, from what is typed.
        Run run(program);
        PostMessageW(GetDlgItem(run.window, kIdFitChords), BM_CLICK, 0, 0);
        HWND timing = run.dialog(L"AsterChordTiming");
        HWND typed = GetDlgItem(timing, kIdTimingTyped);
        auto read = [timing](int id) {
            std::wstring text(200, L'\0');
            text.resize(static_cast<size_t>(SendMessageW(GetDlgItem(timing, id), WM_GETTEXT, text.size(), reinterpret_cast<LPARAM>(text.data()))));
            return narrow(text);
        };
        const std::string first = read(kIdTimingSentence);
        for (const WPARAM key : {WPARAM{'K'}, WPARAM{'A'}}) SendMessageW(typed, WM_KEYDOWN, key, 1);
        for (const WPARAM key : {WPARAM{'K'}, WPARAM{'A'}}) SendMessageW(typed, WM_KEYUP, key, 0xC0000001);
        expect("timing-typed", read(kIdTimingTyped), "か");
        if (argc >= 2) {
            capture(timing, std::filesystem::path(argv[1]) / "settings-timing.bmp");
        }
        SendMessageW(typed, WM_KEYDOWN, VK_RETURN, 1);
        expect("timing-next", read(kIdTimingSentence) != first && read(kIdTimingTyped).empty() ? "y" : "n", "y");
        expect("timing-not-yet", IsWindowEnabled(GetDlgItem(timing, kIdTimingUse)) ? "y" : "n", "n");
        SendMessageW(timing, WM_COMMAND, IDCANCEL, 0);
        PostMessageW(run.window, WM_CLOSE, 0, 0);
        run.ended();
    }
    {
        // Searching: what is found is listed, and Enter goes to it.
        Run run(program);
        auto rows = [&] {
            return std::to_string(SendMessageW(GetDlgItem(run.window, kIdFound), LVM_GETITEMCOUNT, 0, 0)) +
                   (IsWindowVisible(GetDlgItem(run.window, kIdFound)) ? "" : " hidden");
        };
        setText(run.window, kIdSearch, L"らいぶ");
        expect("search", rows(), "4");
        setText(run.window, kIdSearch, L"commitonperiod");
        expect("search-name", rows(), "1");
        setText(run.window, kIdSearch, L"そんな設定はない");
        expect("search-none", rows(), "0");
        setText(run.window, kIdSearch, L"にゅうりょくほうしき かな入力");
        expect("search-reading", rows(), "0"); // (not by how it is read)
        setText(run.window, kIdSearch, L"入力方式 カナ入力");
        expect("search-choice", rows(), "1");
        setText(run.window, kIdSearch, L"かな");
        if (argc > 1) {
            capture(run.window, std::filesystem::path(argv[1]) / "settings-search.bmp");
        }
        setText(run.window, kIdSearch, L"");
        expect("search-empty", rows(), "0 hidden");
        expect("search-back", IsWindowVisible(field(run.window, L"入力方式")) ? "y" : "n", "y");
        setText(run.window, kIdSearch, L"文字の大きさ");
        HWND list = GetDlgItem(run.window, kIdFound);
        const DWORD here = GetCurrentThreadId(),
                    there = GetWindowThreadProcessId(run.window, nullptr);
        AttachThreadInput(here, there, TRUE);
        SetFocus(list);
        AttachThreadInput(here, there, FALSE);
        SendMessageW(run.window, WM_COMMAND, IDOK, 0);
        HWND size = field(run.window, L"文字の大きさ");
        expect("search-goes", IsWindowVisible(size) && !IsWindowVisible(list) ? "y" : "n", "y");
        setText(run.window, GetDlgCtrlID(size), L"24");
        if (argc > 1) {
            capture(run.window, std::filesystem::path(argv[1]) / "settings-font.bmp");
        }
        press(run.window, IDCANCEL);
        expect("search-closes", run.ended() ? "y" : "n", "y");
    }
    {
        // What became of the GPU is told, and kept up to date.
        const std::string before = contents(config);
        write(config, before + "UseGpu=true\r\n");
        write(gpu, "gpu\tRadeon Test\n");
        Run run(program);
        showPage(run.window, L"モデル");
        auto told = [&] {
            wchar_t text[300] = {};
            SendMessageW(GetDlgItem(run.window, kIdGpuStatus), WM_GETTEXT, 300,
                         reinterpret_cast<LPARAM>(text));
            return narrow(text);
        };
        expect("gpu-used", told(), "GPU で動いています: Radeon Test");
        write(gpu, "cpu\tcrashed\n");
        waitFor([&] { return told().rfind("CPU", 0) == 0 ? run.window : nullptr; });
        expect("gpu-crashed", told(),
               "CPU で動いています。GPU を使っている間に止まったためです。もう一度試すには、"
               "いったん無効にして適用し、有効に戻します。");
        if (argc > 1) {
            capture(run.window, std::filesystem::path(argv[1]) / "settings-gpu.bmp");
        }
        press(run.window, IDCANCEL);
        expect("gpu-closes", run.ended() ? "y" : "n", "y");
        write(config, before);
    }
    {
        // The user's words: a new one; then the learned history goes.
        Run run(program);
        press(run.window, kIdWordAdd);
        HWND word = run.dialog(kWordClass);
        expect("word-window", word ? "y" : "n", "y");
        setText(word, kIdReading, L"カタバメ");
        setText(word, kIdText, L"片喰");
        setText(word, kIdComment, L"花");
        if (argc > 1) {
            capture(word, std::filesystem::path(argv[1]) / "settings-word.bmp");
        }
        press(word, IDOK);
        waitFor([&] { return IsWindow(word) ? nullptr : run.window; });
        waitFor([&] { return IsWindowEnabled(run.window) ? run.window : nullptr; });
        Sleep(300);
        expect("word-added", contents(words),
               "# mine\nあすた\tAster\t固有名詞\tIME\nとうきょう\t東京\t地名\n"
               "やめる\t辞める\t抑制単語\nかたばめ\t片喰\t名詞\t花\n");
        // A candidate not to show is shown again.
        HWND list = GetDlgItem(run.window, kIdBlockedList);
        expect("blocked-listed", std::to_string(SendMessageW(list, LVM_GETITEMCOUNT, 0, 0)), "2");
        expect("blocked-unselected", IsWindowEnabled(GetDlgItem(run.window, kIdBlockedRemove)) ? "y" : "n",
               "n");
        LVITEMW state{};
        state.stateMask = state.state = LVIS_SELECTED | LVIS_FOCUSED;
        void *remote = VirtualAllocEx(run.process.hProcess, nullptr, sizeof(state), MEM_COMMIT,
                                      PAGE_READWRITE);
        WriteProcessMemory(run.process.hProcess, remote, &state, sizeof(state), nullptr);
        SendMessageW(list, LVM_SETITEMSTATE, 1, reinterpret_cast<LPARAM>(remote)); // ねこ 🐈
        press(run.window, kIdBlockedRemove);
        waitFor([&] { return SendMessageW(list, LVM_GETITEMCOUNT, 0, 0) == 1 ? run.window : nullptr; });
        const std::string left = contents(blocked);
        expect("blocked-removed",
               left.find("🐈") == std::string::npos && left.find("\t嘔吐\n") != std::string::npos
                   ? "y"
                   : "n",
               "y");
        expect("stats-listed",
               std::to_string(SendMessageW(GetDlgItem(run.window, kIdStatsList), LVM_GETITEMCOUNT, 0, 0)),
               "2");
        // What is told about the installation: nothing of the user's own.
        showPage(run.window, L"診断");
        {
            wchar_t text[8192] = {};
            SendMessageW(GetDlgItem(run.window, kIdDiagnosis), WM_GETTEXT, 8192,
                         reinterpret_cast<LPARAM>(text));
            const std::string report = narrow(text);
            const auto has = [&report](const char *what) {
                return report.find(what) != std::string::npos ? "y" : "n";
            };
            expect("diagnosis", std::string(has("Aster ")) + has("Windows 1") + has("変換モデル: ") +
                                    has("変換サーバー: ") + has("学習した候補: 読み書きできます"), "yyyyy");
            expect("diagnosis-private", std::string(has("日本語\t")) + has("嘔吐") + has("\\Users\\"), "nnn");
            if (argc > 1) {
                capture(run.window, std::filesystem::path(argv[1]) / "settings-diagnosis.bmp");
            }
        }
        showPage(run.window, L"学習");
        // Searched for, and one of them forgotten.
        list = GetDlgItem(run.window, kIdStatsList);
        SendMessageW(GetDlgItem(run.window, kIdHistoryKind), CB_SETCURSEL, 1, 0);
        SendMessageW(run.window, WM_COMMAND, MAKEWPARAM(kIdHistoryKind, CBN_SELCHANGE),
                     reinterpret_cast<LPARAM>(GetDlgItem(run.window, kIdHistoryKind)));
        press(run.window, kIdHistoryAll);
        waitFor([&] { return SendMessageW(list, LVM_GETSELECTEDCOUNT, 0, 0) == 2 ? run.window : nullptr; });
        expect("history-all", std::to_string(SendMessageW(list, LVM_GETSELECTEDCOUNT, 0, 0)), "2");
        setText(run.window, kIdHistorySearch, L"きょ");
        expect("history-searched", std::to_string(SendMessageW(list, LVM_GETITEMCOUNT, 0, 0)), "1");
        SendMessageW(list, LVM_SETITEMSTATE, 0, reinterpret_cast<LPARAM>(remote));
        press(run.window, kIdHistoryRemove);
        waitFor([&] { return SendMessageW(list, LVM_GETITEMCOUNT, 0, 0) == 0 ? run.window : nullptr; });
        setText(run.window, kIdHistorySearch, L"");
        expect("history-removed", std::to_string(SendMessageW(list, LVM_GETITEMCOUNT, 0, 0)), "1");
        press(run.window, kIdClearHistory);
        HWND box = run.dialog();
        if (box) {
            press(box, IDOK);
        }
        waitFor([&] {
            return contents(history).empty() ? run.window : nullptr;
        });
        expect("history-cleared", contents(history), "");
        waitFor([&] {
            return SendMessageW(GetDlgItem(run.window, kIdStatsList), LVM_GETITEMCOUNT, 0, 0) == 0
                       ? run.window
                       : nullptr;
        });
        expect("stats-cleared",
               std::to_string(SendMessageW(GetDlgItem(run.window, kIdStatsList), LVM_GETITEMCOUNT, 0, 0)),
               "0");
        press(run.window, IDCANCEL);
        expect("cancel-closes", run.ended() ? "y" : "n", "y");
    }
    {
        // How much was written on each day.
        Run run(program);
        auto textOf = [&](int id) {
            wchar_t text[200] = {};
            SendMessageW(GetDlgItem(run.window, id), WM_GETTEXT, 200, reinterpret_cast<LPARAM>(text));
            return narrow(text);
        };
        auto numbers = [&] {
            return textOf(kIdUsageToday) + "/" + textOf(kIdUsageTodayConversions) + "/" +
                   textOf(kIdUsageTotal) + "/" + textOf(kIdUsageTotalConversions) + "/" +
                   std::to_string(SendMessageW(GetDlgItem(run.window, kIdUsageList), LVM_GETITEMCOUNT, 0, 0));
        };
        showPage(run.window, L"入力の記録");
        uint64_t characters = 0, conversions = 0;
        for (const auto &day : lastDays(days, localToday(), 30)) {
            characters += day.characters;
            conversions += day.conversions;
        }
        expect("usage", numbers(),
               "400 文字/変換 20 回/" + groupDigits(characters) + " 文字/変換 " + groupDigits(conversions) +
                   " 回/" + std::to_string(days.size()));
        expect("usage-pace", textOf(kIdUsageTodayPace), "毎分 100 文字・打ち直し 5%");
        // Its columns are there, and each day tells its numbers under the mouse.
        HWND graph = GetDlgItem(run.window, kIdUsageGraph);
        auto columnsShown = [&] {
            UpdateWindow(graph);
            Sleep(500);
            RECT rc{};
            GetClientRect(graph, &rc);
            HDC dc = GetDC(graph);
            int columns = 0;
            bool before = false;
            for (LONG x = 0; x < rc.right; ++x) { // (just above where they stand)
                const bool now = GetPixel(dc, x, rc.bottom * 3 / 4) == RGB(0x25, 0x7d, 0xe0);
                columns += now && !before;
                before = now;
            }
            ReleaseDC(graph, dc);
            return columns;
        };
        const int columns = columnsShown();
        expect("usage-columns", columns > 10 && columns <= 30 ? "y" : std::to_string(columns), "y");
        int tips = 0; // (lists may have some of their own)
        for (HWND w = nullptr; (w = FindWindowExW(nullptr, w, TOOLTIPS_CLASSW, nullptr)) != nullptr;) {
            DWORD owner = 0;
            GetWindowThreadProcessId(w, &owner);
            tips += owner == run.process.dwProcessId && SendMessageW(w, TTM_GETTOOLCOUNT, 0, 0) == 30;
        }
        expect("usage-tips", std::to_string(tips), "1");
        // How fast it was typed, in the same graph.
        auto showMeasure = [&](int which) {
            HWND measure = GetDlgItem(run.window, kIdUsageMeasure);
            SendMessageW(measure, CB_SETCURSEL, static_cast<WPARAM>(which), 0);
            SendMessageW(run.window, WM_COMMAND, MAKEWPARAM(kIdUsageMeasure, CBN_SELCHANGE),
                         reinterpret_cast<LPARAM>(measure));
        };
        showMeasure(1);
        const int speeds = columnsShown(); // (they are all of about the same height)
        expect("usage-speeds", speeds >= columns && speeds <= 30 ? "y" : std::to_string(speeds), "y");
        if (argc > 1) {
            capture(run.window, std::filesystem::path(argv[1]) / "settings-usage-speed.bmp");
        }
        showMeasure(0);
        // It is kept from now on.
        SendMessageW(field(run.window, L"入力した文字数、変換の回数、打つ速さを"), BM_CLICK, 0, 0);
        press(run.window, kIdApply);
        waitFor([&] {
            return contents(config).find("KeepUsage=true") != std::string::npos ? run.window : nullptr;
        });
        expect("usage-kept", contents(config).find("KeepUsage=true") != std::string::npos ? "y" : "n", "y");
        // Deleted only when that is wanted.
        press(run.window, kIdUsageClear);
        HWND box = run.dialog();
        if (box) {
            press(box, IDCANCEL);
        }
        waitFor([&] { return IsWindowEnabled(run.window) ? run.window : nullptr; });
        Sleep(300);
        expect("usage-clear-not", contents(usage), usageText(days));
        press(run.window, kIdUsageClear);
        box = run.dialog();
        if (box) {
            press(box, IDOK);
        }
        waitFor([&] { return contents(usage).empty() ? run.window : nullptr; });
        waitFor([&] { return IsWindowEnabled(run.window) ? run.window : nullptr; });
        Sleep(300);
        expect("usage-cleared", contents(usage) + numbers(), "0 文字/変換 0 回/0 文字/変換 0 回/0");
        expect("usage-nothing-to-clear", IsWindowEnabled(GetDlgItem(run.window, kIdUsageClear)) ? "y" : "n", "n");
        if (argc > 1) {
            capture(run.window, std::filesystem::path(argv[1]) / "settings-usage-none.bmp");
        }
        press(run.window, IDCANCEL);
        expect("usage-closes", run.ended() ? "y" : "n", "y");
    }
    {
        // The files to share, encrypted with the passphrase of another device.
        const auto shared = dir / "shared";
        const std::string mine = narrow(history.wstring());
        std::filesystem::create_directories(shared / "other");
        const std::string other = narrow((shared / "other" / "history.tsv").wstring());
        joinSync(other, narrow(shared.wstring()), "correct horse", false, {64, 1});
        const auto key = readSyncKey(other);
        write(shared / "aster-0123456789ab.enc", *secret::encrypt("# aster-sync 1\n", *key));
        Run run(program);
        showPage(run.window, L"学習");
        auto textOf = [](HWND window, int id) {
            wchar_t text[300] = {};
            SendMessageW(GetDlgItem(window, id), WM_GETTEXT, 300, reinterpret_cast<LPARAM>(text));
            return narrow(text);
        };
        auto enabled = [&](int id) { return IsWindowEnabled(GetDlgItem(run.window, id)) ? "+" : "-"; };
        auto state = [&] { return std::string(enabled(kIdEncrypt)) + enabled(kIdStopEncrypting); };
        expect("encryption-no-folder", state(), "--");
        SendMessageW(field(run.window, L"学習とユーザー辞書をほかの端末と共有"), WM_SETTEXT, 0,
                     reinterpret_cast<LPARAM>(shared.wstring().c_str()));
        waitFor([&] { return state() == "+-" ? run.window : nullptr; });
        expect("encryption-locked", state() + textOf(run.window, kIdEncryption),
               "+-ほかの端末のファイルが暗号化されています。合言葉を入れるまで、この端末は共有しません。");
        if (argc > 1) {
            capture(run.window, std::filesystem::path(argv[1]) / "settings-encryption.bmp");
        }
        press(run.window, kIdEncrypt);
        HWND asked = run.dialog(kPassphraseClass);
        press(asked, kIdPassphraseMake);
        waitFor([&] { return textOf(asked, kIdPassphrase).size() == 24 ? asked : nullptr; });
        expect("passphrase-made", std::to_string(textOf(asked, kIdPassphrase).size()), "24");
        if (argc > 1) {
            capture(asked, std::filesystem::path(argv[1]) / "settings-passphrase.bmp");
        }
        // One that is too short, one that does not fit, and then the right one.
        setText(asked, kIdPassphrase, L"short");
        press(asked, IDOK);
        HWND box = run.dialog();
        expect("passphrase-short", box ? "y" : "n", "y");
        dismiss(box);
        waitFor([&] { return IsWindow(box) ? nullptr : asked; });
        setText(asked, kIdPassphrase, L"correct house");
        press(asked, IDOK);
        box = run.dialog();
        expect("passphrase-wrong", box ? "y" : "n", "y");
        press(box, IDNO);
        waitFor([&] { return IsWindow(box) ? nullptr : run.window; });
        asked = run.dialog(kPassphraseClass);
        setText(asked, kIdPassphrase, L"correct horse");
        press(asked, IDOK);
        waitFor([&] { return state() == "++" ? run.window : nullptr; });
        expect("encryption-on", state() + textOf(run.window, kIdEncryption),
               "++共有するファイルを暗号化しています。");
        expect("encryption-key", readSyncKey(mine) == key ? "y" : "n", "y");
        press(run.window, kIdStopEncrypting);
        press(run.dialog(), IDOK);
        waitFor([&] { return state() == "+-" ? run.window : nullptr; });
        expect("encryption-off", state() + (readSyncKey(mine) ? "?" : ""), "+-");
        press(run.window, IDCANCEL);
        expect("encryption-closes", run.ended() ? "y" : "n", "y");
        std::filesystem::remove_all(shared);
    }
    {
        // The romaji table, from AZIK to one of the user's own.
        Run run(program);
        auto closed = [&](HWND window, HWND owner) {
            waitFor([&] { return IsWindow(window) ? nullptr : owner; });
            waitFor([&] { return IsWindowEnabled(owner) ? owner : nullptr; });
        };
        auto textOf = [](HWND window, int id) {
            wchar_t text[200] = {};
            SendMessageW(GetDlgItem(window, id), WM_GETTEXT, 200, reinterpret_cast<LPARAM>(text));
            return narrow(text);
        };
        showPage(run.window, L"入力");
        const int table = GetDlgCtrlID(field(run.window, L"ローマ字表"));
        expect("romaji-azik", textOf(run.window, table), "AZIK");
        setText(run.window, table, L"標準");
        press(run.window, kIdEditRomaji);
        HWND editor = run.dialog(kRomajiClass);
        expect("romaji-window", editor ? "y" : "n", "y");
        auto addRule = [&](const wchar_t *keys, const wchar_t *kana) {
            press(editor, kIdRuleAdd);
            HWND rule = run.dialog(kRuleClass);
            setText(rule, kIdRuleKeys, keys);
            setText(rule, kIdRuleKana, kana);
            return rule;
        };
        HWND rule = addRule(L"ka", L"かい");
        if (argc > 1) {
            capture(rule, std::filesystem::path(argv[1]) / "settings-rule.bmp");
        }
        press(rule, IDOK); // there is one
        HWND box = run.dialog();
        expect("romaji-taken", box ? "told" : "", "told");
        if (box) {
            dismiss(box);
        }
        waitFor([&] { return IsWindowEnabled(rule) ? rule : nullptr; });
        setText(rule, kIdRuleKeys, L"KQ");
        press(rule, IDOK);
        closed(rule, editor);
        setText(editor, kIdRuleTry, L"kqshagakkou");
        expect("romaji-typed", textOf(editor, kIdRuleTyped), "かいしゃがっこう");
        expect("romaji-status", textOf(editor, kIdRuleStatus), "標準の表と違う規則: 1 個。");
        if (argc > 1) {
            capture(editor, std::filesystem::path(argv[1]) / "settings-romaji.bmp");
        }
        HWND list = GetDlgItem(editor, kIdRuleList);
        setText(editor, kIdRuleSearch, L"追加");
        expect("romaji-search", std::to_string(SendMessageW(list, LVM_GETITEMCOUNT, 0, 0)), "1");
        setText(editor, kIdRuleSearch, L"lye");
        LVITEMW state{};
        state.stateMask = state.state = LVIS_SELECTED | LVIS_FOCUSED;
        void *remote = VirtualAllocEx(run.process.hProcess, nullptr, sizeof(state), MEM_COMMIT,
                                      PAGE_READWRITE);
        WriteProcessMemory(run.process.hProcess, remote, &state, sizeof(state), nullptr);
        SendMessageW(list, LVM_SETITEMSTATE, 0, reinterpret_cast<LPARAM>(remote));
        SendMessageW(GetDlgItem(editor, kIdRuleRemove), BM_CLICK, 0, 0);
        expect("romaji-removed", textOf(editor, kIdRuleStatus), "標準の表と違う規則: 2 個。");
        // (It is still selected.)
        SendMessageW(GetDlgItem(editor, kIdRuleRestore), BM_CLICK, 0, 0);
        expect("romaji-put-back", textOf(editor, kIdRuleStatus), "標準の表と違う規則: 1 個。");
        expect("romaji-not-yet", std::filesystem::exists(romaji) ? "y" : "n", "n");
        press(editor, kIdRuleSave);
        closed(editor, run.window);
        expect("romaji-saved", contents(romaji), "# base: standard\nkq\tかい\n");
        expect("romaji-setting",
               contents(config).find("RomajiTable=romaji.tsv\r\n") != std::string::npos ? "y" : "n", "y");
        expect("romaji-own", textOf(run.window, table), "自分の表");
        // Closed without saving what was changed: asked.
        press(run.window, kIdEditRomaji);
        editor = run.dialog(kRomajiClass);
        rule = addRule(L"kz", L"かん");
        press(rule, IDOK);
        closed(rule, editor);
        press(editor, IDCANCEL);
        box = run.dialog();
        expect("romaji-asks", box ? "asked" : "", "asked");
        press(box, IDOK);
        closed(editor, run.window);
        expect("romaji-left", contents(romaji), "# base: standard\nkq\tかい\n");
        press(run.window, IDCANCEL);
        expect("romaji-closes", run.ended() ? "y" : "n", "y");
    }
    {
        // The table of chords: a copy of the one that comes with Aster is opened
        // in the text editor, which is this program here.
        SetEnvironmentVariableW(L"ASTER_EDITOR", self);
        Run run(program);
        SetEnvironmentVariableW(L"ASTER_EDITOR", nullptr);
        auto textOf = [&](int id) {
            wchar_t text[400] = {};
            SendMessageW(GetDlgItem(run.window, id), WM_GETTEXT, 400, reinterpret_cast<LPARAM>(text));
            return narrow(text);
        };
        auto until = [&](const std::function<bool()> &done) {
            waitFor([&] { return done() ? run.window : nullptr; });
        };
        showPage(run.window, L"入力");
        const int table = GetDlgCtrlID(field(run.window, L"同時押しの表"));
        auto choose = [&](int row) {
            SendMessageW(GetDlgItem(run.window, table), CB_SETCURSEL, static_cast<WPARAM>(row), 0);
            SendMessageW(run.window, WM_COMMAND, MAKEWPARAM(table, CBN_SELCHANGE),
                         reinterpret_cast<LPARAM>(GetDlgItem(run.window, table)));
        };
        expect("chords-none", textOf(table), "使わない");
        choose(1);
        const std::string standard = textOf(kIdChordStatus);
        expect("chords-standard", standard.find(" 組を使えます。") != std::string::npos ? "y" : standard,
               "y");
        if (argc > 1) {
            capture(run.window, std::filesystem::path(argv[1]) / "settings-chords.bmp");
        }
        press(run.window, kIdEditChords);
        HWND editor = run.dialog(kChordClass);
        expect("chords-window", editor ? "y" : "n", "y");
        auto closed = [&](HWND window, HWND owner) {
            waitFor([&] { return IsWindow(window) ? nullptr : owner; });
            waitFor([&] { return IsWindowEnabled(owner) ? owner : nullptr; });
        };
        auto textIn = [](HWND window, int id) {
            wchar_t text[400] = {};
            SendMessageW(GetDlgItem(window, id), WM_GETTEXT, 400, reinterpret_cast<LPARAM>(text));
            return narrow(text);
        };
        // One that romaji needs is refused, and told why.
        press(editor, kIdRuleAdd);
        HWND one = run.dialog(kRuleClass);
        setText(one, kIdRuleKeys, L"ky");
        setText(one, kIdRuleKana, L"きょ");
        press(one, IDOK);
        HWND told = run.dialog();
        expect("chords-refused", told ? "told" : "", "told");
        if (told) {
            dismiss(told);
        }
        waitFor([&] { return IsWindowEnabled(one) ? one : nullptr; });
        setText(one, kIdRuleKeys, L"ZX");
        setText(one, kIdRuleKana, L"ぜひとも");
        if (argc > 1) {
            capture(one, std::filesystem::path(argv[1]) / "settings-chord.bmp");
        }
        press(one, IDOK);
        closed(one, editor);
        setText(editor, kIdRuleTry, L"xz");
        expect("chords-typed", textIn(editor, kIdRuleTyped), "ぜひとも");
        if (argc > 1) {
            capture(editor, std::filesystem::path(argv[1]) / "settings-chord-table.bmp");
        }
        // Taken away again, and the table as it came is opened as a text.
        SendMessageW(GetDlgItem(editor, kIdRuleRemove), BM_CLICK, 0, 0); // (it is selected)
        expect("chords-removed", textIn(editor, kIdRuleTyped), "");
        press(editor, kIdRuleExport);
        closed(editor, run.window);
        until([&] { return contents(opened) == contents(standardChords); });
        expect("chords-copied", contents(chords) == contents(standardChords) ? "y" : "n", "y");
        expect("chords-opened", contents(opened) == contents(standardChords) ? "y" : "n", "y");
        expect("chords-own", textOf(table), "自分の表");
        expect("chords-setting",
               contents(config).find("ChordTable=chords.txt\r\n") != std::string::npos ? "y" : "n",
               "y");
        // What cannot be used is told.
        write(chords, "ds です\r\nky\tきょ\r\n");
        choose(2);
        expect("chords-status", textOf(kIdChordStatus),
               "1 組を使えます。使えない組: ky（ローマ字の音と重なるか、かなにもキーにもできないもの）");
        choose(0);
        press(run.window, IDOK);
        expect("chords-closes", run.ended() ? "y" : "n", "y");
        expect("chords-off", contents(config).find("ChordTable") == std::string::npos ? "y" : "n", "y");
    }
    {
        // The user's own ways to write words.
        Run run(program);
        showPage(run.window, L"表記");
        press(run.window, kIdOwnNotation);
        HWND editor = run.dialog(kNotationClass);
        expect("own-notation-window", editor ? "y" : "n", "y");
        press(editor, kIdRuleAdd);
        HWND one = run.dialog(kRuleClass);
        setText(one, kIdRuleKeys, L"お問い合わせ");
        setText(one, kIdRuleKana, L"お問合せ、お問い合せ");
        if (argc > 1) {
            capture(one, std::filesystem::path(argv[1]) / "settings-notation-pair.bmp");
        }
        press(one, IDOK);
        waitFor([&] { return IsWindow(one) ? nullptr : editor; });
        waitFor([&] { return IsWindowEnabled(editor) ? editor : nullptr; });
        SendMessageW(GetDlgItem(editor, kIdLongVowel), CB_SETCURSEL, 2, 0);
        SendMessageW(editor, WM_COMMAND, MAKEWPARAM(kIdLongVowel, CBN_SELCHANGE),
                     reinterpret_cast<LPARAM>(GetDlgItem(editor, kIdLongVowel)));
        if (argc > 1) {
            capture(editor, std::filesystem::path(argv[1]) / "settings-notation-own.bmp");
        }
        press(editor, kIdRuleSave);
        waitFor([&] { return IsWindow(editor) ? nullptr : run.window; });
        expect("own-notation-saved", contents(ownNotation), "＊\t＊ー\nお問い合わせ\tお問合せ\tお問い合せ\n");
        std::filesystem::remove(ownNotation, gone);
        waitFor([&] { return IsWindowEnabled(run.window) ? run.window : nullptr; });
        // All of them at once, as a kind of document has them. What has no tick stays.
        press(run.window, kIdNotationStyles);
        HWND styles = run.dialog(kNotationClass);
        expect("styles-window", styles ? "y" : "n", "y");
        HWND list = GetDlgItem(styles, kIdRuleList);
        const LRESULT official = SendMessageW(list, LVM_GETITEMCOUNT, 0, 0);
        expect("styles-official", official > 20 ? "y" : "n", "y");
        if (argc > 1) {
            capture(styles, std::filesystem::path(argv[1]) / "settings-styles.bmp");
        }
        SendMessageW(GetDlgItem(styles, kIdWritingStyle), CB_SETCURSEL, 2, 0);
        SendMessageW(styles, WM_COMMAND, MAKEWPARAM(kIdWritingStyle, CBN_SELCHANGE),
                     reinterpret_cast<LPARAM>(GetDlgItem(styles, kIdWritingStyle)));
        const LRESULT novel = SendMessageW(list, LVM_GETITEMCOUNT, 0, 0);
        expect("styles-novel", novel > 2 && novel < official ? "y" : "n", "y");
        press(styles, IDOK);
        waitFor([&] { return IsWindow(styles) ? nullptr : run.window; });
        // (The fields are changed once the window is gone.)
        HWND numbers = field(run.window, L"数の書き方");
        const auto shows = [&](LRESULT choice) {
            waitFor([&] {
                return SendMessageW(numbers, CB_GETCURSEL, 0, 0) == choice ? run.window : nullptr;
            });
            waitFor([&] { return IsWindowEnabled(run.window) ? run.window : nullptr; });
        };
        const auto saves = [&](bool kanji) {
            press(run.window, kIdApply);
            waitFor([&] {
                return (contents(config).find("NumberStyle=kanji") != std::string::npos) == kanji ? run.window
                                                                                                  : nullptr;
            });
        };
        shows(2);
        saves(true);
        expect("styles-saved",
               std::string(contents(config).find("NumberStyle=kanji") != std::string::npos ? "y" : "n") +
                   (contents(config).find("Notation=") != std::string::npos ? "y" : "n"),
               "yy");
        // And back to none.
        press(run.window, kIdNotationStyles);
        styles = run.dialog(kNotationClass);
        SendMessageW(GetDlgItem(styles, kIdWritingStyle), CB_SETCURSEL, 3, 0);
        SendMessageW(styles, WM_COMMAND, MAKEWPARAM(kIdWritingStyle, CBN_SELCHANGE),
                     reinterpret_cast<LPARAM>(GetDlgItem(styles, kIdWritingStyle)));
        press(styles, IDOK);
        waitFor([&] { return IsWindow(styles) ? nullptr : run.window; });
        shows(0);
        saves(false);
        expect("styles-none",
               std::string(contents(config).find("NumberStyle=kanji") != std::string::npos ? "y" : "n"), "n");
        press(run.window, IDCANCEL);
        expect("own-notation-closes", run.ended() ? "y" : "n", "y");
    }
    {
        // A kana layout, from a file in Shift_JIS as most of them are.
        write(layoutFile, "[\x94""z\x97\xf1""]\r\n\x96\xbc\x8f\xcc""=\x8e\x8e\x82\xb5""\r\n[\x83\x8d\x81""[\x83""}\x8e\x9a\x83""V\x83""t\x83""g\x96\xb3\x82\xb5""]\r\n\x96\xb3""\r\n\x82\xab"",\x82\xc4""\r\n<q>\r\n\x96\xb3""\r\n\x96\xb3"",\x82\xac"",s\x8d\xb6""\r\n");
        Run run(program);
        showPage(run.window, L"入力");
        if (argc > 1) {
            capture(run.window, std::filesystem::path(argv[1]) / "settings-input.bmp");
        }
        press(run.window, kIdImportLayout);
        HWND told = run.dialog();
        expect("layout-told", told ? "y" : "n", "y");
        if (told) {
            dismiss(told);
        }
        waitFor([&] { return IsWindowEnabled(run.window) ? run.window : nullptr; });
        const int layouts = GetDlgCtrlID(field(run.window, L"自分のかな配列"));
        wchar_t shown[64] = {};
        SendMessageW(GetDlgItem(run.window, layouts), WM_GETTEXT, 64, reinterpret_cast<LPARAM>(shown));
        expect("layout-shown", narrow(shown), "試し");
        expect("layout-setting", contents(config).find("KanaLayout=layout.txt\r\n") != std::string::npos ? "y" : "n", "y");
        expect("layout-copied", contents(ownLayout).find("名称=試し") != std::string::npos ? "y" : "n", "y");
        SendMessageW(GetDlgItem(run.window, layouts), CB_SETCURSEL, 0, 0);
        SendMessageW(run.window, WM_COMMAND, MAKEWPARAM(layouts, CBN_SELCHANGE),
                     reinterpret_cast<LPARAM>(GetDlgItem(run.window, layouts)));
        press(run.window, IDOK);
        expect("layout-closes", run.ended() ? "y" : "n", "y");
        expect("layout-off", contents(config).find("KanaLayout") == std::string::npos ? "y" : "n", "y");
        std::filesystem::remove(ownLayout, gone);
    }
    {
        // The model for English: fetched, checked, stopped, and taken away again.
        const std::filesystem::path model = chords.parent_path() / L"aster-test-translator.gguf";
        std::filesystem::remove(model, gone);
        SetEnvironmentVariableW(L"ASTER_TRANSLATOR", model.wstring().c_str());
        const std::string bytes(3'000'000, 'm');
        write(model, bytes);
        std::string sum;
        if (const HANDLE file = CreateFileW(model.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
            file != INVALID_HANDLE_VALUE) {
            sum = sha256Of(file);
            CloseHandle(file);
        }
        std::filesystem::remove(model, gone);
        std::mutex mutex;
        TestServer::Reply file{200, bytes};
        TestServer server([&](const TestServer::Request &) {
            std::lock_guard lock(mutex);
            return file;
        });
        auto serve = [&](TestServer::Reply other) {
            std::lock_guard lock(mutex);
            file = std::move(other);
        };
        SetEnvironmentVariableW(L"ASTER_TRANSLATOR_SOURCE",
                                widen(server.address() + "/model " + std::to_string(bytes.size()) + " " + sum).c_str());
        Run run(program);
        showPage(run.window, L"LLM で書き換え");
        auto text = [&](int id) {
            wchar_t shown[300] = {};
            SendMessageW(GetDlgItem(run.window, id), WM_GETTEXT, 300, reinterpret_cast<LPARAM>(shown));
            return narrow(shown);
        };
        auto tells = [&](const std::string &what, const std::string &want) {
            waitFor([&] { return text(kIdTranslatorStatus) == want ? run.window : nullptr; });
            expect(what, text(kIdTranslatorStatus) + "|" + text(kIdTranslator), want + "|" + text(kIdTranslator));
        };
        auto there = [&] {
            const bool part = std::filesystem::exists(model.wstring() + L".part");
            return std::string(contents(model) == bytes ? "y" : std::filesystem::exists(model) ? "?" : "n") + (part ? "part" : "");
        };
        tells("translator-none", "まだ取得していません（3 MB）。");
        if (argc > 1) {
            capture(run.window, std::filesystem::path(argv[1]) / "settings-assistant.bmp");
        }
        serve({404, "Not Found"});
        press(run.window, kIdTranslator);
        tells("translator-not-there", "取得できませんでした。ネットワークの接続を確かめて、もう一度試してください。");
        serve({200, std::string(3'000'000, 'n')});
        press(run.window, kIdTranslator);
        tells("translator-wrong", "取得したファイルが正しくないので、使わずに消しました。もう一度試してください。");
        serve({200, bytes + "m"});
        press(run.window, kIdTranslator);
        waitFor([&] { return text(kIdTranslator) == "取得する(&T)" ? run.window : nullptr; });
        tells("translator-too-long", "取得したファイルが正しくないので、使わずに消しました。もう一度試してください。");
        TestServer::Reply slow{200, bytes};
        slow.milliseconds = 6000;
        serve(slow);
        press(run.window, kIdTranslator);
        waitFor([&] { return text(kIdTranslatorStatus).starts_with("取得しています… 1 / 3") ? run.window : nullptr; });
        if (argc > 1) {
            capture(run.window, std::filesystem::path(argv[1]) / "settings-translator.bmp");
        }
        expect("translator-fetching", text(kIdTranslator) + there(), "中止(&T)npart");
        press(run.window, kIdTranslator);
        tells("translator-stopped", "中止しました。");
        expect("translator-nothing-left", there(), "n");
        serve({200, bytes});
        press(run.window, kIdTranslator);
        tells("translator-fetched", "取得済みです（3 MB）。");
        expect("translator-there", there() + text(kIdTranslator), "y削除(&T)...");
        PostMessageW(run.window, WM_COMMAND, MAKEWPARAM(kIdTranslator, BN_CLICKED), 0);
        HWND asks = run.dialog();
        expect("translator-asks", asks ? "y" : "n", "y");
        if (asks) {
            PostMessageW(asks, WM_COMMAND, IDOK, 0);
        }
        waitFor([&] { return IsWindowEnabled(run.window) ? run.window : nullptr; });
        tells("translator-removed", "まだ取得していません（3 MB）。");
        expect("translator-gone", there(), "n");
        // Another one: its terms are to be agreed to first.
        HWND models = GetDlgItem(run.window, kIdTranslatorModel);
        expect("translator-models", std::to_string(SendMessageW(models, CB_GETCOUNT, 0, 0)) + "," +
                                        std::to_string(SendMessageW(models, CB_GETCURSEL, 0, 0)), "3,0");
        SendMessageW(models, CB_SETCURSEL, 2, 0);
        SendMessageW(run.window, WM_COMMAND, MAKEWPARAM(kIdTranslatorModel, CBN_SELCHANGE), reinterpret_cast<LPARAM>(models));
        if (argc > 1) {
            capture(run.window, std::filesystem::path(argv[1]) / "settings-translators.bmp");
        }
        for (const int answer : {IDCANCEL, IDOK}) {
            PostMessageW(run.window, WM_COMMAND, MAKEWPARAM(kIdTranslator, BN_CLICKED), 0);
            HWND terms = run.dialog();
            expect("translator-terms", terms ? "y" : "n", "y");
            if (terms) {
                if (argc > 1 && answer == IDOK) {
                    capture(terms, std::filesystem::path(argv[1]) / "settings-translator-terms.bmp");
                }
                PostMessageW(terms, WM_COMMAND, answer, 0);
            }
            waitFor([&] { return IsWindowEnabled(run.window) ? run.window : nullptr; });
            tells("translator-terms-" + std::to_string(answer),
                  answer == IDOK ? "取得済みです（3 MB）。" : "まだ取得していません（3 MB）。");
        }
        std::filesystem::remove(model, gone);
        // The one that ranks the candidates again is fetched beside its setting.
        const std::filesystem::path ranker = chords.parent_path() / L"aster-test-language-model.gguf";
        std::filesystem::remove(ranker, gone);
        SetEnvironmentVariableW(L"ASTER_LANGUAGE_MODEL", ranker.wstring().c_str());
        SetEnvironmentVariableW(L"ASTER_LANGUAGE_MODEL_SOURCE",
                                widen(server.address() + "/model " + std::to_string(bytes.size()) + " " + sum).c_str());
        press(run.window, IDCANCEL);
        expect("translator-closes", run.ended() ? "y" : "n", "y");
        SetEnvironmentVariableW(L"ASTER_TRANSLATOR_SOURCE", nullptr);
        Run other(program);
        showPage(other.window, L"モデル");
        auto says = [&](const std::string &what, const std::string &want, const std::string &button) {
            auto shown = [&](int id) {
                wchar_t now[300] = {};
                SendMessageW(GetDlgItem(other.window, id), WM_GETTEXT, 300, reinterpret_cast<LPARAM>(now));
                return narrow(now);
            };
            waitFor([&] { return shown(kIdLanguageModelStatus) == want ? other.window : nullptr; });
            expect(what, shown(kIdLanguageModelStatus) + "|" + shown(kIdLanguageModel), want + "|" + button);
        };
        says("language-model-none", "言語モデル: まだ取得していません（3 MB）。", "取得する(&L)");
        serve(slow);
        press(other.window, kIdLanguageModel);
        waitFor([&] {
            wchar_t now[60] = {};
            SendMessageW(GetDlgItem(other.window, kIdLanguageModelStatus), WM_GETTEXT, 60, reinterpret_cast<LPARAM>(now));
            return narrow(now).starts_with("言語モデル: 取得しています… 1 / 3") ? other.window : nullptr;
        });
        if (argc > 1) {
            capture(other.window, std::filesystem::path(argv[1]) / "settings-language-model.bmp");
        }
        press(other.window, kIdLanguageModel);
        says("language-model-stopped", "言語モデル: 中止しました。", "取得する(&L)");
        serve({200, bytes});
        press(other.window, kIdLanguageModel);
        says("language-model-fetched", "言語モデル: 取得済みです（3 MB）。", "削除(&L)...");
        expect("language-model-there", contents(ranker) == bytes ? "y" : "n", "y");
        std::filesystem::remove(ranker, gone);
        press(other.window, IDCANCEL);
        expect("language-model-closes", other.ended() ? "y" : "n", "y");
        SetEnvironmentVariableW(L"ASTER_LANGUAGE_MODEL_SOURCE", nullptr);
    }
    {
        // Words to learn in the user's texts, which this program finds here.
        SetEnvironmentVariableW(L"ASTER_SERVER", self);
        auto learnFrom = [&](const wchar_t *file, const std::function<void(Run &, HWND)> &work,
                             int button = kIdLearnFrom) {
            SetEnvironmentVariableW(L"ASTER_TEXTS", file);
            Run run(program);
            showPage(run.window, L"学習");
            press(run.window, button);
            HWND found = run.dialog(kTextWordsClass);
            expect("texts-window", found ? "y" : "n", "y");
            work(run, found);
            waitFor([&] { return IsWindowEnabled(run.window) ? run.window : nullptr; });
            press(run.window, IDCANCEL);
            expect("texts-closes", run.ended() ? "y" : "n", "y");
        };
        auto status = [](HWND window) {
            wchar_t text[400] = {};
            SendMessageW(GetDlgItem(window, kIdTextStatus), WM_GETTEXT, 400,
                         reinterpret_cast<LPARAM>(text));
            return narrow(text);
        };
        auto until = [](HWND window, const std::function<bool()> &done) {
            return waitFor([&] { return done() ? window : nullptr; }) ? "y" : "n";
        };
        const std::string before = contents(history);
        learnFrom(L"C:\\my texts\\words.txt", [&](Run &run, HWND window) {
            HWND list = GetDlgItem(window, kIdTextList), learn = GetDlgItem(window, IDOK);
            expect("texts-found",
                   until(window, [&] { return SendMessageW(list, LVM_GETITEMCOUNT, 0, 0) == 3; }), "y");
            expect("texts-status", status(window),
                   "書いてあるとおりに出ない語が 3 個ありました。読みが違うものと、覚えないものを"
                   "外してください。");
            if (argc > 1) {
                capture(window, std::filesystem::path(argv[1]) / "settings-texts.bmp");
            }
            auto checked = [&] {
                std::string rows;
                for (WPARAM row = 0; row < 3; ++row) {
                    rows += SendMessageW(list, LVM_GETITEMSTATE, row, LVIS_STATEIMAGEMASK) ==
                                    INDEXTOSTATEIMAGEMASK(2)
                                ? "1"
                                : "0";
                }
                return rows + (IsWindowEnabled(learn) ? " learn" : " -") +
                       (SendMessageW(GetDlgItem(window, kIdTextAll), BM_GETCHECK, 0, 0) ? " all" : "");
            };
            std::string states = checked();
            SendMessageW(GetDlgItem(window, kIdTextAll), BM_CLICK, 0, 0);
            states += ", " + checked();
            SendMessageW(GetDlgItem(window, kIdTextAll), BM_CLICK, 0, 0);
            LVITEMW state{};
            state.stateMask = LVIS_STATEIMAGEMASK;
            state.state = INDEXTOSTATEIMAGEMASK(1);
            void *remote = VirtualAllocEx(run.process.hProcess, nullptr, sizeof(state), MEM_COMMIT,
                                          PAGE_READWRITE);
            WriteProcessMemory(run.process.hProcess, remote, &state, sizeof(state), nullptr);
            SendMessageW(list, LVM_SETITEMSTATE, 1, reinterpret_cast<LPARAM>(remote));
            states += ", " + checked();
            expect("texts-chosen", states, "111 learn all, 000 -, 101 learn");
            press(window, IDOK);
            waitFor([&] { return IsWindow(window) ? nullptr : run.window; });
        });
        std::string learned;
        for (const auto &entry : HistoryChanges::find(narrow(history.wstring())).learned) {
            learned += entry.reading + entry.text + (entry.time > 0 ? " " : "? ");
        }
        expect("texts-learned", learned, "さいとう齋藤 かわふね川舩 ");
        // A folder: which documents were looked at is kept.
        const auto seen = history.parent_path() / L"texts-seen.tsv";
        expect("texts-seen", contents(seen), "C:\\my texts\\words.txt\t5\t6\n");
        learnFrom(L"C:\\my folder nothing.txt", [&](Run &, HWND window) {
            expect("texts-folder", until(window, [&] { return status(window).starts_with("覚える語はありませんでした。"); }), "y");
            press(window, IDCANCEL);
        }, kIdLearnFolder);
        expect("texts-folder-seen", contents(seen),
               "# folder\tC:\\my folder nothing.txt\nC:\\my folder nothing.txt\t5\t6\nC:\\my texts\\words.txt\t5\t6\n");
        expect("texts-history", contents(history) == before ? "y" : "n", "y"); // (the server writes it)
        for (const auto &[file, want] :
             {std::pair(L"nothing.txt", "覚える語はありませんでした。どの語も、今の変換で"
                                        "書いてあるとおりに出ます。"),
              std::pair(L"no data.txt", "調べられませんでした。"),
              std::pair(L"bad.txt", "日本語の文章がありません。")}) {
            learnFrom(file, [&](Run &run, HWND window) {
                expect("texts-end", until(window, [&] { return status(window) == want; }), "y");
                expect("texts-nothing", IsWindowEnabled(GetDlgItem(window, IDOK)) ? "y" : "n", "n");
                if (std::wstring(file) == L"bad.txt") { // (told which)
                    HWND box = run.dialog();
                    expect("texts-unreadable", box ? "told" : "", "told");
                    dismiss(box);
                    waitFor([&] { return IsWindowEnabled(window) ? window : nullptr; });
                }
                press(window, IDCANCEL);
            });
        }
        // Stopped: it does not wait for the program.
        learnFrom(L"slow.txt", [&](Run &, HWND window) {
            HWND progress = GetDlgItem(window, kIdTextProgress);
            expect("texts-progress",
                   until(window, [&] { return SendMessageW(progress, PBM_GETPOS, 0, 0) == 300; }), "y");
            press(window, IDCANCEL);
        });
        SetEnvironmentVariableW(L"ASTER_SERVER", nullptr);
        SetEnvironmentVariableW(L"ASTER_TEXTS", nullptr);
    }
    {
        // The words of another input method: of ATOK, in Shift_JIS, and of Mozc as it keeps them.
        const std::string before = contents(words);
        const auto atok = dir / L"atok.txt", mozc = dir / L"user_dictionary.db";
        write(atok, "!!ATOK\r\n\x82\xA9\x82\xED\x82\xD3\x82\xCB\t\x90\xEC\x8F\x4D\t\x8C\xC5\x97\x4C\x90\x6C\x90\xA9*\r\n"); // かわふね 川舟 固有人姓*
        write(mozc, std::string("\x12\x1e\x22\x1c\x0a\x0f", 6) + "うつくしい" + std::string("\x12\x09", 2) + "麗しい");
        write(words, "");
        for (const auto &file : {atok, mozc}) {
            SetEnvironmentVariableW(L"ASTER_WORDS", file.wstring().c_str());
            Run run(program);
            showPage(run.window, L"ユーザー辞書");
            press(run.window, kIdWordImport);
            press(run.window, IDCANCEL);
            expect("import-closes", run.ended() ? "y" : "n", "y");
        }
        expect("import-words", contents(words), "かわふね\t川舟\t姓\nうつくしい\t麗しい\t名詞\n");
        SetEnvironmentVariableW(L"ASTER_WORDS", nullptr);
        write(words, before);
    }
    {
        // The names of an address book.
        const auto people = dir / L"people.vcf", made = words.parent_path() / L"dictionaries" / L"contacts.tsv";
        write(people, "BEGIN:VCARD\nN:齋藤;翔太;;;\nX-PHONETIC-LAST-NAME:さいとう\nX-PHONETIC-FIRST-NAME:しょうた\nEND:VCARD\n");
        SetEnvironmentVariableW(L"ASTER_WORDS", people.wstring().c_str());
        Run run(program);
        showPage(run.window, L"ユーザー辞書");
        for (const int button : {IDCANCEL, IDOK}) {
            press(run.window, kIdWordImport);
            HWND window = run.dialog(kContactsClass);
            expect("contacts-window", window ? "y" : "n", "y");
            if (argc > 1 && button == IDOK) {
                capture(window, std::filesystem::path(argv[1]) / "settings-contacts.bmp");
            }
            press(window, button);
            waitFor([&] { return IsWindowEnabled(run.window) ? run.window : nullptr; });
            expect("contacts-put", contents(made),
                   button == IDOK ? "# 連絡先から取り込んだ名前\nさいとう\t齋藤\t姓\t連絡先\nしょうた\t翔太\t名\t連絡先\n" : "");
        }
        press(run.window, IDCANCEL);
        expect("contacts-closes", run.ended() ? "y" : "n", "y");
        SetEnvironmentVariableW(L"ASTER_WORDS", nullptr);
    }
    {
        // The backups that Aster made by itself.
        const auto made = history.parent_path() / L"backups";
        const std::string settings = contents(config);
        for (const bool any : {false, true}) {
            if (any) {
                const backup::Paths paths{"windows", narrow(config.wstring()), narrow(words.wstring()), narrow(history.wstring()),
                                          narrow(blocked.wstring())};
                write(config, "[Aster]\r\nPageSize=4\r\n");
                expect("backups-made", backup::save(paths, narrow((made / L"aster-20270102.txt").wstring())) == backup::Error::None ? "y" : "n", "y");
                write(config, settings);
            }
            Run run(program);
            showPage(run.window, L"その他");
            HWND list = GetDlgItem(run.window, kIdBackups);
            wchar_t shown[100] = {};
            SendMessageW(list, WM_GETTEXT, 100, reinterpret_cast<LPARAM>(shown));
            expect("backups", std::string(narrow(shown).starts_with(any ? "2027年1月2日（" : "まだありません") ? "" : narrow(shown)) +
                                  (IsWindowEnabled(GetDlgItem(run.window, kIdRestoreMade)) ? "y" : "n"), any ? "y" : "n");
            if (argc > 1 && any) {
                capture(run.window, std::filesystem::path(argv[1]) / "settings-backups.bmp");
            }
            if (any) {
                PostMessageW(run.window, WM_COMMAND, MAKEWPARAM(kIdRestoreMade, BN_CLICKED), 0);
                HWND asks = run.dialog();
                expect("backups-asks", asks ? "y" : "n", "y");
                PostMessageW(asks, WM_COMMAND, IDOK, 0);
                waitFor([&] { return IsWindow(asks) ? nullptr : run.window; });
                HWND told = run.dialog();
                expect("backups-told", told ? "y" : "n", "y");
                dismiss(told);
                waitFor([&] { return IsWindowEnabled(run.window) ? run.window : nullptr; });
                expect("backups-restored", contents(config).find("PageSize=4") != std::string::npos ? "y" : contents(config), "y");
            }
            press(run.window, IDCANCEL);
            expect("backups-closes", run.ended() ? "y" : "n", "y");
        }
        write(config, settings);
        std::filesystem::remove_all(made);
    }
    updateTests(program, self, config, argc > 1 ? argv[1] : L"");
    {
        // Only the window of a word that was just added.
        Run run(program, L"--edit-word " + widen(toHex("かたばめ")) + L" " + widen(toHex("片喰")),
                kWordClass);
        expect("edit-word", run.window ? "y" : "n", "y");
        setText(run.window, kIdReading, L"かたばみ");
        press(run.window, IDOK);
        expect("edit-word-closes", run.ended() ? "y" : "n", "y");
        expect("edit-word-changed", contents(words),
               "# mine\nあすた\tAster\t固有名詞\tIME\nとうきょう\t東京\t地名\n"
               "やめる\t辞める\t抑制単語\nかたばみ\t片喰\t名詞\t花\n");
    }
    std::filesystem::remove_all(dir);
    if (failures == 0) {
        std::cout << "all tests passed\n";
    }
    return failures == 0 ? 0 : 1;
}
