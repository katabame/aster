#include "langbar.h"

#include "common.h"
#include "dll.h"

#include <olectl.h>

namespace aster::win {

namespace {

constexpr DWORD kSinkCookie = 1;

// A small square icon with the mode's letter, in Aster's purple.
HICON makeIcon(const wchar_t *sign, bool open) {
    const int size = GetSystemMetrics(SM_CXSMICON);
    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(bi.bmiHeader);
    bi.bmiHeader.biWidth = size;
    bi.bmiHeader.biHeight = -size;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    void *bits = nullptr;
    HDC screen = GetDC(nullptr);
    HBITMAP color = CreateDIBSection(screen, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!color) { // the application is out of GDI objects
        ReleaseDC(nullptr, screen);
        return nullptr;
    }
    HDC dc = CreateCompatibleDC(screen);
    ReleaseDC(nullptr, screen);
    HGDIOBJ oldBitmap = SelectObject(dc, color);

    RECT rc{0, 0, size, size};
    HBRUSH background = CreateSolidBrush(open ? RGB(0x7b, 0x4f, 0xbf) : RGB(0x70, 0x70, 0x70));
    FillRect(dc, &rc, background);
    DeleteObject(background);
    HFONT font = CreateFontW(-size * 3 / 4, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE,
                             DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                             ANTIALIASED_QUALITY, DEFAULT_PITCH, L"Yu Gothic UI");
    HGDIOBJ oldFont = SelectObject(dc, font);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, RGB(0xff, 0xff, 0xff));
    DrawTextW(dc, sign, -1, &rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    SelectObject(dc, oldFont);
    DeleteObject(font);
    SelectObject(dc, oldBitmap);
    DeleteDC(dc);
    // GDI leaves alpha at 0: make every pixel opaque.
    auto *pixels = static_cast<DWORD *>(bits);
    for (int i = 0; i < size * size; ++i) {
        pixels[i] |= 0xff000000;
    }
    HBITMAP mask = CreateBitmap(size, size, 1, 1, nullptr);
    ICONINFO info{TRUE, 0, 0, mask, color};
    HICON icon = CreateIconIndirect(&info);
    DeleteObject(mask);
    DeleteObject(color);
    return icon;
}

} // namespace

InputModeButton::InputModeButton(std::function<void()> onClick,
                                 std::function<void(POINT)> onMenu)
    : onClick_(std::move(onClick)), onMenu_(std::move(onMenu)) {
    dllAddRef();
}

InputModeButton::~InputModeButton() {
    if (sink_) {
        sink_->Release();
    }
    dllRelease();
}

void InputModeButton::setMode(bool open, const wchar_t *sign) {
    if (open == open_ && lstrcmpW(sign, sign_) == 0) {
        return;
    }
    open_ = open;
    sign_ = sign;
    if (sink_) {
        sink_->OnUpdate(TF_LBI_ICON | TF_LBI_TEXT | TF_LBI_TOOLTIP);
    }
}

STDMETHODIMP InputModeButton::QueryInterface(REFIID riid, void **ppv) {
    if (!ppv) {
        return E_INVALIDARG;
    }
    if (IsEqualIID(riid, IID_IUnknown) || IsEqualIID(riid, __uuidof(ITfLangBarItem)) ||
        IsEqualIID(riid, __uuidof(ITfLangBarItemButton))) {
        *ppv = static_cast<ITfLangBarItemButton *>(this);
    } else if (IsEqualIID(riid, __uuidof(ITfSource))) {
        *ppv = static_cast<ITfSource *>(this);
    } else {
        *ppv = nullptr;
        return E_NOINTERFACE;
    }
    AddRef();
    return S_OK;
}

STDMETHODIMP_(ULONG) InputModeButton::AddRef() { return ++refs_; }

STDMETHODIMP_(ULONG) InputModeButton::Release() {
    const ULONG n = --refs_;
    if (n == 0) {
        delete this;
    }
    return n;
}

STDMETHODIMP InputModeButton::GetInfo(TF_LANGBARITEMINFO *info) {
    if (!info) {
        return E_INVALIDARG;
    }
    *info = {};
    info->clsidService = kClsid;
    info->guidItem = kLbiInputMode;
    info->dwStyle = TF_LBI_STYLE_BTN_BUTTON | TF_LBI_STYLE_SHOWNINTRAY;
    info->ulSort = 0;
    wcsncpy(info->szDescription, L"Aster の入力モード", TF_LBI_DESC_MAXLEN - 1);
    return S_OK;
}

STDMETHODIMP InputModeButton::GetStatus(DWORD *status) {
    if (!status) {
        return E_INVALIDARG;
    }
    *status = 0;
    return S_OK;
}

STDMETHODIMP InputModeButton::Show(BOOL) { return S_OK; }

STDMETHODIMP InputModeButton::GetTooltipString(BSTR *tooltip) {
    if (!tooltip) {
        return E_INVALIDARG;
    }
    *tooltip = SysAllocString(!open_                          ? L"Aster: 直接入力"
                              : lstrcmpW(sign_, L"カ") == 0 ? L"Aster: カタカナ"
                              : lstrcmpW(sign_, L"ｶ") == 0  ? L"Aster: 半角カナ"
                                                            : L"Aster: ひらがな");
    return *tooltip ? S_OK : E_OUTOFMEMORY;
}

STDMETHODIMP InputModeButton::OnClick(TfLBIClick click, POINT pt, const RECT *) {
    if (click == TF_LBI_CLK_RIGHT) {
        if (onMenu_) {
            onMenu_(pt);
        }
    } else if (onClick_) {
        onClick_();
    }
    return S_OK;
}

STDMETHODIMP InputModeButton::InitMenu(ITfMenu *) { return E_NOTIMPL; }

STDMETHODIMP InputModeButton::OnMenuSelect(UINT) { return E_NOTIMPL; }

STDMETHODIMP InputModeButton::GetIcon(HICON *icon) {
    if (!icon) {
        return E_INVALIDARG;
    }
    *icon = makeIcon(sign_, open_); // the caller destroys it
    return *icon ? S_OK : E_FAIL;
}

STDMETHODIMP InputModeButton::GetText(BSTR *text) {
    if (!text) {
        return E_INVALIDARG;
    }
    *text = SysAllocString(sign_);
    return *text ? S_OK : E_OUTOFMEMORY;
}

STDMETHODIMP InputModeButton::AdviseSink(REFIID riid, IUnknown *sink, DWORD *cookie) {
    if (!sink || !cookie) {
        return E_INVALIDARG;
    }
    if (!IsEqualIID(riid, __uuidof(ITfLangBarItemSink))) {
        return CONNECT_E_CANNOTCONNECT;
    }
    if (sink_) {
        return CONNECT_E_ADVISELIMIT;
    }
    if (FAILED(sink->QueryInterface(__uuidof(ITfLangBarItemSink),
                                    reinterpret_cast<void **>(&sink_)))) {
        sink_ = nullptr;
        return E_NOINTERFACE;
    }
    *cookie = kSinkCookie;
    return S_OK;
}

STDMETHODIMP InputModeButton::UnadviseSink(DWORD cookie) {
    if (cookie != kSinkCookie || !sink_) {
        return CONNECT_E_NOCONNECTION;
    }
    sink_->Release();
    sink_ = nullptr;
    return S_OK;
}

} // namespace aster::win
