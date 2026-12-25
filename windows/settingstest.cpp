// aster-settings-test: works the settings window and checks what it writes.
//
//   aster-settings-test [directory for screenshots]
//
// Needs aster-settings.exe next to it and a desktop. Uses files of its own,
// not the user's.

#include "common.h"
#include "history.h"
#include "secret.h"
#include "settings/ids.h"
#include "synckey.h"
#include "textwords.h"
#include "usage.h"
#include "userdictionary.h"

#include <windows.h>
#include <commctrl.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <iterator>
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

} // namespace

int wmain(int argc, wchar_t **argv) {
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
        // Searching: what is found is listed, and Enter goes to it.
        Run run(program);
        auto rows = [&] {
            return std::to_string(SendMessageW(GetDlgItem(run.window, kIdFound), LVM_GETITEMCOUNT, 0, 0)) +
                   (IsWindowVisible(GetDlgItem(run.window, kIdFound)) ? "" : " hidden");
        };
        setText(run.window, kIdSearch, L"らいぶ");
        expect("search", rows(), "2");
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
        showPage(run.window, L"変換");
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
        // Searched for, and one of them forgotten.
        list = GetDlgItem(run.window, kIdStatsList);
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
               "1 組を使えます。使えない組: ky（ローマ字の音と重なるか、かなにできないもの）");
        choose(0);
        press(run.window, IDOK);
        expect("chords-closes", run.ended() ? "y" : "n", "y");
        expect("chords-off", contents(config).find("ChordTable") == std::string::npos ? "y" : "n", "y");
    }
    {
        // Words to learn in the user's texts, which this program finds here.
        SetEnvironmentVariableW(L"ASTER_SERVER", self);
        auto learnFrom = [&](const wchar_t *file, const std::function<void(Run &, HWND)> &work) {
            SetEnvironmentVariableW(L"ASTER_TEXTS", file);
            Run run(program);
            showPage(run.window, L"学習");
            press(run.window, kIdLearnFrom);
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
