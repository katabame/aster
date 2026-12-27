#include "releasenotesview.h"

#include "common.h"

#include <commctrl.h>
#include <imm.h>
#include <shellapi.h>

#include <algorithm>
#include <iterator>

namespace aster::win {

namespace {

constexpr LONG kMostText = 1 << 20;
constexpr wchar_t kCodeFace[] = L"Consolas";

// The keys of the window (Tab, Enter, Escape) are left to it.
LRESULT CALLBACK notesProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam, UINT_PTR id, DWORD_PTR) {
    if (message == WM_GETDLGCODE) {
        return DLGC_WANTARROWS | DLGC_WANTCHARS;
    }
    if (message == WM_NCDESTROY) {
        RemoveWindowSubclass(hwnd, notesProc, id);
    }
    return DefSubclassProc(hwnd, message, wParam, lParam);
}

} // namespace

const wchar_t *ReleaseNotesView::className() {
    static const HMODULE library = LoadLibraryExW(L"Msftedit.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    return library ? MSFTEDIT_CLASS : nullptr;
}

void ReleaseNotesView::attach(HWND control, HFONT font, int dpi) {
    control_ = control;
    LOGFONTW used{};
    GetObjectW(font, sizeof(used), &used);
    face_ = used.lfFaceName;
    height_ = MulDiv(used.lfHeight < 0 ? -used.lfHeight : used.lfHeight, 1440, dpi);
    ImmAssociateContext(control_, nullptr); // (nothing is typed there)
    SetWindowSubclass(control_, notesProc, 1, 0);
    SendMessageW(control_, EM_EXLIMITTEXT, 0, kMostText);
    SendMessageW(control_, EM_SETUNDOLIMIT, 0, 0);
    SendMessageW(control_, EM_SETEVENTMASK, 0, ENM_LINK);
    SendMessageW(control_, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN,
                 MAKELPARAM(MulDiv(10, dpi, 96), MulDiv(6, dpi, 96)));
}

// At the end, as the text there is to look.
void ReleaseNotesView::add(const std::wstring &text) {
    SendMessageW(control_, EM_REPLACESEL, FALSE, reinterpret_cast<LPARAM>(text.c_str()));
}

void ReleaseNotesView::setParagraph(const NoteLine &line) {
    using Kind = NoteLine::Kind;
    PARAFORMAT2 format{};
    format.cbSize = sizeof(format);
    format.dwMask = PFM_STARTINDENT | PFM_OFFSET | PFM_NUMBERING | PFM_NUMBERINGSTYLE | PFM_NUMBERINGTAB |
                    PFM_SPACEBEFORE | PFM_SPACEAFTER;
    const bool item = line.kind == Kind::Item, heading = line.kind == Kind::Heading;
    if (item) {
        format.wNumbering = PFN_BULLET;
        format.wNumberingTab = static_cast<WORD>(height_);
        format.dxStartIndent = line.depth * height_ * 5 / 4;
        format.dxOffset = height_; // (the lines after the first)
    } else if (line.kind == Kind::Code) {
        format.dxStartIndent = height_;
    }
    format.dySpaceBefore = heading ? height_ : 0;
    format.dySpaceAfter = line.kind == Kind::Row || line.kind == Kind::Code ? 0 : height_ / 3;
    SendMessageW(control_, EM_SETPARAFORMAT, 0, reinterpret_cast<LPARAM>(&format));
}

void ReleaseNotesView::setLetters(const NoteLine &line, const NoteRun &run) {
    const bool heading = line.kind == NoteLine::Kind::Heading, code = run.code || line.kind == NoteLine::Kind::Code;
    CHARFORMAT2W format{};
    format.cbSize = sizeof(format);
    format.dwMask = CFM_BOLD | CFM_FACE | CFM_SIZE | CFM_COLOR | CFM_UNDERLINE | CFM_LINK;
    format.dwEffects = (run.bold || heading ? CFE_BOLD : 0) | (run.url.empty() ? CFE_AUTOCOLOR : CFE_UNDERLINE);
    format.crTextColor = GetSysColor(COLOR_HOTLIGHT); // (of a link)
    format.yHeight = heading ? height_ * (line.depth <= 2 ? 5 : 9) / (line.depth <= 2 ? 4 : 8) : height_;
    lstrcpynW(format.szFaceName, code ? kCodeFace : face_.c_str(), static_cast<int>(std::size(format.szFaceName)));
    SendMessageW(control_, EM_SETCHARFORMAT, SCF_SELECTION, reinterpret_cast<LPARAM>(&format));
}

// Windows does not take this for text that is still to come (only Wine does): it is for what
// is there.
void ReleaseNotesView::makeLink(CHARRANGE range) {
    CHARFORMAT2W format{};
    format.cbSize = sizeof(format);
    format.dwMask = CFM_LINK;
    format.dwEffects = CFE_LINK;
    SendMessageW(control_, EM_EXSETSEL, 0, reinterpret_cast<LPARAM>(&range));
    SendMessageW(control_, EM_SETCHARFORMAT, SCF_SELECTION, reinterpret_cast<LPARAM>(&format));
    range.cpMin = range.cpMax;
    SendMessageW(control_, EM_EXSETSEL, 0, reinterpret_cast<LPARAM>(&range));
}

void ReleaseNotesView::show(const std::vector<NoteLine> &lines) {
    links_.clear();
    SendMessageW(control_, WM_SETREDRAW, FALSE, 0);
    SendMessageW(control_, EM_SETREADONLY, FALSE, 0);
    SetWindowTextW(control_, L"");
    bool first = true;
    for (const auto &line : lines) {
        if (!first) {
            add(L"\r");
        }
        first = false;
        setParagraph(line);
        for (const auto &run : line.runs) {
            CHARRANGE before{}, after{};
            SendMessageW(control_, EM_EXGETSEL, 0, reinterpret_cast<LPARAM>(&before));
            setLetters(line, run);
            add(widen(run.text));
            SendMessageW(control_, EM_EXGETSEL, 0, reinterpret_cast<LPARAM>(&after));
            if (!run.url.empty()) {
                makeLink({before.cpMax, after.cpMax});
                links_.push_back({before.cpMax, after.cpMax, run.url});
            }
        }
    }
    SendMessageW(control_, EM_SETREADONLY, TRUE, 0);
    SendMessageW(control_, EM_SETSEL, 0, 0);
    SendMessageW(control_, WM_VSCROLL, SB_TOP, 0);
    SendMessageW(control_, WM_SETREDRAW, TRUE, 0);
    RedrawWindow(control_, nullptr, nullptr, RDW_ERASE | RDW_FRAME | RDW_INVALIDATE | RDW_ALLCHILDREN);
}

void ReleaseNotesView::notify(const ENLINK &link) const {
    if (link.msg != WM_LBUTTONUP) {
        return;
    }
    const auto clicked = std::find_if(links_.begin(), links_.end(), [&](const Link &one) {
        return one.begin <= link.chrg.cpMin && link.chrg.cpMin < one.end;
    });
    if (clicked != links_.end()) {
        ShellExecuteW(GetParent(control_), L"open", widen(clicked->url).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    }
}

} // namespace aster::win
