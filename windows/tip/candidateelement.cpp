#include "candidateelement.h"

#include "common.h"

#include <algorithm>
#include <utility>

namespace aster::win {

namespace {

// {8A6B2B51-6C2B-4C3E-9A41-0C8E6D0B7F35}
constexpr GUID kCandidatesGuid = {
    0x8a6b2b51, 0x6c2b, 0x4c3e, {0x9a, 0x41, 0x0c, 0x8e, 0x6d, 0x0b, 0x7f, 0x35}};

} // namespace

class CandidateElement::Element final : public ITfCandidateListUIElementBehavior {
public:
    Element(ITfThreadMgr *manager, const Actions &actions) : manager_(manager), actions_(actions) {}

    // Sets what there is, and which of it is new.
    void set(const SessionView &view, bool first) {
        std::vector<std::wstring> texts;
        for (const auto &candidate : view.candidates) {
            texts.push_back(widen(candidate.text));
        }
        const UINT size = static_cast<UINT>(std::max(view.pageSize, 1));
        const UINT selection = static_cast<UINT>(std::max(view.selected, 0));
        updated_ = first ? TF_CLUIE_DOCUMENTMGR : 0;
        updated_ |= texts.size() != texts_.size() ? TF_CLUIE_COUNT : 0;
        updated_ |= texts != texts_ ? TF_CLUIE_STRING | TF_CLUIE_PAGEINDEX : 0;
        updated_ |= size != pageSize_ ? TF_CLUIE_PAGEINDEX : 0;
        updated_ |= selection != selection_ || first ? TF_CLUIE_SELECTION : 0;
        updated_ |= selection / size != selection_ / pageSize_ || first ? TF_CLUIE_CURRENTPAGE : 0;
        texts_ = std::move(texts);
        pageSize_ = size;
        selection_ = selection;
    }
    void forget() { actions_ = {}; } // (the text service is gone)
    BOOL drawn = TRUE;               // by us

    // IUnknown
    STDMETHODIMP QueryInterface(REFIID riid, void **out) override {
        if (!out) {
            return E_INVALIDARG;
        }
        *out = nullptr;
        if (IsEqualIID(riid, IID_IUnknown) || IsEqualIID(riid, __uuidof(ITfUIElement)) ||
            IsEqualIID(riid, __uuidof(ITfCandidateListUIElement)) ||
            IsEqualIID(riid, __uuidof(ITfCandidateListUIElementBehavior))) {
            *out = static_cast<ITfCandidateListUIElementBehavior *>(this);
            AddRef();
            return S_OK;
        }
        return E_NOINTERFACE;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return static_cast<ULONG>(InterlockedIncrement(&references_)); }
    STDMETHODIMP_(ULONG) Release() override {
        const LONG left = InterlockedDecrement(&references_);
        if (left == 0) {
            delete this;
        }
        return static_cast<ULONG>(left);
    }

    // ITfUIElement
    STDMETHODIMP GetDescription(BSTR *out) override {
        if (!out) {
            return E_INVALIDARG;
        }
        *out = SysAllocString(L"Aster の候補");
        return *out ? S_OK : E_OUTOFMEMORY;
    }
    STDMETHODIMP GetGUID(GUID *out) override {
        if (!out) {
            return E_INVALIDARG;
        }
        *out = kCandidatesGuid;
        return S_OK;
    }
    STDMETHODIMP Show(BOOL show) override {
        drawn = show; // (from the next time they are shown)
        return S_OK;
    }
    STDMETHODIMP IsShown(BOOL *out) override {
        if (!out) {
            return E_INVALIDARG;
        }
        *out = drawn;
        return S_OK;
    }

    // ITfCandidateListUIElement
    STDMETHODIMP GetUpdatedFlags(DWORD *out) override {
        if (!out) {
            return E_INVALIDARG;
        }
        *out = updated_;
        return S_OK;
    }
    STDMETHODIMP GetDocumentMgr(ITfDocumentMgr **out) override {
        return out ? manager_->GetFocus(out) : E_INVALIDARG;
    }
    STDMETHODIMP GetCount(UINT *out) override { return give(out, static_cast<UINT>(texts_.size())); }
    STDMETHODIMP GetSelection(UINT *out) override { return give(out, selection_); }
    STDMETHODIMP GetString(UINT index, BSTR *out) override {
        if (!out || index >= texts_.size()) {
            return E_INVALIDARG;
        }
        *out = SysAllocStringLen(texts_[index].data(), static_cast<UINT>(texts_[index].size()));
        return *out ? S_OK : E_OUTOFMEMORY;
    }
    STDMETHODIMP GetPageIndex(UINT *indexes, UINT size, UINT *pages) override {
        if (!pages) {
            return E_INVALIDARG;
        }
        *pages = (static_cast<UINT>(texts_.size()) + pageSize_ - 1) / pageSize_;
        for (UINT page = 0; indexes && page < std::min(size, *pages); ++page) {
            indexes[page] = page * pageSize_;
        }
        return !indexes || size >= *pages ? S_OK : S_FALSE;
    }
    STDMETHODIMP SetPageIndex(UINT *, UINT) override { return S_OK; } // (the pages stay ours)
    STDMETHODIMP GetCurrentPage(UINT *out) override { return give(out, selection_ / pageSize_); }

    // ITfCandidateListUIElementBehavior
    STDMETHODIMP SetSelection(UINT index) override {
        if (index >= texts_.size()) {
            return E_INVALIDARG;
        }
        selection_ = index; // (it is taken by Finalize)
        return S_OK;
    }
    STDMETHODIMP Finalize() override {
        if (actions_.select) {
            actions_.select(static_cast<int>(selection_));
        }
        return S_OK;
    }
    STDMETHODIMP Abort() override {
        if (actions_.cancel) {
            actions_.cancel();
        }
        return S_OK;
    }

private:
    ~Element() = default;
    static HRESULT give(UINT *out, UINT value) {
        if (!out) {
            return E_INVALIDARG;
        }
        *out = value;
        return S_OK;
    }

    LONG references_ = 1;
    ComPtr<ITfThreadMgr> manager_;
    Actions actions_;
    std::vector<std::wstring> texts_;
    UINT selection_ = 0, pageSize_ = 1;
    DWORD updated_ = 0;
};

CandidateElement::CandidateElement(ITfThreadMgr *manager, Actions actions)
    : manager_(manager), actions_(std::move(actions)) {
    if (manager) {
        manager->QueryInterface(__uuidof(ITfUIElementMgr), elements_.putVoid());
    }
}

CandidateElement::~CandidateElement() {
    hide();
    if (element_) {
        element_->forget();
    }
}

bool CandidateElement::show(const SessionView &view) {
    if (!elements_) {
        return true;
    }
    if (view.candidates.empty()) { // (only a line that tells something)
        hide();
        return shown_;
    }
    const bool first = !begun_;
    if (!element_) {
        element_.attach(new Element(manager_.get(), actions_));
    }
    element_->set(view, first);
    if (first) {
        BOOL show = TRUE;
        if (FAILED(elements_->BeginUIElement(element_.get(), &show, &id_))) {
            return shown_ = true;
        }
        begun_ = true;
        element_->drawn = show;
    }
    elements_->UpdateUIElement(id_);
    return shown_ = element_->drawn != FALSE;
}

void CandidateElement::hide() {
    if (std::exchange(begun_, false)) {
        elements_->EndUIElement(id_);
    }
}

} // namespace aster::win
