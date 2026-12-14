#pragma once

#include "session.h"

#include <windows.h>

#include <functional>
#include <string>
#include <vector>

namespace aster::win {

// The candidate list: a popup below the composition that never takes focus.
class CandidateWindow {
public:
    using SelectCallback = std::function<void(int index)>;

    explicit CandidateWindow(SelectCallback onSelect);
    ~CandidateWindow();
    CandidateWindow(const CandidateWindow &) = delete;
    CandidateWindow &operator=(const CandidateWindow &) = delete;

    // Shows the view's candidates and status line next to `anchor` (screen
    // coordinates of the composition). Hides the window if there is nothing.
    void show(const SessionView &view, const RECT &anchor);
    void hide();
    bool visible() const;

    static void unregisterClass();

private:
    struct Row {
        std::wstring label;
        std::wstring text;
        std::wstring comment;
        bool selected = false;
        int index = -1;
    };

    static LRESULT CALLBACK windowProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam);
    bool ensureWindow();
    void layout(SIZE &size);
    void paint(HDC dc);
    int hitTest(POINT pt) const;
    void updateFonts(UINT dpi);

    SelectCallback onSelect_;
    HWND hwnd_ = nullptr;
    HFONT font_ = nullptr;
    HFONT smallFont_ = nullptr;
    UINT fontDpi_ = 0;
    std::wstring aux_;
    std::wstring description_; // meaning of the selected candidate
    std::vector<Row> rows_;
    int padding_ = 4;
    int rowHeight_ = 20;
    int auxHeight_ = 0;
    int descriptionHeight_ = 0;
    int labelWidth_ = 0;
    int textWidth_ = 0;
};

} // namespace aster::win
