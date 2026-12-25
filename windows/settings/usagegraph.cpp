#include "usagegraph.h"

#include "colors.h"
#include "common.h"
#include "ids.h"

#include <commctrl.h>

#include <algorithm>
#include <memory>
#include <string>
#include <utility>

namespace aster::win {

namespace {

constexpr int kLines = 4; // at most
constexpr UINT kShowDays = WM_APP + 1;

COLORREF between(COLORREF a, COLORREF b, int percent) {
    auto mix = [percent](int x, int y) { return static_cast<BYTE>(x + (y - x) * percent / 100); };
    return RGB(mix(GetRValue(a), GetRValue(b)), mix(GetGValue(a), GetGValue(b)),
               mix(GetBValue(a), GetBValue(b)));
}

void fill(HDC dc, const RECT &rc, COLORREF color) {
    HBRUSH brush = CreateSolidBrush(color);
    FillRect(dc, &rc, brush);
    DeleteObject(brush);
}

// Round at the top, square where it stands. (GDI has no smooth corners: their pixels are
// mixed with what is behind.)
void column(HDC dc, const RECT &rc, int radius, COLORREF color) {
    const int r = std::min({radius, static_cast<int>(rc.right - rc.left) / 2,
                            static_cast<int>(rc.bottom - rc.top)});
    fill(dc, {rc.left, rc.top + r, rc.right, rc.bottom}, color);
    fill(dc, {rc.left + r, rc.top, rc.right - r, rc.top + r}, color);
    for (int y = 0; y < r; ++y) {
        for (int x = 0; x < r; ++x) {
            int inside = 0; // of 16 points of the pixel, in eighths of it from the center
            for (int i = 1; i < 8; i += 2) {
                for (int j = 1; j < 8; j += 2) {
                    const int dx = 8 * (r - x) - i, dy = 8 * (r - y) - j;
                    inside += dx * dx + dy * dy <= 64 * r * r ? 1 : 0;
                }
            }
            for (const LONG at : {rc.left + x, rc.right - 1 - x}) {
                SetPixelV(dc, at, rc.top + y,
                          between(GetPixel(dc, at, rc.top + y), color, inside * 100 / 16));
            }
        }
    }
}

class Graph {
public:
    explicit Graph(HWND hwnd) : hwnd_(hwnd) {
        HDC dc = GetDC(nullptr);
        dpi_ = GetDeviceCaps(dc, LOGPIXELSY);
        ReleaseDC(nullptr, dc);
    }

    LRESULT handle(UINT message, WPARAM wParam, LPARAM lParam) {
        switch (message) {
        case WM_SETFONT:
            font_ = reinterpret_cast<HFONT>(wParam);
            return 0;
        case kShowDays:
            show(std::move(*reinterpret_cast<std::vector<UsageDay> *>(lParam)),
                 static_cast<UsageMeasure>(wParam));
            return 0;
        case WM_ERASEBKGND: return 1;
        case WM_PAINT: paint(); return 0;
        case WM_MOUSEMOVE: {
            TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, hwnd_, 0};
            TrackMouseEvent(&track);
            hover(dayAt(static_cast<short>(LOWORD(lParam))));
            return 0;
        }
        case WM_MOUSELEAVE: hover(-1); return 0;
        default: return DefWindowProcW(hwnd_, message, wParam, lParam);
        }
    }

private:
    struct Plot {
        RECT area{};       // of the columns
        uint64_t step = 1; // between two lines
        uint64_t top = 1;  // the value of the highest one
    };

    int px(int n) const { return MulDiv(n, dpi_, 96); }

    static SIZE measure(HDC dc, const std::wstring &text) {
        SIZE size{};
        GetTextExtentPoint32W(dc, text.c_str(), static_cast<int>(text.size()), &size);
        return size;
    }

    // (With the font in `dc`.)
    Plot plot(HDC dc) const {
        Plot p;
        p.step = gridStep(most_, kLines);
        p.top = std::max<uint64_t>(p.step, (most_ + p.step - 1) / p.step * p.step);
        GetClientRect(hwnd_, &p.area);
        const SIZE widest = measure(dc, widen(groupDigits(p.top)));
        p.area.left += widest.cx + px(20);
        p.area.right -= px(12);
        p.area.top += widest.cy + px(10);
        p.area.bottom -= widest.cy + px(12);
        return p;
    }

    // Where the place of a day begins (that of the next: where it ends).
    LONG leftOf(const RECT &area, size_t day) const {
        return area.left + static_cast<LONG>((area.right - area.left) * static_cast<LONG>(day) /
                                             static_cast<LONG>(days_.size()));
    }

    RECT area() const {
        HDC dc = GetDC(hwnd_);
        HGDIOBJ old = SelectObject(dc, font_);
        const RECT rc = plot(dc).area;
        SelectObject(dc, old);
        ReleaseDC(hwnd_, dc);
        return rc;
    }

    // (The whole height counts: a column may be low, or none.)
    int dayAt(int x) const {
        if (most_ == 0) {
            return -1;
        }
        const RECT rc = area();
        for (size_t i = 0; i < days_.size(); ++i) {
            if (x >= leftOf(rc, i) && x < leftOf(rc, i + 1)) {
                return static_cast<int>(i);
            }
        }
        return -1;
    }

    void hover(int day) {
        if (day != under_) {
            under_ = day;
            InvalidateRect(hwnd_, nullptr, FALSE);
        }
    }

    void show(std::vector<UsageDay> days, UsageMeasure measure) {
        days_ = std::move(days);
        measure_ = measure;
        most_ = 0;
        for (const auto &day : days_) {
            most_ = std::max(most_, valueOf(day, measure_));
        }
        under_ = -1;
        InvalidateRect(hwnd_, nullptr, FALSE);
        // What is told of each day.
        if (tips_) {
            DestroyWindow(tips_);
            tips_ = nullptr;
        }
        if (most_ == 0) {
            return;
        }
        tips_ = CreateWindowExW(WS_EX_TOPMOST, TOOLTIPS_CLASSW, nullptr,
                                WS_POPUP | TTS_ALWAYSTIP | TTS_NOPREFIX, CW_USEDEFAULT,
                                CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, hwnd_, nullptr,
                                GetModuleHandleW(nullptr), nullptr);
        SendMessageW(tips_, TTM_SETMAXTIPWIDTH, 0, px(400)); // (several lines)
        const RECT rc = area();
        RECT client{};
        GetClientRect(hwnd_, &client);
        for (size_t i = 0; i < days_.size(); ++i) {
            std::wstring text;
            for (const auto &line : usageLines(days_[i], measure_)) {
                text += (text.empty() ? L"" : L"\r\n") + widen(line);
            }
            TOOLINFOW tool{};
            tool.cbSize = TTTOOLINFOW_V1_SIZE; // (that of every version of the controls)
            tool.uFlags = TTF_SUBCLASS;
            tool.hwnd = hwnd_;
            tool.uId = i + 1;
            tool.rect = {leftOf(rc, i), client.top, leftOf(rc, i + 1), client.bottom};
            tool.lpszText = text.data();
            SendMessageW(tips_, TTM_ADDTOOLW, 0, reinterpret_cast<LPARAM>(&tool));
        }
    }

    void paint() {
        PAINTSTRUCT ps{};
        HDC screen = BeginPaint(hwnd_, &ps);
        RECT rc{};
        GetClientRect(hwnd_, &rc);
        HDC dc = CreateCompatibleDC(screen);
        HBITMAP bitmap = CreateCompatibleBitmap(screen, rc.right, rc.bottom);
        HGDIOBJ oldBitmap = SelectObject(dc, bitmap);
        HGDIOBJ oldFont = SelectObject(dc, font_);
        SetBkMode(dc, TRANSPARENT);
        draw(dc, rc);
        BitBlt(screen, 0, 0, rc.right, rc.bottom, dc, 0, 0, SRCCOPY);
        SelectObject(dc, oldFont);
        SelectObject(dc, oldBitmap);
        DeleteObject(bitmap);
        DeleteDC(dc);
        EndPaint(hwnd_, &ps);
    }

    void draw(HDC dc, const RECT &rc) const {
        const bool contrast = highContrast();
        const COLORREF surface = GetSysColor(COLOR_WINDOW), ink = GetSysColor(COLOR_WINDOWTEXT);
        const COLORREF faint = contrast ? ink : between(ink, surface, 40);
        const COLORREF line = contrast ? GetSysColor(COLOR_GRAYTEXT) : between(ink, surface, 88);
        const COLORREF series = contrast ? GetSysColor(COLOR_HIGHLIGHT) : RGB(0x25, 0x7d, 0xe0);
        auto write = [&](const std::wstring &text, RECT where, COLORREF color, UINT align) {
            SetTextColor(dc, color);
            DrawTextW(dc, text.c_str(), -1, &where, align | DT_SINGLELINE | DT_NOPREFIX | DT_NOCLIP);
        };
        fill(dc, rc, surface);
        if (most_ == 0) {
            write(L"まだ記録がありません", rc, faint, DT_CENTER | DT_VCENTER);
            return;
        }
        const Plot p = plot(dc);
        const LONG text = measure(dc, L"0").cy;
        auto height = [&](uint64_t n) {
            return static_cast<LONG>(static_cast<double>(p.area.bottom - p.area.top) *
                                         static_cast<double>(n) / static_cast<double>(p.top) + 0.5);
        };
        for (uint64_t n = 0; n <= p.top; n += p.step) {
            const LONG y = p.area.bottom - height(n);
            fill(dc, {p.area.left, y, p.area.right, y + std::max(1, px(1))}, line);
            write(widen(groupDigits(n)), {0, y - text, p.area.left - px(8), y + text}, faint,
                  DT_RIGHT | DT_VCENTER);
        }
        size_t highest = 0;
        for (size_t i = 0; i < days_.size(); ++i) {
            const uint64_t n = valueOf(days_[i], measure_);
            const LONG slot = leftOf(p.area, i + 1) - leftOf(p.area, i);
            const LONG width = std::min<LONG>(px(24), slot - std::max<LONG>(px(2), slot * 3 / 10));
            const LONG left = leftOf(p.area, i) + (slot - width) / 2;
            if (n == most_) {
                highest = i;
            }
            if (n > 0) {
                column(dc, {left, p.area.bottom - std::max<LONG>(height(n), px(2)), left + width,
                            p.area.bottom},
                       px(4), static_cast<int>(i) == under_ ? between(series, ink, 30) : series);
            }
            if ((days_.size() - 1 - i) % 7 == 0) { // (today, and the same day of the weeks before)
                const LONG middle = left + width / 2;
                write(widen(shortDate(days_[i].day)),
                      {middle - px(40), p.area.bottom + px(6), middle + px(40), rc.bottom}, faint,
                      DT_CENTER | DT_TOP);
            }
        }
        // The highest has its number, within the graph.
        const std::wstring number = widen(groupDigits(most_));
        const LONG wide = measure(dc, number).cx;
        const LONG middle = (leftOf(p.area, highest) + leftOf(p.area, highest + 1)) / 2;
        const LONG at = std::max(p.area.left, std::min(middle - wide / 2, rc.right - px(4) - wide));
        const LONG over = p.area.bottom - height(most_) - px(3);
        write(number, {at, over - text, at + wide, over}, ink, DT_LEFT | DT_BOTTOM);
    }

    HWND hwnd_;
    HWND tips_ = nullptr;
    HFONT font_ = nullptr;
    int dpi_ = 96;
    std::vector<UsageDay> days_;
    UsageMeasure measure_ = UsageMeasure::Characters;
    uint64_t most_ = 0;
    int under_ = -1; // the day under the mouse
};

LRESULT CALLBACK proc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam) {
    auto *graph = reinterpret_cast<Graph *>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (message == WM_NCCREATE) {
        SetWindowLongPtrW(hwnd, GWLP_USERDATA,
                          reinterpret_cast<LONG_PTR>(std::make_unique<Graph>(hwnd).release()));
    } else if (message == WM_NCDESTROY) {
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
        std::unique_ptr<Graph> gone(graph);
    } else if (graph) {
        return graph->handle(message, wParam, lParam);
    }
    return DefWindowProcW(hwnd, message, wParam, lParam);
}

} // namespace

void registerUsageGraph() {
    WNDCLASSEXW wc{sizeof(wc)};
    wc.lpfnWndProc = proc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = kUsageGraphClass;
    RegisterClassExW(&wc);
}

void showUsage(HWND graph, std::vector<UsageDay> days, UsageMeasure measure) {
    SendMessageW(graph, kShowDays, static_cast<WPARAM>(measure), reinterpret_cast<LPARAM>(&days));
}

} // namespace aster::win
