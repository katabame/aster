#include "textwordswindow.h"

#include "common.h"
#include "ids.h"
#include "modal.h"

#include <commctrl.h>

#include <algorithm>
#include <utility>

namespace aster::win {

namespace {

constexpr UINT kTimer = 1;
constexpr UINT kTimerMs = 100;

// An argument as CommandLineToArgvW reads it. (A name of a file has no
// quotation marks, nor a backslash at its end.)
std::wstring quoted(const std::wstring &argument) { return L" \"" + argument + L"\""; }

class TextWordsWindow : public Modal {
public:
    TextWordsWindow(HFONT font, int dpi) : Modal(font, dpi) {}
    ~TextWordsWindow() override {
        if (process_) {
            TerminateProcess(process_, 1);
            CloseHandle(process_);
        }
        if (output_) {
            CloseHandle(output_);
        }
    }

    std::vector<TextWord> choose(HWND owner, const std::wstring &program,
                                 const std::vector<std::wstring> &files) {
        std::wstring command = quoted(program) + L" --learn-from";
        for (const auto &file : files) {
            command += quoted(file);
        }
        start(program, command.substr(1));
        run(owner, kTextWordsClass, L"文章から学ぶ", kWidth, kHeight);
        return std::move(chosen_);
    }

    const TextWordsReport &report() const { return report_; }

private:
    static constexpr int kWidth = 720, kHeight = 520, kInner = kWidth - 32;

    void start(const std::wstring &program, std::wstring command) {
        SECURITY_ATTRIBUTES inherited{sizeof(inherited), nullptr, TRUE};
        HANDLE write = nullptr;
        if (!CreatePipe(&output_, &write, &inherited, 0)) {
            return;
        }
        SetHandleInformation(output_, HANDLE_FLAG_INHERIT, 0);
        STARTUPINFOW si{sizeof(si)};
        si.dwFlags = STARTF_USESTDHANDLES;
        si.hStdOutput = write;
        PROCESS_INFORMATION started{};
        if (CreateProcessW(program.c_str(), command.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW,
                           nullptr, nullptr, &si, &started)) {
            CloseHandle(started.hThread);
            process_ = started.hProcess;
        }
        CloseHandle(write);
    }

    HWND create() override {
        control(L"STATIC",
                L"文章から、覚える語を探しています…（文章は、このパソコンの外には送りません）",
                SS_NOPREFIX, 16, 14, kInner, 36, kIdTextStatus);
        HWND progress = control(PROGRESS_CLASSW, L"", 0, 16, 54, kInner, 18, kIdTextProgress);
        SendMessageW(progress, PBM_SETRANGE32, 0, 1000);
        control(L"BUTTON", L"すべて選ぶ(&A)", WS_TABSTOP | BS_AUTOCHECKBOX, 16, 52, 160, 22, kIdTextAll);
        ShowWindow(item(kIdTextAll), SW_HIDE);
        HWND list = control(WC_LISTVIEWW, L"",
                            WS_TABSTOP | LVS_REPORT | LVS_SHOWSELALWAYS | LVS_NOSORTHEADER, 16, 80,
                            kInner, kHeight - 136, kIdTextList);
        SendMessageW(list, LVM_SETEXTENDEDLISTVIEWSTYLE, 0, LVS_EX_FULLROWSELECT | LVS_EX_CHECKBOXES);
        int column = 0;
        for (const auto &[name, width] : {std::pair{L"語", 140}, {L"読み", 130}, {L"今の変換", 120},
                                          {L"回数", 48}, {L"書いてあったところ", 226}}) {
            LVCOLUMNW made{};
            made.mask = LVCF_TEXT | LVCF_WIDTH | LVCF_SUBITEM;
            made.pszText = const_cast<wchar_t *>(name);
            made.cx = px(width);
            made.iSubItem = column;
            SendMessageW(list, LVM_INSERTCOLUMNW, static_cast<WPARAM>(column++),
                         reinterpret_cast<LPARAM>(&made));
        }
        control(L"BUTTON", L"選んだ語を覚える(&L)", WS_TABSTOP | BS_DEFPUSHBUTTON, kWidth - 288,
                kHeight - 40, 172, 28, IDOK);
        EnableWindow(item(IDOK), FALSE);
        HWND close = control(L"BUTTON", L"中止", WS_TABSTOP, kWidth - 108, kHeight - 40, 92, 28, IDCANCEL);
        SetTimer(hwnd_, kTimer, kTimerMs, nullptr);
        return close;
    }

    // Takes what was written until now.
    void tick() override {
        const bool ended = !process_ || WaitForSingleObject(process_, 0) == WAIT_OBJECT_0;
        char bytes[4096];
        for (DWORD there = 0; output_ && PeekNamedPipe(output_, nullptr, 0, nullptr, &there, nullptr) &&
                              there > 0;) {
            DWORD got = 0;
            if (!ReadFile(output_, bytes, std::min<DWORD>(there, sizeof(bytes)), &got, nullptr)) {
                break;
            }
            report_.read({bytes, got});
        }
        SendMessageW(item(kIdTextProgress), PBM_SETPOS, static_cast<WPARAM>(report_.progress), 0);
        if (ended) {
            KillTimer(hwnd_, kTimer);
            finished();
        }
    }

    void finished() {
        ShowWindow(item(kIdTextProgress), SW_HIDE);
        SetWindowTextW(item(IDCANCEL), L"閉じる");
        std::wstring message;
        if (!report_.clauses) {
            message = L"調べられませんでした。";
        } else if (report_.words.empty()) {
            message = report_.nothingNew() ? L""
                      : *report_.clauses == 0
                          ? L"日本語の文章がありません。"
                          : L"覚える語はありませんでした。どの語も、今の変換で書いてあるとおりに出ます。";
        } else {
            message = L"書いてあるとおりに出ない語が " + std::to_wstring(report_.words.size()) +
                      L" 個ありました。読みが違うものと、覚えないものを外してください。";
            fill();
        }
        if (const std::string told = report_.clauses ? report_.told() : std::string(); !told.empty()) {
            message += (message.empty() ? L"" : L"\n") + widen(told);
        }
        SetWindowTextW(item(kIdTextStatus), message.c_str());
        if (!report_.unreadable.empty()) {
            constexpr size_t kShown = 12;
            message = L"読めないファイルがありました。テキストは UTF-8 か UTF-16、PDF は文字を含むものだけを読めます。\n";
            for (size_t i = 0; i < std::min(kShown, report_.unreadable.size()); ++i) {
                message += L"\n" + widen(report_.unreadable[i]);
            }
            if (report_.unreadable.size() > kShown) {
                message += L"\nほか " + std::to_wstring(report_.unreadable.size() - kShown) + L" 個";
            }
            MessageBoxW(hwnd_, message.c_str(), kTitle, MB_OK | MB_ICONWARNING);
        }
    }

    void fill() {
        HWND list = item(kIdTextList);
        filling_ = true;
        for (size_t row = 0; row < report_.words.size(); ++row) {
            const TextWord &word = report_.words[row];
            const std::wstring cells[] = {widen(word.text), widen(word.reading), widen(word.instead),
                                          std::to_wstring(word.count), widen(word.example)};
            for (int i = 0; i < 5; ++i) {
                LVITEMW cell{};
                cell.mask = LVIF_TEXT;
                cell.iItem = static_cast<int>(row);
                cell.iSubItem = i;
                cell.pszText = const_cast<wchar_t *>(cells[i].c_str());
                SendMessageW(list, i == 0 ? LVM_INSERTITEMW : LVM_SETITEMW, 0,
                             reinterpret_cast<LPARAM>(&cell));
            }
        }
        filling_ = false;
        ShowWindow(item(kIdTextAll), SW_SHOW);
        checkAll(true);
        SetFocus(list);
    }

    void checkAll(bool on) {
        LVITEMW state{};
        state.stateMask = LVIS_STATEIMAGEMASK;
        state.state = INDEXTOSTATEIMAGEMASK(on ? 2 : 1);
        filling_ = true;
        SendMessageW(item(kIdTextList), LVM_SETITEMSTATE, static_cast<WPARAM>(-1),
                     reinterpret_cast<LPARAM>(&state));
        filling_ = false;
        showChosen();
    }

    bool isChecked(size_t row) const {
        return SendMessageW(item(kIdTextList), LVM_GETITEMSTATE, row, LVIS_STATEIMAGEMASK) ==
               INDEXTOSTATEIMAGEMASK(2);
    }

    void showChosen() {
        size_t some = 0;
        for (size_t row = 0; row < report_.words.size(); ++row) {
            some += isChecked(row);
        }
        SendMessageW(item(kIdTextAll), BM_SETCHECK,
                     some == report_.words.size() ? BST_CHECKED : BST_UNCHECKED, 0);
        EnableWindow(item(IDOK), some > 0);
    }

    void notify(const NMHDR &header) override {
        if (header.idFrom == kIdTextList && header.code == LVN_ITEMCHANGED && !filling_) {
            showChosen();
        }
    }

    void command(int id, int) override {
        if (id == kIdTextAll) {
            checkAll(SendMessageW(item(kIdTextAll), BM_GETCHECK, 0, 0) == BST_CHECKED);
        } else if (id == IDCANCEL) {
            done_ = true;
        } else if (id == IDOK && IsWindowEnabled(item(IDOK))) {
            for (size_t row = 0; row < report_.words.size(); ++row) {
                if (isChecked(row)) {
                    chosen_.push_back(report_.words[row]);
                }
            }
            done_ = true;
        }
    }

    HANDLE process_ = nullptr, output_ = nullptr;
    TextWordsReport report_;
    std::vector<TextWord> chosen_;
    bool filling_ = false;
};

} // namespace

std::vector<TextWord> chooseTextWords(HWND owner, HFONT font, int dpi, const std::wstring &program,
                                      const std::vector<std::wstring> &files, TextWordsReport &report) {
    TextWordsWindow window(font, dpi);
    auto chosen = window.choose(owner, program, files);
    report = window.report();
    return chosen;
}

} // namespace aster::win
