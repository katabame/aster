#include "passphrasewindow.h"

#include "common.h"
#include "ids.h"
#include "modal.h"
#include "secret.h"
#include "utf8.h"

#include <utility>

namespace aster::win {

namespace {

class PassphraseWindow : public Modal {
public:
    PassphraseWindow(HFONT font, int dpi, PassphraseKind kind, std::wstring about)
        : Modal(font, dpi), kind_(kind), about_(std::move(about)) {}

    std::optional<std::string> ask(HWND owner, const wchar_t *title) {
        run(owner, kPassphraseClass, title, 500, isNew() ? 212 : 172);
        return passphrase_;
    }

private:
    bool isNew() const { return kind_ != PassphraseKind::Known; }

    HWND create() override {
        control(L"STATIC", about_, 0, 16, 14, 468, 76, -1);
        control(L"STATIC", L"合言葉(&P)", SS_CENTERIMAGE, 16, 96, 72, 24, -1);
        // (Without an input method, which would learn it.)
        HWND field = keysField("", 92, 96, isNew() ? 296 : 392, kIdPassphrase);
        if (isNew()) {
            control(L"BUTTON", L"作る(&M)", WS_TABSTOP, 396, 94, 88, 28, kIdPassphraseMake);
            control(L"STATIC",
                    L"合言葉はどこにも保存しません。パスワード管理アプリなどに控えてください。", 0, 16, 132,
                    468, 20, -1);
        }
        const int below = isNew() ? 168 : 132;
        control(L"BUTTON", L"OK", WS_TABSTOP | BS_DEFPUSHBUTTON, 300, below, 88, 28, IDOK);
        control(L"BUTTON", L"キャンセル", WS_TABSTOP, 396, below, 88, 28, IDCANCEL);
        return field;
    }

    void command(int id, int) override {
        HWND field = item(kIdPassphrase);
        if (id == IDCANCEL) {
            done_ = true;
        } else if (id == kIdPassphraseMake) {
            SetWindowTextW(field, widen(secret::newPassphrase()).c_str());
            SetFocus(field);
            SendMessageW(field, EM_SETSEL, 0, -1); // (to be copied)
        } else if (id == IDOK) {
            const std::string typed = secret::passphraseOf(narrow(textOf(field)));
            if (typed.empty() && kind_ != PassphraseKind::NewOrNone) {
                SetFocus(field);
                return;
            }
            if (!typed.empty() && isNew() && toU32(typed).size() < secret::kShortestPassphrase) {
                MessageBoxW(hwnd_,
                            (std::to_wstring(secret::kShortestPassphrase) +
                             L" 文字以上の合言葉にしてください。短いと、当てられます。")
                                .c_str(),
                            kTitle, MB_OK | MB_ICONINFORMATION);
                return;
            }
            passphrase_ = typed;
            done_ = true;
        }
    }

    const PassphraseKind kind_;
    const std::wstring about_;
    std::optional<std::string> passphrase_;
};

} // namespace

std::optional<std::string> askPassphrase(HWND owner, HFONT font, int dpi, PassphraseKind kind,
                                         const wchar_t *title, const std::wstring &about) {
    return PassphraseWindow(font, dpi, kind, about).ask(owner, title);
}

} // namespace aster::win
