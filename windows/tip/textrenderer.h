#pragma once

#include <windows.h>

#include <string>

struct ID2D1Factory;
struct ID2D1DCRenderTarget;
struct IDWriteFactory;
struct IDWriteTextFormat;
struct IDWriteInlineObject;

namespace aster::win {

// Text measured and drawn with DirectWrite and Direct2D on a GDI device
// context, so that color fonts (emoji) are drawn in color: GDI draws them in
// one color. d2d1.dll and dwrite.dll are loaded on first use, not by every
// application that loads the text service. When they cannot be used,
// available() is false and the caller draws with GDI.
class TextRenderer {
public:
    enum class Font { Normal, Small };

    TextRenderer();
    ~TextRenderer();
    TextRenderer(const TextRenderer &) = delete;
    TextRenderer &operator=(const TextRenderer &) = delete;

    // Makes the fonts (`normalPoints` and `smallPoints` of `family`) for
    // `dpi`. Returns available().
    bool setFonts(const wchar_t *family, int normalPoints, int smallPoints, UINT dpi);
    bool available() const { return normal_ && small_ && target_; }

    // Width of `text` on one line and the height of a line, in pixels.
    int width(const std::wstring &text, Font font) const;
    int lineHeight(Font font) const;

    // Drawing on `dc` (whose client area is `bounds`) between begin() and
    // end(). end() returns false when the drawing failed.
    bool begin(HDC dc, const RECT &bounds);
    // `text` in `rect`, centered vertically, aligned left or right, cut off
    // with "…" if it is too long and `ellipsis`.
    void draw(const std::wstring &text, Font font, const RECT &rect, COLORREF color,
              bool alignRight, bool ellipsis);
    bool end();

private:
    IDWriteTextFormat *format(Font font) const { return font == Font::Small ? small_ : normal_; }
    void releaseFonts();

    HMODULE d2d1_ = nullptr;
    HMODULE dwrite_ = nullptr;
    ID2D1Factory *d2dFactory_ = nullptr;
    IDWriteFactory *dwriteFactory_ = nullptr;
    ID2D1DCRenderTarget *target_ = nullptr;
    IDWriteTextFormat *normal_ = nullptr;
    IDWriteTextFormat *small_ = nullptr;
    IDWriteInlineObject *ellipsisNormal_ = nullptr;
    IDWriteInlineObject *ellipsisSmall_ = nullptr;
    bool failed_ = false; // could not load or create: GDI from now on
};

} // namespace aster::win
