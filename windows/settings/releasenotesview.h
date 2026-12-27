#pragma once

#include "releasenotes.h"

#include <windows.h>
#include <richedit.h>

#include <string>
#include <vector>

namespace aster::win {

// Shows the notes of a release in a rich edit control.
class ReleaseNotesView {
public:
    // The class of the control, and its style (nullptr: this Windows has none).
    static const wchar_t *className();
    static constexpr DWORD kStyle = WS_TABSTOP | WS_VSCROLL | ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL |
                                    ES_NOHIDESEL;

    // `font`: of the window around it.
    void attach(HWND control, HFONT font, int dpi);
    void show(const std::vector<NoteLine> &lines);
    // (EN_LINK) Opens the link that was clicked.
    void notify(const ENLINK &link) const;

private:
    struct Link {
        LONG begin, end; // characters, as the control counts them
        std::string url;
    };

    void add(const std::wstring &text);
    void setParagraph(const NoteLine &line);
    void setLetters(const NoteLine &line, const NoteRun &run);
    void makeLink(CHARRANGE range);

    HWND control_ = nullptr;
    std::wstring face_; // of the font
    LONG height_ = 0;   // in twentieths of a point
    std::vector<Link> links_;
};

} // namespace aster::win
