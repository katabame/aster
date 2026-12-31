#include "candidateaccess.h"

#include "comptr.h"

#include <ole2.h>
#include <uiautomation.h>

#include <mutex>
#include <optional>
#include <utility>

namespace aster::win {

namespace {

// The functions of UIAutomationCore.dll, which is only loaded once there are candidates.
struct Core {
    decltype(&UiaReturnRawElementProvider) answer = nullptr;
    decltype(&UiaHostProviderFromHwnd) host = nullptr;
    decltype(&UiaRaiseAutomationEvent) raise = nullptr;
    decltype(&UiaClientsAreListening) listening = nullptr;

    static const Core &get() {
        static const Core core = [] {
            Core made;
            const HMODULE library =
                LoadLibraryExW(L"UIAutomationCore.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
            const auto find = [library](auto &function, const char *name) {
                function = library ? reinterpret_cast<std::decay_t<decltype(function)>>(
                                         reinterpret_cast<void *>(GetProcAddress(library, name)))
                                   : nullptr;
            };
            find(made.answer, "UiaReturnRawElementProvider");
            find(made.host, "UiaHostProviderFromHwnd");
            find(made.raise, "UiaRaiseAutomationEvent");
            find(made.listening, "UiaClientsAreListening");
            return made;
        }();
        return core;
    }
    bool available() const { return answer && host && raise && listening; }
};

BSTR text(const std::wstring &value) {
    return SysAllocStringLen(value.data(), static_cast<UINT>(value.size()));
}

} // namespace

// What there is now. Those who ask may be on another thread.
struct CandidateAccess::State {
    std::mutex mutex;
    HWND window = nullptr; // (none: it is gone)
    std::wstring name;
    std::vector<Item> items;
    bool visible = false;

    std::optional<Item> item(size_t index) {
        std::lock_guard lock(mutex);
        return window && index < items.size() ? std::optional(items[index]) : std::nullopt;
    }
    HWND here() {
        std::lock_guard lock(mutex);
        return window;
    }
    std::optional<size_t> selected() {
        std::lock_guard lock(mutex);
        for (size_t i = 0; window && i < items.size(); ++i) {
            if (items[i].selected) {
                return i;
            }
        }
        return std::nullopt;
    }
    size_t size() {
        std::lock_guard lock(mutex);
        return window ? items.size() : 0;
    }
};

namespace {

using State = CandidateAccess::State;

template <class... Interfaces>
class Provider : public Interfaces... {
public:
    STDMETHODIMP QueryInterface(REFIID riid, void **out) override {
        if (!out) {
            return E_INVALIDARG;
        }
        *out = nullptr;
        if (IsEqualIID(riid, IID_IUnknown)) {
            *out = static_cast<IRawElementProviderSimple *>(this);
        }
        ((*out = !*out && IsEqualIID(riid, __uuidof(Interfaces)) ? static_cast<Interfaces *>(this) : *out), ...);
        if (!*out) {
            return E_NOINTERFACE;
        }
        AddRef();
        return S_OK;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return static_cast<ULONG>(InterlockedIncrement(&references_)); }
    STDMETHODIMP_(ULONG) Release() override {
        const LONG left = InterlockedDecrement(&references_);
        if (left == 0) {
            delete this;
        }
        return static_cast<ULONG>(left);
    }

protected:
    virtual ~Provider() = default;

private:
    LONG references_ = 1;
};

UiaRect onScreen(HWND window, const RECT &place) {
    POINT at{place.left, place.top};
    ClientToScreen(window, &at);
    return {static_cast<double>(at.x), static_cast<double>(at.y),
            static_cast<double>(place.right - place.left), static_cast<double>(place.bottom - place.top)};
}

IRawElementProviderFragment *listOf(const std::shared_ptr<State> &state);

class ItemProvider final
    : public Provider<IRawElementProviderSimple, IRawElementProviderFragment, ISelectionItemProvider> {
public:
    ItemProvider(std::shared_ptr<State> state, size_t index) : state_(std::move(state)), index_(index) {}

    // IRawElementProviderSimple
    STDMETHODIMP get_ProviderOptions(ProviderOptions *out) override {
        *out = ProviderOptions_ServerSideProvider;
        return S_OK;
    }
    STDMETHODIMP GetPatternProvider(PATTERNID id, IUnknown **out) override {
        *out = nullptr;
        if (id == UIA_SelectionItemPatternId) {
            *out = static_cast<ISelectionItemProvider *>(this);
            AddRef();
        }
        return S_OK;
    }
    STDMETHODIMP GetPropertyValue(PROPERTYID id, VARIANT *out) override {
        VariantInit(out);
        const auto item = state_->item(index_);
        if (!item) {
            return UIA_E_ELEMENTNOTAVAILABLE;
        }
        switch (id) {
        case UIA_ControlTypePropertyId:
            out->vt = VT_I4;
            out->lVal = UIA_ListItemControlTypeId;
            break;
        case UIA_NamePropertyId:
            out->vt = VT_BSTR;
            out->bstrVal = text(item->name);
            break;
        case UIA_PositionInSetPropertyId:
        case UIA_SizeOfSetPropertyId:
            out->vt = VT_I4;
            out->lVal = static_cast<LONG>(id == UIA_SizeOfSetPropertyId ? state_->size() : index_ + 1);
            break;
        case UIA_IsControlElementPropertyId:
        case UIA_IsContentElementPropertyId:
            out->vt = VT_BOOL;
            out->boolVal = VARIANT_TRUE;
            break;
        case UIA_IsKeyboardFocusablePropertyId:
        case UIA_HasKeyboardFocusPropertyId:
            out->vt = VT_BOOL;
            out->boolVal = VARIANT_FALSE; // (the focus stays in the application)
            break;
        default: break;
        }
        return S_OK;
    }
    STDMETHODIMP get_HostRawElementProvider(IRawElementProviderSimple **out) override {
        *out = nullptr;
        return S_OK;
    }

    // IRawElementProviderFragment
    STDMETHODIMP Navigate(NavigateDirection direction, IRawElementProviderFragment **out) override {
        *out = nullptr;
        if (direction == NavigateDirection_Parent) {
            *out = listOf(state_);
        } else if (direction == NavigateDirection_NextSibling && index_ + 1 < state_->size()) {
            *out = new ItemProvider(state_, index_ + 1);
        } else if (direction == NavigateDirection_PreviousSibling && index_ > 0) {
            *out = new ItemProvider(state_, index_ - 1);
        }
        return S_OK;
    }
    STDMETHODIMP GetRuntimeId(SAFEARRAY **out) override {
        const int id[] = {UiaAppendRuntimeId, static_cast<int>(index_) + 1};
        *out = SafeArrayCreateVector(VT_I4, 0, 2);
        for (LONG i = 0; *out && i < 2; ++i) {
            SafeArrayPutElement(*out, &i, const_cast<int *>(&id[i]));
        }
        return *out ? S_OK : E_OUTOFMEMORY;
    }
    STDMETHODIMP get_BoundingRectangle(UiaRect *out) override {
        const auto item = state_->item(index_);
        const HWND window = state_->here();
        *out = item && window ? onScreen(window, item->place) : UiaRect{};
        return S_OK;
    }
    STDMETHODIMP GetEmbeddedFragmentRoots(SAFEARRAY **out) override {
        *out = nullptr;
        return S_OK;
    }
    STDMETHODIMP SetFocus() override { return S_OK; }
    STDMETHODIMP get_FragmentRoot(IRawElementProviderFragmentRoot **out) override;

    // ISelectionItemProvider (they are chosen with the keys)
    STDMETHODIMP Select() override { return UIA_E_INVALIDOPERATION; }
    STDMETHODIMP AddToSelection() override { return UIA_E_INVALIDOPERATION; }
    STDMETHODIMP RemoveFromSelection() override { return UIA_E_INVALIDOPERATION; }
    STDMETHODIMP get_IsSelected(BOOL *out) override {
        const auto item = state_->item(index_);
        *out = item && item->selected;
        return S_OK;
    }
    STDMETHODIMP get_SelectionContainer(IRawElementProviderSimple **out) override {
        *out = nullptr;
        const ComPtr<IRawElementProviderFragment> list = [this] {
            ComPtr<IRawElementProviderFragment> made;
            made.attach(listOf(state_));
            return made;
        }();
        return list->QueryInterface(__uuidof(IRawElementProviderSimple), reinterpret_cast<void **>(out));
    }

private:
    const std::shared_ptr<State> state_;
    const size_t index_;
};

class ListProvider final
    : public Provider<IRawElementProviderSimple, IRawElementProviderFragment, IRawElementProviderFragmentRoot,
                      ISelectionProvider> {
public:
    explicit ListProvider(std::shared_ptr<State> state) : state_(std::move(state)) {}

    // IRawElementProviderSimple
    STDMETHODIMP get_ProviderOptions(ProviderOptions *out) override {
        *out = ProviderOptions_ServerSideProvider;
        return S_OK;
    }
    STDMETHODIMP GetPatternProvider(PATTERNID id, IUnknown **out) override {
        *out = nullptr;
        if (id == UIA_SelectionPatternId) {
            *out = static_cast<ISelectionProvider *>(this);
            AddRef();
        }
        return S_OK;
    }
    STDMETHODIMP GetPropertyValue(PROPERTYID id, VARIANT *out) override {
        VariantInit(out);
        switch (id) {
        case UIA_ControlTypePropertyId:
            out->vt = VT_I4;
            out->lVal = UIA_ListControlTypeId;
            break;
        case UIA_NamePropertyId: {
            std::lock_guard lock(state_->mutex);
            out->vt = VT_BSTR;
            out->bstrVal = text(state_->name.empty() ? L"候補" : state_->name);
            break;
        }
        case UIA_AutomationIdPropertyId: // (as those of Microsoft's input methods)
            out->vt = VT_BSTR;
            out->bstrVal = text(L"IME_Candidate_Window");
            break;
        case UIA_IsControlElementPropertyId:
        case UIA_IsContentElementPropertyId:
            out->vt = VT_BOOL;
            out->boolVal = VARIANT_TRUE;
            break;
        default: break;
        }
        return S_OK;
    }
    STDMETHODIMP get_HostRawElementProvider(IRawElementProviderSimple **out) override {
        *out = nullptr;
        const HWND window = state_->here();
        return window ? Core::get().host(window, out) : UIA_E_ELEMENTNOTAVAILABLE;
    }

    // IRawElementProviderFragment
    STDMETHODIMP Navigate(NavigateDirection direction, IRawElementProviderFragment **out) override {
        *out = nullptr;
        const size_t size = state_->size();
        if (size > 0 && (direction == NavigateDirection_FirstChild || direction == NavigateDirection_LastChild)) {
            *out = new ItemProvider(state_, direction == NavigateDirection_FirstChild ? 0 : size - 1);
        }
        return S_OK;
    }
    STDMETHODIMP GetRuntimeId(SAFEARRAY **out) override {
        *out = nullptr; // (that of the window)
        return S_OK;
    }
    STDMETHODIMP get_BoundingRectangle(UiaRect *out) override {
        *out = UiaRect{};
        if (const HWND window = state_->here()) {
            RECT rc{};
            GetClientRect(window, &rc);
            *out = onScreen(window, rc);
        }
        return S_OK;
    }
    STDMETHODIMP GetEmbeddedFragmentRoots(SAFEARRAY **out) override {
        *out = nullptr;
        return S_OK;
    }
    STDMETHODIMP SetFocus() override { return S_OK; }
    STDMETHODIMP get_FragmentRoot(IRawElementProviderFragmentRoot **out) override {
        *out = this;
        AddRef();
        return S_OK;
    }

    // IRawElementProviderFragmentRoot
    STDMETHODIMP ElementProviderFromPoint(double x, double y, IRawElementProviderFragment **out) override {
        *out = nullptr;
        const HWND window = state_->here();
        for (size_t i = 0; window && i < state_->size(); ++i) {
            if (const auto item = state_->item(i)) {
                const UiaRect rc = onScreen(window, item->place);
                if (x >= rc.left && x < rc.left + rc.width && y >= rc.top && y < rc.top + rc.height) {
                    *out = new ItemProvider(state_, i);
                    break;
                }
            }
        }
        return S_OK;
    }
    STDMETHODIMP GetFocus(IRawElementProviderFragment **out) override {
        *out = nullptr;
        return S_OK;
    }

    // ISelectionProvider
    STDMETHODIMP GetSelection(SAFEARRAY **out) override {
        const auto selected = state_->selected();
        *out = SafeArrayCreateVector(VT_UNKNOWN, 0, selected ? 1 : 0);
        if (*out && selected) {
            LONG at = 0;
            auto *item = new ItemProvider(state_, *selected);
            SafeArrayPutElement(*out, &at, static_cast<IRawElementProviderSimple *>(item));
            item->Release();
        }
        return *out ? S_OK : E_OUTOFMEMORY;
    }
    STDMETHODIMP get_CanSelectMultiple(BOOL *out) override {
        *out = FALSE;
        return S_OK;
    }
    STDMETHODIMP get_IsSelectionRequired(BOOL *out) override {
        *out = FALSE;
        return S_OK;
    }

private:
    const std::shared_ptr<State> state_;
};

IRawElementProviderFragment *listOf(const std::shared_ptr<State> &state) {
    return static_cast<IRawElementProviderFragment *>(new ListProvider(state));
}

STDMETHODIMP ItemProvider::get_FragmentRoot(IRawElementProviderFragmentRoot **out) {
    *out = static_cast<IRawElementProviderFragmentRoot *>(new ListProvider(state_));
    return S_OK;
}

} // namespace

CandidateAccess::CandidateAccess() : state_(std::make_shared<State>()) {}

CandidateAccess::~CandidateAccess() { destroy(); }

void CandidateAccess::destroy() {
    std::lock_guard lock(state_->mutex);
    state_->window = nullptr; // (somebody may still hold what is in it)
    state_->visible = false;
}

void CandidateAccess::show(HWND window, std::wstring name, std::vector<Item> items) {
    bool opened = false, moved = false;
    std::optional<size_t> selected;
    {
        std::lock_guard lock(state_->mutex);
        auto isSame = [](const Item &a, const Item &b) { return a.name == b.name && a.selected == b.selected; };
        opened = !state_->visible;
        moved = opened || !std::equal(items.begin(), items.end(), state_->items.begin(),
                                      state_->items.end(), isSame);
        state_->window = window;
        state_->visible = true;
        state_->name = std::move(name);
        state_->items = std::move(items);
        for (size_t i = 0; i < state_->items.size(); ++i) {
            selected = state_->items[i].selected ? std::optional(i) : selected;
        }
    }
    if (!moved) {
        return;
    }
    // (For programs that know of events of windows only.)
    NotifyWinEvent(opened ? EVENT_OBJECT_IME_SHOW : EVENT_OBJECT_IME_CHANGE, window, OBJID_WINDOW, CHILDID_SELF);
    const Core &core = Core::get();
    if (!core.available() || !core.listening()) {
        return;
    }
    if (opened) {
        ComPtr<ListProvider> list;
        list.attach(new ListProvider(state_));
        core.raise(list.get(), UIA_MenuOpenedEventId);
    }
    if (selected) {
        ComPtr<ItemProvider> item;
        item.attach(new ItemProvider(state_, *selected));
        core.raise(item.get(), UIA_SelectionItem_ElementSelectedEventId);
    }
}

void CandidateAccess::hide() {
    HWND window = nullptr;
    {
        std::lock_guard lock(state_->mutex);
        if (!std::exchange(state_->visible, false)) {
            return;
        }
        window = state_->window;
    }
    NotifyWinEvent(EVENT_OBJECT_IME_HIDE, window, OBJID_WINDOW, CHILDID_SELF);
    const Core &core = Core::get();
    if (core.available() && core.listening()) {
        ComPtr<ListProvider> list;
        list.attach(new ListProvider(state_));
        core.raise(list.get(), UIA_MenuClosedEventId);
    }
}

bool CandidateAccess::answer(HWND window, WPARAM wParam, LPARAM lParam, LRESULT &result) {
    if (static_cast<LONG>(lParam) != static_cast<LONG>(UiaRootObjectId) || !Core::get().available()) {
        return false;
    }
    ComPtr<ListProvider> list;
    list.attach(new ListProvider(state_));
    result = Core::get().answer(window, wParam, lParam, list.get());
    return true;
}

} // namespace aster::win
