// aster-settings: the settings window.
//
// Writes config.ini and the user's dictionary. The text service reads
// config.ini again when it gets the focus; the server when told to.

#include "apps.h"
#include "assistanttext.h"
#include "autobackup.h"
#include "backup.h"
#include "blocklist.h"
#include "chord.h"
#include "colors.h"
#include "common.h"
#include "dictionary.h"
#include "gpustate.h"
#include "history.h"
#include "ids.h"
#include "importwords.h"
#include "inflection.h"
#include "keymap.h"
#include "lattice.h"
#include "notation.h"
#include "pipe.h"
#include "romaji.h"
#include "romajiedit.h"
#include "passphrasewindow.h"
#include "chordwindow.h"
#include "guidewindow.h"
#include "keypresetwindow.h"
#include "languagemodel.h"
#include "modelpage.h"
#include "handwritingwindow.h"
#include "trialfield.h"
#include "timingwindow.h"
#include "kanachords.h"
#include "notationwindow.h"
#include "diagnosis.h"
#include "contactswindow.h"
#include "documents.h"
#include "romajiwindow.h"
#include "resource.h"
#include "settingfields.h"
#include "settingsearch.h"
#include "sharedfile.h"
#include "synckey.h"
#include "textwordswindow.h"
#include "update.h"
#include "translation.h"
#include "updatespage.h"
#include "usagegraph.h"
#include "userdictionary.h"
#include "utf8.h"
#include "writingstyles.h"

#include <windows.h>
#include <commctrl.h>
#include <commdlg.h>
#include <shellapi.h>
#include <shobjidl.h>

#include <algorithm>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <map>
#include <optional>
#include <span>
#include <sstream>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace aster::win {
namespace {

// Those of SettingsPage. (The last is what a search found, not in the list.)
enum Page {
    kInput, kConversion, kModel, kCandidates, kStyle, kNotation, kView, kKeys, kWords, kBlocked,
    kLearning, kAssistant, kApps, kUsage, kUpdates, kDiagnosis, kOther, kFound, kPageCount
};
static_assert(kOther == static_cast<int>(SettingsPage::Other));

using Kind = SettingKind;

const std::span<const SettingField> kFields = settingFields();
const int kFieldCount = static_cast<int>(kFields.size());

int pageOf(const SettingField &field) { return static_cast<int>(field.page); }
std::wstring pageName(int page) { return widen(nameOf(static_cast<SettingsPage>(page))); }

constexpr const wchar_t *kRomajiStandard = L"標準";
constexpr const wchar_t *kRomajiAzik = L"AZIK";
constexpr const wchar_t *kRomajiOwn = L"自分の表"; // (kOwnRomajiTable)

constexpr const wchar_t *kNoRomaji = L"ローマ字表のファイルを読み込めません。";

constexpr const wchar_t *kNoChords =
    L"同時押しの表のファイルを読み込めないか、使える組が 1 つもありません。";

struct KeyRow {
    std::string key; // in config.ini
    std::string fallback;
    std::wstring label;
    std::string value; // "" : the default
    bool hotkey = false; // turns the input method on or off
};

std::wstring windowText(HWND hwnd) {
    std::wstring text(static_cast<size_t>(GetWindowTextLengthW(hwnd)) + 1, L'\0');
    text.resize(static_cast<size_t>(
        GetWindowTextW(hwnd, text.data(), static_cast<int>(text.size()))));
    return text;
}

std::string trimmed(const std::wstring &text) {
    const auto begin = text.find_first_not_of(L" \t\r\n　");
    if (begin == std::wstring::npos) {
        return {};
    }
    std::string out = narrow(text.substr(begin, text.find_last_not_of(L" \t\r\n　") - begin + 1));
    std::replace_if(out.begin(), out.end(), [](char c) { return c == '\r' || c == '\n'; }, ' ');
    return out;
}

// Tells the running server (none running: there is nothing to tell).
bool tellServer(protocol::Type type) {
    const HANDLE pipe = connectToServer(1000);
    if (!pipe) {
        return false;
    }
    PipeConnection connection(pipe);
    protocol::Message message;
    message.type = type;
    return connection.send(message);
}

// The window of one word, modal.
class WordWindow {
public:
    // False: cancelled.
    static bool ask(HWND owner, HFONT font, int dpi, UserWord &word, bool add) {
        WordWindow w(font, dpi, word);
        return w.run(owner, add);
    }

private:
    WordWindow(HFONT font, int dpi, UserWord &word) : font_(font), dpi_(dpi), word_(word) {}

    int px(int n) const { return MulDiv(n, dpi_, 96); }

    HWND control(const wchar_t *type, const std::wstring &text, DWORD style, int x, int y, int w,
                 int h, int id) {
        const bool edit = lstrcmpW(type, L"EDIT") == 0;
        HWND hwnd = CreateWindowExW(edit ? WS_EX_CLIENTEDGE : 0, type, text.c_str(),
                                    WS_CHILD | WS_VISIBLE | style, px(x), px(y), px(w), px(h),
                                    hwnd_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
                                    GetModuleHandleW(nullptr), nullptr);
        SendMessageW(hwnd, WM_SETFONT, reinterpret_cast<WPARAM>(font_), TRUE);
        return hwnd;
    }

    bool run(HWND owner, bool add) {
        WNDCLASSEXW wc{sizeof(wc)};
        wc.lpfnWndProc = proc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_BTNFACE + 1);
        wc.lpszClassName = kWordClass;
        RegisterClassExW(&wc);
        RECT rc{0, 0, px(380), px(190)};
        constexpr DWORD style = WS_POPUP | WS_CAPTION | WS_SYSMENU;
        AdjustWindowRectEx(&rc, style, FALSE, WS_EX_DLGMODALFRAME);
        RECT over{};
        if (owner) {
            GetWindowRect(owner, &over);
        } else { // the middle of the screen
            SystemParametersInfoW(SPI_GETWORKAREA, 0, &over, 0);
            over.left += (over.right - over.left - (rc.right - rc.left)) / 2 - px(60);
            over.top += (over.bottom - over.top - (rc.bottom - rc.top)) / 2 - px(90);
        }
        hwnd_ = CreateWindowExW(WS_EX_DLGMODALFRAME, kWordClass,
                                add ? L"単語の追加" : L"単語の編集", style, over.left + px(60),
                                over.top + px(90), rc.right - rc.left, rc.bottom - rc.top, owner,
                                nullptr, wc.hInstance, this);
        if (!hwnd_) {
            return false;
        }
        control(L"STATIC", L"読み(&R)", 0, 12, 16, 70, 20, -1);
        HWND reading = control(L"EDIT", widen(word_.reading), WS_TABSTOP | ES_AUTOHSCROLL, 90, 12,
                               276, 24, kIdReading);
        control(L"STATIC", L"語(&W)", 0, 12, 48, 70, 20, -1);
        control(L"EDIT", widen(word_.text), WS_TABSTOP | ES_AUTOHSCROLL, 90, 44, 276, 24, kIdText);
        control(L"STATIC", L"品詞(&P)", 0, 12, 80, 70, 20, -1);
        HWND pos = control(L"COMBOBOX", L"", WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL, 90, 76,
                           276, 300, kIdPos);
        std::vector<std::wstring> names;
        for (const auto &name : userWordPos()) {
            names.push_back(widen(name));
        }
        const std::wstring current = word_.pos.empty() ? L"名詞" : widen(word_.pos);
        if (std::find(names.begin(), names.end(), current) == names.end()) {
            names.push_back(current);
        }
        for (const auto &name : names) {
            SendMessageW(pos, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(name.c_str()));
        }
        SendMessageW(pos, CB_SETCURSEL,
                     static_cast<WPARAM>(std::find(names.begin(), names.end(), current) -
                                         names.begin()),
                     0);
        control(L"STATIC", L"コメント(&C)", 0, 12, 112, 76, 20, -1);
        control(L"EDIT", widen(word_.comment), WS_TABSTOP | ES_AUTOHSCROLL, 90, 108, 276, 24,
                kIdComment);
        control(L"BUTTON", L"OK", WS_TABSTOP | BS_DEFPUSHBUTTON, 182, 150, 88, 28, IDOK);
        control(L"BUTTON", L"キャンセル", WS_TABSTOP, 278, 150, 88, 28, IDCANCEL);

        if (owner) {
            EnableWindow(owner, FALSE);
        }
        ShowWindow(hwnd_, SW_SHOW);
        SetForegroundWindow(hwnd_);
        SetFocus(reading);
        MSG msg;
        while (!done_) {
            const BOOL got = GetMessageW(&msg, nullptr, 0, 0);
            if (got <= 0) {
                PostQuitMessage(static_cast<int>(msg.wParam));
                break;
            }
            if (!IsDialogMessageW(hwnd_, &msg)) {
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
            }
        }
        if (owner) {
            EnableWindow(owner, TRUE);
        }
        DestroyWindow(hwnd_);
        if (owner) {
            SetForegroundWindow(owner);
        }
        return accepted_;
    }

    void accept() {
        const std::string reading =
            normalizeUserReading(trimmed(windowText(GetDlgItem(hwnd_, kIdReading))));
        // (Spaces around the word are a part of it.)
        std::string text = narrow(windowText(GetDlgItem(hwnd_, kIdText)));
        std::replace_if(text.begin(), text.end(),
                        [](char c) { return c == '\t' || c == '\r' || c == '\n'; }, ' ');
        text = isBlankText(text) ? std::string() : text;
        if (reading.empty() || text.empty() || reading[0] == '!' || reading[0] == '#') {
            MessageBoxW(hwnd_, L"読みと語を入力してください。", L"Aster の設定",
                        MB_OK | MB_ICONINFORMATION);
            return;
        }
        word_ = {reading, text, narrow(windowText(GetDlgItem(hwnd_, kIdPos))),
                 trimmed(windowText(GetDlgItem(hwnd_, kIdComment)))};
        accepted_ = done_ = true;
    }

    static LRESULT CALLBACK proc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam) {
        if (message == WM_NCCREATE) {
            SetWindowLongPtrW(hwnd, GWLP_USERDATA,
                              reinterpret_cast<LONG_PTR>(
                                  reinterpret_cast<CREATESTRUCTW *>(lParam)->lpCreateParams));
        }
        auto *self = reinterpret_cast<WordWindow *>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        if (self && message == WM_COMMAND && LOWORD(wParam) == IDOK) {
            self->accept();
            return 0;
        }
        if (self && (message == WM_CLOSE ||
                     (message == WM_COMMAND && LOWORD(wParam) == IDCANCEL))) {
            self->done_ = true;
            return 0;
        }
        return DefWindowProcW(hwnd, message, wParam, lParam);
    }

    HFONT font_;
    int dpi_;
    UserWord &word_;
    HWND hwnd_ = nullptr;
    bool done_ = false;
    bool accepted_ = false;
};

int screenDpi() {
    HDC screen = GetDC(nullptr);
    const int dpi = GetDeviceCaps(screen, LOGPIXELSY);
    ReleaseDC(nullptr, screen);
    return dpi;
}

// (`large`: for a number that is to be seen first.)
HFONT messageFont(bool large = false) {
    NONCLIENTMETRICSW metrics{};
    metrics.cbSize = sizeof(metrics);
    SystemParametersInfoW(SPI_GETNONCLIENTMETRICS, sizeof(metrics), &metrics, 0);
    if (large) {
        metrics.lfMessageFont.lfHeight = metrics.lfMessageFont.lfHeight * 8 / 5;
        metrics.lfMessageFont.lfWeight = FW_SEMIBOLD;
    }
    return CreateFontIndirectW(&metrics.lfMessageFont);
}

// Puts `now` in the place of `old` in the user's dictionary (adds it when that
// is not there), and tells what went wrong. False: nothing was changed.
bool changeWord(HWND owner, const UserWord &old, const UserWord &now) {
    const std::string path = narrow(userDictionaryPath());
    UserDictionary dictionary;
    dictionary.load(path);
    if ((now.reading != old.reading || now.text != old.text) &&
        dictionary.contains(now.reading, now.text)) {
        MessageBoxW(owner, L"同じ読みと語がもう登録されています。", L"Aster の設定",
                    MB_OK | MB_ICONINFORMATION);
        return false;
    }
    if (dictionary.contains(old.reading, old.text) ? !replaceUserWord(path, old, now)
                                                   : addUserWords(path, {now}) < 0) {
        MessageBoxW(owner, (L"辞書を保存できません。\n" + userDictionaryPath()).c_str(),
                    L"Aster の設定", MB_OK | MB_ICONERROR);
        return false;
    }
    return true;
}

class SettingsWindow {
public:
    // `source`: of new versions.
    explicit SettingsWindow(update::Source source) : source_(std::move(source)) {}

    // `page`: the one that is shown first.
    bool create(int page) {
        dpi_ = screenDpi();
        font_ = messageFont();
        largeFont_ = messageFont(true);

        const HINSTANCE instance = GetModuleHandleW(nullptr);
        WNDCLASSEXW wc{sizeof(wc)};
        wc.lpfnWndProc = proc;
        wc.hInstance = instance;
        wc.hIcon = LoadIconW(instance, MAKEINTRESOURCEW(IDI_ASTER));
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_BTNFACE + 1);
        wc.lpszClassName = kSettingsClass;
        RegisterClassExW(&wc);
        RECT rc{0, 0, px(kWidth), px(kHeight + kTrialHeight)};
        constexpr DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
        AdjustWindowRect(&rc, style, FALSE);
        hwnd_ = CreateWindowExW(WS_EX_CONTROLPARENT, kSettingsClass, L"Aster の設定", style,
                                CW_USEDEFAULT, CW_USEDEFAULT, rc.right - rc.left,
                                rc.bottom - rc.top, nullptr, nullptr, instance, this);
        if (!hwnd_) {
            return false;
        }
        updates_.emplace(hwnd_, source_, [this] { return closeForUpdate(); });
        translator_.emplace(hwnd_, ModelPage::Purpose::Translate);
        languageModel_.emplace(hwnd_, ModelPage::Purpose::Rank);
        languageModel_->onFetched = [] { tellServer(protocol::Type::Preload); }; // (it looks for it)
        createControls();
        translator_->fill();
        updates_->attach(font_, dpi_);
        load();
        loadWords();
        loadBlocked();
        showHistory();
        showPage(page);
        ShowWindow(hwnd_, SW_SHOWDEFAULT);
        return true;
    }

    ~SettingsWindow() {
        DeleteObject(font_);
        DeleteObject(largeFont_);
    }

    HWND hwnd() const { return hwnd_; }
    // Another version is in place, whose window is to be opened.
    bool updated() const { return updated_; }

private:
    static constexpr UINT kShowPreview = WM_APP + 1, kGoToFound = WM_APP + 2,
                          kShowChords = WM_APP + 3;
    static constexpr int kWidth = 822;
    static constexpr int kHeight = 640; // without the field to try the settings in, below it
    static constexpr int kTrialHeight = 66;
    static constexpr int kPagesWidth = 170;
    static constexpr int kLeft = 214;
    static constexpr int kTop = 20;
    static constexpr int kInner = 584;

    int px(int n) const { return MulDiv(n, dpi_, 96); }

    HWND add(int page, const wchar_t *type, const std::wstring &text, DWORD style, int x, int y,
             int w, int h, int id) {
        const bool sunken = lstrcmpW(type, L"EDIT") == 0 || lstrcmpW(type, WC_LISTVIEWW) == 0 ||
                            id == kIdReleaseNotes;
        HWND hwnd = CreateWindowExW(sunken ? WS_EX_CLIENTEDGE : 0, type, text.c_str(),
                                    WS_CHILD | style | (page < 0 ? WS_VISIBLE : 0), px(x), px(y),
                                    px(w), px(h), hwnd_,
                                    reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
                                    GetModuleHandleW(nullptr), nullptr);
        SendMessageW(hwnd, WM_SETFONT, reinterpret_cast<WPARAM>(font_), TRUE);
        if (page >= 0) {
            pages_[page].push_back(hwnd);
        }
        return hwnd;
    }

    HWND item(int id) const { return GetDlgItem(hwnd_, id); }

    void addColumns(HWND list, const std::vector<std::pair<const wchar_t *, int>> &columns) {
        SendMessageW(list, LVM_SETEXTENDEDLISTVIEWSTYLE, 0, LVS_EX_FULLROWSELECT);
        for (size_t i = 0; i < columns.size(); ++i) {
            LVCOLUMNW column{};
            column.mask = LVCF_TEXT | LVCF_WIDTH | LVCF_SUBITEM;
            column.pszText = const_cast<wchar_t *>(columns[i].first);
            column.cx = px(columns[i].second);
            column.iSubItem = static_cast<int>(i);
            SendMessageW(list, LVM_INSERTCOLUMNW, i, reinterpret_cast<LPARAM>(&column));
        }
    }

    static void setCell(HWND list, int row, int column, const std::wstring &text) {
        LVITEMW cell{};
        cell.iSubItem = column;
        cell.pszText = const_cast<wchar_t *>(text.c_str());
        SendMessageW(list, LVM_SETITEMTEXTW, static_cast<WPARAM>(row),
                     reinterpret_cast<LPARAM>(&cell));
    }

    static void addRow(HWND list, int row, const std::vector<std::wstring> &cells) {
        LVITEMW first{};
        first.mask = LVIF_TEXT;
        first.iItem = row;
        first.pszText = const_cast<wchar_t *>(cells[0].c_str());
        SendMessageW(list, LVM_INSERTITEMW, 0, reinterpret_cast<LPARAM>(&first));
        for (size_t i = 1; i < cells.size(); ++i) {
            setCell(list, row, static_cast<int>(i), cells[i]);
        }
    }

    static std::vector<int> selectedRows(HWND list) {
        std::vector<int> rows;
        for (LRESULT row = -1;
             (row = SendMessageW(list, LVM_GETNEXTITEM, static_cast<WPARAM>(row),
                                 MAKELPARAM(LVNI_SELECTED, 0))) >= 0;) {
            rows.push_back(static_cast<int>(row));
        }
        return rows;
    }

    // (Asked at every change of the selection, which may be of all rows.)
    static LRESULT selectedCount(HWND list) {
        return SendMessageW(list, LVM_GETSELECTEDCOUNT, 0, 0);
    }

    static void selectRow(HWND list, int row) {
        LVITEMW state{};
        state.stateMask = LVIS_SELECTED | LVIS_FOCUSED;
        SendMessageW(list, LVM_SETITEMSTATE, static_cast<WPARAM>(-1),
                     reinterpret_cast<LPARAM>(&state));
        state.state = LVIS_SELECTED | LVIS_FOCUSED;
        SendMessageW(list, LVM_SETITEMSTATE, static_cast<WPARAM>(row),
                     reinterpret_cast<LPARAM>(&state));
        SendMessageW(list, LVM_ENSUREVISIBLE, static_cast<WPARAM>(row), FALSE);
    }

    void createControls() {
        // (The tab order is that of creation.)
        HWND search = add(-1, L"EDIT", L"", WS_TABSTOP | ES_AUTOHSCROLL, 16, kTop, kPagesWidth, 24,
                          kIdSearch);
        SendMessageW(search, EM_SETCUEBANNER, TRUE, reinterpret_cast<LPARAM>(L"設定を検索"));
        HWND list = add(-1, L"LISTBOX", L"",
                        WS_TABSTOP | LBS_NOTIFY | LBS_NOINTEGRALHEIGHT | LBS_OWNERDRAWFIXED |
                            LBS_HASSTRINGS,
                        16, kTop + 36, kPagesWidth, kHeight - 52 - (kTop + 36), kIdPages);
        SendMessageW(list, LB_SETITEMHEIGHT, 0, px(30));
        for (int page = 0; page < kFound; ++page) {
            SendMessageW(list, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(pageName(page).c_str()));
        }
        HWND found = add(kFound, WC_LISTVIEWW, L"",
                         WS_TABSTOP | LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS |
                             LVS_NOSORTHEADER,
                         kLeft, kTop, kInner, kHeight - 90 - kTop, kIdFound);
        addColumns(found, {{L"設定", 430}, {L"ページ", 130}});
        SendMessageW(found, LVM_SETEXTENDEDLISTVIEWSTYLE, 0,
                     LVS_EX_FULLROWSELECT);
        add(kFound, L"STATIC", L"", 0, kLeft, kHeight - 82, kInner, 20, kIdFoundStatus);

        int y[kPageCount];
        std::fill(std::begin(y), std::end(y), kTop);
        y[kWords] = kTop + 312; // (below the words)
        int colors = 0;
        for (int i = 0; i < kFieldCount; ++i) {
            const SettingField &field = kFields[i];
            const int page = pageOf(field);
            const std::wstring text = widen(field.label);
            int &top = y[page];
            const int id = kIdFirstField + i;
            const int label = kIdFirstLabel + i;
            switch (field.kind) {
            case Kind::Check:
                add(page, L"BUTTON", text, WS_TABSTOP | BS_AUTOCHECKBOX, kLeft, top,
                    kInner, 24, id);
                top += 28;
                if (std::string_view(field.key) == "UseGpu") { // (and what became of it)
                    add(page, L"STATIC", L"", 0, kLeft + 20, top, kInner - 20, 40, kIdGpuStatus);
                    top += 48;
                }
                break;
            case Kind::Number:
                add(page, L"STATIC", text, SS_CENTERIMAGE, kLeft, top, 270, 24, label);
                add(page, L"EDIT", L"", WS_TABSTOP | ES_NUMBER | ES_AUTOHSCROLL,
                    kLeft + 280, top, 60, 24, id);
                top += 30;
                break;
            case Kind::Key:
                add(page, L"STATIC", text, SS_CENTERIMAGE, kLeft, top, 270, 24, label);
                add(page, L"EDIT", L"", WS_TABSTOP | ES_AUTOHSCROLL, kLeft + 280, top, 140,
                    24, id);
                top += 30;
                break;
            case Kind::Text:
                add(page, L"STATIC", text, 0, kLeft, top + 6, kInner, 20, label);
                add(page, L"EDIT", L"", WS_TABSTOP | ES_AUTOHSCROLL, kLeft, top + 28, kInner,
                    24, id);
                top += 62;
                break;
            case Kind::KanaInput:
            case Kind::Choice:
            case Kind::ColorScheme: {
                // (In line with the fields next to it; or there is place for the longest name.)
                const int wide = field.kind == Kind::KanaInput     ? 100
                                 : field.kind == Kind::ColorScheme ? 140
                                                                   : 180;
                add(page, L"STATIC", text, SS_CENTERIMAGE, kLeft, top, wide - 10, 24, label);
                HWND combo = add(page, L"COMBOBOX", L"", WS_TABSTOP | CBS_DROPDOWNLIST,
                                 kLeft + wide, top, 240, 160, id);
                for (const auto &choice : choicesOf(field)) {
                    SendMessageW(combo, CB_ADDSTRING, 0,
                                 reinterpret_cast<LPARAM>(widen(choice.name).c_str()));
                }
                top += 32;
                break;
            }
            case Kind::RomajiTable: {
                add(page, L"STATIC", text, SS_CENTERIMAGE, kLeft, top, 90, 24, label);
                add(page, L"COMBOBOX", L"", WS_TABSTOP | CBS_DROPDOWN | CBS_AUTOHSCROLL,
                    kLeft + 100, top, 256, 120, id);
                add(page, L"BUTTON", L"編集...", WS_TABSTOP, kLeft + 366, top - 1, 100, 26,
                    kIdEditRomaji);
                add(page, L"BUTTON", L"ファイル...", WS_TABSTOP, kLeft + 474, top - 1, 110,
                    26, kIdBrowseRomaji);
                top += 34;
                break;
            }
            case Kind::KanaLayout: {
                add(page, L"STATIC", text, SS_CENTERIMAGE, kLeft, top, 100, 24, label);
                add(page, L"COMBOBOX", L"", WS_TABSTOP | CBS_DROPDOWNLIST, kLeft + 100, top,
                    256, 120, id);
                add(page, L"BUTTON", L"ファイルから読み込む...", WS_TABSTOP, kLeft + 366, top - 1, 218, 26,
                    kIdImportLayout);
                top += 34;
                break;
            }
            case Kind::ChordTable: { // (goes with the check box above)
                add(page, L"STATIC", text, SS_CENTERIMAGE, kLeft + 20, top, 110, 24,
                    label);
                add(page, L"COMBOBOX", L"", WS_TABSTOP | CBS_DROPDOWNLIST, kLeft + 130, top,
                    226, 120, id);
                add(page, L"BUTTON", L"編集...", WS_TABSTOP, kLeft + 366, top - 1,
                    100, 26, kIdEditChords);
                add(page, L"BUTTON", L"指に合わせる...", WS_TABSTOP, kLeft + 472, top - 1,
                    112, 26, kIdFitChords);
                add(page, L"STATIC", L"", 0, kLeft + 130, top + 30, kInner - 130, 38,
                    kIdChordStatus);
                top += 70;
                break;
            }
            case Kind::Font: {
                add(page, L"STATIC", text, SS_CENTERIMAGE, kLeft, top, 190, 24, label);
                HWND combo = add(page, L"COMBOBOX", L"",
                                 WS_TABSTOP | WS_VSCROLL | CBS_DROPDOWN | CBS_SORT | CBS_AUTOHSCROLL,
                                 kLeft + 280, top, 280, 300, id);
                listFonts(combo);
                top += 34;
                break;
            }
            case Kind::Color:
            { // two in a line
                const int left = kLeft + (colors % 2) * 296;
                add(page, L"STATIC", text, SS_CENTERIMAGE, left, top, 140, 24, label);
                add(page, L"EDIT", L"", WS_TABSTOP | ES_AUTOHSCROLL, left + 142, top, 72, 24,
                    id);
                add(page, L"BUTTON", L"選択...", WS_TABSTOP | BS_OWNERDRAW, left + 220,
                    top - 1, 64, 26, kIdFirstColorButton + i);
                top += colors++ % 2 * 32;
                break;
            }
            }
        }

        // (Below the last of them.)
        add(kModel, L"STATIC",
            L"小さな日本語の言語モデル（llm-jp-3-150m。Apache License 2.0、約 100 MB）が、上位の候補のうちどれが"
            L"ありそうかを調べて、同音語の取り違えを減らします。このパソコンの中だけで動き、文章はどこにも送りません。"
            L"使っている間は、メモリを約 150 MB 使います。",
            0, kLeft + 20, y[kModel] + 2, kInner - 20, 60, -1);
        add(kModel, L"BUTTON", L"取得する(&L)", WS_TABSTOP, kLeft + 20, y[kModel] + 70, 120, 28,
            kIdLanguageModel);
        add(kModel, L"STATIC", L"", 0, kLeft + 152, y[kModel] + 75, kInner - 152, 40,
            kIdLanguageModelStatus);
        add(kModel, PROGRESS_CLASSW, L"", 0, kLeft + 20, y[kModel] + 120, kInner - 20, 14,
            kIdLanguageModelProgress);

        // Spellings.
        HWND spellings = add(kNotation, WC_LISTVIEWW, L"",
                             WS_TABSTOP | LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS |
                                 LVS_NOSORTHEADER,
                             kLeft, y[kNotation] + 10, kInner, 280, kIdNotationList);
        addColumns(spellings, {{L"選べる表記", 330}, {L"先に出す表記", 225}});
        add(kNotation, L"STATIC", L"選んだ語で先に出す表記", SS_CENTERIMAGE, kLeft,
            y[kNotation] + 302, 190, 24, -1);
        add(kNotation, L"COMBOBOX", L"", WS_TABSTOP | CBS_DROPDOWNLIST, kLeft + 200,
            y[kNotation] + 302, 200, 160, kIdNotationForm);
        add(kNotation, L"STATIC",
            L"文の途中の語にも効きます。元の表記は次の候補に残り、自分で選んで学習した候補が優先します。",
            0, kLeft, y[kNotation] + 338, kInner, 40, -1);
        add(kNotation, L"BUTTON", L"自分の表記(&O)...", WS_TABSTOP, kLeft, y[kNotation] + 386, 150, 28,
            kIdOwnNotation);
        add(kNotation, L"STATIC", L"一覧にない語の表記（サーバー / サーバ など）を決めます。", SS_CENTERIMAGE,
            kLeft + 162, y[kNotation] + 386, kInner - 162, 28, -1);
        add(kNotation, L"BUTTON", L"学習した候補から探す(&L)...", WS_TABSTOP, kLeft, y[kNotation] + 420, 210,
            28, kIdNotationLearned);
        add(kNotation, L"BUTTON", L"ひな形から選ぶ(&T)...", WS_TABSTOP, kLeft + 218, y[kNotation] + 420, 170,
            28, kIdNotationStyles);
        notation_.load(narrow(notationPath()));
        for (size_t i = 0; i < notation_.groups().size(); ++i) {
            std::wstring forms;
            for (const auto &form : notation_.groups()[i].forms) {
                forms += (forms.empty() ? L"" : L" / ") + widen(form.name);
            }
            addRow(spellings, static_cast<int>(i), {forms, L""});
        }

        // The language model.
        add(kAssistant, L"STATIC",
            L"ollama や llama-server などで、このパソコンで動かしている LLM を使います。文章を選択して "
            L"Alt+; を押し、「LLM で書き換える」を選ぶと、誤字を直す・丁寧にする・短くする・自分の指示などから"
            L"選べます。「操作の一覧」からは、続きや、コピーした文章への返信も書かせられます。\n\n"
            L"送るのは、そのために使う文章と指示だけです。ほかのパソコンには送りません。",
            0, kLeft, y[kAssistant] + 10, kInner, 100, -1);
        add(kAssistant, L"STATIC",
            L"翻訳のモデルを取得すると、LLM がなくても、Alt+; の「英語にする」で、変換中の文や選択した文章を英語に"
            L"できます。このパソコンの中だけで動き、文章はどこにも送りません。PLaMo は、訳が良く、中国語や韓国語などにも"
            L"できますが、仕事で使うには登録が要ります。使っている間は、大きさの 1.5 倍ほどのメモリを使います。",
            0, kLeft, y[kAssistant] + 130, kInner, 60, -1);
        add(kAssistant, L"COMBOBOX", L"", WS_TABSTOP | CBS_DROPDOWNLIST, kLeft, y[kAssistant] + 196, 300, 120,
            kIdTranslatorModel);
        add(kAssistant, L"BUTTON", L"取得する(&T)", WS_TABSTOP, kLeft + 310, y[kAssistant] + 195, 120, 28,
            kIdTranslator);
        add(kAssistant, L"STATIC", L"", 0, kLeft, y[kAssistant] + 232, kInner, 40,
            kIdTranslatorStatus);
        add(kAssistant, PROGRESS_CLASSW, L"", 0, kLeft, y[kAssistant] + 274, kInner, 14,
            kIdTranslatorProgress);

        // Colors.
        add(kView, L"STATIC",
            L"#RRGGBB の形で書くか、ボタンで選びます。空の色は、配色に合わせて決まります。", 0,
            kLeft, y[kView] + 6, kInner, 20, -1);
        add(kView, L"BUTTON", L"色をすべて既定に戻す", WS_TABSTOP, kLeft, y[kView] + 34, 180, 28,
            kIdColorReset);
        add(kView, L"STATIC", L"見本", 0, kLeft, y[kView] + 74, kInner, 20, -1);
        add(kView, L"STATIC", L"", SS_OWNERDRAW, kLeft, y[kView] + 96, kInner,
            kHeight - 56 - (y[kView] + 96), kIdColorPreview);

        // Keys.
        HWND keys = add(kKeys, WC_LISTVIEWW, L"",
                        WS_TABSTOP | LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS |
                            LVS_NOSORTHEADER,
                        kLeft, kTop, kInner, 430, kIdKeyList);
        addColumns(keys, {{L"操作", 280}, {L"キー", 270}});
        SendMessageW(keys, LVM_SETEXTENDEDLISTVIEWSTYLE, 0,
                     LVS_EX_FULLROWSELECT | LVS_EX_LABELTIP); // (some are longer than that)
        add(kKeys, L"EDIT", L"", WS_TABSTOP | ES_AUTOHSCROLL, kLeft, kTop + 442, 340, 24, kIdKeyEdit);
        add(kKeys, L"BUTTON", L"割り当てる", WS_TABSTOP, kLeft + 350, kTop + 441, 110, 26, kIdKeySet);
        add(kKeys, L"BUTTON", L"既定に戻す", WS_TABSTOP, kLeft + 470, kTop + 441, 110, 26,
            kIdKeyDefault);
        add(kKeys, L"STATIC",
            L"操作を選び、キーを空白で区切って書きます（例: space Control+j F7）。none でキーなしにします。",
            0, kLeft, kTop + 476, kInner, 36, -1);
        add(kKeys, L"BUTTON", L"ほかの日本語入力に合わせる(&M)...", WS_TABSTOP, kLeft, kTop + 516, 260, 28,
            kIdKeyPreset);

        // The user's words.
        HWND words = add(kWords, WC_LISTVIEWW, L"",
                         WS_TABSTOP | LVS_REPORT | LVS_SHOWSELALWAYS | LVS_NOSORTHEADER, kLeft,
                         kTop, kInner, 236, kIdWordList);
        addColumns(words, {{L"読み", 150}, {L"語", 180}, {L"品詞", 90}, {L"コメント", 135}});
        add(kWords, L"BUTTON", L"追加...", WS_TABSTOP, kLeft, kTop + 246, 100, 28, kIdWordAdd);
        add(kWords, L"BUTTON", L"編集...", WS_TABSTOP, kLeft + 108, kTop + 246, 100, 28, kIdWordEdit);
        add(kWords, L"BUTTON", L"削除", WS_TABSTOP, kLeft + 216, kTop + 246, 100, 28, kIdWordRemove);
        add(kWords, L"BUTTON", L"ファイルから取り込む...", WS_TABSTOP, kLeft + 404, kTop + 246, 180,
            28, kIdWordImport);
        add(kWords, L"STATIC", L"", 0, kLeft, kTop + 282, kInner, 20, kIdWordStatus);
        // Those for a purpose.
        add(kWords, L"BUTTON", L"用途別の辞書のフォルダーを開く", WS_TABSTOP, kLeft, y[kWords], 240,
            28, kIdOpenDictionaries);
        add(kWords, L"STATIC", L"1 つのファイルが 1 つの辞書です。上に書かない辞書は、いつも使います。",
            0, kLeft + 250, y[kWords], kInner - 250, 34, -1);
        // The candidates not to show.
        add(kBlocked, L"STATIC", L"候補に出さない語（変換中に Ctrl+Shift+Delete で加えます）", 0,
            kLeft, kTop, kInner, 20, -1);
        HWND blocked = add(kBlocked, WC_LISTVIEWW, L"",
                           WS_TABSTOP | LVS_REPORT | LVS_SHOWSELALWAYS | LVS_NOSORTHEADER, kLeft,
                           kTop + 28, kInner, 450, kIdBlockedList);
        addColumns(blocked, {{L"読み", 200}, {L"語", 355}});
        add(kBlocked, L"BUTTON", L"出すようにする", WS_TABSTOP, kLeft, kTop + 490, 140, 28,
            kIdBlockedRemove);
        add(kBlocked, L"STATIC", L"", SS_CENTERIMAGE, kLeft + 152, kTop + 490, kInner - 152, 28,
            kIdBlockedStatus);

        // Learning.
        add(kLearning, L"STATIC", L"", 0, kLeft, y[kLearning] + 8, kInner, 36, kIdEncryption);
        add(kLearning, L"BUTTON", L"", WS_TABSTOP, kLeft, y[kLearning] + 48, 220, 28, kIdEncrypt);
        add(kLearning, L"BUTTON", L"暗号化をやめる...", WS_TABSTOP, kLeft + 230, y[kLearning] + 48,
            150, 28, kIdStopEncrypting);
        y[kLearning] += 76;
        add(kLearning, L"STATIC", L"", 0, kLeft, y[kLearning] + 14, kInner, 20, kIdHistoryStatus);
        add(kLearning, L"BUTTON", L"学習をすべて消去...", WS_TABSTOP, kLeft, y[kLearning] + 40, 180,
            28, kIdClearHistory);
        add(kLearning, L"BUTTON", L"文章から学ぶ(&T)...", WS_TABSTOP, kLeft + 190,
            y[kLearning] + 40, 170, 28, kIdLearnFrom);
        add(kLearning, L"BUTTON", L"フォルダーから学ぶ(&D)...", WS_TABSTOP, kLeft + 370,
            y[kLearning] + 40, 200, 28, kIdLearnFolder);
        add(kLearning, L"STATIC", L"", 0, kLeft, y[kLearning] + 84, kInner, 40, kIdStatsSummary);
        add(kLearning, L"STATIC", L"探す(&S)", SS_CENTERIMAGE, kLeft, y[kLearning] + 130, 60, 24,
            -1);
        add(kLearning, L"EDIT", L"", WS_TABSTOP | ES_AUTOHSCROLL, kLeft + 64, y[kLearning] + 130,
            240, 24, kIdHistorySearch);
        add(kLearning, L"BUTTON", L"選んだ候補の学習を削除", WS_TABSTOP, kLeft + kInner - 220,
            y[kLearning] + 128, 220, 28, kIdHistoryRemove);
        add(kLearning, L"STATIC", L"絞り込み(&K)", SS_CENTERIMAGE, kLeft, y[kLearning] + 162, 90, 24,
            -1);
        HWND kinds = add(kLearning, L"COMBOBOX", L"", WS_TABSTOP | CBS_DROPDOWNLIST, kLeft + 94,
                         y[kLearning] + 162, 210, 160, kIdHistoryKind);
        for (const auto &[kind, name] : UserHistory::unusedKinds()) {
            SendMessageW(kinds, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(widen(name).c_str()));
        }
        SendMessageW(kinds, CB_SETCURSEL, 0, 0);
        add(kLearning, L"BUTTON", L"表示中をすべて選ぶ(&L)", WS_TABSTOP, kLeft + kInner - 220,
            y[kLearning] + 160, 220, 28, kIdHistoryAll);
        HWND stats = add(kLearning, WC_LISTVIEWW, L"",
                         WS_TABSTOP | LVS_REPORT | LVS_NOSORTHEADER | LVS_SHOWSELALWAYS, kLeft,
                         y[kLearning] + 196, kInner, kHeight - 72 - (y[kLearning] + 196), kIdStatsList);
        addColumns(stats, {{L"語", 190}, {L"読み", 190}, {L"回数", 60}, {L"最後に選んだ日", 115}});

        // How much was written.
        const int usage = y[kUsage] + 8;
        for (const auto &[left, title, number, conversions, pace] :
             {std::tuple(0, L"今日", kIdUsageToday, kIdUsageTodayConversions, kIdUsageTodayPace),
              std::tuple(220, L"この 30 日", kIdUsageTotal, kIdUsageTotalConversions,
                         kIdUsageTotalPace)}) {
            add(kUsage, L"STATIC", title, 0, kLeft + left, usage, 210, 20, -1);
            SendMessageW(add(kUsage, L"STATIC", L"", 0, kLeft + left, usage + 20, 210, 30, number),
                         WM_SETFONT, reinterpret_cast<WPARAM>(largeFont_), TRUE);
            add(kUsage, L"STATIC", L"", 0, kLeft + left, usage + 50, 210, 20, conversions);
            add(kUsage, L"STATIC", L"", 0, kLeft + left, usage + 70, 210, 20, pace);
        }
        HWND measure = add(kUsage, L"COMBOBOX", L"", WS_TABSTOP | WS_VSCROLL | CBS_DROPDOWNLIST,
                           kLeft, usage + 98, 260, 200, kIdUsageMeasure);
        for (const wchar_t *of : {L"1 日に入力した文字数", L"打つ速さ（毎分の文字数）"}) {
            SendMessageW(measure, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(of));
        }
        SendMessageW(measure, CB_SETCURSEL, 0, 0);
        registerUsageGraph();
        add(kUsage, kUsageGraphClass, L"日ごとのグラフ。数は下の表にあります", 0, kLeft, usage + 130,
            kInner, 190, kIdUsageGraph);
        HWND days = add(kUsage, WC_LISTVIEWW, L"",
                        WS_TABSTOP | LVS_REPORT | LVS_NOSORTHEADER | LVS_SHOWSELALWAYS, kLeft,
                        usage + 330, kInner, kHeight - 104 - (usage + 330), kIdUsageList);
        addColumns(days, {{L"日付", 180},
                          {L"文字数", 90},
                          {L"変換の回数", 95},
                          {L"毎分の文字数", 105},
                          {L"打ち直し", 75}});
        for (const WPARAM numbers : {WPARAM{1}, WPARAM{2}, WPARAM{3}, WPARAM{4}}) {
            LVCOLUMNW column{};
            column.mask = LVCF_FMT;
            column.fmt = LVCFMT_RIGHT;
            SendMessageW(days, LVM_SETCOLUMNW, numbers, reinterpret_cast<LPARAM>(&column));
        }
        add(kUsage, L"BUTTON", L"記録を消す...", WS_TABSTOP, kLeft, kHeight - 94, 140, 28,
            kIdUsageClear);
        add(kUsage, L"STATIC", L"数だけを、このパソコンに残します。", SS_CENTERIMAGE, kLeft + 152,
            kHeight - 94, kInner - 152, 28, -1);

        // New versions.
        const int updates = y[kUpdates] + 10;
        add(kUpdates, L"STATIC", L"", SS_NOPREFIX, kLeft, updates, kInner, 48, kIdUpdateStatus);
        add(kUpdates, L"BUTTON", L"", WS_TABSTOP, kLeft, updates + 52, 220, 30, kIdUpdate);
        add(kUpdates, PROGRESS_CLASSW, L"", 0, kLeft + 232, updates + 58, kInner - 232, 18,
            kIdUpdateProgress);
        add(kUpdates, L"STATIC", L"リリースノート(&N)", SS_CENTERIMAGE, kLeft, updates + 98, 120, 24, -1);
        add(kUpdates, L"COMBOBOX", L"", WS_TABSTOP | WS_VSCROLL | CBS_DROPDOWNLIST, kLeft + 124,
            updates + 98, 310, 300, kIdReleases);
        add(kUpdates, L"BUTTON", L"ブラウザーで開く(&B)", WS_TABSTOP, kLeft + kInner - 140, updates + 97,
            140, 26, kIdReleasePage);
        if (const wchar_t *notes = ReleaseNotesView::className()) {
            add(kUpdates, notes, L"", ReleaseNotesView::kStyle, kLeft, updates + 132, kInner,
                kHeight - 62 - (updates + 132), kIdReleaseNotes);
        }

        // Whether all is there.
        add(kDiagnosis, L"STATIC", L"", 0, kLeft, kTop, kInner, 20, kIdDiagnosisSummary);
        add(kDiagnosis, L"EDIT", L"",
            WS_TABSTOP | WS_BORDER | WS_VSCROLL | ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL, kLeft,
            kTop + 28, kInner, 408, kIdDiagnosis);
        add(kDiagnosis, L"BUTTON", L"もう一度調べる(&R)", WS_TABSTOP, kLeft, kTop + 446, 170, 28,
            kIdDiagnosisAgain);
        add(kDiagnosis, L"BUTTON", L"コピー(&C)", WS_TABSTOP, kLeft + 180, kTop + 446, 110, 28,
            kIdDiagnosisCopy);
        add(kDiagnosis, L"STATIC",
            L"不具合を報告するときに、貼り付けてください。入力した文章、辞書の語、学習した候補、"
            L"ユーザー名は入りません。どこにも送りません。",
            0, kLeft, kTop + 484, kInner, 36, -1);

        // Other.
        add(kOther, L"BUTTON", L"設定ファイルのフォルダーを開く", WS_TABSTOP, kLeft, y[kOther] + 14,
            240, 28, kIdOpenFolder);
        add(kOther, L"STATIC",
            L"バックアップ: 設定、ユーザー辞書、用途別の辞書、学習した候補、候補に出さない語、自分の表（ローマ字、同時押し）を 1 つの"
            L"ファイルにします。入力した語句が入ります。合言葉を決めると暗号化します。",
            0, kLeft, y[kOther] + 58, kInner, 40, -1);
        add(kOther, L"BUTTON", L"ファイルに保存...", WS_TABSTOP, kLeft, y[kOther] + 102, 180, 28,
            kIdBackup);
        add(kOther, L"BUTTON", L"ファイルから戻す...", WS_TABSTOP, kLeft + 190, y[kOther] + 102,
            180, 28, kIdRestore);
        add(kOther, L"STATIC", L"自動バックアップ:", SS_CENTERIMAGE, kLeft, y[kOther] + 142, 120, 24, -1);
        add(kOther, L"COMBOBOX", L"", WS_TABSTOP | CBS_DROPDOWNLIST, kLeft + 124, y[kOther] + 142, 250, 160,
            kIdBackups);
        add(kOther, L"BUTTON", L"これに戻す(&B)...", WS_TABSTOP, kLeft + 384, y[kOther] + 140, 140, 28,
            kIdRestoreMade);
        listBackups();

        add(-1, L"BUTTON", L"はじめに(&G)...", WS_TABSTOP, 16, kHeight - 40, kPagesWidth, 28, kIdGuide);
        trial_.emplace(hwnd_, kIdTrial, font_, dpi_,
                       RECT{px(16), px(kHeight), px(kWidth - 16), px(kHeight + kTrialHeight - 10)},
                       [this](SessionConfig &config) {
                           sessionConfigOf([this](const std::string &key) { return valueNow(key); }, config);
                       });
        add(-1, L"BUTTON", L"OK", WS_TABSTOP | BS_DEFPUSHBUTTON, kWidth - 304, kHeight - 40, 92, 28,
            IDOK);
        add(-1, L"BUTTON", L"キャンセル", WS_TABSTOP, kWidth - 206, kHeight - 40, 92, 28, IDCANCEL);
        add(-1, L"BUTTON", L"適用", WS_TABSTOP, kWidth - 108, kHeight - 40, 92, 28, kIdApply);
    }

    HWND fieldNamed(const char *key) const {
        for (int i = 0; i < kFieldCount; ++i) {
            if (std::string_view(kFields[i].key) == key) {
                return item(kIdFirstField + i);
            }
        }
        return nullptr;
    }

    // The list in step with the field, which is what is saved.
    void showNotation() {
        notation_.prefer(trimmed(windowText(fieldNamed("Notation"))));
        HWND list = item(kIdNotationList);
        for (size_t i = 0; i < notation_.groups().size(); ++i) {
            const auto &group = notation_.groups()[i];
            setCell(list, static_cast<int>(i), 1,
                    group.preferred ? widen(group.forms[*group.preferred].name) : L"");
        }
        showNotationForms();
    }

    // Those of the selected word.
    void showNotationForms() {
        const auto rows = selectedRows(item(kIdNotationList));
        HWND combo = item(kIdNotationForm);
        EnableWindow(combo, !rows.empty());
        SendMessageW(combo, CB_RESETCONTENT, 0, 0);
        if (rows.empty()) {
            return;
        }
        const auto &group = notation_.groups()[static_cast<size_t>(rows.front())];
        SendMessageW(combo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"（決めない）"));
        for (const auto &form : group.forms) {
            SendMessageW(combo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(widen(form.name).c_str()));
        }
        SendMessageW(combo, CB_SETCURSEL, group.preferred ? *group.preferred + 1 : 0, 0);
    }

    void chooseNotation() {
        const auto rows = selectedRows(item(kIdNotationList));
        const LRESULT chosen = SendMessageW(item(kIdNotationForm), CB_GETCURSEL, 0, 0);
        if (rows.empty() || chosen < 0) {
            return;
        }
        const std::string names = notation_.settingWith(
            static_cast<size_t>(rows.front()),
            chosen > 0 ? std::optional<size_t>(static_cast<size_t>(chosen) - 1) : std::nullopt);
        SetWindowTextW(fieldNamed("Notation"), widen(names).c_str()); // (and showNotation)
    }

    // What the server says about the GPU.
    void showGpu() {
        std::wstring text;
        if (Settings::load().getBool("UseGpu", false)) {
            text = widen(gpuStateText(readGpuState(narrow(gpuStatePath()))));
        }
        HWND label = item(kIdGpuStatus);
        if (windowText(label) != text) {
            SetWindowTextW(label, text.c_str());
            InvalidateRect(label, nullptr, TRUE);
        }
    }

    void showPage(int page) {
        if (page == kModel) {
            showGpu();
            SetTimer(hwnd_, kGpuTimer, 1000, nullptr); // (it takes a moment)
        } else {
            KillTimer(hwnd_, kGpuTimer);
        }
        if (page == kBlocked) {
            loadBlocked(); // (blocked while the window was open)
        } else if (page == kLearning) {
            showHistory(); // (learned meanwhile)
            loadEncryption();
        } else if (page == kUsage) {
            loadUsage();
        }
        if (page != kFound) {
            page_ = page;
        }
        SendMessageW(item(kIdPages), LB_SETCURSEL,
                     page == kFound ? static_cast<WPARAM>(-1) : static_cast<WPARAM>(page), 0);
        for (int i = 0; i < kPageCount; ++i) {
            for (const HWND control : pages_[i]) {
                ShowWindow(control, i == page ? SW_SHOW : SW_HIDE);
            }
        }
        if (page == kDiagnosis) {
            showDiagnosis();
        }
        translator_->show(); // (its progress is seen on its page only)
        languageModel_->show();
        if (page == kUpdates) {
            // (Who does not want Aster to look for them is not to be surprised, either.)
            updates_->open(SendMessageW(fieldNamed("CheckForUpdates"), BM_GETCHECK, 0, 0) == BST_CHECKED);
        }
    }

    // Whether something in the window has not been saved.
    bool changed() const {
        for (int i = 0; i < kFieldCount; ++i) {
            if (value(i) != loaded_[i]) {
                return true;
            }
        }
        return std::any_of(keys_.begin(), keys_.end(), [this](const KeyRow &key) {
            const auto loaded = loadedKeys_.find(key.key);
            return loaded == loadedKeys_.end() || loaded->second != key.value;
        });
    }

    // Closes the window, for that of the version that was installed. False: it has to stay.
    bool closeForUpdate() {
        if (!IsWindowEnabled(hwnd_) || changed()) { // (or another one is open over it)
            return false;
        }
        updated_ = true;
        DestroyWindow(hwnd_);
        return true;
    }

    // Searching -----------------------------------------------------------------

    struct Place {
        std::wstring label;
        int page;
        int control;
        int row = -1; // in the list of keys
    };

    // What is in the window besides the settings.
    std::vector<Place> places() const {
        std::vector<Place> all;
        for (int i = 0; i < kFieldCount; ++i) {
            all.push_back({widen(kFields[i].label), pageOf(kFields[i]), kIdFirstField + i});
        }
        for (const auto &[label, page, control] :
             {std::tuple<const wchar_t *, int, int>{L"ローマ字表を編集する（キーとかなの割り当て、インポート）", kInput, kIdEditRomaji},
              {L"同時に押して語を入れるキーの組を編集する（D+S → です）", kInput, kIdEditChords},
              {L"同時押しの判定を自分の指に合わせる", kInput, kIdFitChords},
              {L"かな配列の定義ファイルを読み込む（新下駄、薙刀式、月、飛鳥、NICOLA、やまぶき、紅皿）", kInput, kIdImportLayout},
              {L"ユーザー辞書の語を追加・編集・削除する", kWords, kIdWordList},
              {L"ほかの IME の辞書をファイルから取り込む（インポート）", kWords, kIdWordImport},
              {L"用途別の辞書のフォルダーを開く", kWords, kIdOpenDictionaries},
              {L"候補に出さない語をまた出すようにする", kBlocked, kIdBlockedList},
              {L"自分の表記を決める（サーバー / サーバ など）", kNotation, kIdOwnNotation},
              {L"表記のひな形から選ぶ（公用文、技術文書、小説）", kNotation, kIdNotationStyles},
              {L"学習した候補から、いつもの表記を探す", kNotation, kIdNotationLearned},
              {L"言語モデルを取得する、削除する（同音語の取り違えを減らす）", kModel, kIdLanguageModel},
              {L"学習をすべて消去する", kLearning, kIdClearHistory},
              {L"文章から学ぶ（自分で書いたテキスト、Word、PDF、フォルダー）", kLearning, kIdLearnFrom},
              {L"学習した候補を探して削除する、よく選ぶ候補を見る", kLearning, kIdHistorySearch},
              {L"入力の記録を消す", kUsage, kIdUsageClear},
              {L"Aster を新しい版に更新する（アップデート、バージョン）", kUpdates, kIdUpdate},
              {L"リリースノートを読む（変更点、更新履歴）", kUpdates, kIdReleases},
              {L"うまく動かないときに調べる（診断、不具合の報告、モデルや辞書の有無）", kDiagnosis, kIdDiagnosis},
              {L"設定ファイルのフォルダーを開く", kOther, kIdOpenFolder},
              {L"バックアップをファイルに保存する", kOther, kIdBackup},
              {L"バックアップをファイルから戻す", kOther, kIdRestore},
              {L"自動バックアップに戻す（復元）", kOther, kIdBackups}}) {
            all.push_back({label, page, control});
        }
        for (size_t i = 0; i < keys_.size(); ++i) {
            all.push_back({L"キー: " + keys_[i].label, kKeys, kIdKeyList, static_cast<int>(i)});
        }
        return all;
    }

    // What can be chosen in a list (かな入力), but not the fonts.
    std::string choicesIn(int id) const {
        std::string all;
        HWND control = item(id);
        wchar_t type[32] = {};
        GetClassNameW(control, type, 32);
        if (lstrcmpiW(type, L"COMBOBOX") == 0 &&
            kFields[id - kIdFirstField].kind != Kind::Font) {
            const LRESULT count = SendMessageW(control, CB_GETCOUNT, 0, 0);
            for (LRESULT i = 0; i < count; ++i) {
                std::wstring text(
                    static_cast<size_t>(std::max<LRESULT>(
                        SendMessageW(control, CB_GETLBTEXTLEN, static_cast<WPARAM>(i), 0), 0)) + 1,
                    L'\0');
                SendMessageW(control, CB_GETLBTEXT, static_cast<WPARAM>(i),
                             reinterpret_cast<LPARAM>(text.data()));
                all += " " + narrow(text.c_str());
            }
        }
        return all;
    }

    void search() {
        const std::string query = trimmed(windowText(item(kIdSearch)));
        if (query.empty()) {
            found_.clear();
            SendMessageW(item(kIdFound), LVM_DELETEALLITEMS, 0, 0);
            showPage(page_);
            return;
        }
        found_.clear();
        for (auto &place : places()) {
            std::string text = narrow(place.label);
            if (place.control >= kIdFirstField) { // by its name in config.ini too
                text += std::string(" ") + kFields[place.control - kIdFirstField].key;
                text += choicesIn(place.control);
            } else if (place.row >= 0) {
                text += " " + keys_[static_cast<size_t>(place.row)].key;
            }
            if (findsSetting(text + " " + nameOf(static_cast<SettingsPage>(place.page)), query)) {
                found_.push_back(std::move(place));
            }
        }
        HWND list = item(kIdFound);
        SendMessageW(list, WM_SETREDRAW, FALSE, 0);
        SendMessageW(list, LVM_DELETEALLITEMS, 0, 0);
        for (size_t i = 0; i < found_.size(); ++i) {
            addRow(list, static_cast<int>(i), {found_[i].label, pageName(found_[i].page)});
        }
        SendMessageW(list, WM_SETREDRAW, TRUE, 0);
        if (!found_.empty()) {
            selectRow(list, 0);
        }
        SetWindowTextW(item(kIdFoundStatus), found_.empty()
                                                 ? L"見つかりません。"
                                                 : L"選ぶと、その設定に移ります。");
        showPage(kFound);
    }

    // Goes to what was chosen among the found ones.
    void goToFound() {
        const auto rows = selectedRows(item(kIdFound));
        if (rows.empty() || static_cast<size_t>(rows.front()) >= found_.size()) {
            return;
        }
        const Place place = found_[static_cast<size_t>(rows.front())];
        showPage(place.page);
        if (place.row >= 0) {
            selectRow(item(kIdKeyList), place.row);
        }
        SetFocus(item(place.control));
    }

    bool searching() const { return IsWindowVisible(item(kIdFound)); }

    // Settings ----------------------------------------------------------------

    // `only`: these settings, and nothing else.
    void load(const std::map<std::string, std::string> *only = nullptr) {
        const Settings settings = Settings::load();
        for (int i = 0; i < kFieldCount; ++i) {
            const SettingField &field = kFields[i];
            if (only && !only->count(field.key)) {
                continue;
            }
            HWND control = item(kIdFirstField + i);
            switch (field.kind) {
            case Kind::Check:
                SendMessageW(control, BM_SETCHECK,
                             settings.getBool(field.key, std::string(field.fallback) == "true")
                                 ? BST_CHECKED : BST_UNCHECKED, 0);
                break;
            case Kind::KanaInput:
                choose(control, field, settings.getBool(field.key, false) ? "true" : "false");
                break;
            case Kind::Choice:
                choose(control, field, settings.get(field.key, field.fallback));
                break;
            case Kind::Number:
                SetWindowTextW(control,
                               std::to_wstring(settings.getInt(field.key, std::atoi(field.fallback),
                                                               field.min, field.max)).c_str());
                break;
            case Kind::Text:
            case Kind::Key:
            case Kind::Color:
                SetWindowTextW(control, widen(settings.get(field.key, field.fallback)).c_str());
                break;
            case Kind::Font:
                SetWindowTextW(control, widen(settings.get(field.key, field.fallback)).c_str());
                break;
            case Kind::ColorScheme:
                SendMessageW(control, CB_SETCURSEL,
                             static_cast<WPARAM>(ColorSettings::read([&](const char *key) {
                                                     return settings.get(key);
                                                 }).scheme),
                             0);
                break;
            case Kind::RomajiTable: {
                listRomaji();
                showRomaji(settings.get(field.key));
                break;
            }
            case Kind::ChordTable: listChords(settings.get(field.key)); break;
            case Kind::KanaLayout: listLayouts(settings.get(field.key)); break;
            }
            loaded_[i] = value(i);
        }

        if (only) { // (those keys: setKeys)
            return;
        }
        keys_.clear();
        auto addKey = [&](const char *key, const char *fallback, const std::wstring &label, bool hotkey) {
            keys_.push_back({key, fallback, label, settings.get(key), hotkey});
            loadedKeys_[key] = keys_.back().value;
        };
        addKey("KeyToggle", "Zenkaku_Hankaku Alt+grave", L"Aster のオン / オフ", true);
        addKey("KeyOn", "Ime_On", L"Aster をオンにする", true);
        addKey("KeyOff", "Ime_Off", L"Aster をオフにする", true);
        for (const auto &action : keyActions()) {
            addKey((std::string("Key") + action.name).c_str(), action.defaults,
                   widen(action.description), false);
        }
        HWND list = item(kIdKeyList);
        SendMessageW(list, LVM_DELETEALLITEMS, 0, 0);
        for (size_t i = 0; i < keys_.size(); ++i) {
            addRow(list, static_cast<int>(i), {keys_[i].label, shownKeys(keys_[i])});
        }
        selectRow(list, 0);
    }

    // Shows which one it is (none of them: the first, which is the default).
    static void choose(HWND control, const SettingField &field, const std::string &now) {
        const auto choices = choicesOf(field);
        const auto it = std::find_if(choices.begin(), choices.end(),
                                     [&](const SettingChoice &choice) { return now == choice.value; });
        SendMessageW(control, CB_SETCURSEL,
                     it == choices.end() ? 0 : static_cast<WPARAM>(it - choices.begin()), 0);
    }

    static std::wstring shownKeys(const KeyRow &row) {
        const std::string &keys = row.value.empty() ? row.fallback : row.value;
        return keys.empty() || keys == "none" ? L"（なし）" : widen(keys);
    }

    // The same by its name, or as it was saved if it is not in the window.
    std::string valueNow(const std::string &key) const {
        for (int i = 0; i < kFieldCount; ++i) {
            if (key == kFields[i].key) {
                return value(i);
            }
        }
        for (const auto &row : keys_) {
            if (row.key == key) {
                return row.value;
            }
        }
        return Settings::load().get(key);
    }

    // The settings of a session, as the text service makes them (but for what depends on the
    // application), for a field to try them in.
    void sessionConfigOf(const SettingValue &of, SessionConfig &config) const {
        readSettings(of, config);
        if (const std::string name = of("RomajiTable"); !name.empty()) {
            config.romajiTable = RomajiTable::load(narrow(romajiTablePath(name)), config.keepRepeats);
        }
        if (const std::string name = of("KanaLayout"); !name.empty()) {
            setKanaLayout(KanaLayout::load(narrow(kanaLayoutPath(name))), config);
        }
        readSymbols(of, config);
        if (const std::string name = of("ChordTable"); !name.empty()) {
            config.chordTable = ChordTable::load(narrow(chordTablePath(name)));
        }
        for (const auto &action : keyActions()) {
            if (const std::string keys = of(std::string("Key") + action.name); !keys.empty()) {
                config.keymap.set(action.action, parseKeyBindings(keys));
            }
        }
    }

    // The first settings: chosen one after the other, they go into the window and are saved.
    void openGuideWindow() {
        const auto changes = openGuide(
            hwnd_, font_, dpi_, [this](const std::string &key) { return valueNow(key); },
            [this](const SettingValue &of, SessionConfig &config) { sessionConfigOf(of, config); });
        if (changes.empty()) {
            return;
        }
        if (!Settings::save(changes)) {
            MessageBoxW(hwnd_, (L"設定を保存できません。\n" + Settings::path()).c_str(), L"Aster の設定",
                        MB_OK | MB_ICONERROR);
            return;
        }
        load(&changes); // (what else was changed in the window stays there)
        setKeys(changes);
        for (const auto &[key, value] : changes) {
            if (loadedKeys_.count(key) > 0) {
                loadedKeys_[key] = value;
            }
        }
        tellServer(protocol::Type::Preload); // (which reads them)
        trial_->reload();
    }

    // What is set in the window, as config.ini has it ("": the default).
    std::string value(int i) const {
        const SettingField &field = kFields[i];
        HWND control = item(kIdFirstField + i);
        std::string now;
        switch (field.kind) {
        case Kind::Check:
            now = SendMessageW(control, BM_GETCHECK, 0, 0) == BST_CHECKED ? "true" : "false";
            break;
        case Kind::KanaInput:
        case Kind::Choice:
        case Kind::ColorScheme: {
            const auto choices = choicesOf(field);
            now = choices[static_cast<size_t>(std::clamp<LRESULT>(
                              SendMessageW(control, CB_GETCURSEL, 0, 0), 0,
                              static_cast<LRESULT>(choices.size()) - 1))].value;
            break;
        }
        case Kind::RomajiTable:
            now = trimmed(windowText(control));
            if (now == narrow(kRomajiStandard)) {
                now.clear();
            } else if (now == narrow(kRomajiAzik)) {
                now = "azik";
            } else if (now == narrow(kRomajiOwn)) {
                now = kOwnRomajiTable;
            }
            break;
        case Kind::ChordTable:
        case Kind::KanaLayout: {
            const auto &names = kFields[i].kind == Kind::ChordTable ? chordNames_ : layoutNames_;
            const LRESULT chosen = SendMessageW(control, CB_GETCURSEL, 0, 0);
            now = chosen >= 0 && chosen < static_cast<LRESULT>(names.size())
                      ? names[static_cast<size_t>(chosen)]
                      : std::string();
            break;
        }
        case Kind::Color:
            now = trimmed(windowText(control));
            if (const auto color = parseColor(now)) {
                now = formatColor(*color);
            }
            break;
        default:
            now = trimmed(windowText(control));
            break;
        }
        return now == field.fallback ? std::string() : now;
    }

    void complain(int page, HWND control, const std::wstring &text) {
        showPage(page);
        MessageBoxW(hwnd_, text.c_str(), L"Aster の設定", MB_OK | MB_ICONWARNING);
        SetFocus(control);
    }

    // Writes what changed. False: something is wrong, and was told.
    bool apply() {
        // (Keys written but not yet assigned.)
        if (const int row = keyRow(); row >= 0) {
            const KeyRow &key = keys_[static_cast<size_t>(row)];
            const std::string text = trimmed(windowText(item(kIdKeyEdit)));
            if (text != (key.value.empty() ? key.fallback : key.value) && !setKey(text)) {
                return false;
            }
        }
        std::map<std::string, std::string> changes;
        for (int i = 0; i < kFieldCount; ++i) {
            const SettingField &field = kFields[i];
            const std::string now = value(i);
            if (now == loaded_[i]) {
                continue;
            }
            HWND control = item(kIdFirstField + i);
            if (const std::string problem = settingProblem(field, now); !problem.empty()) {
                complain(pageOf(field), control, widen(problem));
                return false;
            }
            if (field.kind == Kind::Color && !now.empty() && !parseColor(now)) {
                complain(pageOf(field), control,
                         L"「" + widen(field.label) +
                             L"」の色は #RRGGBB の形で書いてください（例: #E4DAF6）。");
                return false;
            }
            if (field.kind == Kind::RomajiTable && !now.empty() && now != "azik" &&
                !RomajiTable::load(narrow(romajiTablePath(now)))) {
                complain(pageOf(field), control, kNoRomaji);
                return false;
            }
            if (field.kind == Kind::ChordTable && !now.empty() &&
                !ChordTable::load(narrow(chordTablePath(now)))) {
                complain(pageOf(field), control, kNoChords);
                return false;
            }
            if (field.kind == Kind::KanaLayout && !now.empty() &&
                !KanaLayout::load(narrow(kanaLayoutPath(now)))) {
                complain(pageOf(field), control, L"このかな配列のファイルを読み込めません。");
                return false;
            }
            changes[field.key] = now;
        }
        for (const auto &row : keys_) {
            if (row.value != loadedKeys_[row.key]) {
                changes[row.key] = row.value;
            }
        }
        if (changes.empty()) {
            return true;
        }
        if (!Settings::save(changes)) {
            MessageBoxW(hwnd_, (L"設定を保存できません。\n" + Settings::path()).c_str(),
                        L"Aster の設定", MB_OK | MB_ICONERROR);
            return false;
        }
        for (int i = 0; i < kFieldCount; ++i) {
            loaded_[i] = value(i);
        }
        for (const auto &row : keys_) {
            loadedKeys_[row.key] = row.value;
        }
        tellServer(protocol::Type::Preload); // reads the settings again
        return true;
    }

    // The romaji table ------------------------------------------------------------

    static int fieldOf(Kind kind) { // the only one
        int i = 0;
        while (kFields[i].kind != kind) {
            ++i;
        }
        return i;
    }

    static int romajiField() { return fieldOf(Kind::RomajiTable); }

    // The tables to choose from.
    void listRomaji() {
        HWND combo = item(kIdFirstField + romajiField());
        SendMessageW(combo, CB_RESETCONTENT, 0, 0);
        for (const wchar_t *name : {kRomajiStandard, kRomajiAzik, kRomajiOwn}) {
            if (name != kRomajiOwn || RomajiTable::load(narrow(romajiTablePath(kOwnRomajiTable)))) {
                SendMessageW(combo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(name));
            }
        }
    }

    void showRomaji(const std::string &name) {
        SetWindowTextW(item(kIdFirstField + romajiField()),
                       name.empty()              ? kRomajiStandard
                       : name == "azik"          ? kRomajiAzik
                       : name == kOwnRomajiTable ? kRomajiOwn
                                                 : widen(name).c_str());
    }

    void editRomaji() {
        const int field = romajiField();
        const std::string name = value(field);
        RomajiEditor editor(readTable(romajiTablePath("azik")));
        if (name == "azik" ? !editor.start(RomajiEditor::Base::Azik)
                           : !name.empty() && !editor.open(readTable(romajiTablePath(name)))) {
            complain(pageOf(kFields[field]), item(kIdFirstField + field), kNoRomaji);
            return;
        }
        editRomajiTable(hwnd_, font_, dpi_, editor, [&](HWND window) {
            return saveRomaji(window, editor, name == kOwnRomajiTable);
        });
    }

    // Keeps the table, and has it used, at once. `own`: it was the user's own
    // table before. False: not saved.
    bool saveRomaji(HWND window, const RomajiEditor &editor, bool own) {
        const std::wstring path = romajiTablePath(kOwnRomajiTable);
        std::error_code ec;
        const bool changed = editor.changed(); // (always without a base)
        if (changed && !own && std::filesystem::exists(path, ec) &&
            MessageBoxW(window, L"前に作った「自分の表」があります。この表に置き換えますか？",
                        L"Aster の設定", MB_OKCANCEL | MB_ICONQUESTION) != IDOK) {
            return false;
        }
        const std::string name = changed                                     ? kOwnRomajiTable
                                 : editor.base() == RomajiEditor::Base::Azik ? "azik"
                                                                             : "";
        if ((changed && !writeTable(path, editor.text())) ||
            !Settings::save({{kFields[romajiField()].key, name}})) {
            MessageBoxW(window, L"保存できません。", L"Aster の設定", MB_OK | MB_ICONERROR);
            return false;
        }
        if (!changed && own) {
            removeFile(linkTarget(std::filesystem::path(path)));
        }
        listRomaji();
        showRomaji(name);
        loaded_[romajiField()] = name;
        return true;
    }

    // The table of chords ---------------------------------------------------------

    // The tables to choose from, with the one that is `name`.
    void listChords(const std::string &name) {
        HWND combo = item(kIdFirstField + fieldOf(Kind::ChordTable));
        std::error_code ec;
        SendMessageW(combo, CB_RESETCONTENT, 0, 0);
        chordNames_.clear();
        auto add = [&](const std::string &one, const std::wstring &text) {
            SendMessageW(combo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(text.c_str()));
            if (one == name) {
                SendMessageW(combo, CB_SETCURSEL, chordNames_.size(), 0);
            }
            chordNames_.push_back(one);
        };
        add("", L"使わない");
        add(kStandardChordTable, L"付属の表");
        if (name == kOwnChordTable ||
            std::filesystem::exists(chordTablePath(kOwnChordTable), ec)) {
            add(kOwnChordTable, L"自分の表");
        }
        if (std::find(chordNames_.begin(), chordNames_.end(), name) == chordNames_.end()) {
            add(name, widen(name));
        }
        showChords();
    }

    // How many chords the table has, and what cannot be used.
    void showChords() {
        const std::string name = value(fieldOf(Kind::ChordTable));
        const auto table = name.empty() ? nullptr : ChordTable::load(narrow(chordTablePath(name)));
        const std::wstring text = name.empty() ? L"D と S を同時に押すと「です」のように、語を 1 回で入れます。"
                                  : table      ? widen(describeChords(*table))
                                               : kNoChords;
        if (text != windowText(item(kIdChordStatus))) {
            SetWindowTextW(item(kIdChordStatus), text.c_str());
        }
    }

    // The user's own table: at first a copy of the one that comes with Aster. It is used at
    // once.
    void editChords() {
        const std::wstring path = chordTablePath(kOwnChordTable);
        const std::string standard = readTable(chordTablePath(kStandardChordTable));
        std::error_code ec;
        const auto own =
            std::filesystem::exists(path, ec) ? fileContents(path) : std::optional(standard);
        if (!own) {
            MessageBoxW(hwnd_, (L"ファイルを読み込めません。\n" + path).c_str(), L"Aster の設定",
                        MB_OK | MB_ICONERROR);
            return;
        }
        ChordEditor editor(standard, *own);
        const auto save = [&](HWND window) {
            const int field = fieldOf(Kind::ChordTable);
            if (!writeTable(path, editor.text())) {
                MessageBoxW(window, (L"保存できません。\n" + path).c_str(), L"Aster の設定",
                            MB_OK | MB_ICONERROR);
                return false;
            }
            if (!Settings::save({{kFields[field].key, kOwnChordTable}})) {
                MessageBoxW(window, (L"設定を保存できません。\n" + Settings::path()).c_str(),
                            L"Aster の設定", MB_OK | MB_ICONERROR);
                return false;
            }
            listChords(kOwnChordTable);
            loaded_[field] = kOwnChordTable;
            return true;
        };
        const auto suggest = [&editor] {
            UserHistory history;
            history.load(narrow(historyPath()));
            std::vector<std::pair<std::string, size_t>> readings;
            for (const auto &entry : history.entries()) {
                readings.emplace_back(entry.reading, static_cast<size_t>(entry.count));
            }
            return suggestChords(readings, editor);
        };
        if (editChordTable(hwnd_, font_, dpi_, editor, save, suggest) && !openText(path)) {
            MessageBoxW(hwnd_,
                        (L"ファイルを開けません。テキストエディターで開いてください。\n" + path).c_str(),
                        L"Aster の設定", MB_OK | MB_ICONWARNING);
        }
    }

    // Finds the times of keys pressed together, of the layout or of romaji, as it is chosen now.
    // They are saved with the others.
    void fitChords() {
        const auto chosen = [this](Kind kind) { return value(fieldOf(kind)); };
        const std::string layoutName = chosen(Kind::KanaLayout), table = chosen(Kind::ChordTable);
        const auto layout =
            layoutName.empty() ? nullptr : KanaLayout::load(narrow(kanaLayoutPath(layoutName)));
        HWND field = fieldNamed("ChordTiming");
        const auto found = fitTiming(
            hwnd_, font_, dpi_, layout,
            table.empty() ? nullptr : ChordTable::load(narrow(chordTablePath(table))),
            ChordTiming::parse(trimmed(windowText(field))).value_or(ChordTiming()),
            parseKeyBinding(trimmed(windowText(fieldNamed("ThumbLeftKey")))),
            parseKeyBinding(trimmed(windowText(fieldNamed("ThumbRightKey")))));
        if (found) {
            SetWindowTextW(field, widen(found->text()).c_str());
        }
    }

    // The user's own kana layout ---------------------------------------------------

    void listLayouts(const std::string &name) {
        HWND combo = item(kIdFirstField + fieldOf(Kind::KanaLayout));
        std::error_code ec;
        SendMessageW(combo, CB_RESETCONTENT, 0, 0);
        layoutNames_.clear();
        auto add = [&](const std::string &one, const std::wstring &text) {
            SendMessageW(combo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(text.c_str()));
            if (one == name) {
                SendMessageW(combo, CB_SETCURSEL, layoutNames_.size(), 0);
            }
            layoutNames_.push_back(one);
        };
        add("", L"使わない");
        const std::wstring own = kanaLayoutPath(kOwnKanaLayout);
        if (name == kOwnKanaLayout || std::filesystem::exists(own, ec)) {
            const auto layout = KanaLayout::load(narrow(own));
            add(kOwnKanaLayout,
                layout && !layout->name().empty() ? widen(layout->name()) : L"自分の配列");
        }
        if (std::find(layoutNames_.begin(), layoutNames_.end(), name) == layoutNames_.end()) {
            add(name, widen(name));
        }
    }

    // A copy of the file is kept, in UTF-8, and used from now on.
    void importLayout() {
        wchar_t given[MAX_PATH] = {}; // (tests)
        const std::wstring path =
            GetEnvironmentVariableW(L"ASTER_LAYOUT_FILE", given, MAX_PATH) != 0
                ? std::wstring(given)
                : chooseFile(L"かな配列の定義ファイル（やまぶきの .yab、紅皿の .bnz）",
                             L"かな配列 (*.yab;*.bnz;*.txt)\0*.yab;*.bnz;*.txt\0すべてのファイル\0*.*\0");
        if (path.empty()) {
            return;
        }
        const auto bytes = fileContents(path);
        auto text = bytes ? decodeText(*bytes) : std::nullopt;
        if (bytes && !text) { // of Windows from before UTF-8, as most of these files are
            text = fromShiftJis(*bytes);
        }
        const auto layout = text ? KanaLayout::parse(*text) : nullptr;
        if (!layout) {
            MessageBoxW(hwnd_,
                        L"かな配列の定義が見つかりません。やまぶきの .yab か、紅皿の .bnz のファイルを選んでください。",
                        L"Aster の設定", MB_OK | MB_ICONWARNING);
            return;
        }
        const std::wstring own = kanaLayoutPath(kOwnKanaLayout);
        const int field = fieldOf(Kind::KanaLayout);
        if (!writeTable(own, *text) || !Settings::save({{kFields[field].key, kOwnKanaLayout}})) {
            MessageBoxW(hwnd_, (L"保存できません。\n" + own).c_str(), L"Aster の設定", MB_OK | MB_ICONERROR);
            return;
        }
        listLayouts(kOwnKanaLayout);
        loaded_[field] = kOwnKanaLayout;
        MessageBoxW(hwnd_,
                    (widen(describeLayout(*layout)) +
                     L"\n\nこれからは、この配列でかなを打ちます。「入力方式」、ローマ字表、同時押し、親指シフトは使いません。"
                     L"親指キーは、「左親指キー」と「右親指キー」です。")
                        .c_str(),
                    L"Aster の設定", MB_OK | MB_ICONINFORMATION);
    }

    // The user's own ways to write words, used at once.
    void editOwnNotation() {
        const std::wstring path = ownNotationPath();
        auto own = OwnNotation::load(narrow(path));
        if (!own) {
            MessageBoxW(hwnd_, (L"ファイルを読み込めません。\n" + path).c_str(), L"Aster の設定",
                        MB_OK | MB_ICONERROR);
            return;
        }
        editNotation(hwnd_, font_, dpi_, *own, [&](HWND window) {
            if (!writeTable(path, own->text())) {
                MessageBoxW(window, (L"保存できません。\n" + path).c_str(), L"Aster の設定",
                            MB_OK | MB_ICONERROR);
                return false;
            }
            tellServer(protocol::Type::Preload); // (reads it)
            return true;
        });
    }

    // Several ways to write at once: as one writes by what was learned, or as one of some styles
    // has it. The fields are changed, to be saved with the others.
    void findStyle() {
        Dictionary dictionary;
        Connection connection;
        const auto data = std::filesystem::path(notationPath()).parent_path();
        if (!dictionary.load(toU8Path(data / L"dictionary.tsv")) ||
            !connection.load(toU8Path(data / L"mozc-connection.txt"), toU8Path(data / L"mozc-pos.txt"))) {
            MessageBoxW(hwnd_, L"辞書のデータがありません。", L"Aster の設定", MB_OK | MB_ICONINFORMATION);
            return;
        }
        const LatticeConverter lattice(dictionary, connection);
        UserHistory history;
        history.load(narrow(historyPath()));
        std::vector<WrittenText> written;
        for (const auto &entry : history.entries()) {
            written.push_back({entry.reading, entry.text, static_cast<size_t>(std::max(entry.count, 1))});
        }
        const auto own = OwnNotation::load(narrow(ownNotationPath()));
        const auto changes = changesByTexts(written, styleSettings(), notation_, own.value_or(OwnNotation()),
                                            {&dictionary, &connection, &lattice, nullptr});
        if (changes.empty()) {
            MessageBoxW(hwnd_,
                        L"すすめる表記は見つかりませんでした。同じ語を 3 回以上、ほとんど同じ形で選ぶと、出せるようになります。",
                        L"Aster の設定", MB_OK | MB_ICONINFORMATION);
            return;
        }
        changeStyle(chooseStyleChanges(
            hwnd_, font_, dpi_, L"学習した候補から探す",
            L"これまでに選んだ候補で、ほとんど同じ形で書いていたものです（8 割以上）。", {},
            [&changes](size_t) { return changes; }));
    }

    void chooseStyle() {
        const auto own = OwnNotation::load(narrow(ownNotationPath()));
        changeStyle(chooseStyleChanges(
            hwnd_, font_, dpi_, L"ひな形から選ぶ",
            L"文書の種類に合わせて、表記の設定をまとめて変えます。変えたくないものは、印を外してください。",
            writingStyles(), [&](size_t style) {
                return changesForStyle(style, styleSettings(), notation_, own.value_or(OwnNotation()));
            }));
    }

    // As they are in the window.
    SettingValue styleSettings() const {
        return [this](const std::string &key) {
            for (int i = 0; i < kFieldCount; ++i) {
                if (key == kFields[i].key) {
                    return value(i);
                }
            }
            return std::string();
        };
    }

    void changeStyle(const std::vector<StyleChange> &changes) {
        const std::wstring path = ownNotationPath();
        const auto own = OwnNotation::load(narrow(path));
        if (changes.empty() || !own) {
            return;
        }
        const StyleResult result = withStyleChanges(changes, notation_, *own);
        for (int i = 0; i < kFieldCount; ++i) {
            const auto found = result.settings.find(kFields[i].key);
            if (found == result.settings.end()) {
                continue;
            }
            HWND control = item(kIdFirstField + i);
            if (kFields[i].kind == Kind::Check) {
                SendMessageW(control, BM_SETCHECK, found->second == "true" ? BST_CHECKED : BST_UNCHECKED, 0);
            } else if (kFields[i].kind == Kind::Choice) {
                const auto choices = choicesOf(kFields[i]);
                for (size_t c = 0; c < choices.size(); ++c) {
                    if (found->second == choices[c].value) {
                        SendMessageW(control, CB_SETCURSEL, c, 0);
                    }
                }
            } else {
                SetWindowTextW(control, widen(found->second).c_str()); // (and showNotation)
            }
        }
        if (result.own && !writeTable(path, result.own->text())) {
            MessageBoxW(hwnd_, (L"保存できません。\n" + path).c_str(), L"Aster の設定", MB_OK | MB_ICONERROR);
        } else if (result.own) {
            tellServer(protocol::Type::Preload); // (reads it)
        }
    }

    // Opens a file as Windows does, or with the program in $ASTER_EDITOR (tests).
    bool openText(const std::wstring &path) {
        wchar_t editor[MAX_PATH] = {};
        const DWORD length = GetEnvironmentVariableW(L"ASTER_EDITOR", editor, MAX_PATH);
        const bool set = length > 0 && length < MAX_PATH;
        const std::wstring quoted = L"\"" + path + L"\"";
        const HINSTANCE result =
            ShellExecuteW(hwnd_, L"open", set ? editor : path.c_str(), set ? quoted.c_str() : nullptr,
                          nullptr, SW_SHOWNORMAL);
        return reinterpret_cast<INT_PTR>(result) > 32;
    }

    // The user's own texts. (Tests name them in $ASTER_TEXTS, with | between.)
    std::vector<std::wstring> chooseTexts() {
        std::vector<std::wstring> files;
        std::wstring names(32768, L'\0');
        if (const DWORD n = GetEnvironmentVariableW(L"ASTER_TEXTS", names.data(),
                                                    static_cast<DWORD>(names.size()));
            n > 0 && n < names.size()) {
            std::wistringstream parts(names.substr(0, n));
            for (std::wstring file; std::getline(parts, file, L'|');) {
                files.push_back(file);
            }
            return files;
        }
        OPENFILENAMEW open{};
        open.lStructSize = sizeof(open);
        open.hwndOwner = hwnd_;
        open.lpstrFilter = L"文書 (*.txt;*.md;*.docx;*.odt;*.epub;*.pdf;*.html;*.csv)\0"
                           L"*.txt;*.md;*.docx;*.odt;*.epub;*.pdf;*.html;*.htm;*.csv\0"
                           L"すべてのファイル\0*.*\0";
        open.lpstrFile = names.data();
        open.nMaxFile = static_cast<DWORD>(names.size());
        open.lpstrTitle = L"自分で書いた文章を選ぶ（いくつでも）";
        open.Flags = OFN_FILEMUSTEXIST | OFN_HIDEREADONLY | OFN_NOCHANGEDIR | OFN_EXPLORER |
                     OFN_ALLOWMULTISELECT;
        if (!GetOpenFileNameW(&open)) {
            return files;
        }
        // One path, or a folder and the names in it, each with a zero after it.
        const std::wstring first = names.c_str();
        for (size_t at = first.size() + 1; at < names.size() && names[at] != L'\0';
             at += files.back().size() - first.size()) {
            files.push_back(first + L'\\' + (names.c_str() + at));
        }
        if (files.empty()) {
            files.push_back(first);
        }
        return files;
    }

    // (The same in the tests, where it is the only one.)
    std::wstring chooseFolder(const std::wstring &last) {
        wchar_t named[1024] = {};
        if (const DWORD n = GetEnvironmentVariableW(L"ASTER_TEXTS", named, 1024); n > 0 && n < 1024) {
            return named;
        }
        std::wstring chosen;
        const bool initialized = SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED));
        IFileOpenDialog *dialog = nullptr;
        if (SUCCEEDED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER,
                                       IID_PPV_ARGS(&dialog)))) {
            DWORD options = 0;
            dialog->GetOptions(&options);
            dialog->SetOptions(options | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM);
            dialog->SetTitle(L"自分で書いた文書のあるフォルダーを選ぶ");
            IShellItem *item = nullptr;
            if (!last.empty() &&
                SUCCEEDED(SHCreateItemFromParsingName(last.c_str(), nullptr, IID_PPV_ARGS(&item)))) {
                dialog->SetFolder(item);
                item->Release();
            }
            item = nullptr;
            if (SUCCEEDED(dialog->Show(hwnd_)) && SUCCEEDED(dialog->GetResult(&item))) {
                PWSTR path = nullptr;
                if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path))) {
                    chosen = path;
                    CoTaskMemFree(path);
                }
                item->Release();
            }
            dialog->Release();
        }
        if (initialized) {
            CoUninitialize();
        }
        return chosen;
    }

    std::wstring chooseFile(
        const wchar_t *title,
        const wchar_t *kinds = L"テキスト (*.txt;*.tsv)\0*.txt;*.tsv\0すべてのファイル\0*.*\0") {
        wchar_t path[MAX_PATH] = {};
        OPENFILENAMEW open{};
        open.lStructSize = sizeof(open);
        open.hwndOwner = hwnd_;
        open.lpstrFilter = kinds;
        open.lpstrFile = path;
        open.nMaxFile = MAX_PATH;
        open.lpstrTitle = title;
        open.Flags = OFN_FILEMUSTEXIST | OFN_HIDEREADONLY | OFN_NOCHANGEDIR;
        return GetOpenFileNameW(&open) ? path : L"";
    }

    // Colors --------------------------------------------------------------------

    // As the candidate window will have them.
    CandidateColors colors() const {
        return currentColors(ColorSettings::read([this](const char *key) {
            for (int i = 0; i < kFieldCount; ++i) {
                if (std::string(kFields[i].key) == key) {
                    return value(i);
                }
            }
            return std::string();
        }));
    }

    // Those that have kana, without those for vertical writing (@).
    static void listFonts(HWND combo) {
        LOGFONTW want{};
        want.lfCharSet = SHIFTJIS_CHARSET;
        HDC dc = GetDC(nullptr);
        EnumFontFamiliesExW(
            dc, &want,
            [](const LOGFONTW *font, const TEXTMETRICW *, DWORD, LPARAM to) -> int {
                HWND list = reinterpret_cast<HWND>(to);
                const auto name = reinterpret_cast<LPARAM>(font->lfFaceName);
                if (font->lfFaceName[0] != L'@' &&
                    SendMessageW(list, CB_FINDSTRINGEXACT, static_cast<WPARAM>(-1), name) ==
                        CB_ERR) {
                    SendMessageW(list, CB_ADDSTRING, 0, name);
                }
                return 1;
            },
            reinterpret_cast<LPARAM>(combo), 0);
        ReleaseDC(nullptr, dc);
    }

    // The fonts as the candidate window will have them.
    HFONT candidateFont(bool small_) const {
        const std::wstring family = trimmedWide(windowText(fieldNamed("CandidateFont")));
        const int typed = _wtoi(windowText(fieldNamed("CandidateFontSize")).c_str());
        const int points = typed < kMinCandidatePoints || typed > kMaxCandidatePoints
                               ? kCandidatePoints
                               : typed;
        return CreateFontW(-MulDiv(small_ ? smallPoints(points) : points, dpi_, 72), 0, 0, 0,
                           FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                           CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH,
                           family.empty() ? kCandidateFont : family.c_str());
    }

    static std::wstring trimmedWide(const std::wstring &text) { return widen(trimmed(text)); }

    static COLORREF colorOf(const CandidateColors &colors, const std::string &key) {
        return key == "ColorBackground"     ? colors.background
               : key == "ColorText"         ? colors.text
               : key == "ColorSelected"     ? colors.selected
               : key == "ColorSelectedText" ? colors.selectedText
               : key == "ColorComment"      ? colors.comment
                                            : colors.border;
    }

    void showColors() {
        InvalidateRect(item(kIdColorPreview), nullptr, TRUE);
        for (int i = 0; i < kFieldCount; ++i) {
            if (kFields[i].kind == Kind::Color) {
                InvalidateRect(item(kIdFirstColorButton + i), nullptr, TRUE);
            }
        }
    }

    void chooseColor(int i) {
        CHOOSECOLORW choose{};
        choose.lStructSize = sizeof(choose);
        choose.hwndOwner = hwnd_;
        choose.rgbResult = colorOf(colors(), kFields[i].key);
        choose.lpCustColors = customColors_;
        choose.Flags = CC_RGBINIT | CC_FULLOPEN;
        if (ChooseColorW(&choose)) {
            SetWindowTextW(item(kIdFirstField + i), widen(formatColor(choose.rgbResult)).c_str());
        }
    }

    void resetColors() {
        for (int i = 0; i < kFieldCount; ++i) {
            if (kFields[i].kind == Kind::Color) {
                SetWindowTextW(item(kIdFirstField + i), L"");
            } else if (kFields[i].kind == Kind::ColorScheme) {
                SendMessageW(item(kIdFirstField + i), CB_SETCURSEL, 0, 0);
            }
        }
        showColors();
    }

    static void fill(HDC dc, const RECT &rc, COLORREF color) {
        HBRUSH brush = CreateSolidBrush(color);
        FillRect(dc, &rc, brush);
        DeleteObject(brush);
    }

    static void frame(HDC dc, const RECT &rc, COLORREF color) {
        HBRUSH brush = CreateSolidBrush(color);
        FrameRect(dc, &rc, brush);
        DeleteObject(brush);
    }

    static void drawText(HDC dc, const wchar_t *text, RECT rc, COLORREF color, UINT align) {
        SetTextColor(dc, color);
        DrawTextW(dc, text, -1, &rc, align | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    }

    void drawItem(const DRAWITEMSTRUCT &draw) const {
        const CandidateColors c = colors();
        const int id = static_cast<int>(draw.CtlID);
        RECT rc = draw.rcItem;
        HGDIOBJ old = SelectObject(draw.hDC, font_);
        SetBkMode(draw.hDC, TRANSPARENT);
        if (id == kIdColorPreview) {
            fill(draw.hDC, rc, GetSysColor(COLOR_BTNFACE));
            HFONT normal = candidateFont(false), comments = candidateFont(true);
            const struct {
                const wchar_t *number, *text, *comment;
            } rows[] = {{L"1.", L"橋", L"川に架ける"}, {L"2.", L"箸", L"食事に使う"},
                        {L"3.", L"端", L"物のへり"}};
            constexpr wchar_t kMeaning[] = L"川や道の上に渡した通路";
            auto measure = [&](HFONT font, const wchar_t *text) {
                SelectObject(draw.hDC, font);
                SIZE size{};
                GetTextExtentPoint32W(draw.hDC, text, lstrlenW(text), &size);
                return size;
            };
            const SIZE number = measure(normal, L"1. "), word = measure(normal, L"橋"),
                       comment = measure(comments, rows[0].comment),
                       meaning = measure(comments, kMeaning);
            const int row = word.cy + px(6), edge = px(6);
            const int width = std::max({number.cx + word.cx + px(10) + comment.cx, meaning.cx,
                                        static_cast<LONG>(px(140))}) + 2 * edge;
            rc.right = std::min<LONG>(rc.right, rc.left + width);
            rc.bottom = std::min<LONG>(rc.bottom, rc.top + 3 * row + meaning.cy + px(8) + 2 * edge);
            fill(draw.hDC, rc, c.background);
            frame(draw.hDC, rc, c.border);
            int top = rc.top + edge;
            for (const auto &line : rows) {
                const bool selected = &line == rows;
                if (selected) {
                    fill(draw.hDC, {rc.left + 1, top, rc.right - 1, top + row}, c.selected);
                }
                const COLORREF faint = selected ? c.selectedComment : c.comment;
                const RECT inside{rc.left + edge, top, rc.right - edge, top + row};
                SelectObject(draw.hDC, normal);
                drawText(draw.hDC, line.number, inside, faint, DT_LEFT);
                drawText(draw.hDC, line.text,
                         {inside.left + number.cx, inside.top, inside.right, inside.bottom},
                         selected ? c.selectedText : c.text, DT_LEFT);
                SelectObject(draw.hDC, comments);
                drawText(draw.hDC, line.comment, inside, faint, DT_RIGHT);
                top += row;
            }
            fill(draw.hDC, {rc.left + edge, top + px(3), rc.right - edge, top + px(3) + 1},
                 c.border);
            drawText(draw.hDC, kMeaning,
                     {rc.left + edge, top + px(5), rc.right - edge, rc.bottom - px(4)}, c.text,
                     DT_LEFT);
            SelectObject(draw.hDC, font_);
            DeleteObject(normal);
            DeleteObject(comments);
        } else if (id == kIdPages) {
            if (draw.itemID == static_cast<UINT>(-1)) {
                SelectObject(draw.hDC, old);
                return;
            }
            const bool selected = draw.itemState & ODS_SELECTED;
            fill(draw.hDC, rc, GetSysColor(selected ? COLOR_HIGHLIGHT : COLOR_WINDOW));
            drawText(draw.hDC, pageName(static_cast<int>(draw.itemID)).c_str(),
                     {rc.left + px(10), rc.top, rc.right, rc.bottom},
                     GetSysColor(selected ? COLOR_HIGHLIGHTTEXT : COLOR_WINDOWTEXT), DT_LEFT);
            if ((draw.itemState & ODS_FOCUS) && !(draw.itemState & ODS_NOFOCUSRECT)) {
                SetTextColor(draw.hDC, GetSysColor(COLOR_WINDOWTEXT));
                DrawFocusRect(draw.hDC, &rc);
            }
        } else if (id >= kIdFirstColorButton && id < kIdFirstColorButton + kFieldCount) {
            const COLORREF color = colorOf(c, kFields[id - kIdFirstColorButton].key);
            const bool light = GetRValue(color) * 299 + GetGValue(color) * 587 +
                                   GetBValue(color) * 114 >= 128 * 1000;
            fill(draw.hDC, rc, color);
            frame(draw.hDC, rc, GetSysColor(COLOR_BTNSHADOW));
            const COLORREF text = light ? RGB(0, 0, 0) : RGB(255, 255, 255);
            drawText(draw.hDC, L"選択...", rc, text, DT_CENTER);
            if (draw.itemState & ODS_FOCUS) {
                InflateRect(&rc, -px(2), -px(2));
                frame(draw.hDC, rc, text);
            }
        }
        SelectObject(draw.hDC, old);
    }

    // Keys ----------------------------------------------------------------------

    int keyRow() const {
        const auto rows = selectedRows(item(kIdKeyList));
        return rows.empty() || rows[0] >= static_cast<int>(keys_.size()) ? -1 : rows[0];
    }

    void showKey() {
        const int i = keyRow();
        if (i >= 0) {
            const KeyRow &row = keys_[static_cast<size_t>(i)];
            SetWindowTextW(item(kIdKeyEdit),
                           widen(row.value.empty() ? row.fallback : row.value).c_str());
        }
    }

    bool setKey(const std::string &text) {
        const int i = keyRow();
        if (i < 0) {
            return true;
        }
        KeyRow &row = keys_[static_cast<size_t>(i)];
        std::vector<std::string> unknown;
        if (row.hotkey) {
            parseHotkeys(text, &unknown);
        } else {
            parseKeyBindings(text, &unknown);
        }
        if (!unknown.empty()) {
            complain(kKeys, item(kIdKeyEdit), L"「" + widen(unknown[0]) + L"」というキーはありません。");
            return false;
        }
        row.value = text == row.fallback ? std::string() : text;
        setCell(item(kIdKeyList), i, 1, shownKeys(row));
        showKey();
        return true;
    }

    // Those of another input method. (Saved with the rest of the window.)
    void chooseKeys() {
        if (const KeyPreset *preset = chooseKeyPreset(hwnd_, font_, dpi_, [this](const std::string &key) { return valueNow(key); })) {
            setKeys(settingsOf(*preset));
        }
    }

    template <typename Settings> void setKeys(const Settings &settings) {
        for (const auto &[key, value] : settings) {
            for (size_t i = 0; i < keys_.size(); ++i) {
                if (keys_[i].key == key) {
                    keys_[i].value = value;
                    setCell(item(kIdKeyList), static_cast<int>(i), 1, shownKeys(keys_[i]));
                }
            }
        }
        showKey();
    }

    // The user's words ------------------------------------------------------------

    void loadWords() {
        UserDictionary dictionary;
        std::error_code ec;
        const std::wstring path = userDictionaryPath();
        readable_ = !std::filesystem::exists(path, ec) || dictionary.load(narrow(path));
        words_ = dictionary.words();
        HWND list = item(kIdWordList);
        SendMessageW(list, WM_SETREDRAW, FALSE, 0);
        SendMessageW(list, LVM_DELETEALLITEMS, 0, 0);
        for (size_t i = 0; i < words_.size(); ++i) {
            addRow(list, static_cast<int>(i),
                   {widen(words_[i].reading), widen(words_[i].text), widen(words_[i].pos),
                    widen(words_[i].comment)});
        }
        SendMessageW(list, WM_SETREDRAW, TRUE, 0);
        for (const int id : {kIdWordAdd, kIdWordImport}) {
            EnableWindow(item(id), readable_);
        }
        status(readable_ ? std::to_wstring(words_.size()) +
                               L" 語。ここでの変更はすぐに保存され、次の変換から使われます。"
                         : L"辞書のファイルを読み込めません（文字コードは UTF-8 か UTF-16 です）: " + path);
        showWordButtons();
    }

    void loadBlocked() {
        BlockList list;
        list.setPath(narrow(blockedPath()));
        list.refresh();
        blocked_.assign(list.entries().begin(), list.entries().end());
        HWND rows = item(kIdBlockedList);
        SendMessageW(rows, WM_SETREDRAW, FALSE, 0);
        SendMessageW(rows, LVM_DELETEALLITEMS, 0, 0);
        for (size_t i = 0; i < blocked_.size(); ++i) {
            addRow(rows, static_cast<int>(i),
                   {blocked_[i].first.empty() ? L"（すべての読み）" : widen(blocked_[i].first),
                    widen(blocked_[i].second)});
        }
        SendMessageW(rows, WM_SETREDRAW, TRUE, 0);
        SetWindowTextW(item(kIdBlockedStatus), (std::to_wstring(blocked_.size()) + L" 語").c_str());
        showBlockedButton();
    }

    void showBlockedButton() {
        EnableWindow(item(kIdBlockedRemove), selectedCount(item(kIdBlockedList)) > 0);
    }

    void unblock() {
        BlockList list;
        list.setPath(narrow(blockedPath()));
        for (const int row : selectedRows(item(kIdBlockedList))) {
            const auto &[reading, text] = blocked_[static_cast<size_t>(row)];
            if (!list.remove(reading, text)) {
                MessageBoxW(hwnd_, (L"保存できません。\n" + blockedPath()).c_str(), L"Aster の設定",
                            MB_OK | MB_ICONERROR);
                break;
            }
        }
        loadBlocked();
    }

    void showWordButtons() {
        const LRESULT count = selectedCount(item(kIdWordList));
        EnableWindow(item(kIdWordEdit), count == 1);
        EnableWindow(item(kIdWordRemove), count > 0);
    }

    void status(const std::wstring &text) { SetWindowTextW(item(kIdWordStatus), text.c_str()); }

    void selectWord(const UserWord &word) {
        for (size_t i = 0; i < words_.size(); ++i) {
            if (words_[i].reading == word.reading && words_[i].text == word.text) {
                selectRow(item(kIdWordList), static_cast<int>(i));
                return;
            }
        }
    }

    void cannotSave() {
        MessageBoxW(hwnd_, (L"辞書を保存できません。\n" + userDictionaryPath()).c_str(),
                    L"Aster の設定", MB_OK | MB_ICONERROR);
    }

    void alreadyThere() {
        MessageBoxW(hwnd_, L"同じ読みと語がもう登録されています。", L"Aster の設定",
                    MB_OK | MB_ICONINFORMATION);
    }

    void addWord() {
        UserWord word;
        if (!WordWindow::ask(hwnd_, font_, dpi_, word, true)) {
            return;
        }
        const int added = addUserWords(narrow(userDictionaryPath()), {word});
        if (added < 0) {
            cannotSave();
        } else if (added == 0) {
            alreadyThere();
        }
        loadWords();
        selectWord(word);
    }

    void editWord() {
        const auto rows = selectedRows(item(kIdWordList));
        if (rows.size() != 1) {
            return;
        }
        const UserWord old = words_[static_cast<size_t>(rows[0])];
        UserWord word = old;
        if (!WordWindow::ask(hwnd_, font_, dpi_, word, false) || word == old) {
            return;
        }
        changeWord(hwnd_, old, word);
        loadWords();
        selectWord(word);
    }

    void removeWords() {
        std::vector<UserWord> words;
        for (const int row : selectedRows(item(kIdWordList))) {
            words.push_back(words_[static_cast<size_t>(row)]);
        }
        if (words.empty()) {
            return;
        }
        const std::wstring question =
            words.size() == 1 ? L"「" + widen(words[0].text) + L"」を削除しますか？"
                              : std::to_wstring(words.size()) + L" 語を削除しますか？";
        if (MessageBoxW(hwnd_, question.c_str(), L"Aster の設定", MB_OKCANCEL | MB_ICONQUESTION) !=
            IDOK) {
            return;
        }
        if (removeUserWords(narrow(userDictionaryPath()), words) < 0) {
            cannotSave();
        }
        loadWords();
    }

    static std::optional<std::string> fromShiftJis(const std::string &bytes) {
        constexpr UINT kShiftJis = 932;
        const int size = MultiByteToWideChar(kShiftJis, MB_ERR_INVALID_CHARS, bytes.data(),
                                             static_cast<int>(bytes.size()), nullptr, 0);
        std::wstring wide(static_cast<size_t>(std::max(size, 0)), L'\0');
        return size > 0 && MultiByteToWideChar(kShiftJis, MB_ERR_INVALID_CHARS, bytes.data(),
                                               static_cast<int>(bytes.size()), wide.data(), size) == size
                   ? std::optional(narrow(wide))
                   : std::nullopt;
    }

    // The names of an address book become a dictionary of their own.
    void importContacts(const std::wstring &path) {
        const auto bytes = fileContents(path);
        const auto contacts = bytes ? readContacts(*bytes, fromShiftJis) : std::nullopt;
        if (!contacts || contacts->words.empty()) {
            MessageBoxW(hwnd_,
                        L"読みの付いた名前が見つかりません。連絡先に「よみがな」を入れて、.vcf（vCard）の形で"
                        L"書き出したファイルを選んでください。",
                        L"Aster の設定", MB_OK | MB_ICONWARNING);
            return;
        }
        const auto file = std::filesystem::path(userDictionaryPath()).parent_path() / L"dictionaries" /
                          widen(kContactsDictionary);
        UserDictionary before;
        before.load(toU8Path(file));
        const auto words = chooseContacts(hwnd_, font_, dpi_, *contacts, before.size());
        if (words.empty()) {
            return;
        }
        if (!writeTable(file.wstring(), dictionaryText(words, "連絡先から取り込んだ名前"))) {
            cannotSave();
            return;
        }
        status(std::to_wstring(words.size()) + L" 語を、用途別の辞書 contacts.tsv に入れました。次の変換から使われます。");
    }

    // The words of Google Japanese Input or Mozc, if there are some that are not here yet: nobody
    // needs to look for that file. False: another is to be chosen.
    bool importMozc() {
        std::vector<UserWord> more;
        std::wstring from;
        for (const auto &[name, file] : mozcDictionaries()) {
            for (auto &word : wordsFrom(file).value_or(std::vector<UserWord>())) {
                if (std::none_of(words_.begin(), words_.end(), [&](const UserWord &one) {
                        return one.reading == word.reading && one.text == word.text;
                    })) {
                    more.push_back(std::move(word));
                }
            }
            from = more.empty() ? from : widen(name);
        }
        if (more.empty()) {
            return false;
        }
        const int answer = MessageBoxW(
            hwnd_,
            (from + L" のユーザー辞書に、まだ入っていない語が " + std::to_wstring(more.size()) +
             L" 個あります。取り込みますか？（" + from + L" の辞書は、そのまま残ります）\n\n"
             L"「いいえ」を押すと、ほかのファイルを選べます。").c_str(),
            L"Aster の設定", MB_YESNOCANCEL | MB_ICONQUESTION);
        if (answer == IDYES) {
            addImported(more);
        }
        return answer != IDNO;
    }

    void importWords() {
        // (Tests name it in $ASTER_WORDS.)
        wchar_t given[MAX_PATH] = {};
        const DWORD named = GetEnvironmentVariableW(L"ASTER_WORDS", given, MAX_PATH);
        if (named == 0 && importMozc()) {
            return;
        }
        const std::wstring path =
            named > 0 && named < MAX_PATH
                ? std::wstring(given)
                : chooseFile(L"取り込むファイル（ほかの日本語入力の書き出しか、連絡先の .vcf）",
                             L"単語と連絡先 (*.txt;*.tsv;*.db;*.vcf)\0*.txt;*.tsv;*.db;*.vcf\0すべてのファイル\0*.*\0");
        if (path.empty()) {
            return;
        }
        if (path.size() > 4 && lstrcmpiW(path.c_str() + path.size() - 4, L".vcf") == 0) {
            importContacts(path);
            return;
        }
        const auto words = wordsFrom(path, fromShiftJis);
        if (!words) {
            MessageBoxW(hwnd_,
                        L"単語が見つかりません。読み、語、品詞をタブで区切ったテキストか、Mozc の user_dictionary.db、"
                        L"連絡先の .vcf を選んでください。",
                        L"Aster の設定", MB_OK | MB_ICONWARNING);
            return;
        }
        addImported(*words);
    }

    void addImported(const std::vector<UserWord> &words) {
        const int added = addUserWords(narrow(userDictionaryPath()), words);
        if (added < 0) {
            cannotSave();
        }
        loadWords();
        if (added >= 0) {
            status(std::to_wstring(added) + L" 語を取り込みました（登録済みの語を除く）。");
        }
    }

    // How much was written on each day ---------------------------------------------

    void loadUsage() {
        constexpr int kDays = 30;
        const auto days =
            parseUsage(fileContents(std::filesystem::path(usagePath())).value_or(std::string()));
        const auto shown = lastDays(days, localToday(), kDays);
        UsageDay sum;
        for (const auto &day : shown) {
            sum.characters += day.characters;
            sum.conversions += day.conversions;
            sum.pace += day.pace;
        }
        for (const auto &[of, number, conversions, pace] :
             {std::tuple(&shown.back(), kIdUsageToday, kIdUsageTodayConversions, kIdUsageTodayPace),
              std::tuple(static_cast<const UsageDay *>(&sum), kIdUsageTotal, kIdUsageTotalConversions,
                         kIdUsageTotalPace)}) {
            SetWindowTextW(item(number), (widen(groupDigits(of->characters)) + L" 文字").c_str());
            SetWindowTextW(item(conversions),
                           (L"変換 " + widen(groupDigits(of->conversions)) + L" 回").c_str());
            SetWindowTextW(item(pace), widen(paceLine(of->pace)).c_str());
        }
        shownDays_ = shown;
        showGraph();
        HWND list = item(kIdUsageList);
        SendMessageW(list, WM_SETREDRAW, FALSE, 0);
        SendMessageW(list, LVM_DELETEALLITEMS, 0, 0);
        int row = 0;
        for (auto day = days.rbegin(); day != days.rend(); ++day) { // (the last one first)
            const auto speed = speedOf(day->pace), erased = erasedOf(day->pace);
            addRow(list, row++, {widen(longDate(day->day)), widen(groupDigits(day->characters)),
                                 widen(groupDigits(day->conversions)),
                                 speed ? widen(groupDigits(*speed)) : std::wstring(),
                                 erased ? std::to_wstring(*erased) + L"%" : std::wstring()});
        }
        SendMessageW(list, WM_SETREDRAW, TRUE, 0);
        EnableWindow(item(kIdUsageClear), !days.empty());
    }

    void showGraph() {
        const bool speed = SendMessageW(item(kIdUsageMeasure), CB_GETCURSEL, 0, 0) == 1;
        showUsage(item(kIdUsageGraph), shownDays_,
                  speed ? UsageMeasure::Speed : UsageMeasure::Characters);
    }

    void clearUsage() {
        if (MessageBoxW(hwnd_, L"すべての日の記録を消しますか？元に戻せません。",
                        L"Aster の設定", MB_OKCANCEL | MB_ICONWARNING | MB_DEFBUTTON2) != IDOK) {
            return;
        }
        SharedFile file; // (the server reads it again before it writes)
        file.setPath(narrow(usagePath()));
        if (!file.write("")) {
            MessageBoxW(hwnd_, (L"保存できません。\n" + usagePath()).c_str(), L"Aster の設定",
                        MB_OK | MB_ICONERROR);
        }
        loadUsage();
    }

    // Diagnostics -----------------------------------------------------------------

    void showDiagnosis() {
        Installed what;
        what.system = narrow(windowsName());
        const std::wstring installed =
            installDirectory(reinterpret_cast<const void *>(&chooseTextWords));
        what.data = [installed](const std::string &name) {
            for (const TranslatorModel &model : kTranslatorModels) { // (fetched by the user)
                if (name == model.file) {
                    return narrow(translatorPath(model.file));
                }
            }
            if (name == kLanguageModelFile) {
                return narrow(languageModelPath());
            }
            return narrow(installed + L"\\data\\" + widen(name));
        };
        what.fetch = "Aster のインストーラをもう一度実行してください。";
        const Settings settings = Settings::load();
        what.setting = [&settings](const std::string &key) { return settings.get(key); };
        what.table = [](const std::string &key, const std::string &name) {
            return narrow(key == "RomajiTable"  ? romajiTablePath(name)
                          : key == "KanaLayout" ? kanaLayoutPath(name)
                                                : chordTablePath(name));
        };
        what.gpuState = narrow(gpuStatePath());
        what.history = narrow(historyPath());
        what.userDictionary = narrow(userDictionaryPath());
        wchar_t home[MAX_PATH] = {};
        GetEnvironmentVariableW(L"USERPROFILE", home, MAX_PATH);
        what.home = narrow(home);

        std::vector<Finding> findings;
        const HANDLE pipe = connectToServer(1000);
        findings.push_back(
            pipe ? Finding{Finding::Kind::Good, "変換サーバー", "動いています", {}}
                 : Finding{Finding::Kind::Notice, "変換サーバー", "動いていません",
                           "Aster で入力を始めると動きます。動かなければ、サインインし直してください。"});
        if (pipe) {
            CloseHandle(pipe);
        }
        SYSTEM_INFO system{};
        GetNativeSystemInfo(&system);
        constexpr DWORD kAvx2 = 40; // PF_AVX2_INSTRUCTIONS_AVAILABLE
        if (system.wProcessorArchitecture == PROCESSOR_ARCHITECTURE_AMD64 &&
            !IsProcessorFeaturePresent(kAvx2)) {
            findings.push_back({Finding::Kind::Notice, "CPU", "AVX2 の命令がありません",
                                "変換モデルは使えないので、単語辞書だけで変換します。"});
        }
        if (settings.unreadable()) {
            findings.push_back({Finding::Kind::Bad, "設定ファイル", "読み込めません",
                                "ほかのプログラムが config.ini を開いていないか確かめてください。"});
        }
        for (auto &finding : diagnose(what)) {
            findings.push_back(std::move(finding));
        }
        SetWindowTextW(item(kIdDiagnosisSummary), widen(summaryOf(findings)).c_str());
        std::wstring report = widen(reportOf(findings, what));
        for (size_t at = 0; (at = report.find(L'\n', at)) != std::wstring::npos; at += 2) {
            report.replace(at, 1, L"\r\n");
        }
        SetWindowTextW(item(kIdDiagnosis), report.c_str());
    }

    // Windows 11 (10.0.26100), x64.
    static std::wstring windowsName() {
        using GetVersion = LONG(WINAPI *)(OSVERSIONINFOW *);
        OSVERSIONINFOW version{};
        version.dwOSVersionInfoSize = sizeof(version);
        // (GetVersionEx tells what the manifest of the program is for.)
        if (const auto get = reinterpret_cast<GetVersion>(reinterpret_cast<void *>(
                GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlGetVersion")))) {
            get(&version);
        }
        constexpr DWORD kEleven = 22000;
        SYSTEM_INFO system{};
        GetNativeSystemInfo(&system);
        return (version.dwBuildNumber >= kEleven ? L"Windows 11" : L"Windows 10") + std::wstring(L"（") +
               std::to_wstring(version.dwMajorVersion) + L"." + std::to_wstring(version.dwMinorVersion) +
               L"." + std::to_wstring(version.dwBuildNumber) + L"）、" +
               (system.wProcessorArchitecture == PROCESSOR_ARCHITECTURE_ARM64 ? L"arm64" : L"x64");
    }

    // Learning --------------------------------------------------------------------

    void showHistory() {
        history_ = UserHistory();
        history_.load(narrow(historyPath()));
        HistoryChanges::find(narrow(historyPath())).apply(history_); // (not taken yet)
        const size_t count = history_.size();
        SetWindowTextW(item(kIdHistoryStatus),
                       (L"学習した候補: " + std::to_wstring(count) + L" 件").c_str());
        EnableWindow(item(kIdClearHistory), count > 0);
        showStats();
    }

    // What was learned, in figures (read from the files: the server is not asked).
    void showStats() {
        const int64_t now = static_cast<int64_t>(std::time(nullptr));
        auto stats = history_.stats(history_.size(), now);
        BlockList blocked;
        blocked.setPath(narrow(blockedPath()));
        blocked.refresh();
        SetWindowTextW(item(kIdStatsSummary),
                       (L"選んだ回数の合計: " + std::to_wstring(stats.choices) +
                        L" 回。この 1 週間に選んだ候補: " + std::to_wstring(stats.lastWeek) +
                        L" 件\nユーザー辞書: " + std::to_wstring(words_.size()) +
                        L" 語。候補に出さない語: " + std::to_wstring(blocked.entries().size()) + L" 語")
                           .c_str());
        byCount_ = std::move(stats.top);
        listLearned();
    }

    // The learned texts that have what is searched for in them.
    void listLearned() {
        const std::string search = trimmed(windowText(item(kIdHistorySearch)));
        listed_.clear();
        HWND list = item(kIdStatsList);
        SendMessageW(list, WM_SETREDRAW, FALSE, 0);
        SendMessageW(list, LVM_DELETEALLITEMS, 0, 0);
        SendMessageW(list, LVM_SETITEMCOUNT, byCount_.size(), 0); // (as many as there may be)
        const auto chosen = static_cast<size_t>(
            std::max<LRESULT>(SendMessageW(item(kIdHistoryKind), CB_GETCURSEL, 0, 0), 0));
        const auto kind = UserHistory::unusedKinds()[chosen].first;
        const int64_t now = static_cast<int64_t>(std::time(nullptr));
        for (const auto &entry : byCount_) {
            if (!UserHistory::isUnused(entry, kind, now)) {
                continue;
            }
            if (entry.text.find(search) == std::string::npos &&
                entry.reading.find(search) == std::string::npos) {
                continue;
            }
            addRow(list, static_cast<int>(listed_.size()),
                   {widen(entry.text), widen(entry.reading), std::to_wstring(entry.count),
                    widen(UserHistory::lastChosen(entry))});
            listed_.push_back(entry);
        }
        SendMessageW(list, WM_SETREDRAW, TRUE, 0);
        showHistoryButton();
    }

    void showHistoryButton() {
        EnableWindow(item(kIdHistoryRemove), selectedCount(item(kIdStatsList)) > 0);
    }

    void forgetSelected() {
        HistoryChanges changes;
        const int64_t now = static_cast<int64_t>(std::time(nullptr));
        for (const int row : selectedRows(item(kIdStatsList))) {
            const auto &entry = listed_[static_cast<size_t>(row)];
            changes.forgotten.push_back({entry.reading, entry.text, std::max(now, entry.time)});
        }
        if (changes.forgotten.empty()) {
            return;
        }
        constexpr size_t kMany = 10; // (they cannot be taken back)
        if (changes.forgotten.size() > kMany &&
            MessageBoxW(hwnd_,
                        (std::to_wstring(changes.forgotten.size()) +
                         L" 件の学習を消しますか？元に戻せません。")
                            .c_str(),
                        L"Aster の設定", MB_OKCANCEL | MB_ICONWARNING | MB_DEFBUTTON2) != IDOK) {
            return;
        }
        if (!changes.leave(narrow(historyPath()))) {
            MessageBoxW(hwnd_, (L"保存できません。\n" + historyPath()).c_str(), L"Aster の設定",
                        MB_OK | MB_ICONERROR);
        }
        tellServer(protocol::Type::Preload); // (takes them)
        showHistory();
    }

    // Looks for words to learn in texts that the user wrote. (This window has no
    // model: the program of the server does it, or the one in $ASTER_SERVER.)
    void learnFromTexts(bool folder) {
        const std::string seenPath = seenDocumentsPath(narrow(historyPath()));
        std::vector<std::wstring> files;
        if (folder) {
            SeenDocuments seen;
            seen.load(seenPath);
            if (std::wstring chosen = chooseFolder(widen(seen.folder)); !chosen.empty()) {
                files.push_back(std::move(chosen));
            }
        } else {
            files = chooseTexts();
        }
        if (files.empty()) {
            return;
        }
        wchar_t server[MAX_PATH] = {};
        const DWORD length = GetEnvironmentVariableW(L"ASTER_SERVER", server, MAX_PATH);
        TextWordsReport report;
        const auto words = chooseTextWords(
            hwnd_, font_, dpi_,
            length > 0 && length < MAX_PATH
                ? std::wstring(server)
                : installDirectory(reinterpret_cast<const void *>(&chooseTextWords)) +
                      L"\\aster-server.exe",
            files, report);
        // (Words that were not taken are there the next time, too.)
        if (report.clauses && (!words.empty() || report.words.empty())) {
            report.remember(seenPath, folder ? narrow(files.front()) : std::string());
        }
        if (words.empty()) {
            return;
        }
        HistoryChanges changes;
        for (const auto &word : words) {
            changes.learned.push_back(
                {word.reading, word.text, static_cast<int64_t>(std::time(nullptr)), 1, {}});
        }
        if (!changes.leave(narrow(historyPath()))) {
            MessageBoxW(hwnd_, (L"保存できません。\n" + historyPath()).c_str(), L"Aster の設定",
                        MB_OK | MB_ICONERROR);
        }
        tellServer(protocol::Type::Preload); // (takes them)
        showHistory();
    }

    // Backup ----------------------------------------------------------------------

    void tell(const std::wstring &text, UINT icon) {
        MessageBoxW(hwnd_, text.c_str(), L"Aster の設定", MB_OK | icon);
    }

    void backUp() {
        const auto passphrase =
            askPassphrase(hwnd_, font_, dpi_, PassphraseKind::NewOrNone, L"バックアップの保存",
                          L"暗号化するときは、合言葉を入れてください。忘れると、戻せなくなります。\n"
                          L"空のままにすると、暗号化せずに保存します。");
        if (!passphrase) {
            return;
        }
        const bool plain = passphrase->empty();
        wchar_t path[MAX_PATH] = L"";
        lstrcpyW(path, plain ? L"aster-backup.txt" : L"aster-backup.enc");
        OPENFILENAMEW file{};
        file.lStructSize = sizeof(file);
        file.hwndOwner = hwnd_;
        file.lpstrFilter = plain ? L"テキスト (*.txt)\0*.txt\0すべてのファイル\0*.*\0"
                                 : L"暗号化したもの (*.enc)\0*.enc\0すべてのファイル\0*.*\0";
        file.lpstrFile = path;
        file.nMaxFile = MAX_PATH;
        file.lpstrTitle = L"バックアップの保存先";
        file.lpstrDefExt = plain ? L"txt" : L"enc";
        file.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_HIDEREADONLY | OFN_NOCHANGEDIR;
        if (!GetSaveFileNameW(&file)) {
            return;
        }
        switch (backup::save(backupPaths(), narrow(path), *passphrase)) {
        case backup::Error::None:
            tell(passphrase->empty()
                     ? L"バックアップを保存しました。暗号化していないので、置き場所に注意してください。"
                     : L"バックアップを暗号化して保存しました。戻すときに、合言葉が要ります。",
                 MB_ICONINFORMATION);
            break;
        case backup::Error::CannotWrite:
            tell(L"ファイルに書き込めません。", MB_ICONERROR);
            break;
        default: tell(L"Aster の設定か辞書のファイルを読み込めません。", MB_ICONERROR); break;
        }
    }

    // Those that Aster made by itself.
    void listBackups() {
        backups_ = backup::madeBackups(backup::autoFolder(narrow(historyPath())));
        for (const auto &made : backups_) {
            SendMessageW(item(kIdBackups), CB_ADDSTRING, 0,
                         reinterpret_cast<LPARAM>(widen(backup::nameOf(made)).c_str()));
        }
        if (backups_.empty()) {
            SendMessageW(item(kIdBackups), CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"まだありません"));
        }
        SendMessageW(item(kIdBackups), CB_SETCURSEL, 0, 0);
        EnableWindow(item(kIdBackups), !backups_.empty());
        EnableWindow(item(kIdRestoreMade), !backups_.empty());
    }

    void restoreBackup(const std::wstring &path) {
        if (path.empty() ||
            MessageBoxW(hwnd_,
                        L"辞書、学習した候補、候補に出さない語は、今あるものに加えます（消しません）。\n"
                        L"設定（この画面で変更中のものも含む）と、自分の表（ローマ字、同時押し、かな配列、表記）は、バックアップの"
                        L"ものに置き換えます（直前のものは、名前の最後に .bak を付けて残します）。\n\n"
                        L"バックアップから戻しますか？",
                        L"Aster の設定", MB_OKCANCEL | MB_ICONQUESTION) != IDOK) {
            return;
        }
        backup::Restored done;
        auto error = backup::restore(backupPaths(), narrow(path), &done);
        std::wstring about = L"このバックアップは暗号化されています。合言葉を入れてください。";
        while (error == backup::Error::Encrypted || error == backup::Error::WrongPassphrase) {
            const auto passphrase = askPassphrase(hwnd_, font_, dpi_, PassphraseKind::Known,
                                                  L"バックアップから戻す", about);
            if (!passphrase) {
                return;
            }
            error = backup::restore(backupPaths(), narrow(path), &done, *passphrase);
            about = L"この合言葉では読めません（合言葉が違うか、ファイルが壊れています）。もう一度入れてください。";
        }
        if (error == backup::Error::None || error == backup::Error::CannotWrite) {
            tellServer(protocol::Type::Preload);
            if (done.settings) {
                load();
            } else { // (there may be tables to choose now)
                const std::string name = value(romajiField());
                listRomaji();
                showRomaji(name);
                listChords(value(fieldOf(Kind::ChordTable)));
                listLayouts(value(fieldOf(Kind::KanaLayout)));
            }
            loadWords();
            loadBlocked();
            showHistory();
        }
        switch (error) {
        case backup::Error::None:
            tell(L"バックアップから戻しました。\n加えたもの: ユーザー辞書 " +
                     std::to_wstring(done.words) + L" 語、用途別の辞書 " +
                     std::to_wstring(done.dictionaries) + L" 個、候補に出さない語 " +
                     std::to_wstring(done.blocked) + L" 語。学習した候補 " +
                     std::to_wstring(done.learned) + L" 件を、今あるものと合わせました。" +
                     (done.otherSettings ? L"\n設定は、ほかの OS のものなので使いませんでした。" : L""),
                 MB_ICONINFORMATION);
            break;
        case backup::Error::CannotRead:
            tell(L"バックアップか、Aster の設定か辞書のファイルを読み込めません。何も変えていません。",
                 MB_ICONERROR);
            break;
        case backup::Error::Damaged:
            tell(L"ファイルが壊れているか、Aster のバックアップではありません。何も変えていません。",
                 MB_ICONERROR);
            break;
        case backup::Error::Newer:
            tell(L"新しい版の Aster のバックアップです。Aster を更新してください。何も変えていません。",
                 MB_ICONERROR);
            break;
        case backup::Error::CannotWrite:
            tell(L"一部のファイルに書き込めませんでした。", MB_ICONERROR);
            break;
        case backup::Error::Encrypted:
        case backup::Error::WrongPassphrase: break; // (asked for above)
        }
    }

    // The encryption of the files to share --------------------------------------------

    // (As it is in the window, which may not be saved yet.)
    std::string sharedFolder() const { return trimmed(windowText(fieldNamed("SyncFolder"))); }

    void loadEncryption() {
        const SyncLook look = lookAtSync(narrow(historyPath()), sharedFolder());
        SetWindowTextW(item(kIdEncryption), widen(syncLookText(look)).c_str());
        SetWindowTextW(item(kIdEncrypt), look.encrypted    ? L"合言葉を変える(&W)..."
                                         : look.locked > 0 ? L"合言葉を入れる(&W)..."
                                                           : L"合言葉を決めて暗号化する(&W)...");
        EnableWindow(item(kIdEncrypt), look.folder);
        EnableWindow(item(kIdStopEncrypting), look.encrypted);
    }

    void encrypt() {
        constexpr const wchar_t *title = L"共有するファイルの暗号化";
        const std::string history = narrow(historyPath()), folder = sharedFolder();
        SyncJoin joined = SyncJoin::Wrong;
        while (joined == SyncJoin::Wrong) {
            const auto passphrase = askPassphrase(
                hwnd_, font_, dpi_, PassphraseKind::New, title,
                L"学習とユーザー辞書を共有するファイルを、合言葉なしでは読めなくします。"
                L"ほかの端末で決めた合言葉があれば、同じものを入れてください。\n"
                L"共有するすべての端末に、Aster 0.26 以降と、同じ合言葉が要ります。");
            if (!passphrase) {
                return;
            }
            joined = joinSync(history, folder, *passphrase);
            if (joined == SyncJoin::Wrong) {
                const int answer = MessageBoxW(
                    hwnd_,
                    L"この合言葉では、ほかの端末のファイルを読めません。この合言葉に変えますか？\n\n"
                    L"「はい」: 変えます。ほかの端末でも同じように変えてください。変えるまで、その端末とは"
                    L"共有できません。\n「いいえ」: 合言葉を入れ直します。",
                    title, MB_YESNOCANCEL | MB_ICONQUESTION | MB_DEFBUTTON2);
                if (answer == IDCANCEL) {
                    return;
                }
                if (answer == IDYES) {
                    joined = joinSync(history, folder, *passphrase, true);
                }
            }
        }
        if (joined == SyncJoin::NoFolder) {
            tell(L"共有するフォルダーがありません。\n" + widen(folder), MB_ICONERROR);
        } else if (joined != SyncJoin::Done) {
            tell(L"鍵を保存できません。\n" + widen(syncKeyPath(history)), MB_ICONERROR);
        }
        tellServer(protocol::Type::Preload); // (reads the key)
        loadEncryption();
    }

    void stopEncrypting() {
        if (MessageBoxW(hwnd_,
                        L"共有するファイルの暗号化をやめます。フォルダーを見られる人が、学習した語とユーザー辞書を"
                        L"読めるようになります。\n\nほかの端末でもやめるまで、この端末は共有しません。",
                        L"Aster の設定", MB_OKCANCEL | MB_ICONWARNING | MB_DEFBUTTON2) != IDOK) {
            return;
        }
        const std::string history = narrow(historyPath());
        if (!leaveSync(history, sharedFolder())) {
            tell(L"鍵を削除できません。\n" + widen(syncKeyPath(history)), MB_ICONERROR);
        }
        tellServer(protocol::Type::Preload);
        loadEncryption();
    }

    void clearHistory() {
        const bool shared = !Settings::load().get("SyncFolder").empty();
        if (MessageBoxW(hwnd_,
                        shared ? L"学習した候補をすべて消去しますか？"
                                 L"共有しているほかの端末からも消えます。元に戻せません。"
                               : L"学習した候補をすべて消去しますか？元に戻せません。",
                        L"Aster の設定", MB_OKCANCEL | MB_ICONWARNING | MB_DEFBUTTON2) != IDOK) {
            return;
        }
        const std::filesystem::path path(historyPath());
        auto gone = [&path] {
            std::error_code ec;
            const auto size = std::filesystem::file_size(path, ec);
            return ec ? !std::filesystem::exists(path, ec) : size == 0;
        };
        // The server has it in memory, and would write it again.
        if (tellServer(protocol::Type::ClearHistory)) {
            for (int i = 0; i < 30 && !gone(); ++i) {
                Sleep(100);
            }
        } else {
            // Emptied, not removed: the server tells the devices it shares
            // with from that (Sync::foundEmpty).
            std::ofstream(path, std::ios::binary | std::ios::trunc).close();
        }
        if (!gone()) {
            MessageBoxW(hwnd_, L"学習を消去できませんでした。", L"Aster の設定",
                        MB_OK | MB_ICONERROR);
        }
        showHistory();
    }

    // ---------------------------------------------------------------------------

    void command(int id, int code) {
        if (id >= kIdFirstField && id < kIdFirstField + kFieldCount) {
            const Kind kind = kFields[id - kIdFirstField].kind;
            if ((kind == Kind::Color && code == EN_CHANGE) ||
                (kind == Kind::ColorScheme && code == CBN_SELCHANGE)) {
                showColors();
            }
            if ((kind == Kind::Font && (code == CBN_EDITCHANGE || code == CBN_SELCHANGE)) ||
                (code == EN_CHANGE &&
                 std::string_view(kFields[id - kIdFirstField].key) == "CandidateFontSize")) {
                // (The text is there only after the choice.)
                PostMessageW(hwnd_, kShowPreview, 0, 0);
            }
            if ((code == EN_KILLFOCUS || code == EN_CHANGE) &&
                std::string_view(kFields[id - kIdFirstField].key) == "SyncFolder" &&
                (code == EN_KILLFOCUS || GetFocus() != item(id)) && page_ == kLearning) {
                loadEncryption(); // (written, or put there by a button)
            }
            if (code == EN_CHANGE && std::string_view(kFields[id - kIdFirstField].key) == "Notation") {
                showNotation();
            }
            if (kind == Kind::ChordTable && code == CBN_SELCHANGE) {
                showChords();
            }
            return;
        }
        if (id >= kIdFirstColorButton && id < kIdFirstColorButton + kFieldCount) {
            chooseColor(id - kIdFirstColorButton);
            return;
        }
        switch (id) {
        case IDOK:
            if (searching() && (GetFocus() == item(kIdSearch) || GetFocus() == item(kIdFound))) {
                goToFound(); // (Enter)
            } else if (apply()) {
                DestroyWindow(hwnd_);
            }
            break;
        case IDCANCEL:
            if (code == 0 && GetFocus() == item(kIdSearch) && searching()) { // Escape
                SetWindowTextW(item(kIdSearch), L"");
            } else {
                DestroyWindow(hwnd_);
            }
            break;
        case kIdPages:
            if (code == LBN_SELCHANGE) {
                showPage(static_cast<int>(SendMessageW(item(kIdPages), LB_GETCURSEL, 0, 0)));
            }
            break;
        case kIdSearch:
            if (code == EN_CHANGE) {
                search();
            }
            break;
        case kIdApply: apply(); break;
        case kIdKeySet: setKey(trimmed(windowText(item(kIdKeyEdit)))); break;
        case kIdKeyPreset: chooseKeys(); break;
        case kIdKeyDefault: setKey(""); break;
        case kIdBrowseRomaji:
            if (const std::wstring path = chooseFile(L"ローマ字表"); !path.empty()) {
                showRomaji(narrow(path));
            }
            break;
        case kIdEditRomaji: editRomaji(); break;
        case kIdEditChords: editChords(); break;
        case kIdFitChords: fitChords(); break;
        case kIdGuide: openGuideWindow(); break;
        case kIdImportLayout: importLayout(); break;
        case kIdWordAdd: addWord(); break;
        case kIdWordEdit: editWord(); break;
        case kIdWordRemove: removeWords(); break;
        case kIdWordImport: importWords(); break;
        case kIdBlockedRemove: unblock(); break;
        case kIdClearHistory: clearHistory(); break;
        case kIdHistoryRemove: forgetSelected(); break;
        case kIdDiagnosisAgain: showDiagnosis(); break;
        case kIdDiagnosisCopy:
            SendMessageW(item(kIdDiagnosis), EM_SETSEL, 0, -1);
            SendMessageW(item(kIdDiagnosis), WM_COPY, 0, 0);
            break;
        case kIdHistoryAll: {
            LVITEMW state{};
            state.state = state.stateMask = LVIS_SELECTED;
            SendMessageW(item(kIdStatsList), LVM_SETITEMSTATE, static_cast<WPARAM>(-1),
                         reinterpret_cast<LPARAM>(&state));
            break;
        }
        case kIdHistoryKind:
            if (code == CBN_SELCHANGE) {
                listLearned();
            }
            break;
        case kIdLearnFrom: learnFromTexts(false); break;
        case kIdLearnFolder: learnFromTexts(true); break;
        case kIdUsageClear: clearUsage(); break;
        case kIdEncrypt: encrypt(); break;
        case kIdStopEncrypting: stopEncrypting(); break;
        case kIdUsageMeasure:
            if (code == CBN_SELCHANGE) {
                showGraph();
            }
            break;
        case kIdUpdate:
        case kIdReleases:
        case kIdReleasePage: updates_->command(id, code); break;
        case kIdTranslator: translator_->press(); break;
        case kIdLanguageModel: languageModel_->press(); break;
        case kIdTranslatorModel:
            if (code == CBN_SELCHANGE) {
                translator_->choose();
            }
            break;
        case kIdBackup: backUp(); break;
        case kIdRestore: restoreBackup(chooseFile(L"戻すバックアップ")); break;
        case kIdRestoreMade:
            if (const auto chosen = static_cast<size_t>(SendMessageW(item(kIdBackups), CB_GETCURSEL, 0, 0));
                chosen < backups_.size()) {
                restoreBackup(widen(backups_[chosen].file));
            }
            break;
        case kIdOwnNotation: editOwnNotation(); break;
        case kIdNotationLearned: findStyle(); break;
        case kIdNotationStyles: chooseStyle(); break;
        case kIdNotationForm:
            if (code == CBN_SELCHANGE) {
                chooseNotation();
            }
            break;
        case kIdHistorySearch:
            if (code == EN_CHANGE) {
                listLearned();
            }
            break;
        case kIdOpenFolder: {
            const std::wstring folder = roamingDirectory();
            std::error_code ec;
            std::filesystem::create_directories(folder, ec);
            ShellExecuteW(hwnd_, L"open", folder.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
            break;
        }
        case kIdOpenDictionaries: {
            const std::filesystem::path folder =
                std::filesystem::path(userDictionaryPath()).parent_path() / L"dictionaries";
            std::error_code ec;
            std::filesystem::create_directories(folder, ec);
            ShellExecuteW(hwnd_, L"open", folder.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
            break;
        }
        case kIdColorReset: resetColors(); break;
        default: break;
        }
    }

    void notify(const NMHDR &header) {
        if (header.idFrom == kIdFound && (header.code == NM_CLICK || header.code == NM_DBLCLK)) {
            PostMessageW(hwnd_, kGoToFound, 0, 0); // (once the list is done with the click)
        } else if (header.idFrom == kIdKeyList && header.code == LVN_ITEMCHANGED) {
            showKey();
        } else if (header.idFrom == kIdWordList && header.code == LVN_ITEMCHANGED) {
            showWordButtons();
        } else if (header.idFrom == kIdWordList && header.code == NM_DBLCLK) {
            editWord();
        } else if (header.idFrom == kIdBlockedList && header.code == LVN_ITEMCHANGED) {
            showBlockedButton();
        } else if (header.idFrom == kIdStatsList && header.code == LVN_ITEMCHANGED) {
            showHistoryButton();
        } else if (header.idFrom == kIdNotationList && header.code == LVN_ITEMCHANGED) {
            showNotationForms();
        } else if (header.idFrom == kIdReleaseNotes && header.code == EN_LINK) {
            updates_->notify(reinterpret_cast<const ENLINK &>(header));
        }
    }

    static LRESULT CALLBACK proc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam) {
        if (message == WM_NCCREATE) {
            auto *self = static_cast<SettingsWindow *>(
                reinterpret_cast<CREATESTRUCTW *>(lParam)->lpCreateParams);
            self->hwnd_ = hwnd;
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        }
        auto *self = reinterpret_cast<SettingsWindow *>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        switch (message) {
        case WM_COMMAND:
            if (self) {
                self->command(LOWORD(wParam), HIWORD(wParam));
            }
            return 0;
        case WM_NOTIFY:
            if (self) {
                self->notify(*reinterpret_cast<const NMHDR *>(lParam));
            }
            return 0;
        case WM_TIMER:
            if (self && wParam == kGpuTimer) {
                self->showGpu();
            } else if (self && wParam == kUpdatesTimer) {
                self->updates_->tick();
            } else if (self && wParam == kTranslatorTimer) {
                self->translator_->tick();
            } else if (self && wParam == kLanguageModelTimer) {
                self->languageModel_->tick();
            }
            return 0;
        case kShowUpdates:
            if (self) {
                SetWindowTextW(self->item(kIdSearch), L"");
                self->showPage(kUpdates);
                self->updates_->lookAgain();
            }
            return 0;
        case WM_DRAWITEM:
            if (self) {
                self->drawItem(*reinterpret_cast<const DRAWITEMSTRUCT *>(lParam));
            }
            return TRUE;
        case WM_ACTIVATE: // (back from the text editor)
            if (self && LOWORD(wParam) != WA_INACTIVE) {
                PostMessageW(hwnd, kShowChords, 0, 0);
            }
            return DefWindowProcW(hwnd, message, wParam, lParam);
        case kShowChords:
            if (self && self->item(kIdChordStatus)) {
                self->showChords();
            }
            return 0;
        case WM_SETTINGCHANGE: // the mode of Windows, dark or light
            if (self) {
                self->showColors();
            }
            return DefWindowProcW(hwnd, message, wParam, lParam);
        case kShowPreview:
            if (self) {
                InvalidateRect(self->item(kIdColorPreview), nullptr, TRUE);
            }
            return 0;
        case kGoToFound:
            if (self && self->searching()) {
                self->goToFound();
            }
            return 0;
        case WM_DESTROY: PostQuitMessage(0); return 0;
        default: return DefWindowProcW(hwnd, message, wParam, lParam);
        }
    }

    const update::Source source_;
    std::optional<UpdatesPage> updates_;
    std::optional<ModelPage> translator_, languageModel_;
    std::vector<backup::Made> backups_;
    std::optional<TrialField> trial_;
    bool updated_ = false;
    HWND hwnd_ = nullptr;
    HFONT font_ = nullptr;
    HFONT largeFont_ = nullptr;
    int dpi_ = 96;
    int page_ = 0; // shown, or shown before the search
    std::vector<Place> found_;
    COLORREF customColors_[16] = {}; // of the window that chooses a color
    std::vector<HWND> pages_[kPageCount];
    std::vector<std::string> loaded_ = std::vector<std::string>(kFields.size()); // as in config.ini
    std::vector<std::string> chordNames_; // in the list of them
    std::vector<std::string> layoutNames_; // the same, of kana layouts
    std::vector<KeyRow> keys_;
    std::vector<UsageDay> shownDays_; // in the graph
    std::map<std::string, std::string> loadedKeys_;
    std::vector<UserWord> words_; // as listed
    std::vector<BlockList::Entry> blocked_; // as listed
    UserHistory history_;
    Notation notation_;
    std::vector<UserHistory::Entry> byCount_; // all of it, chosen most often first
    std::vector<UserHistory::Entry> listed_;  // those the list shows
    bool readable_ = true;
};

// aster-settings --edit-word <reading> <word> (both as toHex makes them): only
// changes a word that was just added to the dictionary.
int editWord(const std::string &typed, const std::string &text) {
    const std::string reading = normalizeUserReading(typed); // as it is in the file
    UserWord word{reading, text, "名詞", ""};
    if (reading.empty() || text.empty()) {
        return 2;
    }
    UserDictionary dictionary;
    dictionary.load(narrow(userDictionaryPath()));
    for (const auto &known : dictionary.words()) {
        if (known.reading == reading && known.text == text) {
            word = known;
        }
    }
    const UserWord old = word;
    HFONT font = messageFont();
    int result = 1;
    // (Asked again with what was entered, when it could not be taken.)
    while (WordWindow::ask(nullptr, font, screenDpi(), word, false)) {
        if (word == old || changeWord(nullptr, old, word)) {
            result = 0;
            break;
        }
    }
    DeleteObject(font);
    return result;
}

// aster-settings --updates: begins with the page of new versions. (Tests have a server of
// their own, http://127.0.0.1:<port>, whose address follows.)
int run() {
    int count = 0;
    bool updates = false, handwriting = false;
    std::wstring address;
    if (wchar_t **arguments = CommandLineToArgvW(GetCommandLineW(), &count)) {
        updates = count >= 2 && lstrcmpW(arguments[1], L"--updates") == 0;
        handwriting = count == 2 && lstrcmpW(arguments[1], L"--handwriting") == 0;
        address = updates && count >= 3 ? arguments[2] : L"";
        const bool edit = count == 4 && lstrcmpW(arguments[1], L"--edit-word") == 0;
        const std::string reading = edit ? fromHex(narrow(arguments[2])) : std::string();
        const std::string text = edit ? fromHex(narrow(arguments[3])) : std::string();
        LocalFree(arguments);
        if (edit) {
            return editWord(reading, text);
        }
    }
    if (handwriting) {
        const int dpi = static_cast<int>(GetDpiForSystem());
        HFONT font = CreateFontW(-MulDiv(9, dpi, 72), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                                 DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                                 CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Yu Gothic UI");
        findByHandwriting(font, dpi, dataFileHere(L"ASTER_STROKES", L"strokes.tsv"),
                          dataFileHere(L"ASTER_KANJI_PARTS", L"kanji-parts.tsv"));
        DeleteObject(font);
        return 0;
    }
    // One window: bring the one that is open to the front.
    if (instanceSuffix().empty()) {
        if (HWND open = FindWindowW(kSettingsClass, nullptr)) {
            if (IsIconic(open)) {
                ShowWindow(open, SW_RESTORE);
            }
            if (updates) {
                PostMessageW(open, kShowUpdates, 0, 0);
            }
            SetForegroundWindow(open);
            return 0;
        }
    }
    const auto source = address.empty() ? update::Source() : update::testSource(narrow(address));
    if (!source) {
        return 2;
    }
    INITCOMMONCONTROLSEX controls{sizeof(controls), ICC_LISTVIEW_CLASSES | ICC_PROGRESS_CLASS |
                                                        ICC_STANDARD_CLASSES};
    InitCommonControlsEx(&controls);
    SettingsWindow window(*source);
    if (!window.create(updates ? kUpdates : 0)) {
        return 1;
    }
    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (!IsDialogMessageW(window.hwnd(), &msg)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
    if (window.updated()) {
        openSettings(L"--updates" + (address.empty() ? L"" : L" " + address));
    }
    return 0;
}

} // namespace
} // namespace aster::win

int WINAPI WinMain(HINSTANCE, HINSTANCE, LPSTR, int) {
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    const int r = aster::win::run();
    CoUninitialize();
    return r;
}
