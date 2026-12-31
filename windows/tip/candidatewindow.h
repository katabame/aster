#pragma once

#include "candidateaccess.h"
#include "colors.h"
#include "session.h"
#include "textrenderer.h"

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

    // Used from the next time the window appears.
    void setColors(const ColorSettings &settings) { colorSettings_ = settings; }

    // Used from the next time it is shown.
    void setFont(const std::wstring &family, int points);

    // Shows the view's candidates and status line next to `anchor` (screen
    // coordinates of the composition). Hides the window if there is nothing.
    // `square`: only a letter, in the middle of a small window.
    void show(const SessionView &view, const RECT &anchor, bool square = false);
    void hide();
    // Only the window goes: the application draws what is there.
    void conceal();
    // Called by hide().
    void setOnHide(std::function<void()> onHide) { onHide_ = std::move(onHide); }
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
    void layout(SIZE &size, int points);
    void paint(HDC dc);
    int hitTest(POINT pt) const;
    void updateFonts(UINT dpi, int points);
    // A line of text drawn by paint().
    struct TextItem {
        const std::wstring *text;
        bool smallText;
        RECT rect;
        COLORREF color;
        bool alignRight;
        bool ellipsis;
    };
    int measure(HDC dc, const std::wstring &text, bool smallText) const;
    void drawGdi(HDC dc, const TextItem &item) const;

    SelectCallback onSelect_;
    std::function<void()> onHide_;
    CandidateAccess access_; // for programs that read it out
    ColorSettings colorSettings_;
    CandidateColors colors_ = resolveColors({}, false);
    HWND hwnd_ = nullptr;
    HFONT font_ = nullptr;
    HFONT smallFont_ = nullptr;
    TextRenderer renderer_; // color emoji; GDI when it is not available
    UINT fontDpi_ = 0;
    std::wstring fontFamily_ = kCandidateFont;
    int fontPoints_ = kCandidatePoints;
    int shownPoints_ = 0; // smaller where that does not fit the screen
    std::wstring aux_;
    std::wstring description_; // meaning of the selected candidate
    std::vector<Row> rows_;
    bool square_ = false;
    int padding_ = 4;
    int rowHeight_ = 20;
    int auxHeight_ = 0;
    int descriptionHeight_ = 0;
    int labelWidth_ = 0;
    int textWidth_ = 0;
};

} // namespace aster::win
