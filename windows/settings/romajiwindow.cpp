#include "romajiwindow.h"

#include "common.h"
#include "ids.h"
#include "utf8.h"

#include <commctrl.h>
#include <commdlg.h>
#include <imm.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <utility>
#include <vector>

namespace aster::win {

namespace {

constexpr const wchar_t *kTitle = L"Aster の設定";

std::wstring textOf(HWND hwnd) {
    std::wstring text(static_cast<size_t>(GetWindowTextLengthW(hwnd)) + 1, L'\0');
    text.resize(static_cast<size_t>(
        GetWindowTextW(hwnd, text.data(), static_cast<int>(text.size()))));
    return text;
}

std::string trimmed(const std::wstring &text) {
    const auto begin = text.find_first_not_of(L" \t\r\n　");
    return begin == std::wstring::npos
               ? std::string()
               : narrow(text.substr(begin, text.find_last_not_of(L" \t\r\n　") - begin + 1));
}

std::string lower(std::string keys) {
    std::transform(keys.begin(), keys.end(), keys.begin(),
                   [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c; });
    return keys;
}

// A window over its owner, which waits until it is closed.
class Modal {
public:
    virtual ~Modal() = default;

protected:
    Modal(HFONT font, int dpi) : font_(font), dpi_(dpi) {}

    int px(int n) const { return MulDiv(n, dpi_, 96); }
    HWND item(int id) const { return GetDlgItem(hwnd_, id); }

    HWND control(const wchar_t *type, const std::wstring &text, DWORD style, int x, int y, int w,
                 int h, int id) {
        const bool sunken = lstrcmpW(type, L"EDIT") == 0 || lstrcmpW(type, WC_LISTVIEWW) == 0;
        HWND hwnd = CreateWindowExW(sunken ? WS_EX_CLIENTEDGE : 0, type, text.c_str(),
                                    WS_CHILD | WS_VISIBLE | style, px(x), px(y), px(w), px(h),
                                    hwnd_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
                                    GetModuleHandleW(nullptr), nullptr);
        SendMessageW(hwnd, WM_SETFONT, reinterpret_cast<WPARAM>(font_), TRUE);
        return hwnd;
    }

    // A field for what is typed with the keys: without an input method, which
    // would make kana of it.
    HWND keysField(const std::string &text, int x, int y, int w, int id) {
        HWND hwnd = control(L"EDIT", widen(text), WS_TABSTOP | ES_AUTOHSCROLL, x, y, w, 24, id);
        ImmAssociateContext(hwnd, nullptr);
        return hwnd;
    }

    void run(HWND owner, const wchar_t *name, const wchar_t *title, int width, int height) {
        WNDCLASSEXW wc{sizeof(wc)};
        wc.lpfnWndProc = proc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_BTNFACE + 1);
        wc.lpszClassName = name;
        RegisterClassExW(&wc);
        RECT rc{0, 0, px(width), px(height)};
        constexpr DWORD style = WS_POPUP | WS_CAPTION | WS_SYSMENU;
        AdjustWindowRectEx(&rc, style, FALSE, WS_EX_DLGMODALFRAME);
        const int w = rc.right - rc.left, h = rc.bottom - rc.top;
        // In the middle of the owner, but on the screen.
        RECT over{};
        GetWindowRect(owner, &over);
        MONITORINFO monitor{sizeof(monitor)};
        GetMonitorInfoW(MonitorFromWindow(owner, MONITOR_DEFAULTTONEAREST), &monitor);
        const RECT &work = monitor.rcWork;
        const LONG x = std::max(work.left, std::min<LONG>((over.left + over.right - w) / 2, work.right - w));
        const LONG y = std::max(work.top, std::min<LONG>((over.top + over.bottom - h) / 2, work.bottom - h));
        hwnd_ = CreateWindowExW(WS_EX_DLGMODALFRAME, name, title, style, x, y, w, h, owner, nullptr,
                                wc.hInstance, this);
        if (!hwnd_) {
            return;
        }
        HWND first = create();
        EnableWindow(owner, FALSE);
        ShowWindow(hwnd_, SW_SHOW);
        SetForegroundWindow(hwnd_);
        SetFocus(first);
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
        EnableWindow(owner, TRUE);
        DestroyWindow(hwnd_);
        SetForegroundWindow(owner);
    }

    virtual HWND create() = 0; // the controls; returns the one to start in
    virtual void command(int id, int code) = 0; // (IDCANCEL: it is to be closed)
    virtual void notify(const NMHDR &) {}

    HWND hwnd_ = nullptr;
    HFONT font_;
    bool done_ = false;

private:
    static LRESULT CALLBACK proc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam) {
        if (message == WM_NCCREATE) {
            SetWindowLongPtrW(hwnd, GWLP_USERDATA,
                              reinterpret_cast<LONG_PTR>(
                                  reinterpret_cast<CREATESTRUCTW *>(lParam)->lpCreateParams));
        }
        auto *self = reinterpret_cast<Modal *>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        if (self && self->hwnd_ && message == WM_COMMAND) {
            self->command(LOWORD(wParam), HIWORD(wParam));
            return 0;
        }
        if (self && self->hwnd_ && message == WM_NOTIFY) {
            self->notify(*reinterpret_cast<const NMHDR *>(lParam));
            return 0;
        }
        if (self && message == WM_CLOSE) {
            self->command(IDCANCEL, 0);
            return 0;
        }
        return DefWindowProcW(hwnd, message, wParam, lParam);
    }

    int dpi_;
};

// Asks for one rule.
class RuleWindow : public Modal {
public:
    RuleWindow(HFONT font, int dpi, RomajiEditor &editor, const RomajiRule &rule, bool add)
        : Modal(font, dpi), editor_(editor), rule_(rule), old_(add ? std::string() : rule.keys) {}

    // The keys of the rule that was set ("": cancelled).
    std::string ask(HWND owner) {
        run(owner, kRuleClass, old_.empty() ? L"規則の追加" : L"規則の編集", 380, 196);
        return set_;
    }

private:
    HWND create() override {
        control(L"STATIC", L"入力(&K)", 0, 12, 16, 84, 20, -1);
        HWND keys = keysField(rule_.keys, 100, 12, 266, kIdRuleKeys);
        control(L"STATIC", L"出力(&O)", 0, 12, 48, 84, 20, -1);
        control(L"EDIT", widen(rule_.kana), WS_TABSTOP | ES_AUTOHSCROLL, 100, 44, 266, 24, kIdRuleKana);
        control(L"STATIC", L"次の入力(&N)", 0, 12, 80, 84, 20, -1);
        keysField(rule_.next, 100, 76, 266, kIdRuleNext);
        control(L"STATIC",
                L"「次の入力」は、出力した後に、打ったことにして残すキーです（例: tt → っ、次の入力 t）。"
                L"ふつうは空です。",
                0, 12, 108, 356, 40, -1);
        control(L"BUTTON", L"OK", WS_TABSTOP | BS_DEFPUSHBUTTON, 182, 156, 88, 28, IDOK);
        control(L"BUTTON", L"キャンセル", WS_TABSTOP, 278, 156, 88, 28, IDCANCEL);
        return keys;
    }

    void command(int id, int) override {
        if (id == IDCANCEL) {
            done_ = true;
        } else if (id == IDOK) {
            const RomajiRule rule{lower(trimmed(textOf(item(kIdRuleKeys)))),
                                  trimmed(textOf(item(kIdRuleKana))),
                                  lower(trimmed(textOf(item(kIdRuleNext))))};
            const auto result = editor_.set(old_, rule);
            if (result != RomajiEditor::Result::Ok) {
                MessageBoxW(hwnd_, widen(romajiMessage(result, rule)).c_str(), kTitle,
                            MB_OK | MB_ICONINFORMATION);
                return;
            }
            set_ = rule.keys;
            done_ = true;
        }
    }

    RomajiEditor &editor_;
    const RomajiRule rule_;
    const std::string old_;
    std::string set_;
};

class RomajiWindow : public Modal {
public:
    RomajiWindow(HFONT font, int dpi, RomajiEditor &editor, const std::function<bool(HWND)> &save)
        : Modal(font, dpi), dpi_(dpi), editor_(editor), before_(editor.text()), save_(save) {}

    void show(HWND owner) { run(owner, kRomajiClass, L"ローマ字表の編集", kWidth, kHeight); }

private:
    static constexpr int kWidth = 660, kHeight = 560, kInner = kWidth - 32;

    HWND create() override {
        HWND search = control(L"EDIT", L"", WS_TABSTOP | ES_AUTOHSCROLL, 16, 14, kInner, 24,
                              kIdRuleSearch);
        SendMessageW(search, EM_SETCUEBANNER, TRUE,
                     reinterpret_cast<LPARAM>(L"検索（キー、かな、「変更」など）"));
        HWND list = control(WC_LISTVIEWW, L"",
                            WS_TABSTOP | LVS_REPORT | LVS_SHOWSELALWAYS | LVS_NOSORTHEADER, 16, 46,
                            kInner, 360, kIdRuleList);
        SendMessageW(list, LVM_SETEXTENDEDLISTVIEWSTYLE, 0, LVS_EX_FULLROWSELECT);
        int column = 0;
        for (const auto &[name, width] :
             {std::pair{L"入力", 130}, {L"出力", 170}, {L"次の入力", 120}, {L"元の表との違い", 180}}) {
            LVCOLUMNW made{};
            made.mask = LVCF_TEXT | LVCF_WIDTH | LVCF_SUBITEM;
            made.pszText = const_cast<wchar_t *>(name);
            made.cx = px(width);
            made.iSubItem = column;
            SendMessageW(list, LVM_INSERTCOLUMNW, static_cast<WPARAM>(column++),
                         reinterpret_cast<LPARAM>(&made));
        }
        control(L"BUTTON", L"追加(&A)...", WS_TABSTOP, 16, 416, 92, 28, kIdRuleAdd);
        control(L"BUTTON", L"編集(&E)...", WS_TABSTOP, 114, 416, 92, 28, kIdRuleEdit);
        control(L"BUTTON", L"削除(&D)", WS_TABSTOP, 212, 416, 92, 28, kIdRuleRemove);
        control(L"BUTTON", L"元に戻す(&U)", WS_TABSTOP, 310, 416, 104, 28, kIdRuleRestore);
        control(L"BUTTON", L"取り込む(&I)...", WS_TABSTOP, 430, 416, 104, 28, kIdRuleImport);
        control(L"BUTTON", L"書き出す(&X)...", WS_TABSTOP, 540, 416, 104, 28, kIdRuleExport);
        control(L"STATIC", L"試し打ち(&T)", SS_CENTERIMAGE, 16, 456, 84, 24, -1);
        keysField("", 104, 456, 240, kIdRuleTry);
        control(L"STATIC", L"→", SS_CENTERIMAGE | SS_CENTER, 348, 456, 24, 24, -1);
        control(L"STATIC", L"", SS_CENTERIMAGE | SS_NOPREFIX, 376, 456, kWidth - 392, 24,
                kIdRuleTyped);
        control(L"STATIC", L"", 0, 16, 490, kInner, 20, kIdRuleStatus);
        control(L"BUTTON", L"保存(&S)", WS_TABSTOP, kWidth - 206, kHeight - 40, 92, 28, kIdRuleSave);
        control(L"BUTTON", L"キャンセル", WS_TABSTOP, kWidth - 108, kHeight - 40, 92, 28, IDCANCEL);
        load();
        return search;
    }

    static const wchar_t *stateName(RomajiEditor::State state) {
        switch (state) {
        case RomajiEditor::State::Changed: return L"変更";
        case RomajiEditor::State::Added: return L"追加";
        case RomajiEditor::State::Removed: return L"削除";
        default: return L"";
        }
    }

    // `select`: the rule to show selected, by its keys.
    void load(const std::string &select = {}) {
        rows_.clear();
        const std::string wanted = trimmed(textOf(item(kIdRuleSearch)));
        HWND list = item(kIdRuleList);
        SendMessageW(list, WM_SETREDRAW, FALSE, 0);
        SendMessageW(list, LVM_DELETEALLITEMS, 0, 0);
        int different = 0, total = 0, selected = -1;
        for (auto &row : editor_.rows()) {
            ++total;
            different += row.state != RomajiEditor::State::Same;
            const std::wstring cells[] = {widen(row.rule.keys), widen(row.rule.kana),
                                          widen(row.rule.next), stateName(row.state)};
            if (!wanted.empty() &&
                std::none_of(std::begin(cells), std::end(cells), [&](const std::wstring &cell) {
                    return cell.find(widen(lower(wanted))) != std::wstring::npos;
                })) {
                continue;
            }
            const int at = static_cast<int>(rows_.size());
            for (int i = 0; i < 4; ++i) {
                LVITEMW cell{};
                cell.mask = LVIF_TEXT;
                cell.iItem = at;
                cell.iSubItem = i;
                cell.pszText = const_cast<wchar_t *>(cells[i].c_str());
                SendMessageW(list, i == 0 ? LVM_INSERTITEMW : LVM_SETITEMW, 0,
                             reinterpret_cast<LPARAM>(&cell));
            }
            if (row.rule.keys == select) {
                selected = at;
            }
            rows_.push_back(std::move(row));
        }
        if (selected >= 0) {
            LVITEMW state{};
            state.state = state.stateMask = LVIS_SELECTED | LVIS_FOCUSED;
            SendMessageW(list, LVM_SETITEMSTATE, static_cast<WPARAM>(selected),
                         reinterpret_cast<LPARAM>(&state));
            SendMessageW(list, LVM_ENSUREVISIBLE, static_cast<WPARAM>(selected), FALSE);
        }
        SendMessageW(list, WM_SETREDRAW, TRUE, 0);
        InvalidateRect(list, nullptr, TRUE);
        SetWindowTextW(item(kIdRuleStatus),
                       (editor_.base() == RomajiEditor::Base::None
                            ? std::to_wstring(total) + L" 個の規則。"
                            : std::wstring(editor_.base() == RomajiEditor::Base::Azik ? L"AZIK の"
                                                                                      : L"標準の") +
                                  L"表と違う規則: " + std::to_wstring(different) + L" 個。")
                           .c_str());
        showButtons();
        showTyped();
    }

    std::vector<size_t> selected() const {
        std::vector<size_t> rows;
        for (LRESULT row = -1;
             (row = SendMessageW(item(kIdRuleList), LVM_GETNEXTITEM, static_cast<WPARAM>(row),
                                 MAKELPARAM(LVNI_SELECTED, 0))) >= 0;) {
            if (static_cast<size_t>(row) < rows_.size()) {
                rows.push_back(static_cast<size_t>(row));
            }
        }
        return rows;
    }

    void showButtons() {
        const auto rows = selected();
        bool there = false, different = false;
        for (const size_t i : rows) {
            there = there || rows_[i].state != RomajiEditor::State::Removed;
            different = different || rows_[i].state != RomajiEditor::State::Same;
        }
        EnableWindow(item(kIdRuleEdit), rows.size() == 1 && there);
        EnableWindow(item(kIdRuleRemove), there);
        EnableWindow(item(kIdRuleRestore), different);
    }

    void showTyped() {
        SetWindowTextW(item(kIdRuleTyped),
                       widen(editor_.typed(narrow(textOf(item(kIdRuleTry))))).c_str());
    }

    void edit(bool add) {
        RomajiRule rule;
        if (!add) {
            const auto rows = selected();
            if (rows.size() != 1 || rows_[rows[0]].state == RomajiEditor::State::Removed) {
                return;
            }
            rule = rows_[rows[0]].rule;
        }
        const std::string keys = RuleWindow(font_, dpi_, editor_, rule, add).ask(hwnd_);
        if (!keys.empty()) {
            load(keys);
        }
    }

    void remove() {
        auto worst = RomajiEditor::Result::Ok;
        std::string last;
        for (const size_t i : selected()) {
            last = rows_[i].rule.keys;
            if (const auto result = editor_.remove(last); result != RomajiEditor::Result::Ok) {
                worst = result;
            }
        }
        load(last);
        if (worst != RomajiEditor::Result::Ok) {
            MessageBoxW(hwnd_, widen(romajiMessage(worst, {})).c_str(), kTitle,
                        MB_OK | MB_ICONINFORMATION);
        }
    }

    void restore() {
        std::string last;
        for (const size_t i : selected()) {
            last = rows_[i].rule.keys;
            editor_.restore(last);
        }
        load(last);
    }

    // "": cancelled.
    std::wstring chooseFile(bool toSave) {
        wchar_t path[MAX_PATH] = L"";
        OPENFILENAMEW file{};
        file.lStructSize = sizeof(file);
        file.hwndOwner = hwnd_;
        file.lpstrFilter = L"テキスト (*.txt;*.tsv)\0*.txt;*.tsv\0すべてのファイル\0*.*\0";
        file.lpstrFile = path;
        file.nMaxFile = MAX_PATH;
        file.lpstrDefExt = L"txt";
        if (toSave) {
            lstrcpyW(path, L"romaji-table.txt");
            file.lpstrTitle = L"ローマ字表の保存先";
            file.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_HIDEREADONLY | OFN_NOCHANGEDIR;
            return GetSaveFileNameW(&file) ? path : L"";
        }
        file.lpstrTitle = L"取り込むローマ字表（Mozc や Google 日本語入力の形式）";
        file.Flags = OFN_FILEMUSTEXIST | OFN_HIDEREADONLY | OFN_NOCHANGEDIR;
        return GetOpenFileNameW(&file) ? path : L"";
    }

    void importFile() {
        const std::wstring path = chooseFile(false);
        if (path.empty()) {
            return;
        }
        int skipped = 0;
        if (!editor_.open(readTable(path), &skipped)) {
            MessageBoxW(hwnd_,
                        L"規則が見つかりません。入力、出力、次の入力をタブで区切った UTF-8 の"
                        L"ファイルを選んでください。",
                        kTitle, MB_OK | MB_ICONWARNING);
            return;
        }
        load();
        if (skipped > 0) {
            SetWindowTextW(item(kIdRuleStatus), (textOf(item(kIdRuleStatus)) + L"使えない行を " +
                                                 std::to_wstring(skipped) + L" 行とばしました。")
                                                    .c_str());
        }
    }

    void exportFile() {
        const std::wstring path = chooseFile(true);
        if (!path.empty() && !writeTable(path, editor_.allText())) {
            MessageBoxW(hwnd_, (L"保存できません。\n" + path).c_str(), kTitle, MB_OK | MB_ICONERROR);
        }
    }

    void command(int id, int code) override {
        switch (id) {
        case IDOK: // (Enter)
            if (GetFocus() == item(kIdRuleList)) {
                edit(false);
            }
            break;
        case IDCANCEL:
            done_ = editor_.text() == before_ ||
                    MessageBoxW(hwnd_, L"変更を保存せずに閉じますか？", kTitle,
                                MB_OKCANCEL | MB_ICONQUESTION) == IDOK;
            break;
        case kIdRuleSearch:
            if (code == EN_CHANGE) {
                load();
            }
            break;
        case kIdRuleTry:
            if (code == EN_CHANGE) {
                showTyped();
            }
            break;
        case kIdRuleAdd: edit(true); break;
        case kIdRuleEdit: edit(false); break;
        case kIdRuleRemove: remove(); break;
        case kIdRuleRestore: restore(); break;
        case kIdRuleImport: importFile(); break;
        case kIdRuleExport: exportFile(); break;
        case kIdRuleSave: done_ = save_(hwnd_); break;
        default: break;
        }
    }

    void notify(const NMHDR &header) override {
        if (header.idFrom == kIdRuleList && header.code == LVN_ITEMCHANGED) {
            showButtons();
        } else if (header.idFrom == kIdRuleList && header.code == NM_DBLCLK) {
            edit(false);
        }
    }

    int dpi_;
    RomajiEditor &editor_;
    const std::string before_;
    const std::function<bool(HWND)> &save_;
    std::vector<RomajiEditor::Row> rows_; // as listed
};

} // namespace

void editRomajiTable(HWND owner, HFONT font, int dpi, RomajiEditor &editor,
                     const std::function<bool(HWND)> &save) {
    RomajiWindow(font, dpi, editor, save).show(owner);
}

std::string readTable(const std::wstring &path) {
    std::ifstream in(std::filesystem::path(path), std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

bool writeTable(const std::wstring &path, const std::string &text) {
    const std::filesystem::path target = linkTarget(std::filesystem::path(path));
    std::filesystem::path tmp = target;
    tmp += L".new";
    std::error_code ec;
    std::filesystem::create_directories(target.parent_path(), ec);
    std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
    out << text;
    out.close();
    if (!out || !replaceFile(tmp, target)) {
        std::filesystem::remove(tmp, ec);
        return false;
    }
    return true;
}

} // namespace aster::win
