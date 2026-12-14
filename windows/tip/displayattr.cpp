#include "displayattr.h"

#include "common.h"
#include "dll.h"

#include <algorithm>
#include <new>

namespace aster::win {

namespace {

class DisplayAttributeInfo final : public ITfDisplayAttributeInfo {
public:
    explicit DisplayAttributeInfo(AttrKind kind) : kind_(kind) { dllAddRef(); }
    ~DisplayAttributeInfo() { dllRelease(); }

    STDMETHODIMP QueryInterface(REFIID riid, void **ppv) override {
        if (!ppv) {
            return E_INVALIDARG;
        }
        if (IsEqualIID(riid, IID_IUnknown) || IsEqualIID(riid, __uuidof(ITfDisplayAttributeInfo))) {
            *ppv = static_cast<ITfDisplayAttributeInfo *>(this);
            AddRef();
            return S_OK;
        }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return ++refs_; }
    STDMETHODIMP_(ULONG) Release() override {
        const ULONG n = --refs_;
        if (n == 0) {
            delete this;
        }
        return n;
    }

    STDMETHODIMP GetGUID(GUID *guid) override {
        if (!guid) {
            return E_INVALIDARG;
        }
        *guid = attributeGuid(kind_);
        return S_OK;
    }
    STDMETHODIMP GetDescription(BSTR *description) override {
        if (!description) {
            return E_INVALIDARG;
        }
        *description = SysAllocString(kind_ == AttrKind::Input ? L"Aster: input"
                                                                : L"Aster: converted");
        return *description ? S_OK : E_OUTOFMEMORY;
    }
    STDMETHODIMP GetAttributeInfo(TF_DISPLAYATTRIBUTE *attribute) override {
        if (!attribute) {
            return E_INVALIDARG;
        }
        *attribute = {};
        attribute->crText.type = TF_CT_NONE;
        attribute->crBk.type = TF_CT_NONE;
        attribute->crLine.type = TF_CT_NONE;
        if (kind_ == AttrKind::Input) {
            attribute->lsStyle = TF_LS_DOT;
            attribute->fBoldLine = FALSE;
            attribute->bAttr = TF_ATTR_INPUT;
        } else {
            attribute->lsStyle = TF_LS_SOLID;
            attribute->fBoldLine = TRUE;
            attribute->bAttr = TF_ATTR_TARGET_CONVERTED;
        }
        return S_OK;
    }
    STDMETHODIMP SetAttributeInfo(const TF_DISPLAYATTRIBUTE *) override { return E_NOTIMPL; }
    STDMETHODIMP Reset() override { return S_OK; }

private:
    ULONG refs_ = 1;
    AttrKind kind_;
};

class DisplayAttributeEnum final : public IEnumTfDisplayAttributeInfo {
public:
    DisplayAttributeEnum() { dllAddRef(); }
    ~DisplayAttributeEnum() { dllRelease(); }

    STDMETHODIMP QueryInterface(REFIID riid, void **ppv) override {
        if (!ppv) {
            return E_INVALIDARG;
        }
        if (IsEqualIID(riid, IID_IUnknown) ||
            IsEqualIID(riid, __uuidof(IEnumTfDisplayAttributeInfo))) {
            *ppv = static_cast<IEnumTfDisplayAttributeInfo *>(this);
            AddRef();
            return S_OK;
        }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return ++refs_; }
    STDMETHODIMP_(ULONG) Release() override {
        const ULONG n = --refs_;
        if (n == 0) {
            delete this;
        }
        return n;
    }

    STDMETHODIMP Clone(IEnumTfDisplayAttributeInfo **out) override {
        if (!out) {
            return E_INVALIDARG;
        }
        auto *clone = new (std::nothrow) DisplayAttributeEnum();
        if (!clone) {
            return E_OUTOFMEMORY;
        }
        clone->index_ = index_;
        *out = clone;
        return S_OK;
    }
    STDMETHODIMP Next(ULONG count, ITfDisplayAttributeInfo **infos, ULONG *fetched) override {
        if (!infos) {
            return E_INVALIDARG;
        }
        ULONG n = 0;
        while (n < count && index_ < 2) {
            createDisplayAttributeInfo(index_ == 0 ? AttrKind::Input : AttrKind::Converted,
                                       &infos[n]);
            ++n;
            ++index_;
        }
        if (fetched) {
            *fetched = n;
        }
        return n == count ? S_OK : S_FALSE;
    }
    STDMETHODIMP Reset() override {
        index_ = 0;
        return S_OK;
    }
    STDMETHODIMP Skip(ULONG count) override {
        const ULONG skipped = std::min<ULONG>(count, 2 - index_);
        index_ += skipped;
        return skipped == count ? S_OK : S_FALSE;
    }

private:
    ULONG refs_ = 1;
    ULONG index_ = 0;
};

} // namespace

const GUID &attributeGuid(AttrKind kind) {
    return kind == AttrKind::Input ? kAttrInput : kAttrConverted;
}

HRESULT createDisplayAttributeInfo(AttrKind kind, ITfDisplayAttributeInfo **out) {
    if (!out) {
        return E_INVALIDARG;
    }
    *out = new (std::nothrow) DisplayAttributeInfo(kind);
    return *out ? S_OK : E_OUTOFMEMORY;
}

HRESULT createDisplayAttributeEnum(IEnumTfDisplayAttributeInfo **out) {
    if (!out) {
        return E_INVALIDARG;
    }
    *out = new (std::nothrow) DisplayAttributeEnum();
    return *out ? S_OK : E_OUTOFMEMORY;
}

} // namespace aster::win
