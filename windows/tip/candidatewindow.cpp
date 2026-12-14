#include "candidatewindow.h"

#include "common.h"
#include "dll.h"

#include <algorithm>

namespace aster::win {

namespace {

constexpr wchar_t kClassName[] = L"AsterCandidateWindow";
constexpr COLORREF kBackground = RGB(0xff, 0xff, 0xff);
constexpr COLORREF kBorder = RGB(0xb4, 0xa8, 0xcc);
constexpr COLORREF kSelected = RGB(0xe4, 0xda, 0xf6);
constexpr COLORREF kText = RGB(0x1f, 0x1f, 0x1f);
constexpr COLORREF kDim = RGB(0x76, 0x6e, 0x84);

ATOM g_class = 0;

UINT windowDpi(HWND hwnd) {
    using GetDpiForWindowFn = UINT(WINAPI *)(HWND);
    static const auto getDpiForWindow = reinterpret_cast<GetDpiForWindowFn>(
        GetProcAddress(GetModuleHandleW(L"user32.dll"), "GetDpiForWindow"));
    if (getDpiForWindow && hwnd) {
        if (const UINT dpi = getDpiForWindow(hwnd)) {
            return dpi;
        }
    }
    HDC dc = GetDC(nullptr);
    const UINT dpi = static_cast<UINT>(GetDeviceCaps(dc, LOGPIXELSY));
    ReleaseDC(nullptr, dc);
    return dpi;
}

SIZE textSize(HDC dc, const std::wstring &text) {
    SIZE size{0, 0};
    if (!text.empty()) {
        GetTextExtentPoint32W(dc, text.c_str(), static_cast<int>(text.size()), &size);
    }
    return size;
}

} // namespace

CandidateWindow::CandidateWindow(SelectCallback onSelect) : onSelect_(std::move(onSelect)) {}

CandidateWindow::~CandidateWindow() {
    if (hwnd_) {
        DestroyWindow(hwnd_);
    }
    if (font_) {
        DeleteObject(font_);
    }
    if (smallFont_) {
        DeleteObject(smallFont_);
    }
}

void CandidateWindow::unregisterClass() {
    if (g_class) {
        UnregisterClassW(kClassName, g_module);
        g_class = 0;
    }
}

bool CandidateWindow::ensureWindow() {
    if (hwnd_) {
        return true;
    }
    if (!g_class) {
        WNDCLASSEXW wc{sizeof(wc)};
        wc.style = CS_HREDRAW | CS_VREDRAW | CS_DROPSHADOW | CS_IME;
        wc.lpfnWndProc = windowProc;
        wc.hInstance = g_module;
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.lpszClassName = kClassName;
        g_class = RegisterClassExW(&wc);
        if (!g_class && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
            return false;
        }
        g_class = g_class ? g_class : 1;
    }
    hwnd_ = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, kClassName, L"",
                            WS_POPUP, 0, 0, 1, 1, nullptr, nullptr, g_module, this);
    return hwnd_ != nullptr;
}

void CandidateWindow::updateFonts(UINT dpi) {
    if (font_ && dpi == fontDpi_) {
        return;
    }
    if (font_) {
        DeleteObject(font_);
    }
    if (smallFont_) {
        DeleteObject(smallFont_);
    }
    auto make = [dpi](int points) {
        return CreateFontW(-MulDiv(points, static_cast<int>(dpi), 72), 0, 0, 0, FW_NORMAL, FALSE,
                           FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                           CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Yu Gothic UI");
    };
    font_ = make(12);
    smallFont_ = make(9);
    fontDpi_ = dpi;
}

void CandidateWindow::show(const SessionView &view, const RECT &anchor) {
    if (view.candidates.empty() && view.aux.empty()) {
        hide();
        return;
    }
    if (!ensureWindow()) {
        return;
    }
    aux_ = widen(view.aux);
    description_ = widen(view.description);
    rows_.clear();
    const int pageSize = std::max(view.pageSize, 1);
    const int total = static_cast<int>(view.candidates.size());
    const int first = view.conversion ? (std::max(view.selected, 0) / pageSize) * pageSize : 0;
    for (int i = first; i < std::min(total, first + pageSize); ++i) {
        Row row;
        row.index = i;
        if (view.conversion) {
            row.label = std::to_wstring(i - first + 1) + L".";
        }
        row.text = widen(view.candidates[i].text);
        row.comment = widen(view.candidates[i].comment);
        row.selected = view.conversion && i == view.selected;
        rows_.push_back(std::move(row));
    }

    SIZE size;
    layout(size);

    // Below the composition, kept inside the monitor's work area; above it
    // when there is no room below.
    MONITORINFO monitor{sizeof(monitor)};
    GetMonitorInfoW(MonitorFromRect(&anchor, MONITOR_DEFAULTTONEAREST), &monitor);
    const RECT &work = monitor.rcWork;
    int x = anchor.left;
    int y = anchor.bottom + 2;
    if (y + size.cy > work.bottom && anchor.top - size.cy - 2 >= work.top) {
        y = anchor.top - size.cy - 2;
    }
    x = std::clamp<int>(x, work.left, std::max<int>(work.left, work.right - size.cx));
    y = std::clamp<int>(y, work.top, std::max<int>(work.top, work.bottom - size.cy));
    SetWindowPos(hwnd_, HWND_TOPMOST, x, y, size.cx, size.cy,
                 SWP_NOACTIVATE | SWP_SHOWWINDOW);
    InvalidateRect(hwnd_, nullptr, TRUE);
}

void CandidateWindow::hide() {
    if (hwnd_ && IsWindowVisible(hwnd_)) {
        ShowWindow(hwnd_, SW_HIDE);
    }
}

bool CandidateWindow::visible() const { return hwnd_ && IsWindowVisible(hwnd_); }

void CandidateWindow::layout(SIZE &size) {
    const UINT dpi = windowDpi(hwnd_);
    updateFonts(dpi);
    const int scale = static_cast<int>(dpi);
    padding_ = MulDiv(5, scale, 96);
    const int gap = MulDiv(10, scale, 96);

    HDC dc = GetDC(hwnd_);
    HGDIOBJ old = SelectObject(dc, font_);
    TEXTMETRICW tm{};
    GetTextMetricsW(dc, &tm);
    rowHeight_ = tm.tmHeight + MulDiv(6, scale, 96);
    labelWidth_ = 0;
    textWidth_ = 0;
    int commentWidth = 0;
    for (const auto &row : rows_) {
        labelWidth_ = std::max<int>(labelWidth_, textSize(dc, row.label).cx);
        textWidth_ = std::max<int>(textWidth_, textSize(dc, row.text).cx);
    }
    SelectObject(dc, smallFont_);
    for (const auto &row : rows_) {
        commentWidth = std::max<int>(commentWidth, textSize(dc, row.comment).cx);
    }
    TEXTMETRICW smallMetrics{};
    GetTextMetricsW(dc, &smallMetrics);
    const int auxWidth = textSize(dc, aux_).cx;
    auxHeight_ = aux_.empty() ? 0 : smallMetrics.tmHeight + MulDiv(6, scale, 96);
    // The meaning below the candidates, cut off with "..." past a width.
    const int descriptionWidth =
        std::min<int>(textSize(dc, description_).cx, MulDiv(420, scale, 96));
    descriptionHeight_ =
        description_.empty() ? 0 : smallMetrics.tmHeight + MulDiv(8, scale, 96);
    SelectObject(dc, old);
    ReleaseDC(hwnd_, dc);

    if (labelWidth_ > 0) {
        labelWidth_ += gap / 2;
    }
    int width = labelWidth_ + textWidth_ + (commentWidth > 0 ? gap + commentWidth : 0);
    width = std::max(
        {width, auxWidth, descriptionWidth, MulDiv(rows_.empty() ? 60 : 140, scale, 96)});
    size.cx = width + 2 * padding_ + 2;
    size.cy = auxHeight_ + static_cast<int>(rows_.size()) * rowHeight_ + descriptionHeight_ +
              2 * padding_ + 2;
}

void CandidateWindow::paint(HDC dc) {
    RECT client;
    GetClientRect(hwnd_, &client);
    HBRUSH background = CreateSolidBrush(kBackground);
    FillRect(dc, &client, background);
    DeleteObject(background);
    HBRUSH border = CreateSolidBrush(kBorder);
    FrameRect(dc, &client, border);
    DeleteObject(border);

    SetBkMode(dc, TRANSPARENT);
    const int left = 1 + padding_;
    int y = 1 + padding_;
    if (!aux_.empty()) {
        HGDIOBJ old = SelectObject(dc, smallFont_);
        SetTextColor(dc, kDim);
        RECT rc{left, y, client.right - padding_, y + auxHeight_};
        DrawTextW(dc, aux_.c_str(), -1, &rc, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        SelectObject(dc, old);
        y += auxHeight_;
    }
    for (const auto &row : rows_) {
        RECT line{1, y, client.right - 1, y + rowHeight_};
        if (row.selected) {
            HBRUSH selected = CreateSolidBrush(kSelected);
            FillRect(dc, &line, selected);
            DeleteObject(selected);
        }
        HGDIOBJ old = SelectObject(dc, font_);
        if (!row.label.empty()) {
            SetTextColor(dc, kDim);
            RECT rc{left, y, left + labelWidth_, y + rowHeight_};
            DrawTextW(dc, row.label.c_str(), -1, &rc,
                      DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        }
        SetTextColor(dc, kText);
        RECT text{left + labelWidth_, y, client.right - padding_, y + rowHeight_};
        DrawTextW(dc, row.text.c_str(), -1, &text,
                  DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        if (!row.comment.empty()) {
            SelectObject(dc, smallFont_);
            SetTextColor(dc, kDim);
            DrawTextW(dc, row.comment.c_str(), -1, &text,
                      DT_RIGHT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        }
        SelectObject(dc, old);
        y += rowHeight_;
    }
    if (!description_.empty()) {
        HBRUSH border = CreateSolidBrush(kBorder);
        RECT rule{left, y + MulDiv(2, static_cast<int>(fontDpi_), 96), client.right - padding_ - 1,
                  y + MulDiv(2, static_cast<int>(fontDpi_), 96) + 1};
        FillRect(dc, &rule, border);
        DeleteObject(border);
        HGDIOBJ old = SelectObject(dc, smallFont_);
        SetTextColor(dc, kText);
        RECT rc{left, y + MulDiv(3, static_cast<int>(fontDpi_), 96), client.right - padding_,
                y + descriptionHeight_};
        DrawTextW(dc, description_.c_str(), -1, &rc,
                  DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
        SelectObject(dc, old);
    }
}

int CandidateWindow::hitTest(POINT pt) const {
    const int top = 1 + padding_ + auxHeight_;
    if (pt.y < top) {
        return -1;
    }
    const size_t row = static_cast<size_t>((pt.y - top) / std::max(rowHeight_, 1));
    return row < rows_.size() ? rows_[row].index : -1;
}

LRESULT CALLBACK CandidateWindow::windowProc(HWND hwnd, UINT message, WPARAM wParam,
                                             LPARAM lParam) {
    if (message == WM_NCCREATE) {
        auto *create = reinterpret_cast<CREATESTRUCTW *>(lParam);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA,
                          reinterpret_cast<LONG_PTR>(create->lpCreateParams));
    }
    auto *self = reinterpret_cast<CandidateWindow *>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    switch (message) {
    case WM_MOUSEACTIVATE:
        return MA_NOACTIVATE; // keep the focus in the application
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(hwnd, &ps);
        if (self) {
            self->paint(dc);
        }
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_ERASEBKGND:
        return 1;
    case WM_LBUTTONUP:
        if (self && self->onSelect_) {
            const POINT pt{static_cast<short>(LOWORD(lParam)), static_cast<short>(HIWORD(lParam))};
            if (const int index = self->hitTest(pt); index >= 0) {
                self->onSelect_(index);
            }
        }
        return 0;
    case WM_NCDESTROY:
        if (self) {
            self->hwnd_ = nullptr;
        }
        break;
    }
    return DefWindowProcW(hwnd, message, wParam, lParam);
}

} // namespace aster::win
