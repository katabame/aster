#include "handwritingwindow.h"

#include "common.h"
#include "handwriting.h"
#include "ids.h"
#include "kanjiparts.h"
#include "modal.h"

#include <commctrl.h>
#include <windowsx.h>

#include <cstring>
#include <utility>
#include <vector>

namespace aster::win {

namespace {

class HandwritingWindow : public Modal {
public:
    HandwritingWindow(HFONT font, int dpi, const std::string &strokes, const std::string &parts)
        : Modal(font, dpi) {
        handwriting_.load(strokes);
        parts_.load(parts);
    }
    ~HandwritingWindow() override {
        if (large_) {
            DeleteObject(large_);
        }
    }
    void show() { run(nullptr, kHandwritingClass, L"手書きで漢字を探す", 620, 420); }

private:
    HWND create() override {
        area_ = control(L"STATIC", L"", SS_OWNERDRAW | SS_NOTIFY, 12, 12, 340, 340, kIdWriting);
        SetWindowSubclass(area_, areaProc, 1, reinterpret_cast<DWORD_PTR>(this));
        HWND found = control(L"LISTBOX", L"", WS_TABSTOP | WS_VSCROLL | WS_BORDER | LBS_NOTIFY, 364, 12, 244,
                             340, kIdWritingFound);
        LOGFONTW font{};
        GetObjectW(font_, sizeof(font), &font);
        font.lfHeight = font.lfHeight * 8 / 5;
        large_ = CreateFontIndirectW(&font);
        SendMessageW(found, WM_SETFONT, reinterpret_cast<WPARAM>(large_), TRUE);
        control(L"BUTTON", L"1 画戻す(&Z)", WS_TABSTOP, 12, 360, 100, 26, kIdWritingUndo);
        control(L"BUTTON", L"消す(&C)", WS_TABSTOP, 120, 360, 100, 26, kIdWritingClear);
        control(L"STATIC", L"", SS_CENTERIMAGE, 12, 392, 596, 22, kIdWritingStatus);
        find();
        return found;
    }

    void command(int id, int code) override {
        switch (id) {
        case IDCANCEL: done_ = true; break;
        case kIdWritingUndo:
            drawing_ = false; // (by a key, while the mouse is still held)
            if (!strokes_.empty()) {
                strokes_.pop_back();
                find();
            }
            break;
        case kIdWritingClear:
            drawing_ = false;
            strokes_.clear();
            find();
            break;
        case IDOK: // (Enter)
            choose();
            break;
        case kIdWritingFound:
            if (code == LBN_SELCHANGE) {
                choose();
            }
            break;
        default: break;
        }
    }

    void find() {
        InvalidateRect(area_, nullptr, FALSE);
        HWND list = item(kIdWritingFound);
        SendMessageW(list, LB_RESETCONTENT, 0, 0);
        found_ = handwriting_.find(strokes_);
        for (const auto &kanji : found_) {
            const std::string readings = parts_.readingsOf(kanji);
            SendMessageW(list, LB_ADDSTRING, 0,
                         reinterpret_cast<LPARAM>(
                             widen(kanji + (readings.empty() ? "" : "  " + readings)).c_str()));
        }
        tell(!handwriting_.loaded() ? L"漢字の形のデータ（strokes.tsv）がありません。"
             : strokes_.empty()     ? L"左の枠に、マウスかペンで漢字を 1 字書いてください。"
                                    : L"クリックすると、コピーします。");
    }

    void choose() {
        const LRESULT row = SendMessageW(item(kIdWritingFound), LB_GETCURSEL, 0, 0);
        if (row < 0 || static_cast<size_t>(row) >= found_.size()) {
            return;
        }
        const std::wstring kanji = widen(found_[static_cast<size_t>(row)]);
        bool copied = false;
        if (OpenClipboard(hwnd_)) {
            EmptyClipboard();
            const size_t bytes = (kanji.size() + 1) * sizeof(wchar_t);
            if (HGLOBAL memory = GlobalAlloc(GMEM_MOVEABLE, bytes)) {
                if (void *text = GlobalLock(memory)) {
                    std::memcpy(text, kanji.c_str(), bytes);
                    GlobalUnlock(memory);
                    copied = SetClipboardData(CF_UNICODETEXT, memory) != nullptr;
                }
                if (!copied) {
                    GlobalFree(memory);
                }
            }
            CloseClipboard();
        }
        tell(copied ? (L"「" + kanji + L"」をコピーしました。入れたい所で貼り付けてください。").c_str()
                    : L"コピーできませんでした。もう一度クリックしてください。");
    }

    void tell(const wchar_t *text) { SetWindowTextW(item(kIdWritingStatus), text); }

    void paint(HDC dc) const {
        RECT rc;
        GetClientRect(area_, &rc);
        FillRect(dc, &rc, GetSysColorBrush(COLOR_WINDOW));
        FrameRect(dc, &rc, GetSysColorBrush(COLOR_GRAYTEXT));
        const auto drawWith = [dc](HPEN pen, auto &&draw) {
            HGDIOBJ before = SelectObject(dc, pen);
            draw();
            SelectObject(dc, before);
            DeleteObject(pen);
        };
        drawWith(CreatePen(PS_DOT, 1, GetSysColor(COLOR_GRAYTEXT)), [&] {
            SetBkMode(dc, TRANSPARENT);
            MoveToEx(dc, rc.right / 2, 0, nullptr);
            LineTo(dc, rc.right / 2, rc.bottom);
            MoveToEx(dc, 0, rc.bottom / 2, nullptr);
            LineTo(dc, rc.right, rc.bottom / 2);
        });
        const LOGBRUSH brush{BS_SOLID, GetSysColor(COLOR_WINDOWTEXT), 0};
        drawWith(ExtCreatePen(PS_GEOMETRIC | PS_SOLID | PS_ENDCAP_ROUND | PS_JOIN_ROUND,
                              static_cast<DWORD>(px(5)), &brush, 0, nullptr),
                 [&] {
                     for (const auto &stroke : strokes_) {
                         std::vector<POINT> points;
                         for (const auto &p : stroke) {
                             points.push_back({static_cast<LONG>(p.x), static_cast<LONG>(p.y)});
                         }
                         points.push_back(points.back()); // (a dot is a line, too)
                         Polyline(dc, points.data(), static_cast<int>(points.size()));
                     }
                 });
    }

    static LRESULT CALLBACK areaProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam, UINT_PTR,
                                     DWORD_PTR data) {
        auto *self = reinterpret_cast<HandwritingWindow *>(data);
        const Handwriting::Point at{static_cast<float>(GET_X_LPARAM(lParam)),
                                    static_cast<float>(GET_Y_LPARAM(lParam))};
        switch (message) {
        case WM_LBUTTONDOWN:
        case WM_LBUTTONDBLCLK:
            SetCapture(hwnd);
            self->drawing_ = true;
            self->strokes_.push_back({at});
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        case WM_MOUSEMOVE:
            // (While the mouse is captured Windows may tell where it is although nobody moves it.)
            if (self->drawing_ && (wParam & MK_LBUTTON)) {
                self->strokes_.back().push_back(at);
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        case WM_LBUTTONUP:
        case WM_CAPTURECHANGED:
            if (std::exchange(self->drawing_, false)) {
                ReleaseCapture();
                self->find();
            }
            return 0;
        case WM_ERASEBKGND: return 1;
        case WM_PAINT: {
            // (Drawn elsewhere first: it would flicker.)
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
        case WM_NCDESTROY: RemoveWindowSubclass(hwnd, areaProc, 1); break;
        default: break;
        }
        return DefSubclassProc(hwnd, message, wParam, lParam);
    }

    Handwriting handwriting_;
    KanjiParts parts_;
    HWND area_ = nullptr;
    HFONT large_ = nullptr;
    std::vector<Handwriting::Stroke> strokes_;
    std::vector<std::string> found_;
    bool drawing_ = false;
};

} // namespace

void findByHandwriting(HFONT font, int dpi, const std::string &strokes, const std::string &parts) {
    HandwritingWindow(font, dpi, strokes, parts).show();
}

} // namespace aster::win
