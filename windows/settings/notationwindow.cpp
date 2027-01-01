#include "notationwindow.h"

#include "common.h"
#include "ids.h"
#include "modal.h"

#include <commctrl.h>

#include <algorithm>
#include <iterator>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace aster::win {

namespace {

// Asks for one pair.
class OnePairWindow : public Modal {
public:
    OnePairWindow(HFONT font, int dpi, OwnNotation &own, std::optional<size_t> index)
        : Modal(font, dpi), own_(own), index_(index) {}

    bool ask(HWND owner) {
        run(owner, kRuleClass, index_ ? L"表記の編集" : L"表記の追加", 440, 212);
        return set_;
    }

private:
    HWND create() override {
        const auto pair = index_ ? own_.pairs()[*index_] : OwnNotation::Pair();
        control(L"STATIC", L"先に出す形(&P)", 0, 12, 16, 120, 20, -1);
        HWND preferred = control(L"EDIT", widen(pair.preferred), WS_TABSTOP | ES_AUTOHSCROLL, 136, 12, 292,
                                 24, kIdRuleKeys);
        control(L"STATIC", L"ほかの形(&O)", 0, 12, 48, 120, 20, -1);
        control(L"EDIT", widen(othersOf(pair)), WS_TABSTOP | ES_AUTOHSCROLL, 136, 44, 292, 24, kIdRuleKana);
        control(L"STATIC",
                L"ほかの形は、「、」で区切っていくつでも書けます。「行う」と「行なう」のように、終わりの同じ動詞と"
                L"形容詞は、活用した形（行なった → 行った）にも効きます。",
                0, 12, 80, 416, 60, -1);
        control(L"BUTTON", L"OK", WS_TABSTOP | BS_DEFPUSHBUTTON, 242, 172, 88, 28, IDOK);
        control(L"BUTTON", L"キャンセル", WS_TABSTOP, 338, 172, 88, 28, IDCANCEL);
        return preferred;
    }

    void command(int id, int) override {
        if (id == IDCANCEL) {
            done_ = true;
        } else if (id == IDOK) {
            const auto problem = own_.set(index_, narrow(textOf(item(kIdRuleKeys))),
                                          narrow(textOf(item(kIdRuleKana))));
            if (problem != OwnNotation::Problem::None) {
                MessageBoxW(hwnd_, widen(ownNotationMessage(problem)).c_str(), kTitle,
                            MB_OK | MB_ICONINFORMATION);
                return;
            }
            set_ = done_ = true;
        }
    }

    OwnNotation &own_;
    const std::optional<size_t> index_;
    bool set_ = false;
};

class NotationWindow : public Modal {
public:
    NotationWindow(HFONT font, int dpi, OwnNotation &own, const std::function<bool(HWND)> &save)
        : Modal(font, dpi), own_(own), before_(own.text()), save_(save) {}

    void show(HWND owner) { run(owner, kNotationClass, L"自分の表記", kWidth, kHeight); }

private:
    static constexpr int kWidth = 560, kHeight = 480, kInner = kWidth - 32;

    HWND create() override {
        control(L"STATIC",
                L"変換では左の形を先に出し（元の形はその次に残ります）、「表記をそろえる」では左の形に書き換えます。", 0,
                16, 12, kInner, 40, -1);
        HWND list = control(WC_LISTVIEWW, L"",
                            WS_TABSTOP | LVS_REPORT | LVS_SHOWSELALWAYS | LVS_NOSORTHEADER, 16, 56, kInner,
                            290, kIdRuleList);
        SendMessageW(list, LVM_SETEXTENDEDLISTVIEWSTYLE, 0, LVS_EX_FULLROWSELECT);
        int column = 0;
        for (const auto &[name, width] : {std::pair{L"先に出す形", 200}, {L"ほかの形", 300}}) {
            LVCOLUMNW made{};
            made.mask = LVCF_TEXT | LVCF_WIDTH | LVCF_SUBITEM;
            made.pszText = const_cast<wchar_t *>(name);
            made.cx = px(width);
            made.iSubItem = column;
            SendMessageW(list, LVM_INSERTCOLUMNW, static_cast<WPARAM>(column++),
                         reinterpret_cast<LPARAM>(&made));
        }
        control(L"BUTTON", L"追加(&A)...", WS_TABSTOP, 16, 356, 92, 28, kIdRuleAdd);
        control(L"BUTTON", L"編集(&E)...", WS_TABSTOP, 114, 356, 92, 28, kIdRuleEdit);
        control(L"BUTTON", L"削除(&D)", WS_TABSTOP, 212, 356, 92, 28, kIdRuleRemove);
        control(L"STATIC", L"カタカナ語の終わりの「ー」(&L)", SS_CENTERIMAGE, 16, 396, 200, 24, -1);
        HWND ends = control(L"COMBOBOX", L"", WS_TABSTOP | CBS_DROPDOWNLIST, 220, 396, kWidth - 236, 120,
                            kIdLongVowel);
        for (const wchar_t *choice : {L"（決めない）", L"付ける（サーバー、ユーザー、メモリー）",
                                      L"付けない（サーバ、ユーザ、メモリ）"}) {
            SendMessageW(ends, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(choice));
        }
        SendMessageW(ends, CB_SETCURSEL, static_cast<WPARAM>(own_.longVowel()), 0);
        control(L"BUTTON", L"保存(&S)", WS_TABSTOP, kWidth - 206, kHeight - 40, 92, 28, kIdRuleSave);
        control(L"BUTTON", L"キャンセル", WS_TABSTOP, kWidth - 108, kHeight - 40, 92, 28, IDCANCEL);
        load();
        return list;
    }

    void load() {
        HWND list = item(kIdRuleList);
        SendMessageW(list, LVM_DELETEALLITEMS, 0, 0);
        int row = 0;
        for (const auto &pair : own_.pairs()) {
            const std::wstring cells[] = {widen(pair.preferred), widen(othersOf(pair))};
            for (int i = 0; i < 2; ++i) {
                LVITEMW cell{};
                cell.mask = LVIF_TEXT;
                cell.iItem = row;
                cell.iSubItem = i;
                cell.pszText = const_cast<wchar_t *>(cells[i].c_str());
                SendMessageW(list, i == 0 ? LVM_INSERTITEMW : LVM_SETITEMW, 0,
                             reinterpret_cast<LPARAM>(&cell));
            }
            ++row;
        }
        showButtons();
    }

    std::vector<size_t> selected() const {
        std::vector<size_t> rows;
        for (LRESULT row = -1;
             (row = SendMessageW(item(kIdRuleList), LVM_GETNEXTITEM, static_cast<WPARAM>(row),
                                 MAKELPARAM(LVNI_SELECTED, 0))) >= 0;) {
            rows.push_back(static_cast<size_t>(row));
        }
        return rows;
    }

    void showButtons() {
        const size_t count = selected().size();
        EnableWindow(item(kIdRuleEdit), count == 1);
        EnableWindow(item(kIdRuleRemove), count > 0);
    }

    void edit(bool add) {
        const auto rows = selected();
        if (!add && rows.size() != 1) {
            return;
        }
        if (OnePairWindow(font_, dpi_, own_, add ? std::nullopt : std::optional(rows[0])).ask(hwnd_)) {
            load();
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
            done_ = own_.text() == before_ ||
                    MessageBoxW(hwnd_, L"変更を保存せずに閉じますか？", kTitle,
                                MB_OKCANCEL | MB_ICONQUESTION) == IDOK;
            break;
        case kIdRuleAdd: edit(true); break;
        case kIdRuleEdit: edit(false); break;
        case kIdRuleRemove: {
            const auto rows = selected();
            for (auto row = rows.rbegin(); row != rows.rend(); ++row) {
                own_.remove(*row); // (the last first: the others keep their places)
            }
            load();
            break;
        }
        case kIdLongVowel:
            if (code == CBN_SELCHANGE) {
                const LRESULT chosen = SendMessageW(item(kIdLongVowel), CB_GETCURSEL, 0, 0);
                own_.setLongVowel(static_cast<OwnNotation::LongVowel>(std::max<LRESULT>(chosen, 0)));
            }
            break;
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

    OwnNotation &own_;
    const std::string before_;
    const std::function<bool(HWND)> &save_;
};

// Changes of how things are written, with a tick each.
class StyleWindow : public Modal {
public:
    StyleWindow(HFONT font, int dpi, const wchar_t *about, const std::vector<WritingStyle> &styles,
                const std::function<std::vector<StyleChange>(size_t style)> &find)
        : Modal(font, dpi), about_(about), styles_(styles), find_(find) {}

    std::vector<StyleChange> choose(HWND owner, const wchar_t *title) {
        run(owner, kNotationClass, title, kWidth, kHeight);
        return std::move(chosen_);
    }

private:
    static constexpr int kWidth = 640, kHeight = 500, kInner = kWidth - 32;

    HWND create() override {
        control(L"STATIC", about_, 0, 16, 12, kInner, 40, -1);
        int top = 56;
        if (!styles_.empty()) {
            control(L"STATIC", L"ひな形(&T)", SS_CENTERIMAGE, 16, top, 90, 24, -1);
            HWND choice = control(L"COMBOBOX", L"", WS_TABSTOP | CBS_DROPDOWNLIST, 110, top, 300, 160,
                                  kIdWritingStyle);
            for (const auto &style : styles_) {
                SendMessageW(choice, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(widen(style.name).c_str()));
            }
            SendMessageW(choice, CB_SETCURSEL, 0, 0);
            control(L"STATIC", L"", 0, 16, top + 32, kInner, 36, kIdWritingStyleAbout);
            top += 74;
        }
        HWND list = control(WC_LISTVIEWW, L"",
                            WS_TABSTOP | LVS_REPORT | LVS_SHOWSELALWAYS | LVS_NOSORTHEADER, 16, top, kInner,
                            kHeight - 52 - top, kIdRuleList);
        SendMessageW(list, LVM_SETEXTENDEDLISTVIEWSTYLE, 0, LVS_EX_FULLROWSELECT | LVS_EX_CHECKBOXES);
        int column = 0;
        const bool learned = styles_.empty();
        for (const auto &[name, width] : {std::pair{L"変えるもの", learned ? 230 : 270},
                                          {L"今", learned ? 120 : 155},
                                          {L"変えた後", learned ? 120 : 155},
                                          {L"使った回数", 115}}) {
            if (column == 3 && !learned) {
                break;
            }
            LVCOLUMNW made{};
            made.mask = LVCF_TEXT | LVCF_WIDTH | LVCF_SUBITEM;
            made.pszText = const_cast<wchar_t *>(name);
            made.cx = px(width);
            made.iSubItem = column;
            SendMessageW(list, LVM_INSERTCOLUMNW, static_cast<WPARAM>(column++),
                         reinterpret_cast<LPARAM>(&made));
        }
        control(L"BUTTON", L"印の付いたものを変える(&O)", WS_TABSTOP | BS_DEFPUSHBUTTON, kWidth - 324,
                kHeight - 40, 210, 28, IDOK);
        control(L"BUTTON", L"キャンセル", WS_TABSTOP, kWidth - 108, kHeight - 40, 92, 28, IDCANCEL);
        load();
        return styles_.empty() ? list : item(kIdWritingStyle);
    }

    void load() {
        const LRESULT style = styles_.empty() ? 0 : SendMessageW(item(kIdWritingStyle), CB_GETCURSEL, 0, 0);
        changes_ = find_(static_cast<size_t>(std::max<LRESULT>(style, 0)));
        if (!styles_.empty()) {
            SetWindowTextW(item(kIdWritingStyleAbout),
                           (widen(styles_[static_cast<size_t>(std::max<LRESULT>(style, 0))].about) +
                            (changes_.empty() ? L" 今の設定で、もうこのとおりです。" : L"")).c_str());
        }
        HWND list = item(kIdRuleList);
        SendMessageW(list, LVM_DELETEALLITEMS, 0, 0);
        for (size_t row = 0; row < changes_.size(); ++row) {
            const auto &change = changes_[row];
            const std::wstring cells[] = {widen(change.name), widen(change.now), widen(change.then),
                                          widen(change.why)};
            for (int i = 0; i < (styles_.empty() ? 4 : 3); ++i) {
                LVITEMW cell{};
                cell.mask = LVIF_TEXT;
                cell.iItem = static_cast<int>(row);
                cell.iSubItem = i;
                cell.pszText = const_cast<wchar_t *>(cells[i].c_str());
                SendMessageW(list, i == 0 ? LVM_INSERTITEMW : LVM_SETITEMW, 0,
                             reinterpret_cast<LPARAM>(&cell));
            }
            LVITEMW tick{};
            tick.stateMask = LVIS_STATEIMAGEMASK;
            tick.state = INDEXTOSTATEIMAGEMASK(2);
            SendMessageW(list, LVM_SETITEMSTATE, row, reinterpret_cast<LPARAM>(&tick));
        }
        EnableWindow(item(IDOK), !changes_.empty());
    }

    void command(int id, int code) override {
        if (id == kIdWritingStyle && code == CBN_SELCHANGE) {
            load();
        }
        for (size_t row = 0; id == IDOK && row < changes_.size(); ++row) {
            if (SendMessageW(item(kIdRuleList), LVM_GETITEMSTATE, row, LVIS_STATEIMAGEMASK) ==
                INDEXTOSTATEIMAGEMASK(2)) {
                chosen_.push_back(changes_[row]);
            }
        }
        done_ = done_ || id == IDOK || id == IDCANCEL;
    }

    const wchar_t *about_;
    const std::vector<WritingStyle> &styles_;
    const std::function<std::vector<StyleChange>(size_t style)> &find_;
    std::vector<StyleChange> changes_, chosen_;
};

} // namespace

std::vector<StyleChange>
chooseStyleChanges(HWND owner, HFONT font, int dpi, const wchar_t *title, const wchar_t *about,
                   const std::vector<WritingStyle> &styles,
                   const std::function<std::vector<StyleChange>(size_t style)> &find) {
    return StyleWindow(font, dpi, about, styles, find).choose(owner, title);
}

void editNotation(HWND owner, HFONT font, int dpi, OwnNotation &own,
                  const std::function<bool(HWND)> &save) {
    NotationWindow(font, dpi, own, save).show(owner);
}

} // namespace aster::win
