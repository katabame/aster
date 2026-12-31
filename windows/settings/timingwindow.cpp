#include "timingwindow.h"

#include "common.h"
#include "ids.h"
#include "keys.h"
#include "modal.h"

#include <commctrl.h>

#include <string>
#include <utility>

namespace aster::win {

namespace {

class TimingWindow : public Modal {
public:
    TimingWindow(HFONT font, int dpi, std::shared_ptr<const KanaLayout> layout,
                 std::shared_ptr<const ChordTable> table, const ChordTiming &now,
                 std::optional<KeyBinding> left, std::optional<KeyBinding> right)
        : Modal(font, dpi), layout_(layout != nullptr),
          run_(std::move(layout), std::move(table), now), left_(std::move(left)),
          right_(std::move(right)) {}

    std::optional<ChordTiming> ask(HWND owner) {
        run(owner, L"AsterChordTiming", L"同時押しを指に合わせる", 560, 268);
        return found_;
    }

private:
    HWND create() override {
        control(L"STATIC",
                L"いつもの速さで、下の文を同時押しで打ってください。打ち終えたら Enter で次の文に進みます。\n"
                L"打ち直すときは BackSpace を押すと、その文の初めからになります。打った内容は残しません。",
                0, 12, 12, 536, 40, -1);
        control(L"STATIC", L"", 0, 12, 62, 200, 20, kIdTimingProgress);
        control(L"STATIC", L"", 0, 12, 88, 536, 40, kIdTimingSentence);
        // (It takes the keys: a field that nothing can be typed in, without an input method.)
        HWND typed = keysField("", 12, 134, 536, kIdTimingTyped);
        SendMessageW(typed, EM_SETREADONLY, TRUE, 0);
        SetWindowSubclass(typed, keyProc, 1, reinterpret_cast<DWORD_PTR>(this));
        control(L"STATIC", L"", 0, 12, 170, 536, 44, kIdTimingStatus);
        control(L"BUTTON", L"この判定を使う(&U)", WS_TABSTOP, 300, 228, 148, 28, kIdTimingUse);
        control(L"BUTTON", L"キャンセル", WS_TABSTOP, 460, 228, 88, 28, IDCANCEL);
        display();
        return typed;
    }

    void command(int id, int) override {
        if (id == kIdTimingUse && run_.sentence().empty()) {
            found_ = result_;
            done_ = true;
        } else if (id == IDCANCEL) {
            done_ = true;
        }
    }

    unsigned keyOf(WPARAM vk, LPARAM lParam) const {
        if (!layout_) {
            return vk >= 'A' && vk <= 'Z' ? static_cast<unsigned>(vk - 'A' + 'a') : 0;
        }
        const Key::Sym sym = symOf(static_cast<unsigned>(vk));
        if (sym != Key::Sym::Other && sym != Key::Sym::Char) {
            KeyBinding binding;
            binding.sym = sym;
            if (left_ && binding == *left_) {
                return KanaLayout::kLeftThumb;
            }
            if (right_ && binding == *right_) {
                return KanaLayout::kRightThumb;
            }
        }
        const unsigned code = static_cast<unsigned>((lParam >> 16) & 0xff);
        const bool extended = (lParam & (1 << 24)) != 0;
        return extended ? 0 : code == 0x73 ? 89 : code == 0x7D ? 124 : code;
    }

    void pressed(WPARAM vk, LPARAM lParam, bool down) {
        if (run_.sentence().empty()) {
            return;
        }
        const unsigned key = keyOf(vk, lParam);
        const bool thumb = key >= KanaLayout::kLeftThumb;
        if (down && !thumb && vk == VK_RETURN) {
            if (run_.next() && run_.sentence().empty()) {
                const auto result = run_.result();
                result_ = result.timing;
                SetWindowTextW(item(kIdTimingStatus), widen(describeFit(result)).c_str());
            }
        } else if (down && !thumb && vk == VK_BACK) {
            run_.again();
        } else if (key != 0) {
            run_.key(key, static_cast<uint32_t>(GetMessageTime()), down);
        }
        display();
    }

    void display() {
        const bool over = run_.sentence().empty();
        SetWindowTextW(item(kIdTimingProgress), over ? L"終わりました" : widen(run_.progress()).c_str());
        SetWindowTextW(item(kIdTimingSentence), widen(run_.sentence()).c_str());
        SetWindowTextW(item(kIdTimingTyped), widen(run_.typed()).c_str());
        EnableWindow(item(kIdTimingUse), over);
    }

    static LRESULT CALLBACK keyProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam, UINT_PTR,
                                    DWORD_PTR data) {
        auto *self = reinterpret_cast<TimingWindow *>(data);
        switch (message) {
        case WM_GETDLGCODE: // (Enter and Tab, but not Escape)
            if (lParam && reinterpret_cast<const MSG *>(lParam)->wParam == VK_ESCAPE) {
                break;
            }
            return DLGC_WANTALLKEYS | DLGC_WANTCHARS;
        case WM_KEYDOWN:
            if ((lParam & (1 << 30)) == 0) { // (not repeated)
                self->pressed(wParam, lParam, true);
            }
            return 0;
        case WM_KEYUP: self->pressed(wParam, lParam, false); return 0;
        case WM_CHAR: return 0;
        case WM_NCDESTROY: RemoveWindowSubclass(hwnd, keyProc, 1); break;
        default: break;
        }
        return DefSubclassProc(hwnd, message, wParam, lParam);
    }

    const bool layout_;
    FitRun run_;
    const std::optional<KeyBinding> left_, right_;
    ChordTiming result_;
    std::optional<ChordTiming> found_;
};

} // namespace

std::optional<ChordTiming> fitTiming(HWND owner, HFONT font, int dpi,
                                     std::shared_ptr<const KanaLayout> layout,
                                     std::shared_ptr<const ChordTable> table,
                                     const ChordTiming &now, std::optional<KeyBinding> left,
                                     std::optional<KeyBinding> right) {
    return TimingWindow(font, dpi, std::move(layout), std::move(table), now, std::move(left),
                        std::move(right))
        .ask(owner);
}

} // namespace aster::win
