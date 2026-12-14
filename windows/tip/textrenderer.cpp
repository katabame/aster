#include "textrenderer.h"

#include <d2d1.h>
#include <dwrite.h>

#include <cmath>

namespace aster::win {

namespace {

template <class T>
void release(T *&p) {
    if (p) {
        p->Release();
        p = nullptr;
    }
}

D2D1_COLOR_F toColor(COLORREF c) {
    return D2D1::ColorF(GetRValue(c) / 255.0f, GetGValue(c) / 255.0f, GetBValue(c) / 255.0f);
}

} // namespace

TextRenderer::TextRenderer() = default;

TextRenderer::~TextRenderer() {
    releaseFonts();
    release(target_);
    release(dwriteFactory_);
    release(d2dFactory_);
    if (dwrite_) {
        FreeLibrary(dwrite_);
    }
    if (d2d1_) {
        FreeLibrary(d2d1_);
    }
}

void TextRenderer::releaseFonts() {
    release(ellipsisNormal_);
    release(ellipsisSmall_);
    release(normal_);
    release(small_);
}

bool TextRenderer::setFonts(const wchar_t *family, int normalPoints, int smallPoints, UINT dpi) {
    if (failed_) {
        return false;
    }
    if (!d2dFactory_) {
        using D2D1CreateFactoryFn = HRESULT(WINAPI *)(D2D1_FACTORY_TYPE, REFIID,
                                                      const D2D1_FACTORY_OPTIONS *, void **);
        using DWriteCreateFactoryFn = HRESULT(WINAPI *)(DWRITE_FACTORY_TYPE, REFIID, IUnknown **);
        d2d1_ = LoadLibraryExW(L"d2d1.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        dwrite_ = LoadLibraryExW(L"dwrite.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        const auto createD2d = d2d1_ ? reinterpret_cast<D2D1CreateFactoryFn>(
                                           GetProcAddress(d2d1_, "D2D1CreateFactory"))
                                     : nullptr;
        const auto createDwrite = dwrite_ ? reinterpret_cast<DWriteCreateFactoryFn>(
                                                GetProcAddress(dwrite_, "DWriteCreateFactory"))
                                          : nullptr;
        if (!createD2d || !createDwrite ||
            FAILED(createD2d(D2D1_FACTORY_TYPE_SINGLE_THREADED, __uuidof(ID2D1Factory), nullptr,
                             reinterpret_cast<void **>(&d2dFactory_))) ||
            FAILED(createDwrite(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                                reinterpret_cast<IUnknown **>(&dwriteFactory_)))) {
            failed_ = true;
            return false;
        }
    }
    if (!target_) {
        // Pixels as they are: the window is laid out in pixels for its DPI.
        const D2D1_RENDER_TARGET_PROPERTIES props = D2D1::RenderTargetProperties(
            D2D1_RENDER_TARGET_TYPE_DEFAULT,
            D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE), 96.0f, 96.0f);
        if (FAILED(d2dFactory_->CreateDCRenderTarget(&props, &target_))) {
            failed_ = true;
            return false;
        }
    }
    releaseFonts();
    auto make = [&](int points, IDWriteTextFormat **format, IDWriteInlineObject **ellipsis) {
        const float pixels = points * static_cast<float>(dpi) / 72.0f;
        if (FAILED(dwriteFactory_->CreateTextFormat(family, nullptr, DWRITE_FONT_WEIGHT_NORMAL,
                                                    DWRITE_FONT_STYLE_NORMAL,
                                                    DWRITE_FONT_STRETCH_NORMAL, pixels, L"ja-JP",
                                                    format))) {
            return false;
        }
        (*format)->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
        (*format)->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
        return SUCCEEDED(dwriteFactory_->CreateEllipsisTrimmingSign(*format, ellipsis));
    };
    if (!make(normalPoints, &normal_, &ellipsisNormal_) ||
        !make(smallPoints, &small_, &ellipsisSmall_)) {
        releaseFonts();
        failed_ = true;
        return false;
    }
    return true;
}

int TextRenderer::width(const std::wstring &text, Font font) const {
    if (text.empty() || !available()) {
        return 0;
    }
    IDWriteTextLayout *layout = nullptr;
    if (FAILED(dwriteFactory_->CreateTextLayout(text.c_str(), static_cast<UINT32>(text.size()),
                                                format(font), 100000.0f, 1000.0f, &layout))) {
        return 0;
    }
    DWRITE_TEXT_METRICS metrics{};
    layout->GetMetrics(&metrics);
    layout->Release();
    return static_cast<int>(std::ceil(metrics.widthIncludingTrailingWhitespace));
}

int TextRenderer::lineHeight(Font font) const {
    if (!available()) {
        return 0;
    }
    IDWriteTextLayout *layout = nullptr;
    if (FAILED(dwriteFactory_->CreateTextLayout(L"あ", 1, format(font), 1000.0f, 1000.0f,
                                                &layout))) {
        return 0;
    }
    DWRITE_TEXT_METRICS metrics{};
    layout->GetMetrics(&metrics);
    layout->Release();
    return static_cast<int>(std::ceil(metrics.height));
}

bool TextRenderer::begin(HDC dc, const RECT &bounds) {
    if (!available() || FAILED(target_->BindDC(dc, &bounds))) {
        return false;
    }
    target_->BeginDraw();
    target_->SetTransform(D2D1::Matrix3x2F::Identity());
    return true;
}

void TextRenderer::draw(const std::wstring &text, Font font, const RECT &rect, COLORREF color,
                        bool alignRight, bool ellipsis) {
    if (text.empty() || rect.right <= rect.left) {
        return;
    }
    IDWriteTextLayout *layout = nullptr;
    const float width = static_cast<float>(rect.right - rect.left);
    const float height = static_cast<float>(rect.bottom - rect.top);
    if (FAILED(dwriteFactory_->CreateTextLayout(text.c_str(), static_cast<UINT32>(text.size()),
                                                format(font), width, height, &layout))) {
        return;
    }
    layout->SetTextAlignment(alignRight ? DWRITE_TEXT_ALIGNMENT_TRAILING
                                        : DWRITE_TEXT_ALIGNMENT_LEADING);
    if (ellipsis) {
        const DWRITE_TRIMMING trimming{DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0};
        layout->SetTrimming(&trimming, font == Font::Small ? ellipsisSmall_ : ellipsisNormal_);
    }
    ID2D1SolidColorBrush *brush = nullptr;
    if (SUCCEEDED(target_->CreateSolidColorBrush(toColor(color), &brush))) {
        target_->DrawTextLayout(D2D1::Point2F(static_cast<float>(rect.left),
                                              static_cast<float>(rect.top)),
                                layout, brush,
                                D2D1_DRAW_TEXT_OPTIONS_ENABLE_COLOR_FONT |
                                    D2D1_DRAW_TEXT_OPTIONS_CLIP);
        brush->Release();
    }
    layout->Release();
}

bool TextRenderer::end() {
    const HRESULT hr = target_->EndDraw();
    if (hr == static_cast<HRESULT>(D2DERR_RECREATE_TARGET)) {
        release(target_); // made again by the next setFonts()
        return false;
    }
    return SUCCEEDED(hr);
}

} // namespace aster::win
