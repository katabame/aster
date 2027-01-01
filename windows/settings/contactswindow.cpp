#include "contactswindow.h"

#include "common.h"
#include "ids.h"
#include "modal.h"

#include <commctrl.h>

#include <string>
#include <utility>

namespace aster::win {

namespace {

class ContactsWindow : public Modal {
public:
    ContactsWindow(HFONT font, int dpi, const Contacts &contacts, size_t there)
        : Modal(font, dpi), contacts_(contacts), there_(there) {}

    std::vector<UserWord> choose(HWND owner) {
        run(owner, kContactsClass, L"連絡先から取り込む", kWidth, kHeight);
        return std::move(chosen_);
    }

private:
    static constexpr int kWidth = 560, kHeight = 480, kInner = kWidth - 32;

    HWND create() override {
        std::wstring text = std::to_wstring(contacts_.people) + L" 人の連絡先に、読みの付いた名前が " +
                            std::to_wstring(contacts_.words.size()) + L" 個ありました。入れない語を外してください。";
        if (contacts_.unread > 0) {
            text += L"読みの付いていない " + std::to_wstring(contacts_.unread) + L" 人は入れません。";
        }
        text += L"\n用途別の辞書（contacts.tsv）に入れます。メールアドレスや電話番号は読みません。";
        if (there_ > 0) {
            text += L"前に入れた " + std::to_wstring(there_) + L" 語と入れ替えます。";
        }
        control(L"STATIC", text, SS_NOPREFIX, 16, 12, kInner, 72, kIdContactsText);
        HWND list = control(WC_LISTVIEWW, L"",
                            WS_TABSTOP | LVS_REPORT | LVS_SHOWSELALWAYS | LVS_NOSORTHEADER, 16, 90, kInner,
                            kHeight - 146, kIdContactsList);
        SendMessageW(list, LVM_SETEXTENDEDLISTVIEWSTYLE, 0, LVS_EX_FULLROWSELECT | LVS_EX_CHECKBOXES);
        int column = 0;
        for (const auto &[name, width] : {std::pair{L"語", 220}, {L"読み", 200}, {L"種類", 80}}) {
            LVCOLUMNW made{};
            made.mask = LVCF_TEXT | LVCF_WIDTH | LVCF_SUBITEM;
            made.pszText = const_cast<wchar_t *>(name);
            made.cx = px(width);
            made.iSubItem = column;
            SendMessageW(list, LVM_INSERTCOLUMNW, static_cast<WPARAM>(column++), reinterpret_cast<LPARAM>(&made));
        }
        for (size_t row = 0; row < contacts_.words.size(); ++row) {
            const UserWord &word = contacts_.words[row];
            const std::wstring cells[] = {widen(word.text), widen(word.reading), widen(word.pos)};
            for (int i = 0; i < 3; ++i) {
                LVITEMW cell{};
                cell.mask = LVIF_TEXT;
                cell.iItem = static_cast<int>(row);
                cell.iSubItem = i;
                cell.pszText = const_cast<wchar_t *>(cells[i].c_str());
                SendMessageW(list, i == 0 ? LVM_INSERTITEMW : LVM_SETITEMW, 0, reinterpret_cast<LPARAM>(&cell));
            }
        }
        LVITEMW state{};
        state.stateMask = LVIS_STATEIMAGEMASK;
        state.state = INDEXTOSTATEIMAGEMASK(2);
        SendMessageW(list, LVM_SETITEMSTATE, static_cast<WPARAM>(-1), reinterpret_cast<LPARAM>(&state));
        control(L"BUTTON", L"選んだ語を入れる(&P)", WS_TABSTOP | BS_DEFPUSHBUTTON, kWidth - 288, kHeight - 40, 172, 28,
                IDOK);
        control(L"BUTTON", L"やめる", WS_TABSTOP, kWidth - 108, kHeight - 40, 92, 28, IDCANCEL);
        filled_ = true;
        showChosen();
        return list;
    }

    bool isChecked(size_t row) const {
        return SendMessageW(item(kIdContactsList), LVM_GETITEMSTATE, row, LVIS_STATEIMAGEMASK) ==
               INDEXTOSTATEIMAGEMASK(2);
    }

    std::vector<UserWord> checked() const {
        std::vector<UserWord> out;
        for (size_t row = 0; row < contacts_.words.size(); ++row) {
            if (isChecked(row)) {
                out.push_back(contacts_.words[row]);
            }
        }
        return out;
    }

    void showChosen() { EnableWindow(item(IDOK), !checked().empty()); }

    void notify(const NMHDR &header) override {
        if (header.idFrom == kIdContactsList && header.code == LVN_ITEMCHANGED && filled_) {
            showChosen();
        }
    }

    void command(int id, int) override {
        if (id == IDCANCEL) {
            done_ = true;
        } else if (id == IDOK && IsWindowEnabled(item(IDOK))) {
            chosen_ = checked();
            done_ = true;
        }
    }

    const Contacts &contacts_;
    const size_t there_;
    std::vector<UserWord> chosen_;
    bool filled_ = false;
};

} // namespace

std::vector<UserWord> chooseContacts(HWND owner, HFONT font, int dpi, const Contacts &contacts, size_t there) {
    return ContactsWindow(font, dpi, contacts, there).choose(owner);
}

} // namespace aster::win
