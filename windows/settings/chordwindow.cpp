#include "chordwindow.h"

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

// Asks for one chord.
class OneChordWindow : public Modal {
public:
    OneChordWindow(HFONT font, int dpi, ChordEditor &editor, std::optional<ChordEditor::Row> row)
        : Modal(font, dpi), editor_(editor), row_(std::move(row)) {}

    // The keys that were set ("": cancelled).
    std::string ask(HWND owner) {
        run(owner, kRuleClass, row_ ? L"語の編集" : L"語の追加", 420, 212);
        return set_;
    }

private:
    HWND create() override {
        control(L"STATIC", L"同時に押すキー(&K)", 0, 12, 16, 130, 20, -1);
        HWND keys = keysField(row_ ? row_->keys : "", 146, 12, 262, kIdRuleKeys);
        control(L"STATIC", L"入るかな(&O)", 0, 12, 48, 130, 20, -1);
        // (Kana are typed, a key is chosen.)
        HWND kana = control(L"COMBOBOX", L"", WS_TABSTOP | WS_VSCROLL | CBS_DROPDOWN | CBS_AUTOHSCROLL,
                            146, 44, 262, 200, kIdRuleKana);
        for (const char *name : chordKeyNames()) {
            SendMessageW(kana, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(widen(name).c_str()));
        }
        SetWindowTextW(kana, widen(row_ ? row_->kana : "").c_str());
        control(L"STATIC",
                L"押す順番は問いません。ローマ字の音か、その途中になる組（ka、kan、ky、sh など）は"
                L"使えません。\nかなの代わりに、一覧からキーも選べます。{Space} は変換、{Enter} は確定です。",
                0, 12, 80, 396, 80, -1);
        control(L"BUTTON", L"OK", WS_TABSTOP | BS_DEFPUSHBUTTON, 222, 172, 88, 28, IDOK);
        control(L"BUTTON", L"キャンセル", WS_TABSTOP, 318, 172, 88, 28, IDCANCEL);
        return keys;
    }

    void command(int id, int) override {
        if (id == IDCANCEL) {
            done_ = true;
        } else if (id == IDOK) {
            const std::string keys = lower(trimmed(textOf(item(kIdRuleKeys))));
            const auto problem = editor_.set(row_ ? std::optional(row_->line) : std::nullopt, keys,
                                             trimmed(textOf(item(kIdRuleKana))));
            if (problem != ChordProblem::None) {
                MessageBoxW(hwnd_, widen(chordMessage(problem, keys)).c_str(), kTitle,
                            MB_OK | MB_ICONINFORMATION);
                return;
            }
            set_ = keys;
            done_ = true;
        }
    }

    ChordEditor &editor_;
    const std::optional<ChordEditor::Row> row_;
    std::string set_;
};

// Chooses from the chords for what the user types often.
class SuggestedWindow : public Modal {
public:
    SuggestedWindow(HFONT font, int dpi, const std::vector<ChordSuggestion> &found)
        : Modal(font, dpi), found_(found) {}

    std::vector<ChordSuggestion> choose(HWND owner) {
        run(owner, kRuleClass, L"学習した語から足す", 480, 460);
        return std::move(chosen_);
    }

private:
    HWND create() override {
        control(L"STATIC",
                L"よく選ぶ語に、空いているキーの組を割り当てました。足すものを選んでください。\n"
                L"数は、これまでに選んだ回数から求めた、減る打鍵（同時押し）の回数です。",
                0, 16, 12, 448, 40, -1);
        HWND list = control(WC_LISTVIEWW, L"",
                            WS_TABSTOP | LVS_REPORT | LVS_SHOWSELALWAYS | LVS_NOSORTHEADER, 16, 58, 448,
                            350, kIdRuleList);
        SendMessageW(list, LVM_SETEXTENDEDLISTVIEWSTYLE, 0, LVS_EX_FULLROWSELECT | LVS_EX_CHECKBOXES);
        int column = 0;
        for (const auto &[name, width] : {std::pair{L"キー", 90}, {L"入るかな", 230}, {L"減る回数", 90}}) {
            LVCOLUMNW made{};
            made.mask = LVCF_TEXT | LVCF_WIDTH | LVCF_SUBITEM;
            made.pszText = const_cast<wchar_t *>(name);
            made.cx = px(width);
            made.iSubItem = column;
            SendMessageW(list, LVM_INSERTCOLUMNW, static_cast<WPARAM>(column++),
                         reinterpret_cast<LPARAM>(&made));
        }
        for (size_t row = 0; row < found_.size(); ++row) {
            const std::wstring cells[] = {widen(found_[row].keys), widen(found_[row].kana),
                                          std::to_wstring(found_[row].saves)};
            for (int i = 0; i < 3; ++i) {
                LVITEMW cell{};
                cell.mask = LVIF_TEXT;
                cell.iItem = static_cast<int>(row);
                cell.iSubItem = i;
                cell.pszText = const_cast<wchar_t *>(cells[i].c_str());
                SendMessageW(list, i == 0 ? LVM_INSERTITEMW : LVM_SETITEMW, 0,
                             reinterpret_cast<LPARAM>(&cell));
            }
        }
        control(L"BUTTON", L"足す(&A)", WS_TABSTOP | BS_DEFPUSHBUTTON, 272, 420, 92, 28, IDOK);
        control(L"BUTTON", L"キャンセル", WS_TABSTOP, 372, 420, 92, 28, IDCANCEL);
        return list;
    }

    void command(int id, int) override {
        for (size_t row = 0; id == IDOK && row < found_.size(); ++row) {
            if (SendMessageW(item(kIdRuleList), LVM_GETITEMSTATE, row, LVIS_STATEIMAGEMASK) ==
                INDEXTOSTATEIMAGEMASK(2)) {
                chosen_.push_back(found_[row]);
            }
        }
        done_ = done_ || id == IDOK || id == IDCANCEL;
    }

    const std::vector<ChordSuggestion> &found_;
    std::vector<ChordSuggestion> chosen_;
};

class ChordWindow : public Modal {
public:
    ChordWindow(HFONT font, int dpi, ChordEditor &editor, const std::function<bool(HWND)> &save,
                const std::function<std::vector<ChordSuggestion>()> &suggest)
        : Modal(font, dpi), editor_(editor), before_(editor.text()), save_(save), suggest_(suggest) {}

    bool show(HWND owner) {
        run(owner, kChordClass, L"同時押しの表の編集", kWidth, kHeight);
        return asText_;
    }

private:
    static constexpr int kWidth = 600, kHeight = 560, kInner = kWidth - 32;

    HWND create() override {
        HWND search = control(L"EDIT", L"", WS_TABSTOP | ES_AUTOHSCROLL, 16, 14, kInner, 24,
                              kIdRuleSearch);
        SendMessageW(search, EM_SETCUEBANNER, TRUE,
                     reinterpret_cast<LPARAM>(L"検索（キー、かな、「追加」など）"));
        HWND list = control(WC_LISTVIEWW, L"",
                            WS_TABSTOP | LVS_REPORT | LVS_SHOWSELALWAYS | LVS_NOSORTHEADER, 16, 46,
                            kInner, 340, kIdRuleList);
        SendMessageW(list, LVM_SETEXTENDEDLISTVIEWSTYLE, 0, LVS_EX_FULLROWSELECT);
        int column = 0;
        for (const auto &[name, width] :
             {std::pair{L"同時に押すキー", 150}, {L"入るかな", 210}, {L"付属の表との違い", 180}}) {
            LVCOLUMNW made{};
            made.mask = LVCF_TEXT | LVCF_WIDTH | LVCF_SUBITEM;
            made.pszText = const_cast<wchar_t *>(name);
            made.cx = px(width);
            made.iSubItem = column;
            SendMessageW(list, LVM_INSERTCOLUMNW, static_cast<WPARAM>(column++),
                         reinterpret_cast<LPARAM>(&made));
        }
        control(L"BUTTON", L"追加(&A)...", WS_TABSTOP, 16, 396, 92, 28, kIdRuleAdd);
        control(L"BUTTON", L"編集(&E)...", WS_TABSTOP, 114, 396, 92, 28, kIdRuleEdit);
        control(L"BUTTON", L"削除(&D)", WS_TABSTOP, 212, 396, 92, 28, kIdRuleRemove);
        control(L"BUTTON", L"学習した語から(&L)...", WS_TABSTOP, 308, 396, 142, 28, kIdRuleSuggest);
        control(L"BUTTON", L"テキストで開く(&X)...", WS_TABSTOP, kWidth - 144, 396, 128, 28,
                kIdRuleExport);
        control(L"STATIC", L"試し打ち(&T)", SS_CENTERIMAGE, 16, 436, 84, 24, -1);
        keysField("", 104, 436, 200, kIdRuleTry);
        control(L"STATIC", L"→", SS_CENTERIMAGE | SS_CENTER, 308, 436, 24, 24, -1);
        control(L"STATIC", L"", SS_CENTERIMAGE | SS_NOPREFIX, 336, 436, kWidth - 352, 24,
                kIdRuleTyped);
        control(L"STATIC", L"", 0, 16, 470, kInner, 40, kIdRuleStatus);
        control(L"BUTTON", L"保存(&S)", WS_TABSTOP, kWidth - 206, kHeight - 40, 92, 28, kIdRuleSave);
        control(L"BUTTON", L"キャンセル", WS_TABSTOP, kWidth - 108, kHeight - 40, 92, 28, IDCANCEL);
        load();
        return search;
    }

    static const wchar_t *stateName(const ChordEditor::Row &row) {
        return row.problem != ChordProblem::None              ? L"使えません"
               : row.state == ChordEditor::State::Changed ? L"変更"
               : row.state == ChordEditor::State::Added   ? L"追加"
                                                          : L"";
    }

    // `select`: the chord to show selected, by its keys.
    void load(const std::string &select = {}) {
        rows_.clear();
        const std::wstring wanted = widen(lower(trimmed(textOf(item(kIdRuleSearch)))));
        HWND list = item(kIdRuleList);
        SendMessageW(list, WM_SETREDRAW, FALSE, 0);
        SendMessageW(list, LVM_DELETEALLITEMS, 0, 0);
        int selected = -1;
        for (auto &row : editor_.rows()) {
            const std::wstring cells[] = {widen(row.keys), widen(row.kana), stateName(row)};
            if (std::none_of(std::begin(cells), std::end(cells), [&](const std::wstring &cell) {
                    return cell.find(wanted) != std::wstring::npos;
                })) {
                continue;
            }
            const int at = static_cast<int>(rows_.size());
            for (int i = 0; i < 3; ++i) {
                LVITEMW cell{};
                cell.mask = LVIF_TEXT;
                cell.iItem = at;
                cell.iSubItem = i;
                cell.pszText = const_cast<wchar_t *>(cells[i].c_str());
                SendMessageW(list, i == 0 ? LVM_INSERTITEMW : LVM_SETITEMW, 0,
                             reinterpret_cast<LPARAM>(&cell));
            }
            selected = row.keys == select ? at : selected;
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
        const auto table = ChordTable::parse(editor_.text());
        SetWindowTextW(item(kIdRuleStatus),
                       table ? widen(describeChords(*table)).c_str() : L"使える組がありません。");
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
        const size_t count = selected().size();
        EnableWindow(item(kIdRuleEdit), count == 1);
        EnableWindow(item(kIdRuleRemove), count > 0);
    }

    void showTyped() {
        SetWindowTextW(item(kIdRuleTyped),
                       widen(editor_.typed(lower(narrow(textOf(item(kIdRuleTry)))))).c_str());
    }

    void edit(bool add) {
        std::optional<ChordEditor::Row> row;
        if (!add) {
            const auto rows = selected();
            if (rows.size() != 1) {
                return;
            }
            row = rows_[rows[0]];
        }
        const std::string keys = OneChordWindow(font_, dpi_, editor_, std::move(row)).ask(hwnd_);
        if (!keys.empty()) {
            load(keys);
        }
    }

    void addSuggested() {
        const auto found = suggest_();
        if (found.empty()) {
            MessageBoxW(hwnd_,
                        L"足せる語がありません。何度も選んだ語があると、出せるようになります。", kTitle,
                        MB_OK | MB_ICONINFORMATION);
            return;
        }
        for (const auto &one : SuggestedWindow(font_, dpi_, found).choose(hwnd_)) {
            editor_.set(std::nullopt, one.keys, one.kana);
        }
        load();
    }

    void remove() {
        for (const size_t i : selected()) {
            editor_.remove(rows_[i].line);
        }
        load();
    }

    void command(int id, int code) override {
        const auto agrees = [this](const wchar_t *question) {
            return editor_.text() == before_ ||
                   MessageBoxW(hwnd_, question, kTitle, MB_OKCANCEL | MB_ICONQUESTION) == IDOK;
        };
        switch (id) {
        case IDOK: // (Enter)
            if (GetFocus() == item(kIdRuleList)) {
                edit(false);
            }
            break;
        case IDCANCEL: done_ = agrees(L"変更を保存せずに閉じますか？"); break;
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
        case kIdRuleSuggest: addSuggested(); break;
        case kIdRuleExport:
            done_ = asText_ = agrees(L"変更を保存してから開きますか？") && save_(hwnd_);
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

    ChordEditor &editor_;
    const std::string before_;
    const std::function<bool(HWND)> &save_;
    const std::function<std::vector<ChordSuggestion>()> &suggest_;
    std::vector<ChordEditor::Row> rows_; // as listed
    bool asText_ = false;
};

} // namespace

bool editChordTable(HWND owner, HFONT font, int dpi, ChordEditor &editor,
                    const std::function<bool(HWND)> &save,
                    const std::function<std::vector<ChordSuggestion>()> &suggest) {
    return ChordWindow(font, dpi, editor, save, suggest).show(owner);
}

} // namespace aster::win
