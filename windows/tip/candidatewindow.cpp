#include "candidatewindow.h"

#include "common.h"
#include "dll.h"

#include <algorithm>
#include <array>

namespace aster::win {

namespace {

constexpr wchar_t kClassName[] = L"AsterCandidateWindow";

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

void CandidateWindow::setFont(const std::wstring &family, int points) {
    if (family != fontFamily_ || points != fontPoints_) {
        fontFamily_ = family;
        fontPoints_ = points;
        fontDpi_ = 0; // made again
    }
}

void CandidateWindow::updateFonts(UINT dpi, int points) {
    if (font_ && dpi == fontDpi_ && points == shownPoints_) {
        if (!renderer_.available()) {
            // Made again after the drawing failed (or fails again quickly).
            renderer_.setFonts(fontFamily_.c_str(), points, smallPoints(points), dpi);
        }
        return;
    }
    if (font_) {
        DeleteObject(font_);
    }
    if (smallFont_) {
        DeleteObject(smallFont_);
    }
    auto make = [this, dpi](int size) {
        return CreateFontW(-MulDiv(size, static_cast<int>(dpi), 72), 0, 0, 0, FW_NORMAL, FALSE,
                           FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                           CLEARTYPE_QUALITY, DEFAULT_PITCH, fontFamily_.c_str());
    };
    font_ = make(points);
    smallFont_ = make(smallPoints(points));
    fontDpi_ = dpi;
    shownPoints_ = points;
    renderer_.setFonts(fontFamily_.c_str(), points, smallPoints(points), dpi);
}

int CandidateWindow::measure(HDC dc, const std::wstring &text, bool smallText) const {
    if (text.empty()) {
        return 0;
    }
    if (renderer_.available()) {
        return renderer_.width(text, smallText ? TextRenderer::Font::Small : TextRenderer::Font::Normal);
    }
    HGDIOBJ old = SelectObject(dc, smallText ? smallFont_ : font_);
    SIZE size{0, 0};
    GetTextExtentPoint32W(dc, text.c_str(), static_cast<int>(text.size()), &size);
    SelectObject(dc, old);
    return size.cx;
}

void CandidateWindow::show(const SessionView &view, const RECT &anchor, bool square) {
    if (view.candidates.empty() && view.aux.empty()) {
        hide();
        return;
    }
    if (!ensureWindow()) {
        return;
    }
    if (!visible()) {
        colors_ = currentColors(colorSettings_); // Windows may have changed its mode
    }
    square_ = square;
    aux_ = widen(view.aux);
    description_ = widen(view.description);
    rows_.clear();
    const int pageSize = std::max(view.pageSize, 1);
    const int total = static_cast<int>(view.candidates.size());
    const int first = view.conversion ? (std::max(view.selected, 0) / pageSize) * pageSize : 0;
    for (int i = first; i < std::min(total, first + pageSize); ++i) {
        Row row;
        row.index = square ? -1 : i; // (nothing to click)
        if (view.conversion) {
            const int number = i - first + 1;
            row.label = std::to_wstring(number == 10 ? 0 : number) + L"."; // (the key for it)
        }
        row.text = widen(view.candidates[i].text);
        row.comment = widen(view.candidates[i].comment);
        row.selected = view.conversion && i == view.selected;
        rows_.push_back(std::move(row));
    }

    MONITORINFO monitor{sizeof(monitor)};
    GetMonitorInfoW(MonitorFromRect(&anchor, MONITOR_DEFAULTTONEAREST), &monitor);
    const RECT &work = monitor.rcWork;
    const int workWidth = work.right - work.left, workHeight = work.bottom - work.top;

    SIZE size;
    layout(size, fontPoints_);
    // Large letters that do not fit the screen: as large as do.
    for (int points = fontPoints_;
         (size.cx > workWidth || size.cy > workHeight) && points > kCandidatePoints;) {
        const double fits = std::min(static_cast<double>(workWidth) / size.cx,
                                     static_cast<double>(workHeight) / size.cy);
        points = std::clamp(static_cast<int>(points * fits), kCandidatePoints, points - 1);
        layout(size, points);
    }

    // Below the composition, kept inside the monitor's work area; above it
    // when there is no room below, and beside it when there is none above.
    int x = anchor.left;
    int y = anchor.bottom + 2;
    if (y + size.cy > work.bottom) {
        if (anchor.top - size.cy - 2 >= work.top) {
            y = anchor.top - size.cy - 2;
        } else if (anchor.right + 2 + size.cx <= work.right) {
            x = anchor.right + 2;
        } else if (anchor.left - size.cx - 2 >= work.left) {
            x = anchor.left - size.cx - 2;
        }
    }
    x = std::clamp<int>(x, work.left, std::max<int>(work.left, work.right - size.cx));
    y = std::clamp<int>(y, work.top, std::max<int>(work.top, work.bottom - size.cy));
    SetWindowPos(hwnd_, HWND_TOPMOST, x, y, size.cx, size.cy,
                 SWP_NOACTIVATE | SWP_SHOWWINDOW);
    InvalidateRect(hwnd_, nullptr, TRUE);

    if (square_ || rows_.empty()) { // (a notice)
        access_.hide();
        return;
    }
    std::vector<CandidateAccess::Item> items;
    const std::wstring none;
    RECT place{1, 1 + padding_ + auxHeight_, size.cx - 1, 0};
    for (const Row &row : rows_) {
        place.bottom = place.top + rowHeight_;
        // (The meaning of the one that is chosen goes with it.)
        std::wstring name = row.text;
        for (const std::wstring *more : std::array<const std::wstring *, 2>{&row.comment, row.selected ? &description_ : &none}) {
            name += more->empty() ? std::wstring() : L"、" + *more;
        }
        items.push_back({std::move(name), place, row.selected});
        place.top = place.bottom;
    }
    access_.show(hwnd_, aux_, std::move(items));
}

void CandidateWindow::hide() {
    conceal();
    if (onHide_) {
        onHide_();
    }
}

void CandidateWindow::conceal() {
    access_.hide();
    if (hwnd_ && IsWindowVisible(hwnd_)) {
        ShowWindow(hwnd_, SW_HIDE);
    }
}

bool CandidateWindow::visible() const { return hwnd_ && IsWindowVisible(hwnd_); }

void CandidateWindow::layout(SIZE &size, int points) {
    const UINT dpi = windowDpi(hwnd_);
    updateFonts(dpi, points);
    const int scale = static_cast<int>(dpi);
    padding_ = MulDiv(5, scale, 96);
    const int gap = MulDiv(10, scale, 96);

    HDC dc = GetDC(hwnd_);
    int lineHeight = 0, smallLineHeight = 0;
    if (renderer_.available()) {
        lineHeight = renderer_.lineHeight(TextRenderer::Font::Normal);
        smallLineHeight = renderer_.lineHeight(TextRenderer::Font::Small);
    } else {
        TEXTMETRICW tm{};
        HGDIOBJ old = SelectObject(dc, font_);
        GetTextMetricsW(dc, &tm);
        lineHeight = tm.tmHeight;
        SelectObject(dc, smallFont_);
        GetTextMetricsW(dc, &tm);
        smallLineHeight = tm.tmHeight;
        SelectObject(dc, old);
    }
    rowHeight_ = lineHeight + MulDiv(6, scale, 96);
    labelWidth_ = 0;
    textWidth_ = 0;
    int commentWidth = 0;
    for (const auto &row : rows_) {
        labelWidth_ = std::max(labelWidth_, measure(dc, row.label, false));
        textWidth_ = std::max(textWidth_, measure(dc, row.text, false));
        commentWidth = std::max(commentWidth, measure(dc, row.comment, true));
    }
    const int auxWidth = measure(dc, aux_, true);
    auxHeight_ = aux_.empty() ? 0 : smallLineHeight + MulDiv(6, scale, 96);
    // The meaning below the candidates, cut off with "..." past a width.
    const int widest = MulDiv(std::max(420, 420 * points / kCandidatePoints), scale, 96);
    const int descriptionWidth = std::min(measure(dc, description_, true), widest);
    descriptionHeight_ = description_.empty() ? 0 : smallLineHeight + MulDiv(8, scale, 96);
    ReleaseDC(hwnd_, dc);

    if (labelWidth_ > 0) {
        labelWidth_ += gap / 2;
    }
    int width = labelWidth_ + textWidth_ + (commentWidth > 0 ? gap + commentWidth : 0);
    const int least = square_ ? rowHeight_ : MulDiv(rows_.empty() ? 60 : 140, scale, 96);
    width = std::max({width, auxWidth, descriptionWidth, least});
    size.cx = width + 2 * padding_ + 2;
    size.cy = auxHeight_ + static_cast<int>(rows_.size()) * rowHeight_ + descriptionHeight_ +
              2 * padding_ + 2;
}

void CandidateWindow::paint(HDC dc) {
    RECT client;
    GetClientRect(hwnd_, &client);
    HBRUSH background = CreateSolidBrush(colors_.background);
    FillRect(dc, &client, background);
    DeleteObject(background);
    HBRUSH border = CreateSolidBrush(colors_.border);
    FrameRect(dc, &client, border);

    // Backgrounds with GDI; the text after them, in one go.
    std::vector<TextItem> items;
    const int left = 1 + padding_;
    int y = 1 + padding_;
    if (!aux_.empty()) {
        items.push_back({&aux_, true, {left, y, client.right - padding_, y + auxHeight_},
                         colors_.comment, false, false});
        y += auxHeight_;
    }
    for (const auto &row : rows_) {
        RECT line{1, y, client.right - 1, y + rowHeight_};
        if (row.selected) {
            HBRUSH selected = CreateSolidBrush(colors_.selected);
            FillRect(dc, &line, selected);
            DeleteObject(selected);
        }
        const COLORREF comment = row.selected ? colors_.selectedComment : colors_.comment;
        if (!row.label.empty()) {
            items.push_back({&row.label, false, {left, y, left + labelWidth_, y + rowHeight_},
                             comment, false, false});
        }
        RECT text{left + labelWidth_, y, client.right - padding_, y + rowHeight_};
        if (square_) {
            text.left = (client.right - measure(dc, row.text, false)) / 2;
        }
        items.push_back({&row.text, false, text,
                         row.selected ? colors_.selectedText : colors_.text, false, false});
        if (!row.comment.empty()) {
            items.push_back({&row.comment, true, text, comment, true, false});
        }
        y += rowHeight_;
    }
    if (!description_.empty()) {
        const int dpi = static_cast<int>(fontDpi_);
        RECT rule{left, y + MulDiv(2, dpi, 96), client.right - padding_ - 1,
                  y + MulDiv(2, dpi, 96) + 1};
        FillRect(dc, &rule, border);
        items.push_back({&description_, true,
                         {left, y + MulDiv(3, dpi, 96), client.right - padding_,
                          y + descriptionHeight_},
                         colors_.text, false, true});
    }
    DeleteObject(border);

    if (renderer_.begin(dc, client)) {
        for (const auto &item : items) {
            renderer_.draw(*item.text,
                           item.smallText ? TextRenderer::Font::Small : TextRenderer::Font::Normal,
                           item.rect, item.color, item.alignRight, item.ellipsis);
        }
        if (renderer_.end()) {
            return;
        }
    }
    for (const auto &item : items) {
        drawGdi(dc, item);
    }
}

void CandidateWindow::drawGdi(HDC dc, const TextItem &item) const {
    SetBkMode(dc, TRANSPARENT);
    HGDIOBJ old = SelectObject(dc, item.smallText ? smallFont_ : font_);
    SetTextColor(dc, item.color);
    RECT rc = item.rect;
    DrawTextW(dc, item.text->c_str(), -1, &rc,
              (item.alignRight ? DT_RIGHT : DT_LEFT) | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX |
                  (item.ellipsis ? DT_END_ELLIPSIS : 0));
    SelectObject(dc, old);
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
    case WM_PRINTCLIENT: // painting into a bitmap (aster-candidate-test)
        if (self) {
            self->paint(reinterpret_cast<HDC>(wParam));
        }
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_GETOBJECT:
        if (LRESULT result = 0; self && self->access_.answer(hwnd, wParam, lParam, result)) {
            return result;
        }
        break;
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
            self->access_.destroy();
            self->hwnd_ = nullptr;
        }
        break;
    }
    return DefWindowProcW(hwnd, message, wParam, lParam);
}

} // namespace aster::win
