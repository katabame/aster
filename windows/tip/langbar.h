#pragma once

#include "tsfcompat.h"

#include <functional>

namespace aster::win {

// The input mode indicator ("あ" / "A") in the taskbar. Clicking it toggles
// the input method on and off; a right click opens the menu.
class InputModeButton final : public ITfLangBarItemButton, public ITfSource {
public:
    InputModeButton(std::function<void()> onClick, std::function<void(POINT)> onMenu);

    void setMode(bool open, const wchar_t *sign); // (あ, カ, ｶ, A)
    void detach() {
        onClick_ = nullptr;
        onMenu_ = nullptr;
    }

    // IUnknown
    STDMETHODIMP QueryInterface(REFIID riid, void **ppv) override;
    STDMETHODIMP_(ULONG) AddRef() override;
    STDMETHODIMP_(ULONG) Release() override;
    // ITfLangBarItem
    STDMETHODIMP GetInfo(TF_LANGBARITEMINFO *info) override;
    STDMETHODIMP GetStatus(DWORD *status) override;
    STDMETHODIMP Show(BOOL show) override;
    STDMETHODIMP GetTooltipString(BSTR *tooltip) override;
    // ITfLangBarItemButton
    STDMETHODIMP OnClick(TfLBIClick click, POINT pt, const RECT *area) override;
    STDMETHODIMP InitMenu(ITfMenu *menu) override;
    STDMETHODIMP OnMenuSelect(UINT id) override;
    STDMETHODIMP GetIcon(HICON *icon) override;
    STDMETHODIMP GetText(BSTR *text) override;
    // ITfSource
    STDMETHODIMP AdviseSink(REFIID riid, IUnknown *sink, DWORD *cookie) override;
    STDMETHODIMP UnadviseSink(DWORD cookie) override;

private:
    ~InputModeButton();

    ULONG refs_ = 1;
    bool open_ = true;
    const wchar_t *sign_ = L"あ";
    std::function<void()> onClick_;
    std::function<void(POINT)> onMenu_;
    ITfLangBarItemSink *sink_ = nullptr;
};

} // namespace aster::win
