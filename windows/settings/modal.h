#pragma once

#include <windows.h>

#include <string>

namespace aster::win {

inline constexpr const wchar_t *kTitle = L"Aster の設定";

std::wstring textOf(HWND hwnd);

// A window over its owner, which waits until it is closed.
class Modal {
public:
    virtual ~Modal() = default;

protected:
    Modal(HFONT font, int dpi) : font_(font), dpi_(dpi) {}

    int px(int n) const { return MulDiv(n, dpi_, 96); }
    HWND item(int id) const { return GetDlgItem(hwnd_, id); }
    HWND control(const wchar_t *type, const std::wstring &text, DWORD style, int x, int y, int w,
                 int h, int id);
    // A field for what is typed with the keys: without an input method, which
    // would make kana of it.
    HWND keysField(const std::string &text, int x, int y, int w, int id);
    void run(HWND owner, const wchar_t *name, const wchar_t *title, int width, int height);

    virtual HWND create() = 0; // the controls; returns the one to start in
    virtual void command(int id, int code) = 0; // (IDCANCEL: it is to be closed)
    virtual void notify(const NMHDR &) {}
    virtual void tick() {} // of a timer of the window

    HWND hwnd_ = nullptr;
    HFONT font_;
    int dpi_;
    bool done_ = false;

private:
    static LRESULT CALLBACK proc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam);
};

} // namespace aster::win
