#include "modal.h"

#include "common.h"

#include <commctrl.h>
#include <imm.h>

#include <algorithm>

namespace aster::win {

std::wstring textOf(HWND hwnd) {
    std::wstring text(static_cast<size_t>(GetWindowTextLengthW(hwnd)) + 1, L'\0');
    text.resize(static_cast<size_t>(
        GetWindowTextW(hwnd, text.data(), static_cast<int>(text.size()))));
    return text;
}

HWND Modal::control(const wchar_t *type, const std::wstring &text, DWORD style, int x, int y, int w,
                    int h, int id) {
    const bool sunken = lstrcmpW(type, L"EDIT") == 0 || lstrcmpW(type, WC_LISTVIEWW) == 0;
    HWND hwnd = CreateWindowExW(sunken ? WS_EX_CLIENTEDGE : 0, type, text.c_str(),
                                WS_CHILD | WS_VISIBLE | style, px(x), px(y), px(w), px(h), hwnd_,
                                reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
                                GetModuleHandleW(nullptr), nullptr);
    SendMessageW(hwnd, WM_SETFONT, reinterpret_cast<WPARAM>(font_), TRUE);
    return hwnd;
}

HWND Modal::keysField(const std::string &text, int x, int y, int w, int id) {
    HWND hwnd = control(L"EDIT", widen(text), WS_TABSTOP | ES_AUTOHSCROLL, x, y, w, 24, id);
    ImmAssociateContext(hwnd, nullptr);
    return hwnd;
}

void Modal::run(HWND owner, const wchar_t *name, const wchar_t *title, int width, int height) {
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

LRESULT CALLBACK Modal::proc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam) {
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
    if (self && self->hwnd_ && message == WM_TIMER) {
        self->tick();
        return 0;
    }
    if (self && message == WM_CLOSE) {
        self->command(IDCANCEL, 0);
        return 0;
    }
    return DefWindowProcW(hwnd, message, wParam, lParam);
}

} // namespace aster::win
