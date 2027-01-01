#include "keypresetwindow.h"

#include "common.h"
#include "ids.h"
#include "modal.h"

#include <commctrl.h>

#include <string>

namespace aster::win {

namespace {

class KeyPresetWindow : public Modal {
public:
    KeyPresetWindow(HFONT font, int dpi, const SettingValue &now) : Modal(font, dpi), now_(now) {}

    const KeyPreset *choose(HWND owner) {
        run(owner, kKeyPresetClass, L"キーをほかの日本語入力に合わせる", kWidth, kHeight);
        return chosen_;
    }

private:
    static constexpr int kWidth = 680, kHeight = 540, kInner = kWidth - 32;

    HWND create() override {
        for (size_t i = 0; i < keyPresets().size(); ++i) {
            control(L"BUTTON", widen(keyPresets()[i].name), WS_TABSTOP | BS_AUTORADIOBUTTON | (i == 0 ? WS_GROUP : 0),
                    16 + static_cast<int>(i) * 170, 12, 164, 24, kIdKeyPresetOption + static_cast<int>(i));
            at_ = keyChanges(now_, keyPresets()[i]).empty() ? i : at_; // (the one in use)
        }
        control(L"STATIC", L"", SS_NOPREFIX, 16, 44, kInner, 54, kIdKeyPresetText);
        HWND list = control(WC_LISTVIEWW, L"", WS_TABSTOP | LVS_REPORT | LVS_NOSORTHEADER, 16, 102, kInner,
                            kHeight - 158, kIdKeyPresetList);
        SendMessageW(list, LVM_SETEXTENDEDLISTVIEWSTYLE, 0, LVS_EX_FULLROWSELECT | LVS_EX_LABELTIP);
        int column = 0;
        for (const auto &[name, width] : {std::pair{L"操作", 210}, {L"今のキー", 190}, {L"変わった後", 220}}) {
            LVCOLUMNW made{};
            made.mask = LVCF_TEXT | LVCF_WIDTH | LVCF_SUBITEM;
            made.pszText = const_cast<wchar_t *>(name);
            made.cx = px(width);
            made.iSubItem = column;
            SendMessageW(list, LVM_INSERTCOLUMNW, static_cast<WPARAM>(column++), reinterpret_cast<LPARAM>(&made));
        }
        control(L"BUTTON", L"このキーにする(&S)", WS_TABSTOP | BS_DEFPUSHBUTTON, kWidth - 288, kHeight - 40, 172, 28, IDOK);
        control(L"BUTTON", L"やめる", WS_TABSTOP, kWidth - 108, kHeight - 40, 92, 28, IDCANCEL);
        SendMessageW(item(kIdKeyPresetOption + static_cast<int>(at_)), BM_SETCHECK, BST_CHECKED, 0);
        display();
        return item(kIdKeyPresetOption + static_cast<int>(at_));
    }

    void display() {
        const KeyPreset &preset = keyPresets()[at_];
        const auto changes = keyChanges(now_, preset);
        SetWindowTextW(item(kIdKeyPresetText),
                       (widen(preset.about) + (changes.empty() ? L"\n今のキーは、これと同じです。" : L"")).c_str());
        HWND list = item(kIdKeyPresetList);
        SendMessageW(list, LVM_DELETEALLITEMS, 0, 0);
        for (size_t row = 0; row < changes.size(); ++row) {
            const std::wstring cells[] = {widen(changes[row].action), widen(changes[row].before), widen(changes[row].after)};
            for (int i = 0; i < 3; ++i) {
                LVITEMW cell{};
                cell.mask = LVIF_TEXT;
                cell.iItem = static_cast<int>(row);
                cell.iSubItem = i;
                cell.pszText = const_cast<wchar_t *>(cells[i].c_str());
                SendMessageW(list, i == 0 ? LVM_INSERTITEMW : LVM_SETITEMW, 0, reinterpret_cast<LPARAM>(&cell));
            }
        }
        EnableWindow(item(IDOK), !changes.empty());
    }

    void command(int id, int code) override {
        if (id >= kIdKeyPresetOption && id < kIdKeyPresetOption + static_cast<int>(keyPresets().size())) {
            if (code == BN_CLICKED) {
                at_ = static_cast<size_t>(id - kIdKeyPresetOption);
                display();
            }
        } else if (id == IDCANCEL) {
            done_ = true;
        } else if (id == IDOK && IsWindowEnabled(item(IDOK))) {
            chosen_ = &keyPresets()[at_];
            done_ = true;
        }
    }

    const SettingValue &now_;
    size_t at_ = 0;
    const KeyPreset *chosen_ = nullptr;
};

} // namespace

const KeyPreset *chooseKeyPreset(HWND owner, HFONT font, int dpi, const SettingValue &now) {
    return KeyPresetWindow(font, dpi, now).choose(owner);
}

} // namespace aster::win
