#pragma once

#include "apps.h"
#include "candidateelement.h"
#include "candidatewindow.h"
#include "common.h"
#include "comptr.h"
#include "dictionary.h"
#include "extras.h"
#include "keys.h"
#include "meanings.h"
#include "shortcodes.h"
#include "pipebackend.h"
#include "session.h"
#include "wordlist.h"

#include "tsfcompat.h"

#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace aster::win {

class InputModeButton;

// Aster's TSF text input processor. TSF creates one per UI thread that uses
// it; it runs a Session and draws it into the focused document.
class TextService final : public ITfTextInputProcessorEx,
                          public ITfThreadMgrEventSink,
                          public ITfKeyEventSink,
                          public ITfCompositionSink,
                          public ITfDisplayAttributeProvider,
                          public ITfCompartmentEventSink,
                          public ITfTextEditSink,
                          public ITfFunctionProvider,
                          public ITfFnReconversion {
public:
    TextService();

    // IUnknown
    STDMETHODIMP QueryInterface(REFIID riid, void **ppv) override;
    STDMETHODIMP_(ULONG) AddRef() override;
    STDMETHODIMP_(ULONG) Release() override;

    // ITfTextInputProcessor(Ex)
    STDMETHODIMP Activate(ITfThreadMgr *threadMgr, TfClientId clientId) override;
    STDMETHODIMP ActivateEx(ITfThreadMgr *threadMgr, TfClientId clientId, DWORD flags) override;
    STDMETHODIMP Deactivate() override;

    // ITfThreadMgrEventSink
    STDMETHODIMP OnInitDocumentMgr(ITfDocumentMgr *) override { return S_OK; }
    STDMETHODIMP OnUninitDocumentMgr(ITfDocumentMgr *) override { return S_OK; }
    STDMETHODIMP OnSetFocus(ITfDocumentMgr *focus, ITfDocumentMgr *previous) override;
    STDMETHODIMP OnPushContext(ITfContext *) override { return S_OK; }
    STDMETHODIMP OnPopContext(ITfContext *) override { return S_OK; }

    // ITfKeyEventSink
    STDMETHODIMP OnSetFocus(BOOL foreground) override;
    STDMETHODIMP OnTestKeyDown(ITfContext *context, WPARAM wParam, LPARAM lParam,
                               BOOL *eaten) override;
    STDMETHODIMP OnTestKeyUp(ITfContext *context, WPARAM wParam, LPARAM lParam,
                             BOOL *eaten) override;
    STDMETHODIMP OnKeyDown(ITfContext *context, WPARAM wParam, LPARAM lParam,
                           BOOL *eaten) override;
    STDMETHODIMP OnKeyUp(ITfContext *context, WPARAM wParam, LPARAM lParam,
                         BOOL *eaten) override;
    STDMETHODIMP OnPreservedKey(ITfContext *context, REFGUID guid, BOOL *eaten) override;

    // ITfCompositionSink
    STDMETHODIMP OnCompositionTerminated(TfEditCookie ec, ITfComposition *composition) override;

    // ITfDisplayAttributeProvider
    STDMETHODIMP EnumDisplayAttributeInfo(IEnumTfDisplayAttributeInfo **out) override;
    STDMETHODIMP GetDisplayAttributeInfo(REFGUID guid, ITfDisplayAttributeInfo **out) override;

    // ITfCompartmentEventSink
    STDMETHODIMP OnChange(REFGUID guid) override;

    // ITfTextEditSink (only while something is offered after a commit)
    STDMETHODIMP OnEndEdit(ITfContext *context, TfEditCookie ec, ITfEditRecord *record) override;

    // ITfFunctionProvider and ITfFnReconversion: an application asks to convert a
    // text in it again (its menu has that).
    STDMETHODIMP GetType(GUID *guid) override;
    STDMETHODIMP GetDescription(BSTR *description) override;
    STDMETHODIMP GetFunction(REFGUID guid, REFIID riid, IUnknown **out) override;
    STDMETHODIMP GetDisplayName(BSTR *name) override;
    STDMETHODIMP QueryRange(ITfRange *range, ITfRange **newRange, BOOL *convertible) override;
    STDMETHODIMP GetReconversion(ITfRange *range, ITfCandidateList **candidates) override;
    STDMETHODIMP Reconvert(ITfRange *range) override;

private:
    class Host;
    struct Op {
        bool commit = false;
        bool erase = false; // delete `text` left of the caret
        bool moveRight = false; // the caret, by a character
        bool changesText() const { return commit || erase || moveRight; }
        std::string text;   // commit, erase
        std::string right;  // commit: goes right of the caret; erase: is there
        SessionView view;  // update
        bool notice = false; // `view` is one
        bool mode = false;   // and it is the one that tells whether it is on
    };
    enum class Toggle { None, Toggle, Open, Close };

    ~TextService();

    Toggle toggleKey(WPARAM vk) const;
    Key releasedKey(WPARAM vk, LPARAM lParam) const;
    void loadConfig();
    // Reads config.ini again if it changed (the settings window).
    void refreshConfig();
    // False: it could not be started (an application in a sandbox).
    bool openSettings(const std::wstring &arguments = {});

    ComPtr<ITfCompartment> compartment(const GUID &guid) const;
    bool readOpen() const;
    void setOpen(bool open);
    void toggleOpen();
    void openChanged(bool open);
    void showMode();
    // A key goes to the application (`returning`: see returns).
    void keyPassed(const Key &key, bool returning);
    // Turns it off if the key does that in this application (EscapeOffApps).
    void turnOffWith(const Key &key);
    // Whether it is the key that forwardKey had pressed again. The session is
    // told once the application has it, or the last of several.
    bool returns(const Key &key) const;
    void wentUp(WPARAM vk);
    void keyReturned();
    // Goes on with settled_ once Alt is up.
    void lookWhetherHeld();
    // Registers the keys that would not come here otherwise, as they are now
    // (again when the keyboard layout is another one).
    void preserveKeys();
    void preserveKeysOfLayout();
    void unpreserveKeys();
    // Those of all applications.
    ComPtr<ITfCompartment> globalCompartment(const GUID &which) const;
    long globalNumber(const GUID &which) const;
    void setGlobalNumber(const GUID &which, long number);
    long settingsMark() const;
    long switched_ = 0; // with a key, as it is in config_
    bool learningPaused() const;
    void setLearningPaused(bool paused);
    void switchSettings(const Switched &what);
    void kanaModeChanged(KanaMode mode);
    void showMenu(POINT pt);

    void onResult(ConversionResult &result);
    void onCandidateClicked(int index);
    void hideNotice();
    // Watches the caret in the document, or stops to. `elsewhere`: that has the text
    // of an old field (textContext).
    void watchCaret(ITfContext *context, bool elsewhere = false);

    // Applies the queued commits and composition updates in an edit session.
    void requestEdit();
    HRESULT applyOps(TfEditCookie ec, ITfContext *context);
    bool startComposition(TfEditCookie ec, ITfContext *context);
    void endComposition(TfEditCookie ec, ITfContext *context);
    void clearAttributes(TfEditCookie ec, ITfContext *context, ITfRange *range);
    void commitText(TfEditCookie ec, ITfContext *context, const std::wstring &left,
                    const std::wstring &right = {});
    void moveCaretRight(TfEditCookie ec, ITfContext *context);
    void showComposition(TfEditCookie ec, ITfContext *context, const SessionView &view);
    void updateCandidateWindow(TfEditCookie ec, ITfContext *context);
    // Whether no input method is to be used there (a field for a password).
    bool keyboardDisabled(ITfContext *context) const;
    // Where the text is that is around what is composed in `context`. An old field,
    // which knows nothing of TSF, has a context for what is composed and nothing
    // else, and Windows tells its text in another one. None: it does not.
    ComPtr<ITfContext> textContext(ITfContext *context) const;
    // What was committed gets into it after a while: see lookWhetherArrived.
    bool arriving();
    bool hasArrived(ITfContext *text);
    void lookWhetherArrived();
    ComPtr<ITfRange> placeIn(TfEditCookie ec, ITfContext *context) const;
    void readAround();
    std::optional<std::wstring> textLeftOf(TfEditCookie ec, ITfRange *range);
    void readSurroundings(TfEditCookie ec, ITfContext *context);
    void readInputScope(TfEditCookie ec, ITfContext *context);
    std::string readRange(TfEditCookie ec, ITfRange *range);
    // Has something done in a context at once (false when the application does not
    // let us).
    bool editNow(ITfContext *context, DWORD access, const std::function<void(TfEditCookie)> &edit);
    // Reads the text of the field now, with the context it is in.
    bool readNow(const std::function<void(TfEditCookie, ITfContext *)> &read);
    // The context of a range whose text can be converted again now, or none.
    ComPtr<ITfContext> reconvertibleIn(ITfRange *range);
    void waitForReading();
    // Learns from the application's text how it has its line breaks.
    void noteLineBreak(std::wstring_view text);
    std::wstring lineBreak() const;
    void erase(TfEditCookie ec, ITfContext *context, const Op &op);
    void eraseAfterCaret(TfEditCookie ec, ITfContext *context, const std::wstring &text);
    void eraseBeforeCaret(TfEditCookie ec, ITfContext *context, const std::wstring &text);

    bool createMessageWindow();
    void destroyMessageWindow();
    static LRESULT CALLBACK messageProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam);

    ULONG refs_ = 1;
    ComPtr<ITfThreadMgr> threadMgr_;
    TfClientId clientId_ = TF_CLIENTID_NULL;
    DWORD threadMgrCookie_ = TF_INVALID_COOKIE;
    DWORD compartmentCookie_ = TF_INVALID_COOKIE;
    DWORD conversionCookie_ = TF_INVALID_COOKIE;
    bool tellsMode_ = false; // this writes the input mode (and does not take it from others)
    void readKanaMode();
    const wchar_t *modeSign() const;
    ComPtr<ITfContext> watchedContext_;
    bool watchedElsewhere_ = false;
    DWORD editCookie_ = TF_INVALID_COOKIE;
    bool keySinkAdvised_ = false;
    bool providerAdvised_ = false;
    TfGuidAtom inputAtom_ = TF_INVALID_GUIDATOM;
    TfGuidAtom convertedAtom_ = TF_INVALID_GUIDATOM;

    ComPtr<ITfComposition> composition_;
    ComPtr<ITfContext> compositionContext_;
    ComPtr<ITfContext> focusContext_;
    ComPtr<ITfContext> askedContext_; // has the text of the last Reconvert, whatever it is

    HWND messageWindow_ = nullptr;
    HANDLE resultEvent_ = nullptr; // set when a result was posted there
    std::unique_ptr<CandidateWindow> candidateWindow_;
    std::unique_ptr<CandidateElement> candidateElement_; // for applications that draw them
    InputModeButton *modeButton_ = nullptr;
    RECT anchor_{};

    SessionConfig config_;
    std::filesystem::file_time_type configTime_{}; // of config.ini when it was read
    bool configLoaded_ = false;
    std::wstring romajiPath_;                      // the table in use ("": the standard one)
    std::filesystem::file_time_type romajiTime_{}; // and of it
    std::filesystem::file_time_type layoutTime_{}; // of the user's kana layout (layoutPath_)
    std::wstring layoutPath_;
    std::wstring chordsPath_;                      // the same for the table of chords
    std::filesystem::file_time_type chordsTime_{};
    std::vector<Hotkey> toggleKeys_; // turn on or off (半角/全角)
    std::vector<Hotkey> onKeys_;
    std::vector<Hotkey> offKeys_;
    struct PreservedKey {
        GUID guid{};
        TF_PRESERVEDKEY key{};
    };
    std::vector<PreservedKey> preservedKeys_; // registered with TSF
    unsigned preservedCount_ = 0;             // so far
    HKL preservedLayout_ = nullptr;
    std::unique_ptr<PipeBackend> backend_;
    bool tellUsage_ = false; // tell the server how much was committed
    std::unique_ptr<Host> host_;
    std::unique_ptr<Session> session_;
    // English words for completion, read on first use (most applications
    // never need them).
    WordList englishWords_;
    BlockList blockList_; // candidates not to show (blocked.tsv)
    Forms forms_;         // how dates and numbers were written (forms.tsv)
    EmojiUse emojiUse_;   // which emoji were put in (emoji-used.tsv)
    std::string englishPath_;
    bool englishLoaded_ = false;
    Meanings meanings_; // mapped on first use
    std::string meaningsPath_;
    std::string japaneseMeaningsPath_;
    std::string notesPath_;
    Slips slips_; // read on first use, too
    std::string slipsPath_;
    std::filesystem::file_time_type ownNotationTime_{}; // (whether there is one at all)
    bool slipsLoaded_ = false;
    Towns towns_; // mapped on first use
    std::string townsPath_;
    bool townsLoaded_ = false;
    bool meaningsLoaded_ = false;
    Extras extras_; // mapped on first use
    std::string extrasPath_;
    bool extrasLoaded_ = false;
    Dictionary postalCodes_; // mapped on first use
    std::string postalCodesPath_;
    bool postalCodesLoaded_ = false;
    KanjiParts kanjiParts_;
    std::string kanjiPartsPath_;
    bool kanjiPartsLoaded_ = false;
    Dictionary translations_;
    std::string translationsPath_;
    bool translationsLoaded_ = false;
    Dictionary synonyms_;
    std::string synonymsPath_;
    bool synonymsLoaded_ = false;
    Shortcodes shortcodes_; // read on first use
    std::string shortcodesPath_;
    bool shortcodesLoaded_ = false;

    std::vector<Op> ops_;
    std::optional<Key> returning_; // pressed again, for the application
    bool returned_ = false;        // it came down
    size_t toReturn_ = 0;          // how often it is still to come up
    bool erasing_ = false;         // they are the BackSpaces of Host::backspace
    std::function<void(bool)> settled_; // see Host::settle
    ULONGLONG settleUntil_ = 0;
    SessionView shownView_;
    bool noticeShown_ = false; // shownView_ is a notice, which kNoticeTimer takes away
    bool modeShown_ = false;   // the one of showMode
    std::optional<std::string> leftContext_;
    std::string rightContext_; // the text right of the caret
    bool arriving_ = false; // the application may not have got what was committed yet
    ULONGLONG arriveUntil_ = 0;
    int looks_ = 0; // so far, whether it has
    std::string selectedText_; // as read last
    std::wstring lineBreak_;   // of the document, once it has told one
    bool sensitive_ = false; // a password
    bool private_ = false;   // nothing is to be learned
    bool checksBeforeSend_ = false; // it is in CheckBeforeSend
    bool learningDisabled_ = false; // this application is in NoLearningApps
    std::string program_;           // the application this is in
    bool terminal_ = false;         // which is a terminal
    std::string asciiFields_;       // AsciiFields
    FieldKind fieldKind_ = FieldKind::Other;
    bool fieldKnown_ = false;       // that was asked
    FieldSwitch fieldSwitch_;
    void enterField(); // turns it off there, or on again
    bool startOff_ = false;         // in OffApps
    bool escapeOff_ = false;        // in EscapeOffApps
    bool takesCommands_ = false;    // in CommandApps
    bool showMode_ = true;          // tell when it is turned on or off
    bool keypadDirect_ = false;     // its digits are the application's, with nothing composed
    bool started_ = false;          // (not when it starts)
    std::optional<std::string> appProfile_; // in AppProfiles
    bool open_ = false;
    ULONGLONG lastOpenChange_ = 0;
};

} // namespace aster::win
