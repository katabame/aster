#include "trialfield.h"

#include "common.h"
#include "keys.h"
#include "utf8.h"

#include <commctrl.h>
#include <imm.h>

#include <algorithm>
#include <utility>

namespace aster::win {

namespace {

constexpr UINT kResult = WM_APP + 1; // lParam: a ConversionResult to delete

} // namespace

std::string dataFileHere(const wchar_t *variable, const wchar_t *name) {
    wchar_t set[MAX_PATH];
    const DWORD length = GetEnvironmentVariableW(variable, set, MAX_PATH);
    return narrow(length > 0 && length < MAX_PATH
                      ? std::wstring(set, length)
                      : installDirectory(reinterpret_cast<const void *>(&dataFileHere)) + L"\\data\\" + name);
}

TrialField::TrialField(HWND owner, int id, HFONT font, int dpi, RECT place, Config config)
    : font_(font), dpi_(dpi), config_(std::move(config)) {
    hwnd_ = CreateWindowExW(WS_EX_CLIENTEDGE, L"STATIC", L"",
                            WS_CHILD | WS_VISIBLE | WS_TABSTOP | SS_NOTIFY | SS_OWNERDRAW, place.left,
                            place.top, place.right - place.left, place.bottom - place.top, owner,
                            reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), GetModuleHandleW(nullptr),
                            nullptr);
    LOGFONTW large{};
    GetObjectW(font_, sizeof(large), &large);
    large.lfHeight = large.lfHeight * 5 / 4;
    large_ = CreateFontIndirectW(&large);
    ImmAssociateContext(hwnd_, nullptr); // (the keys come as they are)
    SetWindowSubclass(hwnd_, proc, 1, reinterpret_cast<DWORD_PTR>(this));
}

TrialField::~TrialField() {
    trial_.reset();
    backend_.reset(); // (nothing is posted any more)
    if (IsWindow(hwnd_)) {
        RemoveWindowSubclass(hwnd_, proc, 1);
        MSG msg;
        while (PeekMessageW(&msg, hwnd_, kResult, kResult, PM_REMOVE)) {
            delete reinterpret_cast<ConversionResult *>(msg.lParam);
        }
    }
    DeleteObject(large_);
}

void TrialField::start() {
    if (trial_) {
        return;
    }
    const HWND window = hwnd_;
    backend_ = std::make_unique<PipeBackend>(
        installDirectory(reinterpret_cast<const void *>(&dataFileHere)) + L"\\aster-server.exe",
        [window](ConversionResult result) {
            auto *posted = new ConversionResult(std::move(result));
            if (!PostMessageW(window, kResult, 0, reinterpret_cast<LPARAM>(posted))) {
                delete posted;
            }
        });
    trial_ = std::make_unique<Trial>(
        *backend_,
        Trial::Data{dataFileHere(L"ASTER_EXTRAS", L"mozc-extras.tsv"),
                    dataFileHere(L"ASTER_SHORTCODES", L"emoji-shortcodes.tsv"),
                    dataFileHere(L"ASTER_ENGLISH", L"english.txt")},
        [this] {
            SetWindowTextW(hwnd_, shown().c_str());
            InvalidateRect(hwnd_, nullptr, FALSE);
        });
    backend_->preload();
    reload();
}

void TrialField::reload() {
    if (trial_) {
        SessionConfig config;
        config_(config);
        trial_->setConfig(config);
    }
}

// Tab and Escape are the window's, unless there is something to be done with them here.
bool TrialField::wants(WPARAM vk) const {
    return (vk != VK_TAB && vk != VK_ESCAPE) ||
           (trial_ && (!trial_->view().preedit.empty() || !trial_->view().candidates.empty()));
}

std::wstring TrialField::shown() const {
    return widen(toU8(trial_->left()) + trial_->view().preeditText() + toU8(trial_->right()));
}

void TrialField::paint(HDC dc) const {
    RECT rc;
    GetClientRect(hwnd_, &rc);
    FillRect(dc, &rc, GetSysColorBrush(COLOR_WINDOW));
    SetBkMode(dc, TRANSPARENT);
    const int margin = MulDiv(8, dpi_, 96), top = MulDiv(4, dpi_, 96);
    HGDIOBJ before = SelectObject(dc, large_);
    TEXTMETRICW metrics;
    GetTextMetricsW(dc, &metrics);
    const bool focused = GetFocus() == hwnd_;
    if (!trial_ || (!focused && shown().empty())) {
        SetTextColor(dc, GetSysColor(COLOR_GRAYTEXT));
        const std::wstring text = L"試し打ち: ここをクリックして、今の設定で打ってみてください";
        TextOutW(dc, margin, top, text.c_str(), static_cast<int>(text.size()));
        SelectObject(dc, before);
        return;
    }
    // The parts of the line, and where the caret is; the end of it is what is seen.
    struct Part {
        std::wstring text;
        int kind; // 0: committed, 1: composed, 2: the segment that is converted
    };
    const SessionView &view = trial_->view();
    std::vector<Part> parts = {{widen(toU8(trial_->left())), 0}};
    std::wstring line = parts[0].text;
    const std::string preedit = view.preeditText();
    const size_t caret = line.size() + widen(preedit.substr(0, std::min(view.cursor, preedit.size()))).size();
    for (const auto &part : view.preedit) {
        parts.push_back({widen(part.text), part.highlighted ? 2 : 1});
        line += parts.back().text;
    }
    parts.push_back({widen(toU8(trial_->right())), 0});
    const auto widthOf = [dc](const std::wstring &text) {
        SIZE size{};
        GetTextExtentPoint32W(dc, text.c_str(), static_cast<int>(text.size()), &size);
        return static_cast<int>(size.cx);
    };
    const int until = widthOf(line.substr(0, std::min(caret, line.size())));
    int x = margin - std::max(0, until - (static_cast<int>(rc.right) - 4 * margin));
    const int caretX = x + until;
    for (const Part &part : parts) {
        const int width = widthOf(part.text);
        RECT here{x, top, x + width, top + metrics.tmHeight};
        SetTextColor(dc, GetSysColor(part.kind == 2 ? COLOR_HIGHLIGHTTEXT : COLOR_WINDOWTEXT));
        if (part.kind == 2) {
            FillRect(dc, &here, GetSysColorBrush(COLOR_HIGHLIGHT));
        }
        TextOutW(dc, x, top, part.text.c_str(), static_cast<int>(part.text.size()));
        if (part.kind == 1) {
            here.top = here.bottom;
            here.bottom += std::max(1, MulDiv(1, dpi_, 96));
            FillRect(dc, &here, GetSysColorBrush(COLOR_WINDOWTEXT));
        }
        x += width;
    }
    if (focused) {
        RECT bar{caretX, top, caretX + std::max(1, MulDiv(2, dpi_, 96)), top + metrics.tmHeight};
        FillRect(dc, &bar, GetSysColorBrush(COLOR_WINDOWTEXT));
    }
    // Below it, what is told and the candidates.
    SelectObject(dc, font_);
    const int page = std::max(view.pageSize, 1);
    const int first = view.selected >= 0 ? view.selected / page * page : 0;
    std::wstring below = widen(trial_->told().empty() ? view.aux : trial_->told());
    for (int i = first; i < std::min<int>(first + page, static_cast<int>(view.candidates.size())); ++i) {
        const auto &one = view.candidates[static_cast<size_t>(i)];
        below += (below.empty() ? L"" : L"　 ") +
                 (view.conversion ? std::to_wstring(i - first + 1) + L". " : std::wstring()) + widen(one.text);
    }
    SetTextColor(dc, GetSysColor(COLOR_WINDOWTEXT));
    RECT rest{margin, top + metrics.tmHeight + MulDiv(4, dpi_, 96), rc.right - margin, rc.bottom};
    DrawTextW(dc, below.c_str(), static_cast<int>(below.size()), &rest,
              DT_NOPREFIX | DT_SINGLELINE | DT_END_ELLIPSIS);
    SelectObject(dc, before);
}

LRESULT CALLBACK TrialField::proc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam, UINT_PTR,
                                  DWORD_PTR data) {
    auto *self = reinterpret_cast<TrialField *>(data);
    switch (message) {
    case WM_GETDLGCODE: {
        const auto *msg = reinterpret_cast<const MSG *>(lParam);
        return msg && !self->wants(msg->wParam) ? 0 : DLGC_WANTALLKEYS | DLGC_WANTCHARS;
    }
    case WM_LBUTTONDOWN: SetFocus(hwnd); return 0;
    case WM_SETFOCUS: {
        const bool there = self->trial_ != nullptr; // (the settings may be others by now)
        self->start();
        if (there) {
            self->reload();
        }
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    }
    case WM_KILLFOCUS: InvalidateRect(hwnd, nullptr, FALSE); return 0;
    case WM_KEYDOWN:
    case WM_SYSKEYDOWN:
        self->start();
        if (const auto key = keyOf(wParam, lParam)) {
            self->trial_->press(*key);
        }
        return 0;
    case WM_KEYUP:
    case WM_SYSKEYUP:
        if (const auto key = self->trial_ ? keyOf(wParam, lParam) : std::nullopt) {
            self->trial_->release(*key);
        }
        return 0;
    case WM_CHAR:
    case WM_SYSCHAR: return 0;
    case kResult: {
        const std::unique_ptr<ConversionResult> result(reinterpret_cast<ConversionResult *>(lParam));
        if (self->trial_) {
            self->trial_->onResult(std::move(*result));
        }
        return 0;
    }
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(hwnd, &ps);
        RECT rc;
        GetClientRect(hwnd, &rc);
        HDC memory = CreateCompatibleDC(dc);
        HBITMAP bitmap = CreateCompatibleBitmap(dc, rc.right, rc.bottom);
        HGDIOBJ before = SelectObject(memory, bitmap);
        self->paint(memory);
        BitBlt(dc, 0, 0, rc.right, rc.bottom, memory, 0, 0, SRCCOPY);
        SelectObject(memory, before);
        DeleteObject(bitmap);
        DeleteDC(memory);
        EndPaint(hwnd, &ps);
        return 0;
    }
    default: break;
    }
    return DefSubclassProc(hwnd, message, wParam, lParam);
}

} // namespace aster::win
