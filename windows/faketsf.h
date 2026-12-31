#pragma once

// An imitation of TSF for aster-tip-fake-test, enough for the text service to run in: a
// thread manager, documents, contexts with a text, ranges, compositions and compartments.
// It notes what breaks the rules of TSF (a cookie that is not valid, a change without a
// lock for it). What Aster does not use is not there (E_NOTIMPL).

#include "common.h"
#include "tip/comptr.h"

#include "tsfcompat.h"
#include <inputscope.h>

#include <algorithm>
#include <cstring>
#include <deque>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace aster::win::fake {

inline int objects = 0;                 // that exist
inline std::vector<std::string> broken; // rules, since it was looked at last

inline void breaks(const std::string &what) {
    if (broken.size() < 20) {
        broken.push_back(what);
    }
}

template <class First, class... Rest>
class Com : public First, public Rest... {
public:
    Com() { ++objects; }
    STDMETHODIMP QueryInterface(REFIID riid, void **out) override {
        if (!out) {
            return E_INVALIDARG;
        }
        *out = nullptr;
        if (IsEqualIID(riid, IID_IUnknown) || IsEqualIID(riid, __uuidof(First))) {
            *out = static_cast<First *>(this);
        }
        (find<Rest>(riid, out), ...);
        if (!*out) {
            return E_NOINTERFACE;
        }
        AddRef();
        return S_OK;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return ++references_; }
    STDMETHODIMP_(ULONG) Release() override {
        const ULONG left = --references_;
        if (left == 0) {
            delete this;
        }
        return left;
    }
    ULONG references() const { return references_; }

protected:
    virtual ~Com() { --objects; }

private:
    template <class T>
    void find(REFIID riid, void **out) {
        if (!*out && IsEqualIID(riid, __uuidof(T))) {
            *out = static_cast<T *>(this);
        }
    }

    ULONG references_ = 1;
};

// Those who are told of something, by the cookies that they got.
template <class T>
class Sinks {
public:
    HRESULT add(IUnknown *of, DWORD *cookie) {
        ComPtr<T> sink;
        if (FAILED(of->QueryInterface(__uuidof(T), sink.putVoid()))) {
            return E_NOINTERFACE;
        }
        *cookie = ++last_;
        sinks_[last_] = sink;
        return S_OK;
    }
    HRESULT remove(DWORD cookie) { return sinks_.erase(cookie) ? S_OK : E_INVALIDARG; }
    std::vector<ComPtr<T>> all() const { // (one may go while they are told)
        std::vector<ComPtr<T>> found;
        for (const auto &[cookie, sink] : sinks_) {
            found.push_back(sink);
        }
        return found;
    }

private:
    static inline DWORD last_ = 100;
    std::map<DWORD, ComPtr<T>> sinks_;
};

struct GuidLess {
    bool operator()(const GUID &a, const GUID &b) const {
        return std::memcmp(&a, &b, sizeof(GUID)) < 0;
    }
};

class Compartment final : public Com<ITfCompartment, ITfSource> {
public:
    explicit Compartment(const GUID &guid) : guid_(guid) { VariantInit(&value_); }
    STDMETHODIMP SetValue(TfClientId, const VARIANT *value) override {
        VariantCopy(&value_, const_cast<VARIANT *>(value));
        for (const auto &sink : sinks_.all()) {
            sink->OnChange(guid_);
        }
        return S_OK;
    }
    STDMETHODIMP GetValue(VARIANT *value) override {
        VariantInit(value);
        VariantCopy(value, &value_);
        return value_.vt == VT_EMPTY ? S_FALSE : S_OK;
    }
    STDMETHODIMP AdviseSink(REFIID, IUnknown *of, DWORD *cookie) override {
        return sinks_.add(of, cookie);
    }
    STDMETHODIMP UnadviseSink(DWORD cookie) override { return sinks_.remove(cookie); }

private:
    ~Compartment() override { VariantClear(&value_); }
    GUID guid_;
    VARIANT value_;
    Sinks<ITfCompartmentEventSink> sinks_;
};

class Compartments final : public Com<ITfCompartmentMgr> {
public:
    STDMETHODIMP GetCompartment(REFGUID guid, ITfCompartment **out) override {
        auto &one = all_[guid];
        if (!one) {
            one.attach(new Compartment(guid));
        }
        *out = one.get();
        (*out)->AddRef();
        return S_OK;
    }
    STDMETHODIMP ClearCompartment(TfClientId, REFGUID guid) override {
        all_.erase(guid);
        return S_OK;
    }
    STDMETHODIMP EnumCompartments(IEnumGUID **) override { return E_NOTIMPL; }

    void set(const GUID &guid, LONG number) {
        VARIANT value;
        VariantInit(&value);
        value.vt = VT_I4;
        value.lVal = number;
        put(guid, value);
    }
    void setObject(const GUID &guid, IUnknown *object) {
        VARIANT value;
        VariantInit(&value);
        value.vt = VT_UNKNOWN;
        value.punkVal = object;
        put(guid, value);
    }
    LONG number(const GUID &guid) {
        ComPtr<ITfCompartment> one;
        GetCompartment(guid, one.put());
        VARIANT value;
        one->GetValue(&value);
        const LONG found = value.vt == VT_I4 ? value.lVal : 0;
        VariantClear(&value);
        return found;
    }

private:
    void put(const GUID &guid, const VARIANT &value) {
        ComPtr<ITfCompartment> one;
        GetCompartment(guid, one.put());
        one->SetValue(0, &value);
    }

    std::map<GUID, ComPtr<ITfCompartment>, GuidLess> all_;
};

class Context;

class Range final : public Com<ITfRange> {
public:
    // `grows`: what is put at its ends belongs to it (a composition).
    Range(Context *context, LONG start, LONG end, bool grows = false);
    LONG start, end;
    const bool grows;
    Context *context() const { return context_; }

    STDMETHODIMP GetText(TfEditCookie ec, DWORD flags, WCHAR *text, ULONG max,
                         ULONG *length) override;
    STDMETHODIMP SetText(TfEditCookie ec, DWORD flags, const WCHAR *text, LONG length) override;
    STDMETHODIMP ShiftStart(TfEditCookie ec, LONG by, LONG *moved, const TF_HALTCOND *) override;
    STDMETHODIMP ShiftEnd(TfEditCookie ec, LONG by, LONG *moved, const TF_HALTCOND *) override;
    STDMETHODIMP IsEmpty(TfEditCookie ec, BOOL *empty) override;
    STDMETHODIMP Collapse(TfEditCookie ec, TfAnchor to) override;
    STDMETHODIMP Clone(ITfRange **out) override {
        *out = new Range(context_, start, end);
        return S_OK;
    }
    STDMETHODIMP GetContext(ITfContext **out) override;

    STDMETHODIMP GetFormattedText(TfEditCookie, IDataObject **) override { return E_NOTIMPL; }
    STDMETHODIMP GetEmbedded(TfEditCookie, REFGUID, REFIID, IUnknown **) override {
        return E_NOTIMPL;
    }
    STDMETHODIMP InsertEmbedded(TfEditCookie, DWORD, IDataObject *) override { return E_NOTIMPL; }
    STDMETHODIMP ShiftStartToRange(TfEditCookie, ITfRange *, TfAnchor) override {
        return E_NOTIMPL;
    }
    STDMETHODIMP ShiftEndToRange(TfEditCookie, ITfRange *, TfAnchor) override { return E_NOTIMPL; }
    STDMETHODIMP ShiftStartRegion(TfEditCookie, TfShiftDir, BOOL *) override { return E_NOTIMPL; }
    STDMETHODIMP ShiftEndRegion(TfEditCookie, TfShiftDir, BOOL *) override { return E_NOTIMPL; }
    STDMETHODIMP IsEqualStart(TfEditCookie, ITfRange *, TfAnchor, BOOL *) override {
        return E_NOTIMPL;
    }
    STDMETHODIMP IsEqualEnd(TfEditCookie, ITfRange *, TfAnchor, BOOL *) override {
        return E_NOTIMPL;
    }
    STDMETHODIMP CompareStart(TfEditCookie, ITfRange *, TfAnchor, LONG *) override {
        return E_NOTIMPL;
    }
    STDMETHODIMP CompareEnd(TfEditCookie, ITfRange *, TfAnchor, LONG *) override {
        return E_NOTIMPL;
    }
    STDMETHODIMP AdjustForInsert(TfEditCookie, ULONG, BOOL *) override { return E_NOTIMPL; }
    STDMETHODIMP GetGravity(TfGravity *, TfGravity *) override { return E_NOTIMPL; }
    STDMETHODIMP SetGravity(TfEditCookie, TfGravity, TfGravity) override { return E_NOTIMPL; }

private:
    ~Range() override;
    Context *context_;
};

class Composition final : public Com<ITfComposition, ITfCompositionView> {
public:
    Composition(Context *context, LONG start, LONG end, ITfCompositionSink *to)
        : sink(to), context_(context) {
        range.attach(new Range(context, start, end, true));
    }
    ComPtr<Range> range;
    ComPtr<ITfCompositionSink> sink;
    bool ended = false;

    STDMETHODIMP GetRange(ITfRange **out) override { return range->Clone(out); }
    STDMETHODIMP EndComposition(TfEditCookie ec) override;
    STDMETHODIMP ShiftStart(TfEditCookie, ITfRange *) override { return E_NOTIMPL; }
    STDMETHODIMP ShiftEnd(TfEditCookie, ITfRange *) override { return E_NOTIMPL; }
    STDMETHODIMP GetOwnerClsid(CLSID *) override { return E_NOTIMPL; }

private:
    Context *context_; // (kept by the range)
};

class Context final : public Com<ITfContext, ITfInsertAtSelection, ITfContextComposition, ITfSource,
                                 ITfCompartmentMgr> {
public:
    explicit Context(ITfDocumentMgr *document, DWORD staticFlags = 0)
        : document_(document), staticFlags_(staticFlags) {
        compartments.attach(new Compartments);
    }

    // What the application has and does.
    std::wstring text;
    LONG selectionStart = 0, selectionEnd = 0;
    ComPtr<Composition> composition;
    ComPtr<Compartments> compartments;
    std::vector<InputScope> scopes;
    // When a composition begins, and with its text when it is over: that does not stay here.
    std::function<void()> onComposing;
    std::function<void(std::wstring)> onComposed;
    bool readOnly = false;
    // Whether it lets nobody at its text but while a key is handled: what is asked for at
    // once is refused, and the rest waits (runQueued).
    bool refuses = false, queues = false;
    bool inKey = false;

    void replace(LONG start, LONG end, const std::wstring &with, Range *by = nullptr);
    void select(LONG start, LONG end) {
        selectionStart = start;
        selectionEnd = end;
        changed_ = true;
    }
    // The application changed the text itself.
    void tell() { endEdit(); }
    // It ends the composition, and keeps the text.
    void terminate();
    // The field is no more.
    void close() {
        document_ = nullptr;
        onComposing = nullptr;
        onComposed = nullptr;
    }
    void runQueued() {
        while (!queued_.empty()) {
            runFirst(queued_);
        }
    }

    // Whether the cookie is good for this.
    bool allows(TfEditCookie ec, bool write, const char *what) const {
        if (ec == 0 || ec != cookie_) {
            breaks(std::string(what) + ": not the cookie of this context");
            return false;
        }
        if (write && !writes_) {
            breaks(std::string(what) + ": only for reading");
            return false;
        }
        return true;
    }

    // ITfContext
    STDMETHODIMP RequestEditSession(TfClientId, ITfEditSession *session, DWORD flags,
                                    HRESULT *result) override;
    STDMETHODIMP GetSelection(TfEditCookie ec, ULONG, ULONG, TF_SELECTION *out,
                              ULONG *fetched) override {
        *fetched = 0;
        if (!allows(ec, false, "GetSelection")) {
            return TF_E_NOLOCK;
        }
        out->range = new Range(this, selectionStart, selectionEnd);
        out->style.ase = TF_AE_END;
        out->style.fInterimChar = FALSE;
        *fetched = 1;
        return S_OK;
    }
    STDMETHODIMP SetSelection(TfEditCookie ec, ULONG, const TF_SELECTION *in) override {
        const auto *range = own(in->range, "SetSelection");
        if (!allows(ec, true, "SetSelection") || !range) {
            return TF_E_NOLOCK;
        }
        select(range->start, range->end);
        return S_OK;
    }
    STDMETHODIMP GetStatus(TF_STATUS *status) override {
        status->dwDynamicFlags = readOnly ? TF_SD_READONLY : 0;
        status->dwStaticFlags = staticFlags_;
        return S_OK;
    }
    STDMETHODIMP GetAppProperty(REFGUID, ITfReadOnlyProperty **out) override;
    STDMETHODIMP GetDocumentMgr(ITfDocumentMgr **out) override {
        *out = document_;
        if (document_) {
            document_->AddRef();
        }
        return document_ ? S_OK : TF_E_DISCONNECTED;
    }
    STDMETHODIMP InWriteSession(TfClientId, BOOL *writes) override {
        *writes = writes_;
        return S_OK;
    }
    STDMETHODIMP GetStart(TfEditCookie, ITfRange **) override { return E_NOTIMPL; }
    STDMETHODIMP GetEnd(TfEditCookie, ITfRange **) override { return E_NOTIMPL; }
    STDMETHODIMP GetActiveView(ITfContextView **) override { return E_NOTIMPL; }
    STDMETHODIMP EnumViews(IEnumTfContextViews **) override { return E_NOTIMPL; }
    STDMETHODIMP GetProperty(REFGUID, ITfProperty **) override { return E_NOTIMPL; }
    STDMETHODIMP TrackProperties(const GUID **, ULONG, const GUID **, ULONG,
                                 ITfReadOnlyProperty **) override {
        return E_NOTIMPL;
    }
    STDMETHODIMP EnumProperties(IEnumTfProperties **) override { return E_NOTIMPL; }
    STDMETHODIMP CreateRangeBackup(TfEditCookie, ITfRange *, ITfRangeBackup **) override {
        return E_NOTIMPL;
    }

    // ITfInsertAtSelection
    STDMETHODIMP InsertTextAtSelection(TfEditCookie ec, DWORD flags, const WCHAR *, LONG,
                                       ITfRange **out) override {
        if (flags != TF_IAS_QUERYONLY || !allows(ec, true, "InsertTextAtSelection")) {
            return E_NOTIMPL;
        }
        *out = new Range(this, selectionStart, selectionEnd);
        return S_OK;
    }
    STDMETHODIMP InsertEmbeddedAtSelection(TfEditCookie, DWORD, IDataObject *,
                                           ITfRange **) override {
        return E_NOTIMPL;
    }

    // ITfContextComposition
    STDMETHODIMP StartComposition(TfEditCookie ec, ITfRange *over, ITfCompositionSink *sink,
                                  ITfComposition **out) override {
        const auto *range = own(over, "StartComposition");
        if (!allows(ec, true, "StartComposition") || !range) {
            return TF_E_NOLOCK;
        }
        if (composition) {
            breaks("StartComposition: there is one already");
        }
        composition.attach(new Composition(this, range->start, range->end, sink));
        *out = composition.get();
        (*out)->AddRef();
        if (onComposing) {
            onComposing();
        }
        return S_OK;
    }
    STDMETHODIMP EnumCompositions(IEnumITfCompositionView **) override { return E_NOTIMPL; }
    STDMETHODIMP FindComposition(TfEditCookie, ITfRange *, IEnumITfCompositionView **) override {
        return E_NOTIMPL;
    }
    STDMETHODIMP TakeOwnership(TfEditCookie, ITfCompositionView *, ITfCompositionSink *,
                               ITfComposition **) override {
        return E_NOTIMPL;
    }

    // ITfSource
    STDMETHODIMP AdviseSink(REFIID riid, IUnknown *of, DWORD *cookie) override {
        return IsEqualIID(riid, __uuidof(ITfTextEditSink)) ? sinks_.add(of, cookie)
                                                           : E_NOINTERFACE;
    }
    STDMETHODIMP UnadviseSink(DWORD cookie) override { return sinks_.remove(cookie); }

    // ITfCompartmentMgr
    STDMETHODIMP GetCompartment(REFGUID guid, ITfCompartment **out) override {
        return compartments->GetCompartment(guid, out);
    }
    STDMETHODIMP ClearCompartment(TfClientId client, REFGUID guid) override {
        return compartments->ClearCompartment(client, guid);
    }
    STDMETHODIMP EnumCompartments(IEnumGUID **) override { return E_NOTIMPL; }

private:
    friend class Range;
    using Queue = std::deque<std::pair<ComPtr<ITfEditSession>, bool>>; // whether it writes

    // (Everything else would crash.)
    const Range *own(ITfRange *range, const char *what) const {
        const auto *one = static_cast<Range *>(range);
        if (one->context() != this) {
            breaks(std::string(what) + ": a range of another context");
            return nullptr;
        }
        return one;
    }
    HRESULT run(ITfEditSession *session, bool write);
    void runFirst(Queue &queue) {
        const auto [session, write] = queue.front();
        queue.pop_front();
        run(session.get(), write);
    }
    void endEdit();

    ITfDocumentMgr *document_;
    DWORD staticFlags_;
    TfEditCookie cookie_ = 0; // of the lock that is held
    bool writes_ = false;
    bool changed_ = false; // the text or the selection, since it was told
    std::set<Range *> ranges_;
    Queue queued_, afterLock_;
    Sinks<ITfTextEditSink> sinks_;
};

class Document final : public Com<ITfDocumentMgr, ITfCompartmentMgr> {
public:
    explicit Document(DWORD staticFlags = 0) {
        compartments.attach(new Compartments);
        context.attach(new Context(this, staticFlags));
    }
    ComPtr<Context> context;
    ComPtr<Compartments> compartments;
    void close() {
        context->close();
        context.reset();
    }

    STDMETHODIMP GetTop(ITfContext **out) override {
        *out = context.get();
        if (context) {
            context->AddRef();
        }
        return context ? S_OK : S_FALSE;
    }
    STDMETHODIMP GetBase(ITfContext **out) override { return GetTop(out); }
    STDMETHODIMP CreateContext(TfClientId, DWORD, IUnknown *, ITfContext **,
                               TfEditCookie *) override {
        return E_NOTIMPL;
    }
    STDMETHODIMP Push(ITfContext *) override { return E_NOTIMPL; }
    STDMETHODIMP Pop(DWORD) override { return E_NOTIMPL; }
    STDMETHODIMP EnumContexts(IEnumTfContexts **) override { return E_NOTIMPL; }

    STDMETHODIMP GetCompartment(REFGUID guid, ITfCompartment **out) override {
        return compartments->GetCompartment(guid, out);
    }
    STDMETHODIMP ClearCompartment(TfClientId client, REFGUID guid) override {
        return compartments->ClearCompartment(client, guid);
    }
    STDMETHODIMP EnumCompartments(IEnumGUID **) override { return E_NOTIMPL; }
};

// The kinds of text a field wants, as its property tells them.
class Scopes final : public Com<ITfReadOnlyProperty, ITfInputScope> {
public:
    explicit Scopes(Context *context) : context_(context) {}
    STDMETHODIMP GetValue(TfEditCookie ec, ITfRange *, VARIANT *value) override {
        VariantInit(value);
        if (!context_->allows(ec, false, "GetValue") || context_->scopes.empty()) {
            return S_FALSE;
        }
        value->vt = VT_UNKNOWN;
        value->punkVal = static_cast<ITfInputScope *>(this);
        AddRef();
        return S_OK;
    }
    STDMETHODIMP GetInputScopes(InputScope **out, UINT *count) override {
        const auto &scopes = context_->scopes;
        *count = static_cast<UINT>(scopes.size());
        *out = static_cast<InputScope *>(CoTaskMemAlloc(sizeof(InputScope) * scopes.size()));
        std::copy(scopes.begin(), scopes.end(), *out);
        return S_OK;
    }
    STDMETHODIMP GetType(GUID *) override { return E_NOTIMPL; }
    STDMETHODIMP EnumRanges(TfEditCookie, IEnumTfRanges **, ITfRange *) override {
        return E_NOTIMPL;
    }
    STDMETHODIMP GetContext(ITfContext **) override { return E_NOTIMPL; }
    STDMETHODIMP GetPhrase(BSTR **, UINT *) override { return E_NOTIMPL; }
    STDMETHODIMP GetRegularExpression(BSTR *) override { return E_NOTIMPL; }
    STDMETHODIMP GetSRGS(BSTR *) override { return E_NOTIMPL; }
    STDMETHODIMP GetXML(BSTR *) override { return E_NOTIMPL; }

private:
    Context *context_;
};

class ThreadMgr final : public Com<ITfThreadMgr, ITfSource, ITfKeystrokeMgr, ITfCompartmentMgr,
                                   ITfSourceSingle, ITfUIElementMgr> {
public:
    // Of an application that draws the candidates itself (or not), as it sees them.
    bool drawsCandidates = false;
    ComPtr<ITfUIElement> element;
    int begun = 0, updated = 0, ended = 0;

    // ITfUIElementMgr
    STDMETHODIMP BeginUIElement(ITfUIElement *of, BOOL *show, DWORD *id) override {
        if (element) {
            breaks("a list of candidates while there is one");
        }
        element = ComPtr<ITfUIElement>(of);
        *show = !drawsCandidates;
        *id = static_cast<DWORD>(100 + ++begun);
        return S_OK;
    }
    STDMETHODIMP UpdateUIElement(DWORD id) override {
        if (!element || id != static_cast<DWORD>(100 + begun)) {
            breaks("another list of candidates");
        }
        ++updated;
        return S_OK;
    }
    STDMETHODIMP EndUIElement(DWORD id) override {
        if (!element || id != static_cast<DWORD>(100 + begun)) {
            breaks("the end of another list of candidates");
        }
        element.reset();
        ++ended;
        return S_OK;
    }
    STDMETHODIMP GetUIElement(DWORD, ITfUIElement **) override { return E_NOTIMPL; }
    STDMETHODIMP EnumUIElements(IEnumTfUIElements **) override { return E_NOTIMPL; }

    ThreadMgr() {
        compartments.attach(new Compartments);
        global_.attach(new Compartments);
    }
    ComPtr<Compartments> compartments;
    ComPtr<ITfFunctionProvider> provider;
    ComPtr<ITfKeyEventSink> keys;
    std::map<GUID, TF_PRESERVEDKEY, GuidLess> preserved;

    // ITfThreadMgr
    STDMETHODIMP GetFocus(ITfDocumentMgr **out) override {
        *out = focus_.get();
        if (focus_) {
            focus_->AddRef();
        }
        return focus_ ? S_OK : S_FALSE;
    }
    STDMETHODIMP SetFocus(ITfDocumentMgr *to) override {
        const ComPtr<ITfDocumentMgr> before = std::exchange(focus_, ComPtr<ITfDocumentMgr>(to));
        for (const auto &sink : sinks_.all()) {
            sink->OnSetFocus(to, before.get());
        }
        return S_OK;
    }
    STDMETHODIMP IsThreadFocus(BOOL *is) override {
        *is = TRUE;
        return S_OK;
    }
    STDMETHODIMP GetFunctionProvider(REFCLSID, ITfFunctionProvider **out) override {
        *out = provider.get();
        if (provider) {
            provider->AddRef();
        }
        return provider ? S_OK : E_INVALIDARG;
    }
    STDMETHODIMP GetGlobalCompartment(ITfCompartmentMgr **out) override {
        *out = global_.get();
        global_->AddRef();
        return S_OK;
    }
    STDMETHODIMP Activate(TfClientId *) override { return E_NOTIMPL; }
    STDMETHODIMP Deactivate() override { return E_NOTIMPL; }
    STDMETHODIMP CreateDocumentMgr(ITfDocumentMgr **) override { return E_NOTIMPL; }
    STDMETHODIMP EnumDocumentMgrs(IEnumTfDocumentMgrs **) override { return E_NOTIMPL; }
    STDMETHODIMP AssociateFocus(HWND, ITfDocumentMgr *, ITfDocumentMgr **) override {
        return E_NOTIMPL;
    }
    STDMETHODIMP EnumFunctionProviders(IEnumTfFunctionProviders **) override { return E_NOTIMPL; }

    // ITfSource, ITfSourceSingle
    STDMETHODIMP AdviseSink(REFIID riid, IUnknown *of, DWORD *cookie) override {
        return IsEqualIID(riid, __uuidof(ITfThreadMgrEventSink)) ? sinks_.add(of, cookie)
                                                                 : E_NOINTERFACE;
    }
    STDMETHODIMP UnadviseSink(DWORD cookie) override { return sinks_.remove(cookie); }
    STDMETHODIMP AdviseSingleSink(TfClientId, REFIID riid, IUnknown *of) override {
        return IsEqualIID(riid, __uuidof(ITfFunctionProvider))
                   ? of->QueryInterface(riid, provider.putVoid())
                   : E_NOINTERFACE;
    }
    STDMETHODIMP UnadviseSingleSink(TfClientId, REFIID) override {
        provider.reset();
        return S_OK;
    }

    // ITfKeystrokeMgr
    STDMETHODIMP AdviseKeyEventSink(TfClientId, ITfKeyEventSink *sink, BOOL) override {
        keys = ComPtr<ITfKeyEventSink>(sink);
        return S_OK;
    }
    STDMETHODIMP UnadviseKeyEventSink(TfClientId) override {
        keys.reset();
        return S_OK;
    }
    STDMETHODIMP PreserveKey(TfClientId, REFGUID guid, const TF_PRESERVEDKEY *key, const WCHAR *,
                             ULONG) override {
        preserved[guid] = *key;
        return S_OK;
    }
    STDMETHODIMP UnpreserveKey(REFGUID guid, const TF_PRESERVEDKEY *) override {
        return preserved.erase(guid) ? S_OK : E_INVALIDARG;
    }
    STDMETHODIMP GetForeground(CLSID *) override { return E_NOTIMPL; }
    STDMETHODIMP TestKeyDown(WPARAM, LPARAM, BOOL *) override { return E_NOTIMPL; }
    STDMETHODIMP TestKeyUp(WPARAM, LPARAM, BOOL *) override { return E_NOTIMPL; }
    STDMETHODIMP KeyDown(WPARAM, LPARAM, BOOL *) override { return E_NOTIMPL; }
    STDMETHODIMP KeyUp(WPARAM, LPARAM, BOOL *) override { return E_NOTIMPL; }
    STDMETHODIMP GetPreservedKey(ITfContext *, const TF_PRESERVEDKEY *, GUID *) override {
        return E_NOTIMPL;
    }
    STDMETHODIMP IsPreservedKey(REFGUID, const TF_PRESERVEDKEY *, BOOL *) override {
        return E_NOTIMPL;
    }
    STDMETHODIMP SetPreservedKeyDescription(REFGUID, const WCHAR *, ULONG) override {
        return E_NOTIMPL;
    }
    STDMETHODIMP GetPreservedKeyDescription(REFGUID, BSTR *) override { return E_NOTIMPL; }
    STDMETHODIMP SimulatePreservedKey(ITfContext *, REFGUID, BOOL *) override { return E_NOTIMPL; }

    // ITfCompartmentMgr
    STDMETHODIMP GetCompartment(REFGUID guid, ITfCompartment **out) override {
        return compartments->GetCompartment(guid, out);
    }
    STDMETHODIMP ClearCompartment(TfClientId client, REFGUID guid) override {
        return compartments->ClearCompartment(client, guid);
    }
    STDMETHODIMP EnumCompartments(IEnumGUID **) override { return E_NOTIMPL; }

private:
    ComPtr<ITfDocumentMgr> focus_;
    ComPtr<Compartments> global_;
    Sinks<ITfThreadMgrEventSink> sinks_;
};

// ---------------------------------------------------------------------------

inline Range::Range(Context *context, LONG s, LONG e, bool grow)
    : start(s), end(e), grows(grow), context_(context) {
    context_->AddRef();
    context_->ranges_.insert(this);
}

inline Range::~Range() {
    context_->ranges_.erase(this);
    context_->Release();
}

inline STDMETHODIMP Range::GetText(TfEditCookie ec, DWORD, WCHAR *text, ULONG max, ULONG *length) {
    if (!context_->allows(ec, false, "GetText")) {
        return TF_E_NOLOCK;
    }
    *length = std::min(max, static_cast<ULONG>(end - start));
    std::copy_n(context_->text.data() + start, *length, text);
    return S_OK;
}

inline STDMETHODIMP Range::SetText(TfEditCookie ec, DWORD, const WCHAR *text, LONG length) {
    if (!context_->allows(ec, true, "SetText")) {
        return TF_E_NOLOCK;
    }
    context_->replace(start, end, std::wstring(text, static_cast<size_t>(length)), this);
    return S_OK;
}

inline STDMETHODIMP Range::ShiftStart(TfEditCookie ec, LONG by, LONG *moved, const TF_HALTCOND *) {
    if (!context_->allows(ec, false, "ShiftStart")) {
        return TF_E_NOLOCK;
    }
    const LONG to = std::clamp(start + by, LONG{0}, static_cast<LONG>(context_->text.size()));
    *moved = to - start;
    start = to;
    end = std::max(start, end);
    return S_OK;
}

inline STDMETHODIMP Range::ShiftEnd(TfEditCookie ec, LONG by, LONG *moved, const TF_HALTCOND *) {
    if (!context_->allows(ec, false, "ShiftEnd")) {
        return TF_E_NOLOCK;
    }
    const LONG to = std::clamp(end + by, LONG{0}, static_cast<LONG>(context_->text.size()));
    *moved = to - end;
    end = to;
    start = std::min(start, end);
    return S_OK;
}

inline STDMETHODIMP Range::IsEmpty(TfEditCookie ec, BOOL *empty) {
    if (!context_->allows(ec, false, "IsEmpty")) {
        return TF_E_NOLOCK;
    }
    *empty = start == end;
    return S_OK;
}

inline STDMETHODIMP Range::Collapse(TfEditCookie ec, TfAnchor to) {
    if (!context_->allows(ec, false, "Collapse")) {
        return TF_E_NOLOCK;
    }
    (to == TF_ANCHOR_START ? end : start) = to == TF_ANCHOR_START ? start : end;
    return S_OK;
}

inline STDMETHODIMP Range::GetContext(ITfContext **out) {
    *out = context_;
    context_->AddRef();
    return S_OK;
}

inline STDMETHODIMP Composition::EndComposition(TfEditCookie ec) {
    if (!context_->allows(ec, true, "EndComposition")) {
        return TF_E_NOLOCK;
    }
    if (ended) {
        breaks("EndComposition: it was over");
        return E_UNEXPECTED;
    }
    const ComPtr<Composition> self(this);
    ended = true;
    context_->composition.reset();
    if (context_->onComposed) {
        const auto length = static_cast<size_t>(range->end - range->start);
        const std::wstring text =
            context_->text.substr(static_cast<size_t>(range->start), length);
        context_->replace(range->start, range->end, L"");
        context_->onComposed(text);
    }
    return S_OK;
}

// Puts `with` in the place of [start, end). The ranges (`by` is that place) and the
// selection stay where they were in the text.
inline void Context::replace(LONG start, LONG end, const std::wstring &with, Range *by) {
    text.replace(static_cast<size_t>(start), static_cast<size_t>(end - start), with);
    const LONG length = static_cast<LONG>(with.size()), change = length - (end - start);
    for (Range *range : ranges_) {
        if (range == by) {
            range->end = start + length;
            continue;
        }
        const bool grows = range->grows;
        const LONG from = range->start, to = range->end;
        range->start = from <= start ? from : from >= end ? from + change : start;
        range->end = to < start || (to == start && !grows) ? to
                     : to >= end                           ? to + change
                                                           : start + length;
        range->end = std::max(range->start, range->end);
    }
    auto moved = [&](LONG at) {
        return at <= start && start != end ? at : at >= end ? at + change : start + length;
    };
    selectionStart = selectionStart <= start ? selectionStart : moved(selectionStart);
    selectionEnd = std::max(selectionStart, moved(selectionEnd));
    changed_ = true;
}

inline STDMETHODIMP Context::RequestEditSession(TfClientId, ITfEditSession *session, DWORD flags,
                                                HRESULT *result) {
    const bool write = (flags & TF_ES_READWRITE) == TF_ES_READWRITE;
    const bool now = (flags & TF_ES_SYNC) != 0;
    if (write && readOnly) {
        *result = TS_E_READONLY;
        return S_OK;
    }
    const bool locked = cookie_ != 0 && write && !writes_; // (only for reading)
    if (locked || (!inKey && (now ? refuses : queues))) {
        if (!now) {
            (locked ? afterLock_ : queued_).emplace_back(session, write);
        }
        *result = now ? TF_E_SYNCHRONOUS : TF_S_ASYNC;
        return S_OK;
    }
    *result = run(session, write);
    return S_OK;
}

inline HRESULT Context::run(ITfEditSession *session, bool write) {
    static TfEditCookie last = 1000;
    const ComPtr<ITfContext> self(this);
    const ComPtr<ITfEditSession> kept(session);
    const TfEditCookie outer = std::exchange(cookie_, ++last);
    const bool outerWrites = std::exchange(writes_, write);
    const HRESULT result = session->DoEditSession(cookie_);
    cookie_ = outer;
    writes_ = outerWrites;
    if (outer == 0) {
        endEdit();
    }
    return result;
}

// Tells what changed, and goes on with what waited for the lock.
inline void Context::endEdit() {
    struct Record final : public Com<ITfEditRecord> {
        STDMETHODIMP GetSelectionStatus(BOOL *changed) override {
            *changed = TRUE;
            return S_OK;
        }
        STDMETHODIMP GetTextAndPropertyUpdates(DWORD, const GUID **, ULONG,
                                               IEnumTfRanges **) override {
            return E_NOTIMPL;
        }
    };
    if (!std::exchange(changed_, false)) {
        return;
    }
    const ComPtr<ITfContext> self(this);
    ComPtr<Record> record;
    record.attach(new Record);
    const TfEditCookie reading = 1;
    cookie_ = reading;
    for (const auto &sink : sinks_.all()) {
        sink->OnEndEdit(this, reading, record.get());
    }
    cookie_ = 0;
    while (!afterLock_.empty()) {
        runFirst(afterLock_);
    }
}

inline void Context::terminate() {
    if (!composition) {
        return;
    }
    const ComPtr<Composition> one = std::exchange(composition, nullptr);
    one->ended = true;
    const TfEditCookie writing = 2;
    cookie_ = writing;
    writes_ = true;
    one->sink->OnCompositionTerminated(writing, one.get());
    cookie_ = 0;
    writes_ = false;
    endEdit();
}

inline STDMETHODIMP Context::GetAppProperty(REFGUID, ITfReadOnlyProperty **out) {
    *out = new Scopes(this);
    return S_OK;
}

} // namespace aster::win::fake
