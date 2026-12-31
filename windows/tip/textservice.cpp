#include "textservice.h"

#include "apps.h"
#include "common.h"
#include "displayattr.h"
#include "dll.h"
#include "langbar.h"
#include "numberstyle.h"
#include "ownnotation.h"
#include "utf8.h"

#include <inputscope.h>

#include <algorithm>
#include <cstdio>
#include <functional>
#include <iterator>
#include <new>

namespace aster::win {

namespace {

constexpr UINT kResultMessage = WM_APP + 1;
constexpr UINT kActivatedMessage = WM_APP + 2;
constexpr UINT kArrivedMessage = WM_APP + 3; // an old field may have got what was committed
constexpr UINT kCaretMessage = WM_APP + 4;   // the caret of an old field may have moved
constexpr wchar_t kMessageClass[] = L"AsterMessageWindow";
constexpr LONG kContextLength = 40;
constexpr UINT_PTR kNoticeTimer = 1;
constexpr UINT kNoticeMs = 2500;
constexpr UINT kModeMs = 1000;
constexpr UINT_PTR kReturnTimer = 2; // (it comes at once, if it does)
constexpr UINT kReturnMs = 300;
constexpr UINT kEraseMs = 2000; // (what is composed next must not get them)
constexpr UINT_PTR kHeldTimer = 3; // looks whether Alt is still held
constexpr UINT kHeldMs = 15;
constexpr ULONGLONG kMaxHeldMs = 2000;
constexpr int kLooksAtOnce = 10; // whether it has: after the messages there are by then
constexpr UINT_PTR kArrivedTimer = 4; // and after that from time to time
constexpr UINT kArrivedMs = 10;
constexpr ULONGLONG kMaxArrivingMs = 500; // (it never does if it only takes digits, say)
constexpr ULONGLONG kReadingMs = 700; // an application waits for the reading of a text

// Conversion mode reported to the system while the input method is on
// (hiragana, full width, romaji input) and off.
constexpr LONG kModeNative = 0x0001 | 0x0008 | 0x0010;
constexpr LONG kModeAlphanumeric = 0x0000;

class EditSession final : public ITfEditSession {
public:
    explicit EditSession(std::function<HRESULT(TfEditCookie)> body) : body_(std::move(body)) {
        dllAddRef();
    }

    STDMETHODIMP QueryInterface(REFIID riid, void **ppv) override {
        if (!ppv) {
            return E_INVALIDARG;
        }
        if (IsEqualIID(riid, IID_IUnknown) || IsEqualIID(riid, __uuidof(ITfEditSession))) {
            *ppv = static_cast<ITfEditSession *>(this);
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
    STDMETHODIMP DoEditSession(TfEditCookie ec) override { return body_(ec); }

private:
    ~EditSession() { dllRelease(); }
    ULONG refs_ = 1;
    std::function<HRESULT(TfEditCookie)> body_;
};

class Variant {
public:
    Variant() { VariantInit(&value_); }
    ~Variant() { VariantClear(&value_); }
    Variant(const Variant &) = delete;
    Variant &operator=(const Variant &) = delete;
    VARIANT *operator&() { return &value_; }
    const VARIANT *operator->() const { return &value_; }

private:
    VARIANT value_;
};

// Reads a compartment of a document or a context.
template <class T>
bool readCompartment(const ComPtr<T> &of, const GUID &guid, Variant &value) {
    ComPtr<ITfCompartmentMgr> manager;
    ComPtr<ITfCompartment> compartment;
    return SUCCEEDED(of.as(manager)) &&
           SUCCEEDED(manager->GetCompartment(guid, compartment.put())) && compartment &&
           SUCCEEDED(compartment->GetValue(&value));
}

// Whether it is a number with one of these bits.
template <class T>
bool hasBits(const ComPtr<T> &of, const GUID &guid, LONG bits) {
    Variant value;
    return readCompartment(of, guid, value) && value->vt == VT_I4 && (value->lVal & bits) != 0;
}

LONG utf16Length(const std::string &utf8) { return static_cast<LONG>(widen(utf8).size()); }

bool keyDown(const BYTE *state, int vk) { return (state[vk] & 0x80) != 0; }

bool heldNow(int vk) { return (GetAsyncKeyState(vk) & 0x8000) != 0; }

bool inRichEdit() {
    wchar_t name[64] = {}; // (RichEdit50W, WindowsForms10.RichEdit20W..., ...)
    GetClassNameW(GetFocus(), name, 64);
    CharLowerW(name);
    return std::wstring_view(name).find(L"richedit") != std::wstring_view::npos;
}

} // namespace

// The platform side of the session: queues edits for the next edit session.
class TextService::Host final : public SessionHost {
public:
    explicit Host(TextService *service) : service_(service) {}

    // (What is done to the text is left of what is typed next, already before
    // it is in the document: see surroundingText.)
    void commit(const std::string &text) override { commitAround(text, {}); }
    void update(const SessionView &view) override {
        Op op;
        op.view = view;
        service_->ops_.push_back(std::move(op));
    }
    void commitAround(const std::string &left, const std::string &right) override {
        Op op;
        op.commit = true;
        op.text = left;
        op.right = right;
        service_->ops_.push_back(std::move(op));
        if (auto &before = service_->leftContext_) {
            *before += left;
        }
        service_->rightContext_.insert(0, right);
    }
    void moveRight() override {
        Op op;
        op.moveRight = true;
        service_->ops_.push_back(std::move(op));
        auto &before = service_->leftContext_;
        if (auto after = toU32(service_->rightContext_); before && !after.empty()) {
            *before += toU8(after.substr(0, 1));
            service_->rightContext_ = toU8(after.substr(1));
        }
    }
    void forwardKey(const Key &key) override { press(key, 1); }
    bool terminal() const override { return service_->terminal_; }
    bool backspace(size_t count) override {
        flush(); // (what was composed is gone before they come)
        Key key = Key::special(Key::Sym::BackSpace);
        key.native = VK_BACK;
        key.nativeState = MapVirtualKeyW(VK_BACK, MAPVK_VK_TO_VSC) << 16;
        if (!press(key, count)) {
            return false;
        }
        service_->erasing_ = true;
        SetTimer(service_->messageWindow_, kReturnTimer, kEraseMs, nullptr);
        return true;
    }
    // BackSpaces follow. Alt cannot be let go of for them (see pressAgain), and
    // with it they are something else.
    void settle(const std::string & /*selected*/, std::function<void(bool)> then) override {
        unsettle();
        if (!service_->terminal_ || !service_->messageWindow_ || !altHeld()) {
            then(true);
            return;
        }
        service_->settled_ = std::move(then);
        service_->settleUntil_ = GetTickCount64() + kMaxHeldMs;
        SetTimer(service_->messageWindow_, kHeldTimer, kHeldMs, nullptr);
    }
    void unsettle() override { service_->settled_ = nullptr; }
    static bool altHeld() { return heldNow(VK_MENU) || heldNow(VK_LWIN) || heldNow(VK_RWIN); }
    bool pressing() const override { return service_->returning_.has_value(); }
    bool arriving() const override { return service_->arriving(); }
    void flush() override { service_->requestEdit(); }
    bool escapeTurnsOff() const override { return service_->escapeOff_; }
    bool takesCommands() const override { return service_->takesCommands_; }
    std::optional<std::string> surroundingText() override {
        service_->readAround();
        return service_->leftContext_;
    }
    std::string textAfterCaret() override {
        service_->readAround();
        return service_->rightContext_;
    }
    // (The caret of an old field goes behind all that is committed.)
    bool movesCaret() const override {
        const auto &context = service_->focusContext_;
        return service_->textContext(context.get()) == context;
    }
    bool canReplace() override { return static_cast<bool>(textContext()); }
    bool sensitive() const override { return service_->sensitive_; }
    std::optional<std::string> profile() const override { return service_->appProfile_; }
    std::string program() const override { return service_->program_; }
    void notify(const std::string &text) override {
        Op op;
        op.notice = true;
        op.view.aux = text; // without a composition: next to the caret, for a while
        service_->ops_.push_back(std::move(op));
        if (service_->messageWindow_) {
            SetTimer(service_->messageWindow_, kNoticeTimer, kNoticeMs, nullptr);
        }
    }
    bool editWord(const std::string &reading, const std::string &stored) override {
        return service_->openSettings(L"--edit-word " + widen(toHex(reading)) + L" " +
                                      widen(toHex(stored)));
    }
    bool openSettings() override { return service_->openSettings(); }
    bool openHandwriting() override { return service_->openSettings(L"--handwriting"); }
    std::string clipboardText() override { return narrow(win::clipboardText()); }
    bool canTranslate() override {
        return GetFileAttributesW(translatorPath().c_str()) != INVALID_FILE_ATTRIBUTES;
    }
    bool learningPaused() const override { return service_->learningPaused(); }
    bool checksBeforeSend() const override { return service_->checksBeforeSend_; }
    bool learningDisabled() const override { return service_->learningDisabled_; }
    std::optional<std::string> textBeforeCaret(size_t length) override {
        std::optional<std::string> before;
        if (service_->terminal_) { // (it has none that could be changed)
            return before;
        }
        if (service_->arriving()) { // (as it is about to be)
            if (const auto &left = service_->leftContext_) {
                const auto text = toU32(narrow(withLineFeeds(widen(*left))));
                before = toU8(text.substr(text.size() - std::min(text.size(), length)));
            }
            return before;
        }
        service_->readNow([&](TfEditCookie ec, ITfContext *context) {
            TF_SELECTION selection{};
            ULONG fetched = 0;
            if (FAILED(context->GetSelection(ec, TF_DEFAULT_SELECTION, 1, &selection, &fetched)) ||
                fetched != 1) {
                return;
            }
            ComPtr<ITfRange> range;
            range.attach(selection.range);
            BOOL empty = FALSE;
            if (FAILED(range->IsEmpty(ec, &empty)) || !empty) {
                return; // something is selected
            }
            // UTF-16 units: a character may be two.
            const LONG units = static_cast<LONG>(length * 2);
            LONG moved = 0;
            std::wstring buffer(static_cast<size_t>(units), L'\0');
            ULONG read = 0;
            if (SUCCEEDED(range->ShiftStart(ec, -units, &moved, nullptr)) &&
                SUCCEEDED(range->GetText(ec, 0, buffer.data(), static_cast<ULONG>(units), &read))) {
                buffer.resize(read);
                if (!buffer.empty() && buffer[0] >= 0xDC00 && buffer[0] < 0xE000) {
                    buffer.erase(0, 1); // half a character
                }
                service_->noteLineBreak(buffer);
                const auto text = toU32(narrow(withLineFeeds(buffer)));
                before = toU8(text.substr(text.size() - std::min(text.size(), length)));
            }
        });
        return before;
    }
    void deleteBeforeCaret(const std::string &text) override {
        Op op;
        op.erase = true;
        op.text = text;
        service_->ops_.push_back(std::move(op));
        // The context of the conversion that follows.
        if (auto &left = service_->leftContext_; left && left->size() >= text.size() &&
                                                 left->compare(left->size() - text.size(),
                                                               text.size(), text) == 0) {
            left->resize(left->size() - text.size());
        }
    }
    void deleteAround(const std::string &left, const std::string &right) override {
        deleteBeforeCaret(left);
        service_->ops_.back().right = right;
        if (auto &after = service_->rightContext_; after.compare(0, right.size(), right) == 0) {
            after.erase(0, right.size());
        }
    }
    std::string selectedText() override {
        // (When a result arrives the application may not let us read: what
        // was selected when the key was pressed still is.)
        const bool read = service_->readNow([&](TfEditCookie ec, ITfContext *context) {
            service_->selectedText_.clear();
            TF_SELECTION selection{};
            ULONG fetched = 0;
            if (FAILED(context->GetSelection(ec, TF_DEFAULT_SELECTION, 1, &selection, &fetched)) ||
                fetched != 1) {
                return;
            }
            ComPtr<ITfRange> range;
            range.attach(selection.range);
            service_->selectedText_ = service_->readRange(ec, range.get());
            service_->readSurroundings(ec, context);
        });
        if (!read && !textContext()) {
            service_->selectedText_.clear();
        }
        return service_->selectedText_;
    }
    // (deleteSelection: the composition takes the place of the selection.)
    void setLearningPaused(bool paused) override { service_->setLearningPaused(paused); }
    void switchSettings(const Switched &what) override { service_->switchSettings(what); }
    std::vector<Extra> lookupExtras(const std::string &key) override {
        return extras().lookup(key);
    }
    std::vector<std::pair<std::string, std::string>>
    lookupEmojiStartingWith(const std::string &prefix, size_t limit) override {
        return extras().emojiStartingWith(prefix, limit);
    }
    bool isSymbol(const std::string &text) override { return extras().isSymbol(text); }
    std::vector<std::string> lookupPostalCode(const std::string &code) override {
        if (!service_->postalCodesLoaded_) {
            service_->postalCodesLoaded_ = true;
            if (!service_->postalCodes_.load(service_->postalCodesPath_)) {
                log(L"tip", "no postal codes: " + service_->postalCodesPath_);
            }
        }
        std::vector<std::string> found;
        for (auto &entry : service_->postalCodes_.lookup(code, 100)) {
            found.push_back(std::move(entry.word));
        }
        return found;
    }
    std::vector<KanjiParts::Found> lookupKanjiParts(const std::u32string &reading) override {
        if (!service_->kanjiPartsLoaded_) {
            service_->kanjiPartsLoaded_ = true;
            if (!service_->kanjiParts_.load(service_->kanjiPartsPath_)) {
                log(L"tip", "no parts of kanji: " + service_->kanjiPartsPath_);
            }
        }
        return service_->kanjiParts_.lookup(reading);
    }
    std::vector<std::pair<std::string, int>> lookupTranslations(const std::string &word) override {
        if (!service_->translationsLoaded_) {
            service_->translationsLoaded_ = true;
            if (!service_->translations_.load(service_->translationsPath_)) {
                log(L"tip", "no translations: " + service_->translationsPath_);
            }
        }
        std::vector<std::pair<std::string, int>> found;
        for (auto &entry : service_->translations_.lookup(word, 3)) {
            found.emplace_back(std::move(entry.word), entry.cost);
        }
        return found;
    }
    std::vector<Synonym> lookupSynonyms(const std::string &word) override {
        if (!service_->synonymsLoaded_) {
            service_->synonymsLoaded_ = true;
            if (!service_->synonyms_.load(service_->synonymsPath_)) {
                log(L"tip", "no synonyms: " + service_->synonymsPath_);
            }
        }
        std::vector<Synonym> found;
        for (auto &entry : service_->synonyms_.lookup(word, 20)) {
            found.push_back({std::move(entry.word), std::move(entry.extra)});
        }
        return found;
    }
    std::vector<std::pair<std::string, std::string>> lookupShortcodes(const std::string &prefix,
                                                                      size_t limit) override {
        return shortcodes().complete(prefix, limit);
    }
    std::optional<Towns::Address> addressIn(const std::u32string &text) override {
        if (!service_->townsLoaded_) {
            service_->townsLoaded_ = true;
            if (!service_->towns_.load(service_->townsPath_)) {
                log(L"tip", "no towns: " + service_->townsPath_);
            }
        }
        return service_->towns_.addressIn(text);
    }
    std::optional<Slips::Found> findSlip(const std::u32string &reading) override {
        if (!service_->slipsLoaded_) {
            service_->slipsLoaded_ = true;
            if (!service_->slips_.load(service_->slipsPath_)) {
                log(L"tip", "no corrections: " + service_->slipsPath_);
            }
        }
        return service_->slips_.find(reading);
    }
    std::string shortcodeOf(const std::string &emoji, const std::string &prefix) override {
        return shortcodes().codeOf(emoji, prefix);
    }
    const Shortcodes &shortcodes() {
        if (!service_->shortcodesLoaded_) {
            service_->shortcodesLoaded_ = true;
            if (!service_->shortcodes_.load(service_->shortcodesPath_)) {
                log(L"tip", "no emoji shortcodes: " + service_->shortcodesPath_);
            }
        }
        return service_->shortcodes_;
    }
    std::string describe(const std::string &text) override { return meanings().describe(text); }
    std::string compare(const std::string &text) override { return meanings().compare(text); }
    std::vector<std::string> senses(const std::string &text, size_t limit) override {
        return meanings().senses(text, limit);
    }
    const Meanings &meanings() {
        if (!service_->meaningsLoaded_) {
            service_->meaningsLoaded_ = true;
            if (!service_->meanings_.load(service_->meaningsPath_)) {
                log(L"tip", "no meanings: " + service_->meaningsPath_);
            }
            if (!service_->meanings_.loadJapanese(service_->japaneseMeaningsPath_)) {
                log(L"tip", "no meanings: " + service_->japaneseMeaningsPath_);
            }
            if (!service_->meanings_.loadNotes(service_->notesPath_)) {
                log(L"tip", "no notes on words: " + service_->notesPath_);
            }
        }
        return service_->meanings_;
    }
    std::vector<std::string> completeEnglish(const std::string &prefix, size_t limit) override {
        return englishWords().complete(prefix, limit);
    }
    BlockList *blockList() override {
        if (service_->blockList_.path().empty()) {
            service_->blockList_.setPath(narrow(blockedPath()));
        }
        service_->blockList_.refresh();
        return &service_->blockList_;
    }
    Forms *forms() override {
        if (service_->forms_.path().empty()) {
            service_->forms_.setPath(narrow(formsPath()));
        }
        service_->forms_.refresh();
        return &service_->forms_;
    }
    EmojiUse *emojiUse() override {
        if (service_->emojiUse_.path().empty()) {
            service_->emojiUse_.setPath(narrow(emojiUsePath()));
        }
        service_->emojiUse_.refresh();
        return &service_->emojiUse_;
    }
    RecentCommits *recentCommits() override {
        static RecentCommits recent; // (of the application: of all its threads)
        return &recent;
    }
    std::optional<size_t> englishRank(const std::string &word) override {
        return englishWords().rank(word);
    }

private:
    // The key comes back through the key sink, which lets it through (see returns).
    bool press(const Key &pressed, size_t times) {
        const Key key = withCodes(pressed);
        auto inputs = pressAgain(key, heldNow, times);
        const auto count = static_cast<UINT>(inputs.size());
        if (!service_->messageWindow_ ||
            SendInput(count, inputs.data(), sizeof(INPUT)) != count) {
            log(L"tip", "a key could not be given back: " + std::to_string(GetLastError()));
            return false; // (an application in a sandbox, perhaps)
        }
        service_->returning_ = key;
        service_->returned_ = false;
        service_->erasing_ = false;
        service_->toReturn_ = times;
        SetTimer(service_->messageWindow_, kReturnTimer, kReturnMs, nullptr);
        return true;
    }
    ComPtr<ITfContext> textContext() const {
        return service_->textContext(service_->focusContext_.get());
    }
    const Extras &extras() {
        if (!service_->extrasLoaded_) {
            service_->extrasLoaded_ = true;
            if (!service_->extras_.load(service_->extrasPath_)) {
                log(L"tip", "no Mozc extras: " + service_->extrasPath_);
            }
        }
        return service_->extras_;
    }
    const WordList &englishWords() {
        if (!service_->englishLoaded_) {
            service_->englishLoaded_ = true;
            if (!service_->englishWords_.load(service_->englishPath_)) {
                log(L"tip", "no English words: " + service_->englishPath_);
            }
        }
        return service_->englishWords_;
    }

    TextService *service_;
};

TextService::TextService() { dllAddRef(); }

TextService::~TextService() { dllRelease(); }

// IUnknown -----------------------------------------------------------------

STDMETHODIMP TextService::QueryInterface(REFIID riid, void **ppv) {
    if (!ppv) {
        return E_INVALIDARG;
    }
    *ppv = nullptr;
    if (IsEqualIID(riid, IID_IUnknown) || IsEqualIID(riid, __uuidof(ITfTextInputProcessor)) ||
        IsEqualIID(riid, __uuidof(ITfTextInputProcessorEx))) {
        *ppv = static_cast<ITfTextInputProcessorEx *>(this);
    } else if (IsEqualIID(riid, __uuidof(ITfThreadMgrEventSink))) {
        *ppv = static_cast<ITfThreadMgrEventSink *>(this);
    } else if (IsEqualIID(riid, __uuidof(ITfKeyEventSink))) {
        *ppv = static_cast<ITfKeyEventSink *>(this);
    } else if (IsEqualIID(riid, __uuidof(ITfCompositionSink))) {
        *ppv = static_cast<ITfCompositionSink *>(this);
    } else if (IsEqualIID(riid, __uuidof(ITfDisplayAttributeProvider))) {
        *ppv = static_cast<ITfDisplayAttributeProvider *>(this);
    } else if (IsEqualIID(riid, __uuidof(ITfCompartmentEventSink))) {
        *ppv = static_cast<ITfCompartmentEventSink *>(this);
    } else if (IsEqualIID(riid, __uuidof(ITfTextEditSink))) {
        *ppv = static_cast<ITfTextEditSink *>(this);
    } else if (IsEqualIID(riid, __uuidof(ITfFunctionProvider))) {
        *ppv = static_cast<ITfFunctionProvider *>(this);
    } else if (IsEqualIID(riid, __uuidof(ITfFunction)) ||
               IsEqualIID(riid, __uuidof(ITfFnReconversion))) {
        *ppv = static_cast<ITfFnReconversion *>(this);
    } else {
        return E_NOINTERFACE;
    }
    AddRef();
    return S_OK;
}

STDMETHODIMP_(ULONG) TextService::AddRef() { return ++refs_; }

STDMETHODIMP_(ULONG) TextService::Release() {
    const ULONG n = --refs_;
    if (n == 0) {
        delete this;
    }
    return n;
}

// Activation ---------------------------------------------------------------

STDMETHODIMP TextService::Activate(ITfThreadMgr *threadMgr, TfClientId clientId) {
    return ActivateEx(threadMgr, clientId, 0);
}

STDMETHODIMP TextService::ActivateEx(ITfThreadMgr *threadMgr, TfClientId clientId, DWORD) {
    threadMgr_ = ComPtr<ITfThreadMgr>(threadMgr);
    clientId_ = clientId;

    ComPtr<ITfSource> source;
    if (SUCCEEDED(threadMgr_.as(source))) {
        source->AdviseSink(__uuidof(ITfThreadMgrEventSink),
                           static_cast<ITfThreadMgrEventSink *>(this), &threadMgrCookie_);
    }
    ComPtr<ITfKeystrokeMgr> keystrokes;
    if (SUCCEEDED(threadMgr_.as(keystrokes))) {
        keySinkAdvised_ = SUCCEEDED(keystrokes->AdviseKeyEventSink(
            clientId_, static_cast<ITfKeyEventSink *>(this), TRUE));
    }
    ComPtr<ITfSourceSingle> single;
    if (SUCCEEDED(threadMgr_.as(single))) {
        providerAdvised_ = SUCCEEDED(single->AdviseSingleSink(
            clientId_, __uuidof(ITfFunctionProvider), static_cast<ITfFunctionProvider *>(this)));
    }
    if (auto openClose = compartment(kCompartmentOpenClose)) {
        ComPtr<ITfSource> compartmentSource;
        if (SUCCEEDED(openClose.as(compartmentSource))) {
            compartmentSource->AdviseSink(__uuidof(ITfCompartmentEventSink),
                                          static_cast<ITfCompartmentEventSink *>(this),
                                          &compartmentCookie_);
        }
    }
    ComPtr<ITfCategoryMgr> categories;
    if (SUCCEEDED(CoCreateInstance(kClsidCategoryMgr, nullptr, CLSCTX_INPROC_SERVER,
                                   __uuidof(ITfCategoryMgr), categories.putVoid()))) {
        categories->RegisterGUID(kAttrInput, &inputAtom_);
        categories->RegisterGUID(kAttrConverted, &convertedAtom_);
    }

    createMessageWindow();
    candidateWindow_ = std::make_unique<CandidateWindow>([this](int i) { onCandidateClicked(i); });

    loadConfig();
    const std::wstring installDir = installDirectory(reinterpret_cast<const void *>(&dllAddRef));
    const HWND window = messageWindow_;
    const HANDLE posted = resultEvent_ = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    backend_ = std::make_unique<PipeBackend>(
        installDir + L"\\aster-server.exe", [window, posted](ConversionResult result) {
            auto *copy = new ConversionResult(std::move(result));
            if (!window || !PostMessageW(window, kResultMessage, 0, reinterpret_cast<LPARAM>(copy))) {
                delete copy;
            }
            if (posted) {
                SetEvent(posted);
            }
        });
    englishPath_ = narrow(installDir + L"\\data\\english.txt");
    meaningsPath_ = narrow(installDir + L"\\data\\meanings.tsv");
    japaneseMeaningsPath_ = narrow(installDir + L"\\data\\wiktionary-meanings.tsv");
    notesPath_ = narrow(installDir + L"\\data\\usage-notes.tsv");
    slipsPath_ = narrow(installDir + L"\\data\\corrections.tsv");
    townsPath_ = narrow(installDir + L"\\data\\towns.tsv");
    shortcodesPath_ = narrow(installDir + L"\\data\\emoji-shortcodes.tsv");
    extrasPath_ = narrow(installDir + L"\\data\\mozc-extras.tsv");
    postalCodesPath_ = narrow(installDir + L"\\data\\postal-codes.tsv");
    kanjiPartsPath_ = narrow(installDir + L"\\data\\kanji-parts.tsv");
    translationsPath_ = narrow(installDir + L"\\data\\translations.tsv");
    synonymsPath_ = narrow(installDir + L"\\data\\synonyms.tsv");
    host_ = std::make_unique<Host>(this);
    backend_->setUsageEnabled(tellUsage_);
    session_ = std::make_unique<Session>(*backend_, *host_, config_);

    modeButton_ = new (std::nothrow) InputModeButton([this] { toggleOpen(); },
                                                   [this](POINT pt) { showMenu(pt); });
    ComPtr<ITfLangBarItemMgr> langBar;
    if (modeButton_ && SUCCEEDED(threadMgr_.as(langBar))) {
        langBar->AddItem(modeButton_);
    }

    ComPtr<ITfDocumentMgr> document;
    if (SUCCEEDED(threadMgr_->GetFocus(document.put())) && document) {
        document->GetTop(focusContext_.put());
    }

    setOpen(!startOff_); // start in hiragana mode
    openChanged(readOpen());
    started_ = true;
    if (messageWindow_) { // (the keyboard layout may still be that of the last language)
        PostMessageW(messageWindow_, kActivatedMessage, 0, 0);
    }
    backend_->preload();
    return S_OK;
}

STDMETHODIMP TextService::Deactivate() {
    started_ = false;
    if (session_) {
        session_->reset();
        requestEdit();
    }
    watchCaret(nullptr);
    settled_ = nullptr;
    session_.reset();
    host_.reset();
    backend_.reset(); // no more results are posted after this
    if (resultEvent_) {
        CloseHandle(std::exchange(resultEvent_, nullptr));
    }
    destroyMessageWindow();
    candidateWindow_.reset();

    if (modeButton_) {
        ComPtr<ITfLangBarItemMgr> langBar;
        if (threadMgr_ && SUCCEEDED(threadMgr_.as(langBar))) {
            langBar->RemoveItem(modeButton_);
        }
        modeButton_->detach();
        modeButton_->Release();
        modeButton_ = nullptr;
    }
    if (compartmentCookie_ != TF_INVALID_COOKIE) {
        if (auto openClose = compartment(kCompartmentOpenClose)) {
            ComPtr<ITfSource> source;
            if (SUCCEEDED(openClose.as(source))) {
                source->UnadviseSink(compartmentCookie_);
            }
        }
        compartmentCookie_ = TF_INVALID_COOKIE;
    }
    unpreserveKeys();
    if (keySinkAdvised_) {
        ComPtr<ITfKeystrokeMgr> keystrokes;
        if (SUCCEEDED(threadMgr_.as(keystrokes))) {
            keystrokes->UnadviseKeyEventSink(clientId_);
        }
        keySinkAdvised_ = false;
    }
    if (providerAdvised_) {
        ComPtr<ITfSourceSingle> single;
        if (SUCCEEDED(threadMgr_.as(single))) {
            single->UnadviseSingleSink(clientId_, __uuidof(ITfFunctionProvider));
        }
        providerAdvised_ = false;
    }
    if (threadMgrCookie_ != TF_INVALID_COOKIE) {
        ComPtr<ITfSource> source;
        if (SUCCEEDED(threadMgr_.as(source))) {
            source->UnadviseSink(threadMgrCookie_);
        }
        threadMgrCookie_ = TF_INVALID_COOKIE;
    }
    composition_.reset();
    compositionContext_.reset();
    focusContext_.reset();
    askedContext_.reset();
    ops_.clear();
    threadMgr_.reset();
    clientId_ = TF_CLIENTID_NULL;
    return S_OK;
}

static std::filesystem::file_time_type fileTime(const std::filesystem::path &path) {
    std::error_code ec;
    const auto time = std::filesystem::last_write_time(path, ec);
    return ec ? std::filesystem::file_time_type{} : time;
}

void TextService::refreshConfig() {
    if (!session_ || session_->composing() || session_->busy() ||
        (fileTime(Settings::path()) == configTime_ && fileTime(romajiPath_) == romajiTime_ &&
         fileTime(chordsPath_) == chordsTime_ && fileTime(layoutPath_) == layoutTime_ && fileTime(ownNotationPath()) == ownNotationTime_ &&
         globalNumber(kCompartmentSwitched) == switched_)) {
        return;
    }
    loadConfig();
    preserveKeys();
    backend_->setUsageEnabled(tellUsage_);
}

bool TextService::openSettings(const std::wstring &arguments) {
    if (win::openSettings(arguments)) {
        return true;
    }
    log(L"tip", "cannot start aster-settings.exe");
    return false;
}

void TextService::loadConfig() {
    const auto time = fileTime(Settings::path());
    const Settings s = Settings::load();
    if (s.unreadable() && configLoaded_) {
        return; // (all stays as it is: it is read again when the focus moves)
    }
    configLoaded_ = true;
    configTime_ = s.unreadable() ? std::filesystem::file_time_type() : time;
    config_.profile = s.get("Profile");
    config_.useContext = s.getBool("UseContext", true);
    config_.numCandidates = s.getInt("NumCandidates", 6, 1, 16);
    config_.pageSize = s.getInt("PageSize", 9, 1, 10);
    config_.enablePrediction = s.getBool("EnablePrediction", true);
    config_.numPredictions = s.getInt("NumPredictions", 4, 1, 9);
    config_.enableLearning = s.getBool("EnableLearning", true);
    config_.enableEmoji = s.getBool("EnableEmoji", true);
    config_.fullWidthSpace = s.getBool("FullWidthSpace", true);
    config_.comma = U'、';
    config_.period = U'。';
    parsePunctuation(s.get("Punctuation"), config_);
    config_.predictNext = s.getBool("PredictNext", false);
    config_.predictPhrases = s.getBool("PredictPhrases", false);
    config_.hintHomophones = s.getBool("HintHomophones", false);
    config_.checkHomophones = s.getBool("CheckHomophones", false);
    config_.suggestWords = s.getBool("SuggestWords", false);
    config_.enableRomaji = s.getBool("EnableRomaji", true);
    config_.furiganaStyle = parseFuriganaStyle(s.get("FuriganaStyle", "paren"));
    config_.alnumWidth = parseAlnumWidth(s.get("AlnumWidth", "keep"));
    config_.autoCloseBrackets = s.getBool("AutoCloseBrackets", false);
    config_.spaceAroundAlnum = s.getBool("SpaceAroundAlnum", false);
    config_.enableEnglishCompletion = s.getBool("EnableEnglishCompletion", true);
    config_.showMeanings = s.getBool("ShowMeanings", true);
    config_.showMeaningList = s.getBool("ShowMeaningList", true);
    config_.enableEmojiShortcodes = s.getBool("EnableEmojiShortcodes", true);
    config_.enableSymbols = s.getBool("EnableSymbols", true);
    config_.enableSingleKanji = s.getBool("EnableSingleKanji", true);
    config_.enableDateTime = s.getBool("EnableDateTime", true);
    config_.enableCalculator = s.getBool("EnableCalculator", true);
    config_.enablePostalCode = s.getBool("EnablePostalCode", true);
    config_.enableKanjiParts = s.getBool("EnableKanjiParts", true);
    config_.enableTranslations = s.getBool("EnableTranslations", true);
    config_.correctKeyShift = s.getBool("CorrectKeyShift", true);
    config_.correctEnglish = s.getBool("CorrectEnglish", true);
    config_.keepTyped = s.getBool("KeepTyped", true);
    config_.correctTypos = s.getBool("CorrectTypos", true);
    config_.chordTiming = ChordTiming::parse(s.get("ChordTiming")).value_or(ChordTiming());
    config_.chordInput = s.getBool("ChordInput", false);
    config_.liveConversion = s.getBool("LiveConversion", false);
    config_.commitOnPeriod = s.getBool("CommitOnPeriod", false);
    config_.kanaInput = s.getBool("KanaInput", false);
    config_.thumbShift = s.getBool("ThumbShift", false);
    config_.thumbShiftTime = s.getInt("ThumbShiftTime", 100, 20, 500);
    config_.thumbLeft = parseKeyBinding(s.get("ThumbLeftKey", "Muhenkan"))
                            .value_or(KeyBinding{Key::Sym::Muhenkan});
    config_.thumbRight =
        parseKeyBinding(s.get("ThumbRightKey", "Henkan")).value_or(KeyBinding{Key::Sym::Henkan});
    config_.keepRepeats = s.getBool("KeepRepeatedLetters", false);
    config_.romajiTable = nullptr;
    romajiPath_.clear();
    romajiTime_ = {};
    if (const std::string name = s.get("RomajiTable"); !name.empty()) {
        romajiPath_ = romajiTablePath(name);
        romajiTime_ = fileTime(romajiPath_);
        config_.romajiTable = RomajiTable::load(narrow(romajiPath_), config_.keepRepeats);
        if (!config_.romajiTable) {
            log(L"tip", "failed to load the romaji table " + name);
        }
    }
    config_.kanaLayout = nullptr;
    layoutPath_.clear();
    layoutTime_ = {};
    if (const std::string name = s.get("KanaLayout"); !name.empty()) {
        layoutPath_ = kanaLayoutPath(name);
        layoutTime_ = fileTime(layoutPath_);
        setKanaLayout(KanaLayout::load(narrow(layoutPath_)), config_);
        if (!config_.kanaLayout) {
            log(L"tip", "failed to load the kana layout " + name);
        }
    }
    config_.chordTable = nullptr;
    chordsPath_.clear();
    chordsTime_ = {};
    if (const std::string name = s.get("ChordTable"); !name.empty()) {
        chordsPath_ = chordTablePath(name);
        chordsTime_ = fileTime(chordsPath_);
        config_.chordTable = ChordTable::load(narrow(chordsPath_));
        if (!config_.chordTable) {
            log(L"tip", "failed to load the table of chords " + name);
        }
    }
    setSymbols(s.get("Symbols"), s.getBool("HalfWidthSymbols", false), s.getBool("WaveDash", false),
               config_);
    ownNotationTime_ = fileTime(ownNotationPath());
    const auto own = OwnNotation::load(narrow(ownNotationPath()));
    config_.notation = !s.get("Notation").empty() || !own || !own->empty() ||
                       parseNumberStyle(s.get("NumberStyle")) != NumberStyle::Keep;
    config_.assistantCommands = assistantAddress(s.get("AssistantUrl"))
                                    ? assistantCommands(s.get("AssistantCommands"))
                                    : std::vector<AssistantCommand>{};
    tellUsage_ = s.getBool("DiscordPresence", false) || s.getBool("KeepUsage", false);
    wchar_t program[MAX_PATH] = {};
    GetModuleFileNameW(nullptr, program, MAX_PATH);
    program_ = narrow(program);
    terminal_ = isTerminal(program_);
    startOff_ = listsApp(s.get("OffApps"), program_);
    escapeOff_ = listsApp(s.get("EscapeOffApps"), program_);
    takesCommands_ = takesCommands(s.get("CommandApps", "terminal"), program_, terminal_);
    showMode_ = s.getBool("ShowMode", true);
    asciiFields_ = s.get("AsciiFields", "email, tel, number");
    checksBeforeSend_ = listsApp(s.get("CheckBeforeSend"), program_);
    learningDisabled_ = listsApp(s.get("NoLearningApps"), program_);
    appProfile_ = profileFor(s.get("AppProfiles"), program_);
    applyAppSettings(s.get("AppSettings"), program_, config_);
    switched_ = globalNumber(kCompartmentSwitched);
    if ((switched_ & ~15L) == settingsMark()) {
        Switched::from(switched_ & 15).apply(config_);
    }
    for (const auto &setting : unknownAppSettings(s.get("AppSettings"))) {
        log(L"tip", "config.ini: unknown setting of an application: " + setting);
    }

    // Keys: Key<action>=Control+j Return ... ("none": no key).
    std::vector<std::string> unknown;
    for (const auto &action : keyActions()) {
        const std::string value = s.get(std::string("Key") + action.name, action.defaults);
        config_.keymap.set(action.action, parseKeyBindings(value, &unknown));
    }
    toggleKeys_ = parseHotkeys(s.get("KeyToggle", "Zenkaku_Hankaku Alt+grave"), &unknown);
    onKeys_ = parseHotkeys(s.get("KeyOn", "Ime_On"), &unknown);
    offKeys_ = parseHotkeys(s.get("KeyOff", "Ime_Off"), &unknown);
    for (const auto &name : unknown) {
        log(L"tip", "config.ini: unknown key " + name);
    }

    unknown.clear();
    const auto colors =
        ColorSettings::read([&s](const char *key) { return s.get(key); }, &unknown);
    for (const auto &setting : unknown) {
        log(L"tip", "config.ini: unknown color " + setting);
    }
    if (candidateWindow_) {
        candidateWindow_->setColors(colors);
        candidateWindow_->setFont(widen(s.get("CandidateFont", narrow(kCandidateFont))),
                                  s.getInt("CandidateFontSize", kCandidatePoints,
                                           kMinCandidatePoints, kMaxCandidatePoints));
    }
}

// Results from the server ----------------------------------------------------

bool TextService::createMessageWindow() {
    static ATOM atom = 0;
    if (!atom) {
        WNDCLASSEXW wc{sizeof(wc)};
        wc.lpfnWndProc = messageProc;
        wc.hInstance = g_module;
        wc.lpszClassName = kMessageClass;
        atom = RegisterClassExW(&wc);
        if (!atom && GetLastError() == ERROR_CLASS_ALREADY_EXISTS) {
            atom = 1;
        }
    }
    messageWindow_ = CreateWindowExW(0, kMessageClass, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr,
                                     g_module, nullptr);
    if (messageWindow_) {
        SetWindowLongPtrW(messageWindow_, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
    }
    return messageWindow_ != nullptr;
}

void TextService::destroyMessageWindow() {
    if (!messageWindow_) {
        return;
    }
    SetWindowLongPtrW(messageWindow_, GWLP_USERDATA, 0);
    MSG msg;
    while (PeekMessageW(&msg, messageWindow_, kResultMessage, kResultMessage, PM_REMOVE)) {
        delete reinterpret_cast<ConversionResult *>(msg.lParam);
    }
    DestroyWindow(messageWindow_);
    messageWindow_ = nullptr;
}

LRESULT CALLBACK TextService::messageProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam) {
    if (message == kResultMessage) {
        std::unique_ptr<ConversionResult> result(reinterpret_cast<ConversionResult *>(lParam));
        if (auto *self = reinterpret_cast<TextService *>(GetWindowLongPtrW(hwnd, GWLP_USERDATA))) {
            self->onResult(*result);
        }
        return 0;
    }
    if (message == kActivatedMessage) {
        if (auto *self = reinterpret_cast<TextService *>(GetWindowLongPtrW(hwnd, GWLP_USERDATA))) {
            self->preserveKeysOfLayout();
        }
        return 0;
    }
    if (message == kArrivedMessage || message == kCaretMessage) {
        auto *self = reinterpret_cast<TextService *>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        if (self && message == kArrivedMessage) {
            self->lookWhetherArrived();
        } else if (self && self->session_ && self->ops_.empty() && self->session_->checkOffer()) {
            self->requestEdit();
        }
        return 0;
    }
    if (message == WM_TIMER && wParam == kArrivedTimer) {
        KillTimer(hwnd, kArrivedTimer);
        if (auto *self = reinterpret_cast<TextService *>(GetWindowLongPtrW(hwnd, GWLP_USERDATA))) {
            self->lookWhetherArrived();
        }
        return 0;
    }
    if (message == WM_TIMER && wParam == kReturnTimer) { // the key did not come (or go up)
        if (auto *self = reinterpret_cast<TextService *>(GetWindowLongPtrW(hwnd, GWLP_USERDATA))) {
            self->keyReturned();
        }
        return 0;
    }
    if (message == WM_TIMER && wParam == kHeldTimer) {
        if (auto *self = reinterpret_cast<TextService *>(GetWindowLongPtrW(hwnd, GWLP_USERDATA))) {
            self->lookWhetherHeld();
        }
        return 0;
    }
    if (message == WM_TIMER && wParam == kNoticeTimer) {
        KillTimer(hwnd, kNoticeTimer);
        auto *self = reinterpret_cast<TextService *>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        if (self && self->noticeShown_) { // (not what was shown after it)
            self->hideNotice();
            if (self->session_ && self->session_->dismissOffer()) { // hidden with it
                self->requestEdit();
            }
        }
        return 0;
    }
    return DefWindowProcW(hwnd, message, wParam, lParam);
}

void TextService::hideNotice() {
    if (candidateWindow_ && shownView_.preedit.empty()) {
        modeShown_ = false;
        shownView_ = SessionView();
        candidateWindow_->hide();
    }
}

void TextService::watchCaret(ITfContext *context, bool elsewhere) {
    watchedElsewhere_ = elsewhere;
    if (watchedContext_.get() == context) {
        return;
    }
    if (watchedContext_) {
        ComPtr<ITfSource> source;
        if (editCookie_ != TF_INVALID_COOKIE && SUCCEEDED(watchedContext_.as(source))) {
            source->UnadviseSink(editCookie_);
        }
        editCookie_ = TF_INVALID_COOKIE;
        watchedContext_.reset();
    }
    if (context) {
        watchedContext_ = ComPtr<ITfContext>(context);
        ComPtr<ITfSource> source;
        if (FAILED(watchedContext_.as(source)) ||
            FAILED(source->AdviseSink(__uuidof(ITfTextEditSink),
                                      static_cast<ITfTextEditSink *>(this), &editCookie_))) {
            editCookie_ = TF_INVALID_COOKIE;
        }
    }
}

STDMETHODIMP TextService::OnEndEdit(ITfContext *, TfEditCookie, ITfEditRecord *record) {
    BOOL moved = FALSE;
    if (!record || FAILED(record->GetSelectionStatus(&moved)) || !moved || !session_ ||
        !ops_.empty()) {
        return S_OK;
    }
    if (watchedElsewhere_ && messageWindow_) { // (it may tell of what was committed only now)
        PostMessageW(messageWindow_, kCaretMessage, 0, 0);
    } else if (session_->dismissOffer()) {
        requestEdit();
    }
    return S_OK;
}

void TextService::onResult(ConversionResult &result) {
    if (session_ && session_->onResult(result)) {
        requestEdit();
    }
}

void TextService::onCandidateClicked(int index) {
    if (session_) {
        session_->selectCandidate(index);
        requestEdit();
    }
}

// Keys -----------------------------------------------------------------------

TextService::Toggle TextService::toggleKey(WPARAM vk) const {
    const bool ctrl = GetKeyState(VK_CONTROL) & 0x8000;
    const bool shift = GetKeyState(VK_SHIFT) & 0x8000;
    const bool alt = GetKeyState(VK_MENU) & 0x8000;
    const auto key = static_cast<unsigned>(vk);
    if (matchHotkey(toggleKeys_, key, ctrl, shift, alt)) {
        return Toggle::Toggle; // 半角/全角 (Alt+` on US keyboards)
    }
    if (matchHotkey(onKeys_, key, ctrl, shift, alt)) {
        return Toggle::Open;
    }
    if (matchHotkey(offKeys_, key, ctrl, shift, alt)) {
        return Toggle::Close;
    }
    return Toggle::None;
}

std::optional<Key> TextService::translateKey(WPARAM vk, LPARAM lParam) const {
    using S = Key::Sym;
    BYTE state[256];
    if (!GetKeyboardState(state)) {
        return std::nullopt;
    }
    Key key;
    key.native = vk;
    key.time = static_cast<uint32_t>(GetMessageTime());
    key.nativeState = static_cast<uint64_t>(lParam);
    key.shift = keyDown(state, VK_SHIFT);
    key.ctrl = keyDown(state, VK_CONTROL);
    key.alt = keyDown(state, VK_MENU);
    key.super = keyDown(state, VK_LWIN) || keyDown(state, VK_RWIN);

    // Which key it is. The scan codes of the main keys are those of Linux but
    // for the keys of ろ and ー; the extended ones (the keypad's /) are not
    // main keys.
    const unsigned scanCode = static_cast<unsigned>((lParam >> 16) & 0xff);
    const bool extended = (lParam & (1 << 24)) != 0;
    key.code = extended ? 0x100 + scanCode
               : scanCode == 0x73 ? 89
               : scanCode == 0x7D ? 124
                                  : scanCode;

    switch (vk) {
    case VK_SHIFT:
    case VK_LSHIFT:
    case VK_RSHIFT:
    case VK_CONTROL:
    case VK_LCONTROL:
    case VK_RCONTROL:
    case VK_MENU:
    case VK_LMENU:
    case VK_RMENU:
    case VK_LWIN:
    case VK_RWIN:
    case VK_CAPITAL:
    case VK_NUMLOCK:
    case VK_SCROLL:
        return std::nullopt; // modifiers alone are never for us
    default: break;
    }
    key.sym = symOf(static_cast<unsigned>(vk));
    if (key.sym != S::Other) {
        return key;
    }
    if (key.ctrl && !key.alt && !key.super && vk >= 'A' && vk <= 'Z') {
        key.sym = S::Char;
        key.ch = static_cast<char>('a' + (vk - 'A'));
        return key;
    }
    // The character the keyboard layout produces (JIS and US layouts differ
    // in symbols), ignoring Ctrl and Alt.
    for (int vkMod : {VK_CONTROL, VK_LCONTROL, VK_RCONTROL, VK_MENU, VK_LMENU, VK_RMENU}) {
        state[vkMod] = 0;
    }
    wchar_t buf[8] = {};
    const UINT scan = static_cast<UINT>((lParam >> 16) & 0xff);
    // Flag 4: do not change the keyboard state (dead keys).
    const int n = ToUnicodeEx(static_cast<UINT>(vk), scan, state, buf, 8, 4, GetKeyboardLayout(0));
    if (n == 1 && buf[0] >= 0x21 && buf[0] <= 0x7e) {
        key.sym = S::Char;
        key.ch = static_cast<char>(buf[0]);
    }
    return key;
}

STDMETHODIMP TextService::OnSetFocus(BOOL foreground) {
    if (!foreground && candidateWindow_) {
        candidateWindow_->hide();
    }
    if (!foreground && session_ && session_->dismissOffer()) { // (it would take keys unseen)
        requestEdit();
    }
    if (foreground) {
        refreshConfig();
    }
    return S_OK;
}

STDMETHODIMP TextService::OnTestKeyDown(ITfContext *context, WPARAM wParam, LPARAM lParam, BOOL *eaten) {
    if (!eaten) {
        return E_INVALIDARG;
    }
    *eaten = FALSE;
    if (!session_ || keyboardDisabled(context)) {
        return S_OK;
    }
    preserveKeysOfLayout();
    if (modeShown_ && !open_) {
        hideNotice(); // typing goes on without the input method
    }
    if (!fieldKnown_ && !composition_ && context) {
        focusContext_ = ComPtr<ITfContext>(context);
        askedContext_.reset();
        enterField();
    }
    if (toggleKey(wParam) != Toggle::None) {
        *eaten = TRUE;
    } else if (open_) {
        if (!composition_ && context) {
            focusContext_ = ComPtr<ITfContext>(context); // wantsKey may read it
            askedContext_.reset();
        }
        if (auto key = translateKey(wParam, lParam)) {
            const bool returning = returns(*key);
            returned_ = returned_ || returning;
            *eaten = !returning && session_->wantsKey(*key);
            if (!*eaten) { // it never gets to processKey
                keyPassed(*key, returning);
            }
        }
    }
    return S_OK;
}

STDMETHODIMP TextService::OnKeyDown(ITfContext *context, WPARAM wParam, LPARAM lParam,
                                    BOOL *eaten) {
    if (!eaten) {
        return E_INVALIDARG;
    }
    *eaten = FALSE;
    if (!session_ || keyboardDisabled(context)) {
        return S_OK;
    }
    switch (toggleKey(wParam)) {
    case Toggle::Toggle:
        toggleOpen();
        *eaten = TRUE;
        return S_OK;
    case Toggle::Open:
        setOpen(true);
        *eaten = TRUE;
        return S_OK;
    case Toggle::Close:
        setOpen(false);
        *eaten = TRUE;
        return S_OK;
    case Toggle::None:
        break;
    }
    if (!open_) {
        return S_OK;
    }
    const auto key = translateKey(wParam, lParam);
    if (!key) {
        return S_OK;
    }
    if (returns(*key)) { // (an application that did not ask whether it is wanted)
        if (!std::exchange(returned_, true)) {
            keyPassed(*key, true);
        }
        return S_OK;
    }
    if (!composition_ && context) {
        focusContext_ = ComPtr<ITfContext>(context);
        askedContext_.reset();
    }
    if (noticeShown_) { // (not a list, which may take the key without a change)
        hideNotice();
    }
    *eaten = session_->processKey(*key) ? TRUE : FALSE;
    requestEdit();
    if (!*eaten) {
        turnOffWith(*key);
    }
    return S_OK;
}

void TextService::keyPassed(const Key &key, bool returning) {
    if (returning && erasing_) {
        return; // (one that the session asked for, and not of the user's)
    }
    if (session_->keyPassed(key)) {
        requestEdit();
    }
    turnOffWith(key);
}

void TextService::turnOffWith(const Key &key) {
    if (escapeOff_ && open_ && isEscape(key)) {
        session_->giveBackQueued(); // typed after it, while it was on its way
        setOpen(false);
    }
}

bool TextService::returns(const Key &key) const {
    return returning_ && key.native == returning_->native && key.shift == returning_->shift &&
           key.ctrl == returning_->ctrl && key.alt == returning_->alt &&
           key.super == returning_->super;
}

void TextService::keyReturned() {
    if (messageWindow_) {
        KillTimer(messageWindow_, kReturnTimer);
    }
    returning_.reset();
    returned_ = erasing_ = false;
    if (session_ && session_->keyArrived()) {
        requestEdit();
    }
}

void TextService::wentUp(WPARAM vk) {
    if (!returned_ || vk != returning_->native) {
        return;
    }
    // (The application has had it, and the character it types.)
    returned_ = false;
    if (--toReturn_ == 0) {
        keyReturned();
    }
}

void TextService::lookWhetherHeld() {
    const bool held = Host::altHeld();
    if (settled_ && held && GetTickCount64() < settleUntil_) {
        return;
    }
    KillTimer(messageWindow_, kHeldTimer);
    if (auto then = std::exchange(settled_, nullptr)) {
        then(!held);
        requestEdit();
    }
}

// The key that went up (chorded input types a chord on a release, and a thumb
// key pressed alone does what it does otherwise).
Key TextService::releasedKey(WPARAM vk, LPARAM lParam) const {
    Key key = translateKey(vk, lParam).value_or(Key());
    if (vk >= 'A' && vk <= 'Z') {
        key.sym = Key::Sym::Char;
        key.ch = static_cast<char>('a' + (vk - 'A'));
    }
    key.time = static_cast<uint32_t>(GetMessageTime());
    return key;
}

STDMETHODIMP TextService::OnTestKeyUp(ITfContext *context, WPARAM wParam, LPARAM lParam,
                                      BOOL *eaten) {
    if (!eaten) {
        return E_INVALIDARG;
    }
    wentUp(wParam);
    *eaten = !keyboardDisabled(context) &&
                     (toggleKey(wParam) != Toggle::None ||
                      (session_ && open_ && session_->wantsRelease(releasedKey(wParam, lParam))))
                 ? TRUE
                 : FALSE;
    return S_OK;
}

STDMETHODIMP TextService::OnKeyUp(ITfContext *context, WPARAM wParam, LPARAM lParam, BOOL *eaten) {
    if (!eaten) {
        return E_INVALIDARG;
    }
    wentUp(wParam);
    *eaten = FALSE;
    if (keyboardDisabled(context)) {
        return S_OK;
    }
    *eaten = toggleKey(wParam) != Toggle::None ? TRUE : FALSE;
    if (*eaten || !session_ || !open_) {
        return S_OK;
    }
    if (!composition_ && context) {
        focusContext_ = ComPtr<ITfContext>(context);
    }
    if (session_->releaseKey(releasedKey(wParam, lParam))) {
        *eaten = TRUE;
        requestEdit();
    }
    return S_OK;
}

void TextService::preserveKeys() {
    ComPtr<ITfKeystrokeMgr> keystrokes;
    if (!threadMgr_ || FAILED(threadMgr_.as(keystrokes))) {
        return;
    }
    preservedLayout_ = GetKeyboardLayout(0);
    std::vector<TF_PRESERVEDKEY> wanted;
    auto want = [&wanted](const std::vector<TF_PRESERVEDKEY> &keys) {
        wanted.insert(wanted.end(), keys.begin(), keys.end());
    };
    want(keysToPreserve(toggleKeys_));
    want(keysToPreserve(onKeys_));
    want(keysToPreserve(offKeys_));
    if (open_) {
        want(keysToPreserve(config_.keymap, preservedLayout_, program_));
    }
    auto same = [](const TF_PRESERVEDKEY &a, const TF_PRESERVEDKEY &b) {
        return a.uVKey == b.uVKey && a.uModifiers == b.uModifiers;
    };
    // (What is wanted still stays as it is: it may be the key that turns the
    // input method on or off just now.)
    std::erase_if(preservedKeys_, [&](const PreservedKey &old) {
        if (std::any_of(wanted.begin(), wanted.end(),
                        [&](const TF_PRESERVEDKEY &key) { return same(key, old.key); })) {
            return false;
        }
        keystrokes->UnpreserveKey(old.guid, &old.key);
        return true;
    });
    for (const auto &key : wanted) {
        if (std::any_of(preservedKeys_.begin(), preservedKeys_.end(),
                        [&](const PreservedKey &old) { return same(key, old.key); })) {
            continue;
        }
        GUID guid = kPreservedKey;
        ++preservedCount_;
        guid.Data4[6] = static_cast<BYTE>(preservedCount_ >> 8);
        guid.Data4[7] = static_cast<BYTE>(preservedCount_);
        const HRESULT result =
            keystrokes->PreserveKey(clientId_, guid, &key, kDisplayName,
                                    static_cast<ULONG>(std::size(kDisplayName) - 1));
        if (SUCCEEDED(result)) {
            preservedKeys_.push_back({guid, key});
        } else {
            char text[96];
            std::snprintf(text, sizeof(text), "PreserveKey(0x%02x, 0x%04x): 0x%08lx", key.uVKey,
                          key.uModifiers, static_cast<unsigned long>(result));
            log(L"tip", text);
        }
    }
}

void TextService::preserveKeysOfLayout() {
    if (GetKeyboardLayout(0) != preservedLayout_) {
        preserveKeys();
    }
}

void TextService::unpreserveKeys() {
    ComPtr<ITfKeystrokeMgr> keystrokes;
    if (threadMgr_ && SUCCEEDED(threadMgr_.as(keystrokes))) {
        for (const auto &old : preservedKeys_) {
            keystrokes->UnpreserveKey(old.guid, &old.key);
        }
    }
    preservedKeys_.clear();
}

// One of the keys of preserveKeys. TSF does not give it to the application,
// whatever `eaten` says.
STDMETHODIMP TextService::OnPreservedKey(ITfContext *context, REFGUID guid, BOOL *eaten) {
    if (!eaten) {
        return E_INVALIDARG;
    }
    *eaten = FALSE;
    const auto found =
        std::find_if(preservedKeys_.begin(), preservedKeys_.end(),
                     [&](const PreservedKey &one) { return IsEqualGUID(one.guid, guid); });
    if (found == preservedKeys_.end()) {
        return S_OK;
    }
    const UINT vk = found->key.uVKey; // (turning it on or off changes the list)
    const LPARAM lParam = preservedLParam(vk);
    BOOL wanted = FALSE;
    OnTestKeyDown(context, vk, lParam, &wanted);
    if (wanted) {
        OnKeyDown(context, vk, lParam, eaten);
    }
    if (const HWND focus = GetFocus(); !*eaten && focus) {
        const bool ctrl = GetKeyState(VK_CONTROL) & 0x8000;
        PostMessageW(focus, ctrl ? WM_KEYDOWN : WM_SYSKEYDOWN, vk, lParam);
    }
    return S_OK;
}

// On / off -------------------------------------------------------------------

ComPtr<ITfCompartment> TextService::compartment(const GUID &guid) const {
    ComPtr<ITfCompartment> result;
    ComPtr<ITfCompartmentMgr> manager;
    if (threadMgr_ && SUCCEEDED(threadMgr_.as(manager))) {
        manager->GetCompartment(guid, result.put());
    }
    return result;
}

bool TextService::readOpen() const {
    auto openClose = compartment(kCompartmentOpenClose);
    if (!openClose) {
        return open_;
    }
    VARIANT value;
    VariantInit(&value);
    const bool open = SUCCEEDED(openClose->GetValue(&value)) && value.vt == VT_I4 &&
                      value.lVal != 0;
    VariantClear(&value);
    return open;
}

void TextService::setOpen(bool open) {
    VARIANT value;
    VariantInit(&value);
    value.vt = VT_I4;
    if (auto conversion = compartment(kCompartmentConversion)) {
        value.lVal = open ? kModeNative : kModeAlphanumeric;
        conversion->SetValue(clientId_, &value);
    }
    if (auto openClose = compartment(kCompartmentOpenClose)) {
        value.lVal = open ? 1 : 0;
        openClose->SetValue(clientId_, &value); // OnChange follows
    } else {
        openChanged(open);
    }
}

// A global compartment: every application sees the same.
ComPtr<ITfCompartment> TextService::globalCompartment(const GUID &which) const {
    ComPtr<ITfCompartment> result;
    ComPtr<ITfCompartmentMgr> manager;
    if (threadMgr_ && SUCCEEDED(threadMgr_->GetGlobalCompartment(manager.put())) && manager) {
        manager->GetCompartment(which, result.put());
    }
    return result;
}

long TextService::globalNumber(const GUID &which) const {
    const auto compartment = globalCompartment(which);
    if (!compartment) {
        return 0;
    }
    VARIANT value;
    VariantInit(&value);
    const long result =
        SUCCEEDED(compartment->GetValue(&value)) && value.vt == VT_I4 ? value.lVal : 0;
    VariantClear(&value);
    return result;
}

void TextService::setGlobalNumber(const GUID &which, long number) {
    if (auto compartment = globalCompartment(which)) {
        VARIANT value;
        VariantInit(&value);
        value.vt = VT_I4;
        value.lVal = number;
        compartment->SetValue(clientId_, &value);
    }
}

bool TextService::learningPaused() const { return globalNumber(kCompartmentLearningPaused) != 0; }

void TextService::setLearningPaused(bool paused) {
    setGlobalNumber(kCompartmentLearningPaused, paused ? 1 : 0);
}

// The settings as they are now, in the number that tells what was switched: once they are
// written again, that is over in every application.
long TextService::settingsMark() const {
    const auto time = static_cast<unsigned long long>(configTime_.time_since_epoch().count());
    return static_cast<long>((time ^ (time >> 27)) & 0x7ffffff) << 4;
}

void TextService::switchSettings(const Switched &what) {
    const long now = globalNumber(kCompartmentSwitched);
    Switched all = (now & ~15L) == settingsMark() ? Switched::from(now & 15) : Switched();
    all.live = what.live ? what.live : all.live;
    all.western = what.western ? what.western : all.western;
    all.apply(config_);
    switched_ = settingsMark() | static_cast<long>(all.code());
    setGlobalNumber(kCompartmentSwitched, switched_);
}

void TextService::showMenu(POINT pt) {
    enum : UINT { kOpen = 1, kPauseLearning, kSettings };
    HMENU menu = CreatePopupMenu();
    if (!menu) {
        return;
    }
    AppendMenuW(menu, MF_STRING | (open_ ? MF_CHECKED : 0), kOpen, L"ひらがな入力");
    if (config_.enableLearning) {
        AppendMenuW(menu, MF_STRING | (learningPaused() ? MF_CHECKED : 0), kPauseLearning,
                    L"学習を止める");
    }
    if (!inAppContainer()) { // a sandboxed application cannot start a program
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(menu, MF_STRING, kSettings, L"設定...");
    }
    // The menu runs a message loop: the input method may go away meanwhile.
    ComPtr<TextService> self(this);
    HWND owner = GetFocus();
    if (!owner) {
        owner = messageWindow_;
    }
    const UINT chosen = TrackPopupMenuEx(
        menu, TPM_RETURNCMD | TPM_NONOTIFY | TPM_RIGHTBUTTON | TPM_BOTTOMALIGN, pt.x, pt.y, owner,
        nullptr);
    DestroyMenu(menu);
    if (!session_) {
        return;
    }
    if (chosen == kOpen) {
        setOpen(!open_);
    } else if (chosen == kPauseLearning) {
        setLearningPaused(!learningPaused());
    } else if (chosen == kSettings) {
        openSettings();
    }
}

void TextService::toggleOpen() {
    // The system may already have toggled for the same key press (the
    // 半角/全角 hotkey); do not undo it.
    if (GetTickCount64() - lastOpenChange_ < 150) {
        return;
    }
    setOpen(!open_);
}

void TextService::openChanged(bool open) {
    lastOpenChange_ = GetTickCount64();
    open_ = open;
    if (!open && session_) {
        session_->reset(); // commit what was being typed
        requestEdit();
    }
    if (modeButton_) {
        modeButton_->setOpen(open);
    }
    preserveKeys();
    showMode();
}

// あ or A next to the caret, for a moment.
void TextService::showMode() {
    BOOL focused = FALSE;
    if (!showMode_ || !started_ || !messageWindow_ ||
        FAILED(threadMgr_->IsThreadFocus(&focused)) || !focused) {
        return;
    }
    Op op;
    op.notice = op.mode = true;
    op.view.candidates.push_back({open_ ? "あ" : "A", ""});
    ops_.push_back(std::move(op));
    SetTimer(messageWindow_, kNoticeTimer, kModeMs, nullptr);
    requestEdit();
}

STDMETHODIMP TextService::OnChange(REFGUID guid) {
    if (IsEqualGUID(guid, kCompartmentOpenClose)) {
        const bool open = readOpen();
        if (open != open_) {
            openChanged(open);
        } else {
            lastOpenChange_ = GetTickCount64();
        }
    }
    return S_OK;
}

// Focus and composition ------------------------------------------------------

STDMETHODIMP TextService::OnSetFocus(ITfDocumentMgr *focus, ITfDocumentMgr *) {
    if (session_ && (session_->composing() || session_->busy())) {
        session_->reset(); // commit into the document losing focus
        requestEdit();
    }
    if (session_) {
        session_->forgetCommit();
    }
    watchCaret(nullptr);
    selectedText_.clear();
    focusContext_.reset();
    askedContext_.reset();
    arriving_ = false;
    if (focus) {
        focus->GetTop(focusContext_.put());
    }
    leftContext_.reset();
    rightContext_.clear();
    lineBreak_.clear();
    sensitive_ = false;
    if (candidateWindow_) {
        candidateWindow_->hide();
    }
    refreshConfig();
    fieldKnown_ = false;
    enterField();
    return S_OK;
}

// What kind of field it is may only be known once a key is pressed there.
void TextService::enterField() {
    if (fieldKnown_ || !focusContext_ || asciiFields_.empty()) {
        return;
    }
    fieldKind_ = FieldKind::Other;
    const ComPtr<ITfContext> field = focusContext_;
    fieldKnown_ = editNow(field.get(), TF_ES_READ,
                          [&](TfEditCookie ec) { readInputScope(ec, field.get()); });
    if (!fieldKnown_) {
        return;
    }
    if (const auto turn = fieldSwitch_.enter(startsOffIn(asciiFields_, fieldKind_), open_)) {
        setOpen(*turn);
    }
}

STDMETHODIMP TextService::OnCompositionTerminated(TfEditCookie ec, ITfComposition *composition) {
    // The application ended the composition (e.g. a click elsewhere); the
    // text stays where it is.
    if (composition_ && composition_.get() == composition) {
        if (compositionContext_) {
            ComPtr<ITfRange> range;
            if (SUCCEEDED(composition_->GetRange(range.put()))) {
                clearAttributes(ec, compositionContext_.get(), range.get());
            }
        }
        composition_.reset();
        compositionContext_.reset();
    }
    if (session_) {
        session_->abandon();
        ops_.clear(); // nothing left to show
        shownView_ = SessionView();
    }
    if (candidateWindow_) {
        candidateWindow_->hide();
    }
    return S_OK;
}

// Edits ----------------------------------------------------------------------

void TextService::requestEdit() {
    if (ops_.empty()) {
        return;
    }
    ComPtr<ITfContext> context = composition_ ? compositionContext_ : focusContext_;
    if (!context) {
        ops_.clear();
        if (candidateWindow_) {
            candidateWindow_->hide();
        }
        return;
    }
    ComPtr<TextService> self(this);
    if (const ComPtr<ITfContext> text = textContext(context.get()); !(text == context)) {
        // An old field: what is deleted goes before anything is composed again, and
        // while that is there its text cannot be read.
        readAround();
        while (text && !ops_.empty() && ops_.front().erase) {
            const Op op = std::move(ops_.front());
            ops_.erase(ops_.begin());
            editNow(text.get(), TF_ES_READWRITE,
                    [&](TfEditCookie ec) { erase(ec, text.get(), op); });
        }
        if (ops_.empty()) {
            return;
        }
    }
    auto *session = new (std::nothrow) EditSession(
        [self, context](TfEditCookie ec) { return self->applyOps(ec, context.get()); });
    if (!session) {
        return;
    }
    HRESULT result = S_OK;
    // Synchronous when possible (inside key handling), otherwise as soon as
    // the document allows; queued edits are applied in order either way.
    context->RequestEditSession(clientId_, session, TF_ES_ASYNCDONTCARE | TF_ES_READWRITE,
                                &result);
    session->Release();
}

HRESULT TextService::applyOps(TfEditCookie ec, ITfContext *context) {
    std::vector<Op> ops;
    ops.swap(ops_);
    if (ops.empty()) {
        return S_OK;
    }
    const ComPtr<ITfContext> text = textContext(context);
    const bool whole = text.get() == context;
    for (const auto &op : ops) {
        if (op.erase && whole) {
            erase(ec, context, op);
        } else if (op.erase) {
            if (text) {
                editNow(text.get(), TF_ES_READWRITE,
                        [&](TfEditCookie cookie) { erase(cookie, text.get(), op); });
            }
        } else if (op.commit) {
            std::wstring written = widen(op.text), right = widen(op.right);
            const std::wstring lineBreak = this->lineBreak(); // (of a phrase, or several lines)
            for (std::wstring *part : {&written, &right}) {
                for (size_t at = 0; (at = part->find(L'\n', at)) != std::wstring::npos;
                     at += lineBreak.size()) {
                    part->replace(at, 1, lineBreak);
                }
            }
            commitText(ec, context, written, right);
        } else if (op.moveRight) {
            moveCaretRight(ec, context);
        } else {
            showComposition(ec, context, op.view);
            shownView_ = op.view;
            noticeShown_ = op.notice;
            modeShown_ = op.mode;
        }
    }
    if (whole) {
        readSurroundings(ec, context);
    } else {
        readInputScope(ec, context);
        // (The field gets what was committed in messages, once this edit is over.)
        if (messageWindow_ &&
            std::any_of(ops.begin(), ops.end(), [](const Op &op) { return op.commit; })) {
            arriving_ = PostMessageW(messageWindow_, kArrivedMessage, 0, 0) != FALSE;
            arriveUntil_ = GetTickCount64() + kMaxArrivingMs;
            looks_ = 0;
        }
    }
    updateCandidateWindow(ec, context);
    if (session_ && session_->offering()) {
        watchCaret(text ? text.get() : context, !whole);
    } else {
        watchCaret(nullptr);
    }
    return S_OK;
}

// Which text a field has ------------------------------------------------------

bool TextService::keyboardDisabled(ITfContext *context) const {
    const ComPtr<ITfContext> field(context);
    return hasBits(field, kCompartmentKeyboardDisabled, ~0L) ||
           hasBits(field, kCompartmentEmptyContext, ~0L);
}

ComPtr<ITfContext> TextService::textContext(ITfContext *context) const {
    auto transitory = [](const ComPtr<ITfContext> &one) {
        TF_STATUS status{};
        return SUCCEEDED(one->GetStatus(&status)) &&
               (status.dwStaticFlags & TF_SS_TRANSITORY) != 0;
    };
    const ComPtr<ITfContext> composed(context);
    ComPtr<ITfDocumentMgr> document;
    if (!composed || composed == askedContext_ || !transitory(composed) ||
        FAILED(composed->GetDocumentMgr(document.put())) || !document) {
        return composed;
    }
    Variant value;
    ComPtr<ITfDocumentMgr> parent;
    if (readCompartment(document, kCompartmentTransitoryParent, value) &&
        value->vt == VT_UNKNOWN && value->punkVal &&
        SUCCEEDED(value->punkVal->QueryInterface(__uuidof(ITfDocumentMgr), parent.putVoid())) &&
        parent && !(parent == document)) {
        ComPtr<ITfContext> text;
        if (FAILED(parent->GetTop(text.put())) || !text || transitory(text)) {
            return nullptr;
        }
        return text;
    }
    // (Browsers have contexts of this kind as well, which do tell their text.)
    if (hasBits(document, kCompartmentMadeUp, 1)) {
        return nullptr;
    }
    return composed;
}

// Whether the text of an old field has yet to get what was committed.
bool TextService::arriving() {
    const ComPtr<ITfContext> composed = composition_ ? compositionContext_ : focusContext_;
    const ComPtr<ITfContext> text = textContext(composed.get());
    if (!text || text == composed) {
        return false;
    }
    if (arriving_ && hasArrived(text.get())) {
        arriving_ = false;
    }
    return arriving_ ||
           std::any_of(ops_.begin(), ops_.end(), [](const Op &op) { return op.commit; });
}

// Whether what is left of the caret is what should be there by now (leftContext_).
bool TextService::hasArrived(ITfContext *text) {
    if (!leftContext_) {
        return true; // (nobody knows)
    }
    std::optional<std::wstring> left;
    editNow(text, TF_ES_READ, [&](TfEditCookie ec) {
        TF_SELECTION selection{};
        ULONG fetched = 0;
        if (SUCCEEDED(text->GetSelection(ec, TF_DEFAULT_SELECTION, 1, &selection, &fetched)) &&
            fetched == 1) {
            ComPtr<ITfRange> caret;
            caret.attach(selection.range);
            left = textLeftOf(ec, caret.get());
        }
    });
    if (!left) {
        return false;
    }
    // (No more than so much of either is known.)
    const bool all = left->size() < static_cast<size_t>(kContextLength) - 1;
    const std::wstring now = withLineFeeds(*left), want = withLineFeeds(widen(*leftContext_));
    const size_t length = all ? want.size() : std::min(want.size(), now.size());
    return now.size() >= length &&
           now.compare(now.size() - length, length, want, want.size() - length, length) == 0;
}

// Goes on with the keys that wait for it.
void TextService::lookWhetherArrived() {
    if (arriving()) {
        if (!arriving_) {
            return; // (it is still to be committed)
        }
        if (GetTickCount64() < arriveUntil_) {
            if (++looks_ >= kLooksAtOnce || !PostMessageW(messageWindow_, kArrivedMessage, 0, 0)) {
                SetTimer(messageWindow_, kArrivedTimer, kArrivedMs, nullptr);
            }
            return;
        }
        if (session_ && session_->commitLost()) {
            requestEdit();
        }
    }
    arriving_ = false; // (nobody looks any more)
    if (session_ && !returning_ && session_->keyArrived()) {
        requestEdit();
    }
}

bool TextService::editNow(ITfContext *context, DWORD access,
                          const std::function<void(TfEditCookie)> &edit) {
    bool done = false;
    auto *session = new (std::nothrow) EditSession([&](TfEditCookie ec) {
        edit(ec);
        done = true;
        return S_OK;
    });
    if (!session) {
        return false;
    }
    HRESULT result = E_FAIL;
    context->RequestEditSession(clientId_, session, TF_ES_SYNC | access, &result);
    session->Release();
    return done;
}

bool TextService::readNow(const std::function<void(TfEditCookie, ITfContext *)> &read) {
    const ComPtr<ITfContext> field = focusContext_;
    const ComPtr<ITfContext> text = textContext(field.get());
    if (field && !(text == field)) { // (which tells what kind of field it is)
        editNow(field.get(), TF_ES_READ,
                [&](TfEditCookie ec) { readInputScope(ec, field.get()); });
    }
    return text &&
           editNow(text.get(), TF_ES_READ, [&](TfEditCookie ec) { read(ec, text.get()); });
}

// The caret may have moved since what is around it was read. (Not while something
// is composed, nor when what was done is not in the text yet.)
void TextService::readAround() {
    if (composition_ || arriving() ||
        std::any_of(ops_.begin(), ops_.end(), [](const Op &op) { return op.changesText(); })) {
        return;
    }
    if (!readNow([this](TfEditCookie ec, ITfContext *context) { readSurroundings(ec, context); }) &&
        !textContext(focusContext_.get())) {
        leftContext_.reset(); // (nobody knows)
        rightContext_.clear();
    }
}

// Longer than anything that can be done with: the text is longer still (a character
// is two units at most, and so is a line break).
std::string TextService::readRange(TfEditCookie ec, ITfRange *range) {
    std::wstring text(kMaxSelection * 2 + 1, L'\0');
    ULONG read = 0;
    if (FAILED(range->GetText(ec, 0, text.data(), static_cast<ULONG>(text.size()), &read))) {
        return {};
    }
    text.resize(read);
    noteLineBreak(text);
    // (A picture among it would be lost.)
    return text.find(static_cast<wchar_t>(TS_CHAR_EMBEDDED)) == std::wstring::npos
               ? narrow(withLineFeeds(text))
               : std::string();
}

void TextService::noteLineBreak(std::wstring_view text) {
    if (auto found = lineBreakOf(text); !found.empty()) {
        lineBreak_ = std::move(found);
    }
}

// RichEdit has one character for a line break. It takes two as well, but TSF
// goes on telling the text from before then (SetText returns S_FALSE).
std::wstring TextService::lineBreak() const {
    return !lineBreak_.empty() ? lineBreak_ : inRichEdit() ? L"\r" : L"\r\n";
}

void TextService::erase(TfEditCookie ec, ITfContext *context, const Op &op) {
    if (!op.right.empty()) {
        eraseAfterCaret(ec, context, widen(op.right));
    }
    eraseBeforeCaret(ec, context, widen(op.text));
}

void TextService::eraseAfterCaret(TfEditCookie ec, ITfContext *context, const std::wstring &text) {
    TF_SELECTION selection{};
    ULONG fetched = 0;
    if (FAILED(context->GetSelection(ec, TF_DEFAULT_SELECTION, 1, &selection, &fetched)) ||
        fetched != 1) {
        return;
    }
    ComPtr<ITfRange> after;
    after.attach(selection.range);
    after->Collapse(ec, TF_ANCHOR_END);
    for (const wchar_t *lineBreak : {L"\r\n", L"\r", L"\n"}) { // (see eraseBeforeCaret)
        std::wstring want;
        for (const wchar_t c : text) {
            want += c == L'\n' ? std::wstring(lineBreak) : std::wstring(1, c);
        }
        ComPtr<ITfRange> range;
        if (FAILED(after->Clone(range.put()))) {
            return;
        }
        const LONG length = static_cast<LONG>(want.size());
        LONG moved = 0;
        std::wstring found(want.size(), L'\0');
        ULONG read = 0;
        if (SUCCEEDED(range->ShiftEnd(ec, length, &moved, nullptr)) &&
            SUCCEEDED(range->GetText(ec, 0, found.data(), static_cast<ULONG>(length), &read)) &&
            read == want.size() && found == want) {
            range->SetText(ec, 0, L"", 0);
            return;
        }
    }
}

void TextService::eraseBeforeCaret(TfEditCookie ec, ITfContext *context,
                                   const std::wstring &text) {
    TF_SELECTION selection{};
    ULONG fetched = 0;
    if (FAILED(context->GetSelection(ec, TF_DEFAULT_SELECTION, 1, &selection, &fetched)) ||
        fetched != 1) {
        return;
    }
    ComPtr<ITfRange> before;
    before.attach(selection.range);
    before->Collapse(ec, TF_ANCHOR_START);
    // Applications keep the line breaks of a phrase in different ways, or
    // tell the sign that stood for them in the composition (see lineBreak).
    ComPtr<ITfRange> range;
    for (const wchar_t *lineBreak : {L"\r\n", L"\r", L"\n", L"\u23CE"}) {
        std::wstring want;
        for (const wchar_t c : text) {
            want += c == L'\n' ? std::wstring(lineBreak) : std::wstring(1, c);
        }
        ComPtr<ITfRange> candidate;
        if (FAILED(before->Clone(candidate.put()))) {
            return;
        }
        const LONG length = static_cast<LONG>(want.size());
        LONG moved = 0;
        std::wstring found(want.size(), L'\0');
        ULONG read = 0;
        if (SUCCEEDED(candidate->ShiftStart(ec, -length, &moved, nullptr)) &&
            SUCCEEDED(candidate->GetText(ec, 0, found.data(), static_cast<ULONG>(length), &read)) &&
            read == want.size() && found == want) {
            range = candidate;
            break;
        }
    }
    if (!range) {
        return;
    }
    range->SetText(ec, 0, L"", 0);
    TF_SELECTION caret{};
    caret.range = range.get();
    caret.style.ase = TF_AE_NONE;
    caret.style.fInterimChar = FALSE;
    context->SetSelection(ec, 1, &caret);
}

bool TextService::startComposition(TfEditCookie ec, ITfContext *context) {
    ComPtr<ITfInsertAtSelection> insert;
    ComPtr<ITfContextComposition> contextComposition;
    ComPtr<ITfContext> ctx(context);
    if (FAILED(ctx.as(insert)) || FAILED(ctx.as(contextComposition))) {
        return false;
    }
    ComPtr<ITfRange> range;
    if (FAILED(insert->InsertTextAtSelection(ec, TF_IAS_QUERYONLY, nullptr, 0, range.put())) ||
        !range) {
        return false;
    }
    ComPtr<ITfComposition> composition;
    if (FAILED(contextComposition->StartComposition(
            ec, range.get(), static_cast<ITfCompositionSink *>(this), composition.put())) ||
        !composition) {
        return false;
    }
    composition_ = composition;
    compositionContext_ = ctx;
    TF_SELECTION selection{};
    selection.range = range.get();
    selection.style.ase = TF_AE_NONE;
    selection.style.fInterimChar = FALSE;
    context->SetSelection(ec, 1, &selection);
    return true;
}

void TextService::clearAttributes(TfEditCookie ec, ITfContext *context, ITfRange *range) {
    ComPtr<ITfProperty> property;
    if (SUCCEEDED(context->GetProperty(kPropAttribute, property.put()))) {
        property->Clear(ec, range);
    }
}

void TextService::endComposition(TfEditCookie ec, ITfContext *context) {
    if (!composition_) {
        return;
    }
    ComPtr<ITfRange> range;
    if (SUCCEEDED(composition_->GetRange(range.put()))) {
        clearAttributes(ec, context, range.get());
    }
    composition_->EndComposition(ec);
    composition_.reset();
    compositionContext_.reset();
}

void TextService::moveCaretRight(TfEditCookie ec, ITfContext *context) {
    TF_SELECTION selection{};
    ULONG fetched = 0;
    if (FAILED(context->GetSelection(ec, TF_DEFAULT_SELECTION, 1, &selection, &fetched)) ||
        fetched != 1) {
        return;
    }
    ComPtr<ITfRange> caret;
    caret.attach(selection.range);
    LONG moved = 0;
    caret->Collapse(ec, TF_ANCHOR_END);
    caret->ShiftEnd(ec, 1, &moved, nullptr);
    caret->Collapse(ec, TF_ANCHOR_END);
    TF_SELECTION to{};
    to.range = caret.get();
    to.style.ase = TF_AE_NONE;
    to.style.fInterimChar = FALSE;
    context->SetSelection(ec, 1, &to);
}

// `right` goes right of the caret.
void TextService::commitText(TfEditCookie ec, ITfContext *context, const std::wstring &left,
                             const std::wstring &right) {
    const std::wstring text = left + right;
    if (!composition_ && !startComposition(ec, context)) {
        return;
    }
    ComPtr<ITfRange> range;
    if (FAILED(composition_->GetRange(range.put()))) {
        return;
    }
    range->SetText(ec, 0, text.c_str(), static_cast<LONG>(text.size()));
    clearAttributes(ec, context, range.get());
    // Caret after the committed text.
    ComPtr<ITfRange> caret;
    if (SUCCEEDED(range->Clone(caret.put()))) {
        if (!right.empty()) {
            LONG moved = 0;
            caret->ShiftEnd(ec, -static_cast<LONG>(right.size()), &moved, nullptr);
        }
        caret->Collapse(ec, TF_ANCHOR_END);
        TF_SELECTION selection{};
        selection.range = caret.get();
        selection.style.ase = TF_AE_NONE;
        selection.style.fInterimChar = FALSE;
        context->SetSelection(ec, 1, &selection);
    }
    endComposition(ec, context);
}

void TextService::showComposition(TfEditCookie ec, ITfContext *context, const SessionView &view) {
    const std::string preedit = view.preeditText();
    if (preedit.empty()) {
        if (composition_) {
            ComPtr<ITfRange> range;
            if (SUCCEEDED(composition_->GetRange(range.put()))) {
                range->SetText(ec, 0, L"", 0);
            }
            endComposition(ec, context);
        }
        return;
    }
    if (!composition_ && !startComposition(ec, context)) {
        return;
    }
    ComPtr<ITfRange> range;
    if (FAILED(composition_->GetRange(range.put()))) {
        return;
    }
    const std::wstring text = widen(preedit);
    range->SetText(ec, 0, text.c_str(), static_cast<LONG>(text.size()));

    // Underline: dotted while typing, thick on the segment being converted.
    ComPtr<ITfProperty> property;
    if (SUCCEEDED(context->GetProperty(kPropAttribute, property.put()))) {
        LONG offset = 0;
        for (const auto &segment : view.preedit) {
            const LONG length = utf16Length(segment.text);
            ComPtr<ITfRange> part;
            if (length > 0 && SUCCEEDED(range->Clone(part.put()))) {
                LONG moved = 0;
                part->Collapse(ec, TF_ANCHOR_START);
                part->ShiftEnd(ec, offset + length, &moved, nullptr);
                part->ShiftStart(ec, offset, &moved, nullptr);
                VARIANT value;
                VariantInit(&value);
                value.vt = VT_I4;
                value.lVal = static_cast<LONG>(segment.highlighted ? convertedAtom_ : inputAtom_);
                property->SetValue(ec, part.get(), &value);
            }
            offset += length;
        }
    }

    ComPtr<ITfRange> caret;
    if (SUCCEEDED(range->Clone(caret.put()))) {
        LONG moved = 0;
        caret->Collapse(ec, TF_ANCHOR_START);
        caret->ShiftEnd(ec, utf16Length(preedit.substr(0, std::min(view.cursor, preedit.size()))),
                        &moved, nullptr);
        caret->Collapse(ec, TF_ANCHOR_END);
        TF_SELECTION selection{};
        selection.range = caret.get();
        selection.style.ase = TF_AE_NONE;
        selection.style.fInterimChar = FALSE;
        context->SetSelection(ec, 1, &selection);
    }
}

void TextService::updateCandidateWindow(TfEditCookie ec, ITfContext *context) {
    if (!candidateWindow_) {
        return;
    }
    if (shownView_.candidates.empty() && shownView_.aux.empty()) {
        candidateWindow_->hide();
        return;
    }
    RECT rect{};
    bool found = false;
    ComPtr<ITfRange> range;
    if (composition_) {
        composition_->GetRange(range.put());
    } else { // a notice
        TF_SELECTION selection{};
        ULONG fetched = 0;
        if (SUCCEEDED(context->GetSelection(ec, TF_DEFAULT_SELECTION, 1, &selection, &fetched)) &&
            fetched == 1) {
            range.attach(selection.range);
        }
    }
    if (range) {
        ComPtr<ITfContextView> view;
        BOOL clipped = FALSE;
        if (SUCCEEDED(context->GetActiveView(view.put())) &&
            SUCCEEDED(view->GetTextExt(ec, range.get(), &rect, &clipped))) {
            found = rect.bottom > rect.top || rect.right > rect.left;
        }
    }
    if (!found) {
        // The document has no layout yet: use the caret.
        GUITHREADINFO info{sizeof(info)};
        if (GetGUIThreadInfo(GetCurrentThreadId(), &info) && info.hwndCaret) {
            rect = info.rcCaret;
            MapWindowPoints(info.hwndCaret, nullptr, reinterpret_cast<POINT *>(&rect), 2);
            found = true;
        }
    }
    if (found) {
        anchor_ = rect;
    } else if (modeShown_) { // (nowhere to type, perhaps)
        candidateWindow_->hide();
        return;
    }
    candidateWindow_->show(shownView_, anchor_, modeShown_);
}

// Where the next text goes: the composition, or else the selection.
ComPtr<ITfRange> TextService::placeIn(TfEditCookie ec, ITfContext *context) const {
    ComPtr<ITfRange> place;
    if (composition_) {
        composition_->GetRange(place.put());
    } else {
        TF_SELECTION selection{};
        ULONG fetched = 0;
        if (SUCCEEDED(context->GetSelection(ec, TF_DEFAULT_SELECTION, 1, &selection, &fetched)) &&
            fetched == 1) {
            place.attach(selection.range);
        }
    }
    return place;
}

// The end of the text left of a range.
std::optional<std::wstring> TextService::textLeftOf(TfEditCookie ec, ITfRange *range) {
    ComPtr<ITfRange> left;
    LONG moved = 0;
    wchar_t buffer[kContextLength + 1] = {};
    ULONG length = 0;
    if (FAILED(range->Clone(left.put())) || FAILED(left->Collapse(ec, TF_ANCHOR_START)) ||
        FAILED(left->ShiftStart(ec, -kContextLength, &moved, nullptr)) ||
        FAILED(left->GetText(ec, 0, buffer, kContextLength, &length))) {
        return std::nullopt;
    }
    std::wstring_view text(buffer, length);
    noteLineBreak(text);
    if (!text.empty() && text[0] >= 0xDC00 && text[0] < 0xE000) {
        text.remove_prefix(1); // half a character
    }
    return std::wstring(text);
}

void TextService::readSurroundings(TfEditCookie ec, ITfContext *context) {
    const ComPtr<ITfRange> anchor = placeIn(ec, context);
    if (!anchor) {
        return;
    }
    // Text left of it: the context for zenz.
    if (const auto left = textLeftOf(ec, anchor.get())) {
        leftContext_ = narrow(*left);
    }
    // And right of it (typing in the middle of a sentence).
    ComPtr<ITfRange> right;
    rightContext_.clear();
    if (SUCCEEDED(anchor->Clone(right.put()))) {
        LONG moved = 0;
        right->Collapse(ec, TF_ANCHOR_END);
        if (SUCCEEDED(right->ShiftEnd(ec, kContextLength, &moved, nullptr))) {
            wchar_t buffer[kContextLength + 1] = {};
            ULONG length = 0;
            if (SUCCEEDED(right->GetText(ec, 0, buffer, kContextLength, &length))) {
                std::wstring_view text(buffer, length);
                noteLineBreak(text);
                if (!text.empty() && text.back() >= 0xD800 && text.back() < 0xDC00) {
                    text.remove_suffix(1); // half a character
                }
                rightContext_ = narrow(withLineFeeds(std::wstring(text)));
            }
        }
    }
    if (context == (composition_ ? compositionContext_ : focusContext_).get()) {
        readInputScope(ec, context); // (else that is asked elsewhere: see readNow)
    }
}

// Password fields: nothing is learned.
void TextService::readInputScope(TfEditCookie ec, ITfContext *context) {
    const ComPtr<ITfRange> anchor = placeIn(ec, context);
    if (!anchor) {
        return;
    }
    sensitive_ = false;
    fieldKind_ = FieldKind::Other;
    ComPtr<ITfReadOnlyProperty> property;
    if (SUCCEEDED(context->GetAppProperty(kPropInputScope, property.put())) && property) {
        VARIANT value;
        VariantInit(&value);
        if (SUCCEEDED(property->GetValue(ec, anchor.get(), &value)) && value.vt == VT_UNKNOWN &&
            value.punkVal) {
            ITfInputScope *scope = nullptr;
            if (SUCCEEDED(value.punkVal->QueryInterface(__uuidof(ITfInputScope),
                                                        reinterpret_cast<void **>(&scope)))) {
                InputScope *scopes = nullptr;
                UINT count = 0;
                if (SUCCEEDED(scope->GetInputScopes(&scopes, &count))) {
                    for (UINT i = 0; i < count; ++i) {
                        switch (static_cast<int>(scopes[i])) {
                        case IS_PASSWORD:
                        case 61: // IS_PRIVATE: not to be learned
                        case 63: // IS_NUMERIC_PASSWORD
                        case 64: // IS_NUMERIC_PIN
                        case 65: // IS_ALPHANUMERIC_PIN
                        case 66: // IS_ALPHANUMERIC_PIN_SET
                            sensitive_ = true;
                            break;
                        case IS_EMAIL_USERNAME:
                        case IS_EMAIL_SMTPEMAILADDRESS:
                        case 60: // IS_EMAILNAME_OR_ADDRESS
                            fieldKind_ = FieldKind::Email;
                            break;
                        case IS_TELEPHONE_FULLTELEPHONENUMBER:
                        case IS_TELEPHONE_COUNTRYCODE:
                        case IS_TELEPHONE_AREACODE:
                        case IS_TELEPHONE_LOCALNUMBER:
                            fieldKind_ = FieldKind::Phone;
                            break;
                        case IS_DIGITS:
                        case IS_NUMBER:
                            fieldKind_ = FieldKind::Number;
                            break;
                        case IS_URL:
                            fieldKind_ = FieldKind::Url;
                            break;
                        default:
                            break;
                        }
                    }
                    CoTaskMemFree(scopes);
                }
                scope->Release();
            }
        }
        VariantClear(&value);
    }
}

// Converting again what an application asks for -------------------------------

STDMETHODIMP TextService::GetType(GUID *guid) {
    if (!guid) {
        return E_INVALIDARG;
    }
    *guid = kClsid;
    return S_OK;
}

STDMETHODIMP TextService::GetDescription(BSTR *description) {
    return GetDisplayName(description);
}

STDMETHODIMP TextService::GetFunction(REFGUID, REFIID riid, IUnknown **out) {
    if (!out) {
        return E_INVALIDARG;
    }
    *out = nullptr;
    if (!IsEqualIID(riid, __uuidof(ITfFnReconversion))) {
        return E_NOINTERFACE;
    }
    *out = static_cast<ITfFnReconversion *>(this);
    AddRef();
    return S_OK;
}

STDMETHODIMP TextService::GetDisplayName(BSTR *name) {
    if (!name) {
        return E_INVALIDARG;
    }
    *name = SysAllocString(kDisplayName);
    return *name ? S_OK : E_OUTOFMEMORY;
}

ComPtr<ITfContext> TextService::reconvertibleIn(ITfRange *range) {
    ComPtr<ITfContext> context;
    if (!session_ || session_->composing() || session_->busy() ||
        FAILED(range->GetContext(context.put())) || !context || keyboardDisabled(context.get()) ||
        keyboardDisabled(focusContext_.get())) { // (which the text of an old field is not in)
        return nullptr;
    }
    std::string text;
    editNow(context.get(), TF_ES_READ, [&](TfEditCookie ec) { text = readRange(ec, range); });
    if (!session_->canReconvert(text)) {
        return nullptr;
    }
    return context;
}

STDMETHODIMP TextService::QueryRange(ITfRange *range, ITfRange **newRange, BOOL *convertible) {
    if (newRange) {
        *newRange = nullptr;
    }
    if (convertible) {
        *convertible = FALSE;
    }
    if (!range) {
        return E_INVALIDARG;
    }
    if (!reconvertibleIn(range)) {
        return S_OK;
    }
    if (newRange && FAILED(range->Clone(newRange))) {
        return E_FAIL;
    }
    if (convertible) {
        *convertible = TRUE;
    }
    return S_OK;
}

// (Candidates for the menu itself: it would have to wait until they are there.)
STDMETHODIMP TextService::GetReconversion(ITfRange *, ITfCandidateList **candidates) {
    if (!candidates) {
        return E_INVALIDARG;
    }
    *candidates = nullptr;
    return E_NOTIMPL;
}

STDMETHODIMP TextService::Reconvert(ITfRange *range) {
    if (!range) {
        return E_INVALIDARG;
    }
    ComPtr<TextService> self(this);
    const ComPtr<ITfContext> context = reconvertibleIn(range);
    bool selected = false;
    if (context) { // what is composed takes the place of what is selected
        editNow(context.get(), TF_ES_READWRITE, [&](TfEditCookie ec) {
            TF_SELECTION selection{};
            selection.range = range;
            selection.style.ase = TF_AE_END;
            selection.style.fInterimChar = FALSE;
            selected = SUCCEEDED(context->SetSelection(ec, 1, &selection));
        });
    }
    if (!selected) {
        return E_FAIL;
    }
    if (!(textContext(focusContext_.get()) == context)) {
        focusContext_ = askedContext_ = context;
    }
    if (!open_) {
        setOpen(true); // (the keys choose from the candidates)
    }
    if (!session_ || !session_->reconvert()) {
        return E_FAIL;
    }
    requestEdit();
    waitForReading();
    return S_OK;
}

// An application that knows nothing of TSF gives the text for this call only: what is
// composed must be there when it returns, once it is known how the text reads.
void TextService::waitForReading() {
    const ULONGLONG until = GetTickCount64() + kReadingMs;
    while (session_ && session_->busy() && !composition_ && messageWindow_) {
        MSG message;
        if (PeekMessageW(&message, messageWindow_, kResultMessage, kResultMessage, PM_REMOVE)) {
            DispatchMessageW(&message);
            continue;
        }
        const ULONGLONG now = GetTickCount64();
        if (now >= until || !resultEvent_ ||
            WaitForSingleObject(resultEvent_, static_cast<DWORD>(until - now)) != WAIT_OBJECT_0) {
            return; // (it comes later, as after a key)
        }
    }
}

// Display attributes ---------------------------------------------------------

STDMETHODIMP TextService::EnumDisplayAttributeInfo(IEnumTfDisplayAttributeInfo **out) {
    return createDisplayAttributeEnum(out);
}

STDMETHODIMP TextService::GetDisplayAttributeInfo(REFGUID guid, ITfDisplayAttributeInfo **out) {
    if (!out) {
        return E_INVALIDARG;
    }
    *out = nullptr;
    if (IsEqualGUID(guid, kAttrInput)) {
        return createDisplayAttributeInfo(AttrKind::Input, out);
    }
    if (IsEqualGUID(guid, kAttrConverted)) {
        return createDisplayAttributeInfo(AttrKind::Converted, out);
    }
    return E_INVALIDARG;
}

} // namespace aster::win
