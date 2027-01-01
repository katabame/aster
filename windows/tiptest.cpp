// aster-tip-test: types into a text box through the registered Aster text
// service (TSF) and checks what gets committed.
//
// Needs: regsvr32 aster.dll (as administrator), aster-server.exe next to the
// DLL, and the model (data\ next to the server, or $ASTER_MODEL). Runs a
// private server and history so that it does not touch the user's.

#include "apps.h"
#include "common.h"
#include "tip/comptr.h"

#include <windows.h>
#include "tsfcompat.h"
#include <imm.h>
#include <richedit.h>

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <iterator>
#include <fstream>
#include <functional>
#include <initializer_list>
#include <iostream>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

using namespace aster::win;

namespace {

int failures = 0;

// Another program that came to the front while typing: TSF then gives the keys
// to the keyboard that was used there, and nothing after that tells anything
// about Aster. The test ends with kInterrupted, to be run again from the start.
constexpr int kInterrupted = 3;
std::wstring interruptedBy;

void CALLBACK onForeground(HWINEVENTHOOK, DWORD, HWND window, LONG, LONG, DWORD, DWORD) {
    DWORD process = 0;
    GetWindowThreadProcessId(window, &process);
    if (!process || process == GetCurrentProcessId() || !interruptedBy.empty()) {
        return;
    }
    wchar_t path[MAX_PATH] = L"(unknown)";
    DWORD length = MAX_PATH;
    if (HANDLE handle = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, process)) {
        QueryFullProcessImageNameW(handle, 0, path, &length);
        CloseHandle(handle);
    }
    interruptedBy = std::filesystem::path(path).filename().wstring();
}

void stopServer() {
    if (HANDLE event =
            OpenEventW(EVENT_MODIFY_STATE, FALSE, serverShutdownEventName().c_str())) {
        SetEvent(event);
        CloseHandle(event);
    }
}

void endIfInterrupted() {
    if (interruptedBy.empty()) {
        return;
    }
    // (Aster's own windows must never take the focus: that is a failure.)
    const bool own = interruptedBy.rfind(L"aster", 0) == 0;
    std::cout << (own ? "FAIL " : "INTERRUPTED: ") << narrow(interruptedBy)
              << " came to the front" << std::endl;
    stopServer();
    std::fflush(nullptr);
    ExitProcess(own ? 1 : kInterrupted);
}

// What the application gets: the keys that go down (and the characters of
// those with Alt), and its menu, which Alt or F10 alone opens.
std::vector<std::pair<UINT, WPARAM>> keysGot;
std::wstring charactersGot;
int shiftedReturns = 0; // Return with Shift held
int menusOpened = 0;
WNDPROC windowProc = nullptr;

LRESULT CALLBACK noMenu(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    if (message == WM_SYSCOMMAND && (wParam & 0xFFF0) == SC_KEYMENU) {
        ++menusOpened; // (it would wait for keys)
        return 0;
    }
    return CallWindowProcW(windowProc, window, message, wParam, lParam);
}

void pump(DWORD ms) {
    const ULONGLONG end = GetTickCount64() + ms;
    do {
        MSG msg;
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_KEYDOWN || msg.message == WM_SYSKEYDOWN ||
                msg.message == WM_SYSCHAR) {
                keysGot.emplace_back(msg.message, msg.wParam);
                shiftedReturns += msg.wParam == VK_RETURN && (GetKeyState(VK_SHIFT) & 0x8000);
            }
            if (msg.message == WM_CHAR) {
                charactersGot += static_cast<wchar_t>(msg.wParam);
            }
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        MsgWaitForMultipleObjects(0, nullptr, FALSE, 10, QS_ALLINPUT);
    } while (GetTickCount64() < end);
    endIfInterrupted();
}

std::wstring text(HWND edit) {
    const int n = GetWindowTextLengthW(edit);
    std::wstring s(static_cast<size_t>(n) + 1, L'\0');
    GetWindowTextW(edit, s.data(), n + 1);
    s.resize(static_cast<size_t>(n));
    return s;
}

class Typist {
public:
    explicit Typist(ITfKeystrokeMgr *keystrokes) : keystrokes_(keystrokes) {}

    // Returns whether the input method took the key.
    bool key(WPARAM vk) {
        return press(vk, static_cast<LPARAM>(MapVirtualKeyW(static_cast<UINT>(vk), MAPVK_VK_TO_VSC)));
    }
    // The key in a place of the keyboard, whatever the layout makes of it.
    bool keyAt(UINT scan) {
        return press(MapVirtualKeyW(scan, MAPVK_VSC_TO_VK), static_cast<LPARAM>(scan));
    }
    bool press(WPARAM vk, LPARAM scan) {
        BOOL eaten = FALSE;
        keystrokes_->KeyDown(vk, 1 | (scan << 16), &eaten);
        BOOL ignored = FALSE;
        keystrokes_->KeyUp(vk, 1 | (scan << 16) | (1LL << 30) | (1LL << 31), &ignored);
        pump(20);
        return eaten != FALSE;
    }
    // A key that goes down, or up.
    void down(WPARAM vk, LPARAM scan) {
        BOOL ignored = FALSE;
        keystrokes_->KeyDown(vk, 1 | (scan << 16), &ignored);
        pump(20);
    }
    void up(WPARAM vk, LPARAM scan) {
        BOOL ignored = FALSE;
        keystrokes_->KeyUp(vk, 1 | (scan << 16) | (1LL << 30) | (1LL << 31), &ignored);
        pump(20);
    }
    // With Control (and Shift) held.
    bool control(WPARAM vk, bool shift = false) {
        return shift ? send(vk, {VK_CONTROL, VK_LCONTROL, VK_SHIFT, VK_LSHIFT})
                     : send(vk, {VK_CONTROL, VK_LCONTROL});
    }
    // Alt+; (another key on a Japanese keyboard than on others).
    bool altSemicolon() { return send(LOBYTE(VkKeyScanW(L';')), {VK_MENU, VK_LMENU}); }
    // Alt+' (KeyRestyle here): it does nothing where no text is selected.
    bool altQuote() { return send(LOBYTE(VkKeyScanW(L'\'')), {VK_MENU, VK_LMENU}); }
    // As the system does: the key is sent only if it is wanted.
    bool send(WPARAM vk, std::initializer_list<int> held = {}) {
        BYTE before[256], state[256];
        GetKeyboardState(before);
        std::copy(std::begin(before), std::end(before), state);
        for (const int modifier : held) {
            state[modifier] = 0x80;
        }
        SetKeyboardState(state);
        const LPARAM scan = static_cast<LPARAM>(MapVirtualKeyW(static_cast<UINT>(vk), MAPVK_VK_TO_VSC));
        BOOL wanted = FALSE, eaten = FALSE;
        keystrokes_->TestKeyDown(vk, 1 | (scan << 16), &wanted);
        if (wanted) {
            keystrokes_->KeyDown(vk, 1 | (scan << 16), &eaten);
        }
        SetKeyboardState(before);
        pump(50);
        return eaten != FALSE;
    }
    void type(const char *ascii) {
        for (const char *p = ascii; *p; ++p) {
            key(static_cast<WPARAM>(LOBYTE(VkKeyScanW(static_cast<wchar_t>(*p)))));
        }
    }
    // The same, with Shift held for the characters that need it.
    void typeShifted(const char *ascii) {
        for (const char *p = ascii; *p; ++p) {
            const SHORT scanned = VkKeyScanW(static_cast<wchar_t>(*p));
            BYTE before[256], state[256];
            GetKeyboardState(before);
            std::copy(std::begin(before), std::end(before), state);
            if (HIBYTE(scanned) & 1) {
                state[VK_SHIFT] = state[VK_LSHIFT] = 0x80;
            }
            SetKeyboardState(state);
            key(static_cast<WPARAM>(LOBYTE(scanned)));
            SetKeyboardState(before);
        }
    }

private:
    ITfKeystrokeMgr *keystrokes_;
};

// Presses keys as a keyboard does: they come as messages. Those of a group go
// down together, and one group follows the other at once. `held` goes down after
// all of them, and stays.
void pressKeys(std::initializer_list<std::initializer_list<WORD>> groups, WORD held = 0) {
    std::vector<INPUT> inputs;
    for (const auto &keys : groups) {
        const size_t first = inputs.size();
        for (const WORD vk : keys) {
            INPUT input{};
            input.type = INPUT_KEYBOARD;
            input.ki.wVk = vk;
            input.ki.wScan = static_cast<WORD>(MapVirtualKeyW(vk, MAPVK_VK_TO_VSC));
            inputs.push_back(input);
        }
        for (size_t i = inputs.size(); i-- > first;) {
            inputs.push_back(inputs[i]);
            inputs.back().ki.dwFlags = KEYEVENTF_KEYUP;
        }
    }
    if (held) {
        inputs.push_back(inputs.front());
        inputs.back().ki.wVk = held;
        inputs.back().ki.wScan = static_cast<WORD>(MapVirtualKeyW(held, MAPVK_VK_TO_VSC));
        inputs.back().ki.dwFlags = 0;
    }
    SendInput(static_cast<UINT>(inputs.size()), inputs.data(), sizeof(INPUT));
}

// A key that goes down or up.
void sendKey(WORD vk, bool down, bool extended = false) {
    INPUT input{};
    input.type = INPUT_KEYBOARD;
    input.ki.wVk = vk;
    input.ki.wScan = static_cast<WORD>(MapVirtualKeyW(vk, MAPVK_VK_TO_VSC));
    input.ki.dwFlags = (down ? 0 : KEYEVENTF_KEYUP) | (extended ? KEYEVENTF_EXTENDEDKEY : 0);
    SendInput(1, &input, sizeof(INPUT));
    pump(20);
}

void pressTogether(std::initializer_list<WORD> keys) {
    pressKeys({keys});
    pump(300);
}

bool waitForText(HWND edit, const std::wstring &want, DWORD ms) {
    const ULONGLONG end = GetTickCount64() + ms;
    while (GetTickCount64() < end) {
        if (text(edit) == want) {
            return true;
        }
        pump(50);
    }
    return text(edit) == want;
}

void check(const char *name, HWND edit, const std::wstring &want, DWORD ms = 30000) {
    if (!waitForText(edit, want, ms)) {
        std::cerr << "FAIL " << name << ": got '" << narrow(text(edit)) << "' want '"
                  << narrow(want) << "'\n";
        ++failures;
    } else {
        std::cout << "ok   " << name << ": " << narrow(want) << "\n";
    }
}

void clear(HWND edit) {
    SetWindowTextW(edit, L"");
    pump(50);
}

// Waits until the candidate window is there, or is not. Returns whether it is
// there; `size` gets its size.
bool windowShown(bool want, DWORD ms, SIZE *size = nullptr) {
    for (const ULONGLONG end = GetTickCount64() + ms;; pump(50)) {
        bool shown = false;
        for (HWND w = nullptr;
             (w = FindWindowExW(nullptr, w, L"AsterCandidateWindow", nullptr));) {
            RECT at{};
            if (IsWindowVisible(w) && GetWindowRect(w, &at)) {
                shown = true;
                if (size) {
                    *size = {at.right - at.left, at.bottom - at.top};
                }
            }
        }
        if (shown == want || GetTickCount64() >= end) {
            return shown;
        }
    }
}

// An application that draws the candidates itself, as games do: it is told of them.
class Drawer final : public ITfUIElementSink {
public:
    explicit Drawer(ITfThreadMgr *manager) {
        manager->QueryInterface(__uuidof(ITfUIElementMgr), reinterpret_cast<void **>(&elements_));
    }
    ~Drawer() {
        if (elements_) {
            elements_->Release();
        }
    }
    std::wstring seen; // the candidates that were there last
    bool ended = false;

    STDMETHODIMP QueryInterface(REFIID riid, void **out) override {
        const bool known = IsEqualIID(riid, IID_IUnknown) || IsEqualIID(riid, __uuidof(ITfUIElementSink));
        *out = known ? static_cast<ITfUIElementSink *>(this) : nullptr;
        return known ? S_OK : E_NOINTERFACE;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return 1; } // (it is on the stack)
    STDMETHODIMP_(ULONG) Release() override { return 1; }
    STDMETHODIMP BeginUIElement(DWORD id, BOOL *show) override {
        *show = FALSE;
        ended = false;
        return UpdateUIElement(id);
    }
    STDMETHODIMP UpdateUIElement(DWORD id) override {
        ITfUIElement *element = nullptr;
        ITfCandidateListUIElement *list = nullptr;
        if (elements_ && SUCCEEDED(elements_->GetUIElement(id, &element)) && element) {
            element->QueryInterface(__uuidof(ITfCandidateListUIElement), reinterpret_cast<void **>(&list));
            element->Release();
        }
        if (list) {
            UINT count = 0;
            list->GetCount(&count);
            seen.clear();
            for (UINT i = 0; i < count; ++i) {
                BSTR text = nullptr;
                if (SUCCEEDED(list->GetString(i, &text))) {
                    seen += std::wstring(text, SysStringLen(text)) + L"|";
                    SysFreeString(text);
                }
            }
            list->Release();
        }
        return S_OK;
    }
    STDMETHODIMP EndUIElement(DWORD) override {
        ended = true;
        return S_OK;
    }

private:
    ITfUIElementMgr *elements_ = nullptr;
};

// Has something done with what is in a context, at once.
class Within final : public ITfEditSession {
public:
    explicit Within(std::function<void(TfEditCookie)> what) : what_(std::move(what)) {}
    STDMETHODIMP QueryInterface(REFIID riid, void **ppv) override {
        if (IsEqualIID(riid, IID_IUnknown) || IsEqualIID(riid, __uuidof(ITfEditSession))) {
            *ppv = this;
            return S_OK;
        }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return 2; } // lives on the stack
    STDMETHODIMP_(ULONG) Release() override { return 1; }
    STDMETHODIMP DoEditSession(TfEditCookie ec) override {
        what_(ec);
        return S_OK;
    }

private:
    std::function<void(TfEditCookie)> what_;
};

// What is selected in a context, and `read` of it.
ComPtr<ITfRange> selectionIn(ITfContext *context, TfClientId clientId,
                             const std::function<void(TfEditCookie, ITfRange *)> &read = {}) {
    ComPtr<ITfRange> range;
    Within look([&](TfEditCookie ec) {
        TF_SELECTION selection{};
        ULONG fetched = 0;
        if (SUCCEEDED(context->GetSelection(ec, TF_DEFAULT_SELECTION, 1, &selection, &fetched)) &&
            fetched == 1) {
            range.attach(selection.range);
            if (read) {
                read(ec, range.get());
            }
        }
    });
    HRESULT result = E_FAIL;
    context->RequestEditSession(clientId, &look, TF_ES_SYNC | TF_ES_READ, &result);
    return range;
}

// What TSF tells is left of the caret, in UTF-16 units: an application may
// keep line breaks in a way of its own.
std::string leftOfCaret(ITfContext *context, TfClientId clientId) {
    std::string found = "no selection";
    selectionIn(context, clientId, [&](TfEditCookie ec, ITfRange *range) {
        BOOL empty = FALSE;
        range->IsEmpty(ec, &empty);
        LONG moved = 0;
        const HRESULT shifted = range->ShiftStart(ec, -20, &moved, nullptr);
        wchar_t buffer[32] = {};
        ULONG read = 0;
        const HRESULT got = range->GetText(ec, 0, buffer, 32, &read);
        char text[96];
        std::snprintf(text, sizeof(text), "empty %d, shift 0x%08lx by %ld, text 0x%08lx:", empty,
                      static_cast<unsigned long>(shifted), static_cast<long>(moved),
                      static_cast<unsigned long>(got));
        found = text;
        for (ULONG i = 0; i < read; ++i) {
            std::snprintf(text, sizeof(text), " %04x", static_cast<unsigned>(buffer[i]));
            found += text;
        }
    });
    return found;
}

ComPtr<ITfDocumentMgr> focusedDocument(ITfThreadMgr *threadMgr) {
    ComPtr<ITfDocumentMgr> document;
    threadMgr->GetFocus(document.put());
    return document;
}

ComPtr<ITfContext> topOf(const ComPtr<ITfDocumentMgr> &document) {
    ComPtr<ITfContext> context;
    if (document) {
        document->GetTop(context.put());
    }
    return context;
}

template <class T>
ComPtr<ITfCompartment> compartmentOf(const ComPtr<T> &of, const GUID &guid) {
    ComPtr<ITfCompartmentMgr> manager;
    ComPtr<ITfCompartment> compartment;
    if (of && SUCCEEDED(of.as(manager))) {
        manager->GetCompartment(guid, compartment.put());
    }
    return compartment;
}

// The document in which Windows tells the text of an old field.
ComPtr<ITfDocumentMgr> parentOf(const ComPtr<ITfDocumentMgr> &document) {
    ComPtr<ITfDocumentMgr> parent;
    VARIANT value;
    VariantInit(&value);
    const auto compartment = compartmentOf(document, kCompartmentTransitoryParent);
    if (compartment && SUCCEEDED(compartment->GetValue(&value)) && value.vt == VT_UNKNOWN &&
        value.punkVal) {
        value.punkVal->QueryInterface(__uuidof(ITfDocumentMgr), parent.putVoid());
    }
    VariantClear(&value);
    return parent;
}

void tellLeftOfCaret(ITfThreadMgr *threadMgr, TfClientId clientId, HWND edit) {
    DWORD start = 0, end = 0;
    SendMessageW(edit, EM_GETSEL, reinterpret_cast<WPARAM>(&start), reinterpret_cast<LPARAM>(&end));
    std::cout << "     selection " << start << "-" << end;
    const auto document = focusedDocument(threadMgr);
    for (const auto &one : {document, parentOf(document)}) {
        if (const auto context = topOf(one)) {
            TF_STATUS status{};
            context->GetStatus(&status);
            std::cout << "; flags 0x" << std::hex << status.dwStaticFlags << std::dec << ", "
                      << leftOfCaret(context.get(), clientId);
        }
    }
    std::cout << std::endl;
}

// Has the selected text converted again through TSF, as the menu of an application
// does. Returns what went wrong.
std::string convertAgain(ITfThreadMgr *threadMgr, TfClientId clientId, const GUID &whose) {
    ComPtr<ITfFunctionProvider> provider;
    ComPtr<IUnknown> function;
    ComPtr<ITfFnReconversion> reconversion;
    if (FAILED(threadMgr->GetFunctionProvider(whose, provider.put())) || !provider) {
        return "nobody provides functions";
    }
    if (FAILED(provider->GetFunction(GUID{}, __uuidof(ITfFnReconversion), function.put())) ||
        !function || FAILED(function.as(reconversion))) {
        return "no such function";
    }
    const auto context = topOf(focusedDocument(threadMgr));
    const auto range = context ? selectionIn(context.get(), clientId) : ComPtr<ITfRange>();
    if (!range) {
        return "nothing is selected";
    }
    ComPtr<ITfRange> found;
    BOOL can = FALSE;
    if (FAILED(reconversion->QueryRange(range.get(), found.put(), &can)) || !found || !can) {
        return "it cannot be converted";
    }
    return FAILED(reconversion->Reconvert(found.get())) ? "it was not converted" : "";
}

// The function of what is active, whatever that is.
constexpr GUID kSystemFunctions = {
    0x9a698bb0, 0x0f21, 0x11d3, {0x8d, 0xf1, 0x00, 0x10, 0x5a, 0x27, 0x99, 0xb5}};

// Why no key may arrive: what has the focus, and whether the text service is
// in this process.
void tellFocus(const char *when, ITfThreadMgr *threadMgr, ITfKeystrokeMgr *keystrokes, HWND window,
               HWND edit) {
    const HWND front = GetForegroundWindow();
    wchar_t name[128] = {}, title[128] = {};
    GetClassNameW(front, name, 128);
    GetWindowTextW(front, title, 128);
    ITfDocumentMgr *document = nullptr;
    ITfContext *context = nullptr;
    if (SUCCEEDED(threadMgr->GetFocus(&document)) && document) {
        document->GetTop(&context);
    }
    BOOL threadFocus = FALSE;
    threadMgr->IsThreadFocus(&threadFocus);
    CLSID sink{};
    const HRESULT foreground = keystrokes->GetForeground(&sink);
    std::cout << "     " << when << ": in front " << (front == window) << " ('" << narrow(name)
              << "' '" << narrow(title) << "'), focus " << (GetFocus() == edit) << ", TSF focus "
              << threadFocus << ", document " << (document != nullptr) << ", context "
              << (context != nullptr) << ", keys to Aster "
              << (foreground == S_OK && IsEqualCLSID(sink, kClsid)) << ", DLL loaded "
              << (GetModuleHandleW(L"aster.dll") != nullptr) << std::endl;
    if (context) {
        context->Release();
    }
    if (document) {
        document->Release();
    }
}

using InstallLayoutOrTipFn = BOOL(WINAPI *)(LPCWSTR, DWORD);

} // namespace

// The same program under the name of a terminal (see CI): Aster takes back what was
// committed with BackSpaces, which a text box takes as well.
void terminalTests(HWND edit) {
    clear(edit);
    pressTogether({'A'});
    pressTogether({'I'});
    pressTogether({VK_RETURN});
    check("terminal: commit", edit, L"あい", 5000);
    pressTogether({VK_CONTROL, VK_BACK});
    pressTogether({VK_F7}); // of what came back
    check("terminal: undo", edit, L"アイ", 5000);
    pressTogether({VK_RETURN});
    // One more, and both of them, with Control held.
    pressTogether({'U'});
    pressTogether({VK_RETURN});
    check("terminal: two commits", edit, L"アイう", 5000);
    sendKey(VK_CONTROL, true);
    for (int i = 0; i < 2; ++i) {
        sendKey(VK_BACK, true);
        sendKey(VK_BACK, false);
        pump(500);
    }
    sendKey(VK_CONTROL, false);
    pressTogether({VK_F7});
    check("terminal: undo twice", edit, L"アイウ", 10000);
    pressTogether({VK_RETURN});
    // At once, typed ahead.
    clear(edit);
    pressKeys({{'A'}, {VK_RETURN}, {VK_CONTROL, VK_BACK}, {'I'}, {VK_F7}, {VK_RETURN}});
    check("terminal: undo at once", edit, L"アイ", 10000);
    // Nothing may be taken once a key went to the application.
    pressTogether({VK_HOME});
    pressTogether({VK_CONTROL, VK_BACK});
    check("terminal: too late", edit, L"アイ", 1000);
}

// A text box that knows nothing of TSF. It gets what is composed in messages, and none of the
// keys that an application hands to TSF itself: here they are pressed as on a keyboard.
class OldField {
public:
    using Keys = std::initializer_list<std::initializer_list<WORD>>;

    OldField(ITfThreadMgr *threadMgr, TfClientId clientId, HWND window, const wchar_t *type,
             std::string name)
        : threadMgr_(threadMgr), clientId_(clientId), name_(std::move(name)),
          edit_(CreateWindowExW(0, type, L"", WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL, 10, 135, 560,
                                22, window, nullptr, nullptr, nullptr)) {
        proc = reinterpret_cast<WNDPROC>(
            SetWindowLongPtrW(edit_, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(note)));
        SetFocus(edit_);
        pump(300);
        set(L"前に嘔吐した", 2, 4);
        const auto document = focusedDocument(threadMgr);
        std::cout << "     " << name_ << ": on " << number(threadMgr, kCompartmentOpenClose)
                  << ", made up " << number(document.get(), kCompartmentMadeUp) << std::endl;
        tellLeftOfCaret(threadMgr, clientId, edit_);
    }
    ~OldField() { DestroyWindow(edit_); }

    void set(const wchar_t *all, int start, int end) {
        SetWindowTextW(edit_, all);
        SendMessageW(edit_, EM_SETSEL, static_cast<WPARAM>(start), end);
        pump(100);
        keysGot.clear();
        messages.clear();
    }

    void press(Keys keys) const {
        pressKeys(keys);
        pump(60);
    }

    // Has what is selected converted again through IMM32, as a menu does.
    void convertAgain() {
        struct {
            RECONVERTSTRING head;
            wchar_t text[64];
        } again{};
        DWORD start = 0, end = 0;
        SendMessageW(edit_, EM_GETSEL, reinterpret_cast<WPARAM>(&start),
                     reinterpret_cast<LPARAM>(&end));
        const std::wstring all = text(edit_).substr(0, 63);
        std::copy(all.begin(), all.end(), again.text);
        again.head.dwSize = sizeof(again);
        again.head.dwStrLen = static_cast<DWORD>(all.size());
        again.head.dwStrOffset = sizeof(again.head);
        again.head.dwCompStrLen = again.head.dwTargetStrLen = end - start;
        again.head.dwCompStrOffset = again.head.dwTargetStrOffset = start * sizeof(wchar_t);
        const HIMC imm = ImmGetContext(edit_);
        for (const DWORD what : {SCS_QUERYRECONVERTSTRING, SCS_SETRECONVERTSTRING}) {
            if (!ImmSetCompositionStringW(imm, what, &again, sizeof(again), nullptr, 0)) {
                std::cout << "FAIL " << name_ << ": IMM32 refused 0x" << std::hex << what
                          << std::dec << std::endl;
                ++failures;
            }
        }
        ImmReleaseContext(edit_, imm);
        for (int i = 0; i < 100 && messages.find(" start ") == std::string::npos; ++i) {
            pump(50);
        }
    }

    // `passed`: the keys that the field is to get itself.
    void expect(const std::string &what, const std::wstring &want,
                const std::vector<WPARAM> &passed = {}) {
        std::vector<WPARAM> got;
        auto good = [&] {
            got.clear();
            for (const auto &[message, key] : keysGot) {
                if ((message == WM_KEYDOWN || message == WM_SYSKEYDOWN) && key != VK_PROCESSKEY &&
                    key != VK_CONTROL && key != VK_MENU) {
                    got.push_back(key);
                }
            }
            return text(edit_) == want && got == passed;
        };
        for (const ULONGLONG end = GetTickCount64() + 5000; !good() && GetTickCount64() < end;) {
            pump(50);
        }
        if (good()) {
            std::cout << "ok   " << name_ << ": " << what << ": " << narrow(want) << std::endl;
        } else {
            std::cout << "FAIL " << name_ << ": " << what << ": got '" << narrow(text(edit_))
                      << "' want '" << narrow(want) << "', keys for itself:" << std::hex;
            for (const WPARAM key : got) {
                std::cout << " " << key;
            }
            std::cout << std::dec << ", messages:" << messages << std::endl;
            tellLeftOfCaret(threadMgr_, clientId_, edit_);
            ++failures;
        }
        keysGot.clear();
        messages.clear();
    }

private:
    static LRESULT CALLBACK note(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
        static const std::pair<UINT, const char *> noted[] = {
            {WM_KEYDOWN, "key"},
            {WM_SYSKEYDOWN, "syskey"},
            {WM_CHAR, "char"},
            {WM_IME_CHAR, "imechar"},
            {WM_IME_STARTCOMPOSITION, "start"},
            {WM_IME_COMPOSITION, "composition"},
            {WM_IME_ENDCOMPOSITION, "end"},
            {WM_IME_REQUEST, "request"},
            {EM_SETSEL, "select"},
            {EM_REPLACESEL, "replace"},
        };
        for (const auto &[which, name] : noted) {
            if (message == which) {
                char text[64];
                std::snprintf(text, sizeof(text), " %s %llx %llx,", name,
                              static_cast<unsigned long long>(wParam),
                              static_cast<unsigned long long>(lParam));
                messages += text;
            }
        }
        return CallWindowProcW(proc, window, message, wParam, lParam);
    }

    // The number that a compartment has; -1: none.
    template <class T>
    static LONG number(T *of, const GUID &guid) {
        VARIANT value;
        VariantInit(&value);
        if (const auto compartment = compartmentOf(ComPtr<T>(of), guid)) {
            compartment->GetValue(&value);
        }
        const LONG found = value.vt == VT_I4 ? value.lVal : -1;
        VariantClear(&value);
        return found;
    }

    static inline WNDPROC proc = nullptr;
    static inline std::string messages; // to be told when something fails

    ITfThreadMgr *threadMgr_;
    TfClientId clientId_;
    std::string name_;
    HWND edit_;
};

// The key of a character that needs no modifier.
WORD keyOf(wchar_t ch) {
    return static_cast<WORD>(LOBYTE(VkKeyScanW(ch)));
}

// Windows tells the text of this one in a document of its own.
void oldFieldTests(ITfThreadMgr *threadMgr, TfClientId clientId, HWND window) {
    OldField field(threadMgr, clientId, window, L"EDIT", "old field");
    field.press({{VK_CONVERT}});
    field.press({{VK_F7}, {VK_RETURN}});
    field.expect("reconvert", L"前にオウトした");
    field.set(L"前のkyouhaの後", 8, 8);
    field.press({{VK_CONVERT}});
    field.press({{VK_F7}, {VK_RETURN}});
    field.expect("letters left of the caret", L"前のキョウハの後");
    field.set(L"前にひらがなした", 2, 6);
    field.press({{VK_MENU, keyOf(L';')}});
    field.press({{'2'}});
    field.expect("katakana", L"前にヒラガナした");
    field.press({{VK_CONTROL, VK_BACK}});
    field.expect("back", L"前にひらがなした");

    field.set(L"", 0, 0);
    field.press({{'A'}, {'I'}, {'U'}, {VK_RETURN}});
    field.expect("commit", L"あいう");
    field.press({{'E'}, {VK_RETURN}});
    field.expect("another", L"あいうえ");
    field.press({{VK_CONTROL, VK_BACK}});
    pump(300);
    field.press({{VK_CONTROL, VK_BACK}});
    pump(300);
    field.press({{VK_F7}, {VK_RETURN}});
    field.expect("undo twice", L"アイウエ");
    // Typed ahead: before it is converted, and right after a commit.
    field.set(L"", 0, 0);
    field.press({{'A'}, {VK_SPACE}, {VK_RETURN}, {VK_CONTROL, VK_BACK}, {VK_F7}, {VK_RETURN}});
    field.expect("undone ahead", L"ア");
    field.set(L"前か", 2, 2);
    field.press({{'K'}, {'A'}, {VK_RETURN}, {VK_CONTROL, VK_BACK}, {VK_F7}, {VK_RETURN}});
    field.expect("undone at once", L"前かカ");

    field.set(L"前に嘔吐した", 2, 4);
    field.convertAgain();
    field.press({{VK_F7}, {VK_RETURN}});
    field.expect("from a menu", L"前にオウトした");
}

// Nobody tells the text of this one: the keys that look at it are for the field.
void untoldFieldTests(ITfThreadMgr *threadMgr, TfClientId clientId, HWND window) {
    OldField field(threadMgr, clientId, window, MSFTEDIT_CLASS, "untold field");
    field.press({{VK_CONVERT}});
    field.expect("reconvert", L"前に嘔吐した", {VK_CONVERT});
    field.set(L"前のkyouhaの後", 8, 8);
    field.press({{VK_CONVERT}});
    field.expect("letters left of the caret", L"前のkyouhaの後", {VK_CONVERT});
    field.set(L"前にひらがなした", 2, 6);
    field.press({{VK_MENU, keyOf(L';')}});
    field.expect("the list", L"前にひらがなした", {keyOf(L';')});

    field.set(L"", 0, 0);
    field.press({{'A'}, {'I'}, {'U'}, {VK_RETURN}});
    field.expect("commit", L"あいう");
    field.press({{'E'}, {VK_RETURN}});
    field.expect("another", L"あいうえ");
    field.press({{VK_CONTROL, VK_BACK}});
    field.expect("undo", L"", {VK_BACK}); // (which takes a word away in a RichEdit)
    // Typed ahead: what is committed gets there before the key.
    field.press({{'A'}, {VK_F7}, {VK_RETURN}, {VK_CONTROL, VK_BACK}, {'I'}, {VK_RETURN}});
    field.expect("undo, ahead", L"い", {VK_BACK});

    field.set(L"前に嘔吐した", 2, 4);
    field.convertAgain();
    field.press({{VK_F7}, {VK_RETURN}});
    field.expect("from a menu", L"前にオウトした");
}

int main() {
    const bool terminal = [] {
        wchar_t program[MAX_PATH] = {};
        GetModuleFileNameW(nullptr, program, MAX_PATH);
        return aster::isTerminal(narrow(program));
    }();
    SetEnvironmentVariableW(L"ASTER_INSTANCE",
                            (L"tiptest" + std::to_wstring(GetCurrentProcessId())).c_str());
    const auto history = std::filesystem::temp_directory_path() / "aster-tip-test-history.tsv";
    std::filesystem::remove(history);
    SetEnvironmentVariableW(L"ASTER_HISTORY", history.wstring().c_str());
    // A word to convert again: there may be no other dictionary here to tell
    // how it is read.
    const auto words = std::filesystem::temp_directory_path() / "aster-tip-test-words.tsv";
    {
        std::ofstream out(words, std::ios::binary);
        out << "おうと\t嘔吐\t名詞\nていけいぶん\t一行目{br}二行目\t短縮よみ\n";
    }
    SetEnvironmentVariableW(L"ASTER_USER_DICTIONARY", words.wstring().c_str());

    // Aster starts off in this program (OffApps).
    const auto settings = std::filesystem::temp_directory_path() / "aster-tip-test-config.ini";
    {
        std::ofstream out(settings, std::ios::binary);
        out << "[Aster]\r\nOffApps=notepad, aster-tip-test, aster-tip-test-x64\r\nKeyRestyle=Alt+'\r\n";
    }
    SetEnvironmentVariableW(L"ASTER_CONFIG", settings.wstring().c_str());

    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);

    // TSF only activates input methods that are in the user's list.
    if (HMODULE input = LoadLibraryExW(L"input.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32)) {
        if (auto install = reinterpret_cast<InstallLayoutOrTipFn>(
                GetProcAddress(input, "InstallLayoutOrTip"))) {
            const BOOL ok = install(tipSpec().c_str(), 0);
            std::cout << "InstallLayoutOrTip: " << (ok ? "ok" : "failed") << "\n";
        }
    }
    {
        ITfInputProcessorProfiles *legacy = nullptr;
        if (SUCCEEDED(CoCreateInstance(kClsidInputProcessorProfiles, nullptr, CLSCTX_INPROC_SERVER,
                                       __uuidof(ITfInputProcessorProfiles),
                                       reinterpret_cast<void **>(&legacy)))) {
            const HRESULT enabled = legacy->EnableLanguageProfile(kClsid, kLangId, kProfile, TRUE);
            std::printf("EnableLanguageProfile: 0x%08lx\n", static_cast<unsigned long>(enabled));
            legacy->Release();
        }
    }

    LoadLibraryW(L"msftedit.dll");
    HWND window = CreateWindowExW(0, L"STATIC", L"aster-tip-test", WS_OVERLAPPEDWINDOW | WS_VISIBLE,
                                  100, 100, 600, 200, nullptr, nullptr, nullptr, nullptr);
    HWND edit = CreateWindowExW(0, MSFTEDIT_CLASS, L"", WS_CHILD | WS_VISIBLE | ES_MULTILINE, 10,
                                10, 560, 120, window, nullptr, nullptr, nullptr);
    if (!window || !edit) {
        std::cerr << "cannot create the test window\n";
        return 2;
    }
    windowProc = reinterpret_cast<WNDPROC>(
        SetWindowLongPtrW(window, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(noMenu)));
    // RichEdit talks to TSF directly when asked to.
    SendMessageW(edit, EM_SETEDITSTYLE, SES_USECTF, SES_USECTF);
    SetForegroundWindow(window);
    SetFocus(edit);
    pump(300);

    // TSF on this thread (a console program does not get it by itself).
    ITfThreadMgr *threadMgr = nullptr;
    ITfKeystrokeMgr *keystrokes = nullptr;
    TfClientId clientId = 0;
    if (FAILED(CoCreateInstance(kClsidThreadMgr, nullptr, CLSCTX_INPROC_SERVER,
                                __uuidof(ITfThreadMgr), reinterpret_cast<void **>(&threadMgr))) ||
        FAILED(threadMgr->Activate(&clientId)) ||
        FAILED(threadMgr->QueryInterface(__uuidof(ITfKeystrokeMgr),
                                         reinterpret_cast<void **>(&keystrokes)))) {
        std::cerr << "no TSF thread manager\n";
        return 2;
    }
    // The Japanese keyboard layout for this thread.
    if (HKL layout = LoadKeyboardLayoutW(L"00000411", KLF_ACTIVATE)) {
        ActivateKeyboardLayout(layout, 0);
    }
    pump(200);

    // Windows lets a program come to the front only after some input; on a
    // desktop Windows something else (the first sign-in, Search) may be there.
    // Before Aster is activated: coming to the front brings back the keyboard
    // that was used last.
    for (int attempt = 0; attempt < 4 && GetForegroundWindow() != window; ++attempt) {
        auto press = [](WORD vk) {
            INPUT input[2] = {};
            input[0].type = input[1].type = INPUT_KEYBOARD;
            input[0].ki.wVk = input[1].ki.wVk = vk;
            input[1].ki.dwFlags = KEYEVENTF_KEYUP;
            SendInput(2, input, sizeof(INPUT));
            pump(300);
        };
        SetWindowPos(window, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
        const char *how = "Escape";
        if (attempt == 0) {
            press(VK_ESCAPE);
        } else if (attempt == 1) {
            how = "Alt";
            press(VK_MENU);
        } else if (attempt == 2) {
            how = "a click on its title";
            RECT frame{};
            GetWindowRect(window, &frame);
            SetCursorPos(frame.left + 200, frame.top + 12);
            INPUT click[2] = {};
            click[0].type = click[1].type = INPUT_MOUSE;
            click[0].mi.dwFlags = MOUSEEVENTF_LEFTDOWN;
            click[1].mi.dwFlags = MOUSEEVENTF_LEFTUP;
            SendInput(2, click, sizeof(INPUT));
            pump(300);
        } else {
            how = "the input of the one in front";
            const DWORD other = GetWindowThreadProcessId(GetForegroundWindow(), nullptr);
            AttachThreadInput(GetCurrentThreadId(), other, TRUE);
            BringWindowToTop(window);
            SetForegroundWindow(window);
            AttachThreadInput(GetCurrentThreadId(), other, FALSE);
        }
        SetForegroundWindow(window);
        SetFocus(nullptr);
        SetFocus(edit);
        pump(500);
        tellFocus(how, threadMgr, keystrokes, window, edit);
    }
    if (GetForegroundWindow() != window) {
        // (Each of the checks would wait for its time.)
        std::cerr << "FAIL the window does not come to the front: nothing can be typed\n";
        return kInterrupted;
    }

    ITfInputProcessorProfileMgr *profiles = nullptr;
    HRESULT hr = CoCreateInstance(kClsidInputProcessorProfiles, nullptr, CLSCTX_INPROC_SERVER,
                                  __uuidof(ITfInputProcessorProfileMgr),
                                  reinterpret_cast<void **>(&profiles));
    if (FAILED(hr)) {
        std::cerr << "no TSF profile manager\n";
        return 2;
    }
    for (const DWORD flags : {DWORD{TF_IPPMF_FORPROCESS | TF_IPPMF_DONTCARECURRENTINPUTLANGUAGE},
                              DWORD{TF_IPPMF_DONTCARECURRENTINPUTLANGUAGE}, DWORD{0}}) {
        hr = profiles->ActivateProfile(TF_PROFILETYPE_INPUTPROCESSOR, kLangId, kClsid, kProfile,
                                       nullptr, flags);
        std::printf("ActivateProfile(flags 0x%08lx): 0x%08lx\n", static_cast<unsigned long>(flags),
                    static_cast<unsigned long>(hr));
        if (SUCCEEDED(hr)) {
            break;
        }
    }
    if (FAILED(hr)) {
        // The older interface.
        ITfInputProcessorProfiles *legacy = nullptr;
        if (SUCCEEDED(CoCreateInstance(kClsidInputProcessorProfiles, nullptr, CLSCTX_INPROC_SERVER,
                                       __uuidof(ITfInputProcessorProfiles),
                                       reinterpret_cast<void **>(&legacy)))) {
            const HRESULT language = legacy->ChangeCurrentLanguage(kLangId);
            hr = legacy->ActivateLanguageProfile(kClsid, kLangId, kProfile);
            std::printf("ChangeCurrentLanguage: 0x%08lx, ActivateLanguageProfile: 0x%08lx\n",
                        static_cast<unsigned long>(language), static_cast<unsigned long>(hr));
            legacy->Release();
        }
    }
    if (FAILED(hr)) {
        std::fprintf(stderr, "ActivateProfile failed: 0x%08lx (is aster.dll registered?)\n",
                     static_cast<unsigned long>(hr));
        return 2;
    }
    pump(500);
    TF_INPUTPROCESSORPROFILE active{};
    const GUID keyboard = kCatTipKeyboard;
    if (FAILED(profiles->GetActiveProfile(keyboard, &active)) ||
        !IsEqualCLSID(active.clsid, kClsid)) {
        std::cerr << "Aster is not the active input method\n";
        return 2;
    }
    std::cout << "Aster is active\n";
    tellFocus("active", threadMgr, keystrokes, window, edit);
    const HWINEVENTHOOK foregroundHook =
        SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, nullptr, onForeground, 0,
                        0, WINEVENT_OUTOFCONTEXT);
    if (!foregroundHook) {
        std::cout << "     (cannot tell when another program comes to the front)\n";
    }
    if (GetForegroundWindow() != window) { // (since the last look)
        onForeground(nullptr, 0, GetForegroundWindow(), 0, 0, 0, 0);
    }
    auto finish = [&] {
        if (foregroundHook) { // closing the window brings another to the front
            UnhookWinEvent(foregroundHook);
        }
        if (failures) {
            tellFocus("after the failures", threadMgr, keystrokes, window, edit);
        }
        keystrokes->Release();
        threadMgr->Deactivate();
        threadMgr->Release();
        profiles->Release();
        DestroyWindow(window);
        pump(100);
        CoUninitialize();

        // Stop the private server.
        stopServer();
        std::filesystem::remove(history);
        std::filesystem::remove(settings);
        std::filesystem::remove(words);

        if (failures == 0) {
            std::cout << "all tests passed\n";
        }
        return failures ? 1 : 0;
    };
    Typist typist(keystrokes);
    if (terminal) {
        terminalTests(edit);
        return finish();
    }

    if (typist.key('A')) {
        std::cerr << "FAIL start off: a letter was taken\n";
        ++failures;
        typist.key(VK_ESCAPE);
    } else {
        std::cout << "ok   start off\n";
        typist.key(VK_KANJI);
        pump(200);
    }
    clear(edit);

    // Composition shows in the text box while typing.
    typist.type("nihongo");
    check("composition", edit, L"にほんご", 5000);
    // Space converts (in the background); Return, typed before the result
    // arrives, waits for it and commits.
    typist.key(VK_SPACE);
    typist.key(VK_RETURN);
    check("convert", edit, L"日本語");

    // A whole sentence.
    clear(edit);
    typist.type("kyouhaiitenkidesune");
    typist.key(VK_SPACE);
    typist.key(VK_RETURN);
    check("sentence", edit, L"今日はいい天気ですね");

    // Escape drops the composition.
    clear(edit);
    typist.type("aiu");
    typist.key(VK_ESCAPE);
    check("escape", edit, L"", 3000);

    // F7: katakana.
    clear(edit);
    typist.type("asuta-");
    typist.key(VK_F7);
    typist.key(VK_RETURN);
    check("katakana", edit, L"アスター", 5000);

    // F10: the keys typed (Windows opens the menu bar with it otherwise).
    clear(edit);
    typist.type("kyou");
    if (!typist.key(VK_F10)) {
        std::cerr << "FAIL half-alpha: F10 was not taken\n";
        ++failures;
    }
    typist.key(VK_RETURN);
    check("half-alpha", edit, L"kyou", 5000);

    // 半角/全角 turns the input method off: keys go to the application.
    clear(edit);
    const bool tookToggle = typist.key(VK_KANJI);
    pump(200);
    const bool tookLetter = typist.key('A');
    if (!tookToggle || tookLetter) {
        std::cerr << "FAIL toggle: the toggle key " << (tookToggle ? "was" : "was not")
                  << " taken, a letter " << (tookLetter ? "was" : "was not")
                  << " taken while off\n";
        ++failures;
    } else {
        std::cout << "ok   toggle: off\n";
    }
    typist.key(VK_KANJI);
    pump(200);
    typist.type("a");
    typist.key(VK_RETURN);
    check("toggle back on", edit, L"あ", 5000);

    // Control+BackSpace takes back the last commit.
    {
        clear(edit);
        typist.type("aiu");
        typist.key(VK_RETURN);
        check("undo: commit", edit, L"あいう", 5000);
        const bool took = typist.control(VK_BACK);
        typist.key(VK_F7); // of what came back
        typist.key(VK_RETURN);
        check("undo", edit, L"アイウ", 5000);
        if (!took) {
            std::cerr << "FAIL undo: the key was not taken\n";
            ++failures;
        }
        // The key again takes back the commit before it as well.
        clear(edit);
        for (const char *word : {"a", "iu"}) {
            typist.type(word);
            typist.key(VK_RETURN);
        }
        check("undo: two commits", edit, L"あいう", 5000);
        typist.control(VK_BACK);
        typist.control(VK_BACK);
        typist.key(VK_F7);
        typist.key(VK_RETURN);
        check("undo twice", edit, L"アイウ", 10000);
        // Something else there by now: the key is the application's.
        SetWindowTextW(edit, L"別の文");
        SendMessageW(edit, EM_SETSEL, 3, 3);
        pump(50);
        if (typist.control(VK_BACK)) {
            std::cerr << "FAIL undo: taken after the text changed\n";
            ++failures;
        }
    }

    // 変換 converts the selected text again; Escape puts it back.
    {
        clear(edit);
        const bool taken = typist.send(VK_CONVERT) || typist.altQuote();
        // (Alt+; has the list of what else can be done.)
        const bool listed = typist.altSemicolon() && typist.send(VK_ESCAPE);
        if (taken || !listed) {
            std::cerr << "FAIL reconvert: taken with nothing there " << taken << ", listed " << listed
                      << "\n";
            ++failures;
        }
        SetWindowTextW(edit, L"前に嘔吐した");
        SendMessageW(edit, EM_SETSEL, 2, 4);
        pump(50);
        const bool took = typist.key(VK_CONVERT);
        typist.key(VK_F7);
        typist.key(VK_RETURN);
        check("reconvert", edit, L"前にオウトした");
        SetWindowTextW(edit, L"前に嘔吐した");
        SendMessageW(edit, EM_SETSEL, 2, 4);
        pump(50);
        typist.key(VK_CONVERT);
        typist.key(VK_F7);
        check("reconvert: composing", edit, L"前にオウトした");
        typist.key(VK_ESCAPE);
        check("reconvert: escape", edit, L"前に嘔吐した", 5000);
        if (!took) {
            std::cerr << "FAIL reconvert: the key was not taken\n";
            ++failures;
        }
    }

    // And so when the application asks for it.
    {
        auto again = [&](const std::function<std::string()> &ask) {
            SetWindowTextW(edit, L"前に嘔吐した");
            SendMessageW(edit, EM_SETSEL, 2, 4);
            pump(50);
            const std::string wrong = ask();
            pump(1000);
            typist.key(VK_F7);
            typist.key(VK_RETURN);
            return wrong;
        };
        const std::string wrong = again([&] { return convertAgain(threadMgr, clientId, kClsid); });
        check("reconvert, asked for", edit, L"前にオウトした");
        clear(edit);
        if (!wrong.empty() || convertAgain(threadMgr, clientId, kClsid).empty()) {
            std::cerr << "FAIL reconvert, asked for: " << wrong << "\n";
            ++failures;
        }
        // How Windows and RichEdit do it is up to them.
        const std::string system =
            again([&] { return convertAgain(threadMgr, clientId, kSystemFunctions); });
        pump(500);
        std::cout << "     asked of TSF: " << system << " " << narrow(text(edit)) << std::endl;
        again([&] {
            SendMessageW(edit, EM_RECONVERSION, 0, 0);
            return std::string();
        });
        pump(500);
        std::cout << "     asked of RichEdit: " << narrow(text(edit)) << std::endl;
        clear(edit);
    }

    // A field may want no input method: its keys are left alone.
    {
        clear(edit);
        const auto context = topOf(focusedDocument(threadMgr));
        const auto compartment = compartmentOf(context, kCompartmentKeyboardDisabled);
        auto disable = [&](LONG disabled) {
            VARIANT value;
            VariantInit(&value);
            value.vt = VT_I4;
            value.lVal = disabled;
            return compartment && SUCCEEDED(compartment->SetValue(clientId, &value));
        };
        const bool set = disable(1);
        const bool letter = typist.send('A'), toggle = typist.send(VK_KANJI);
        disable(0);
        pump(200);
        typist.type("a");
        typist.key(VK_RETURN);
        check("no input method: over", edit, L"あ", 5000);
        if (!set || letter || toggle) {
            std::cerr << "FAIL no input method: told " << set << ", a letter taken " << letter
                      << ", the toggle key taken " << toggle << "\n";
            ++failures;
        }
    }

    // With nothing selected it is what is left of the caret: the letters typed
    // with Aster off, or the last segment; and so with Alt+;. (There may be no
    // dictionary here but the user's, and nothing to take a text apart with.)
    for (const bool alt : {false, true}) {
        const std::string name = std::string("left of the caret, ") + (alt ? "Alt+;" : "変換");
        auto again = [&] { return alt ? typist.altSemicolon() : typist.send(VK_CONVERT); };
        SetWindowTextW(edit, L"前のkyouhaの後");
        SendMessageW(edit, EM_SETSEL, 8, 8);
        pump(50);
        bool took = again();
        typist.key(VK_F7);
        typist.key(VK_RETURN);
        check((name + ": letters").c_str(), edit, L"前のキョウハの後");
        SetWindowTextW(edit, L"前。嘔吐。後");
        SendMessageW(edit, EM_SETSEL, 4, 4);
        pump(50);
        took = again() && took;
        typist.key(VK_F7);
        check((name + ": composing").c_str(), edit, L"前。オウト。後");
        typist.key(VK_ESCAPE);
        check((name + ": escape").c_str(), edit, L"前。嘔吐。後", 5000);
        // What was committed last, by its own candidates.
        clear(edit);
        typist.type("aiu");
        typist.key(VK_F7);
        typist.key(VK_RETURN);
        check((name + ": commit").c_str(), edit, L"アイウ", 5000);
        took = again() && took;
        typist.key(VK_F6);
        typist.key(VK_RETURN);
        check((name + ": the last").c_str(), edit, L"あいう", 5000);
        // Nothing to convert before the caret: the key is the application's, or has the
        // list of what else can be done.
        SetWindowTextW(edit, L"前。後");
        SendMessageW(edit, EM_SETSEL, 2, 2);
        pump(50);
        const bool listed = again();
        if (listed) {
            typist.key(VK_ESCAPE);
        }
        if (!took || listed != alt) {
            std::cerr << "FAIL " << name << ": taken " << took << ", listed " << listed << "\n";
            ++failures;
        }
    }

    // Alt+;, then 2 (カタカナ: the second that is offered), makes the selected
    // text katakana; Ctrl+BackSpace puts it back. F7 is the application's then.
    {
        SetWindowTextW(edit, L"前にひらがなした");
        SendMessageW(edit, EM_SETSEL, 2, 6);
        pump(50);
        const bool f7 = typist.key(VK_F7);
        const bool took = typist.altSemicolon();
        // (A letter does nothing while the list is there. It stays in sight.)
        if (!windowShown(true, 2000) || !typist.key('A') || (pump(300), !windowShown(true, 0))) {
            std::cerr << "FAIL selection: the list is not there after a letter\n";
            ++failures;
        }
        typist.key('2');
        check("selection: katakana", edit, L"前にヒラガナした");
        const bool undone = typist.control(VK_BACK);
        check("selection: undo", edit, L"前にひらがなした");
        if (f7 || !took || !undone) {
            std::cerr << "FAIL selection: F7 " << f7 << ", taken " << took << ", undone " << undone
                      << "\n";
            ++failures;
        }
    }

    // Two lines as the settings have them (the second that is offered, after
    // the style): neither this nor taking it back adds a line break.
    {
        const std::wstring before = L"前\r\nこれは，１つ目．\r\nこれは，２つ目．\r\n後";
        SetWindowTextW(edit, before.c_str());
        SendMessageW(edit, EM_SETSEL, 2, 19); // (a line break is one character)
        pump(50);
        const bool took = typist.altSemicolon();
        typist.key('2');
        check("selection: two lines", edit, L"前\r\nこれは、１つ目。\r\nこれは、２つ目。\r\n後");
        const bool undone = typist.control(VK_BACK);
        check("selection: two lines undone", edit, before);
        if (!took || !undone) {
            std::cerr << "FAIL selection: two lines, taken " << took << ", undone " << undone
                      << "\n";
            tellLeftOfCaret(threadMgr, clientId, edit);
            ++failures;
        }
    }

    // Another word for the selected one: offered before to look it up, to say it out of
    // respect and what else there is; then the first of the words (from data\synonyms.tsv).
    {
        SetWindowTextW(edit, L"前に重要な点だ");
        SendMessageW(edit, EM_SETSEL, 2, 5);
        pump(50);
        const bool took = typist.altSemicolon();
        for (int i = 0; i < 4; ++i) {
            typist.key(VK_UP);
        }
        typist.key(VK_RETURN);
        typist.key('1');
        check("selection: another word", edit, L"前に大事な点だ");
        const bool undone = typist.control(VK_BACK);
        check("selection: another word undone", edit, L"前に重要な点だ");
        if (!took || !undone) {
            std::cerr << "FAIL selection: another word, taken " << took << ", undone " << undone
                      << "\n";
            ++failures;
        }
    }

    // From a keyboard. Windows gives an input method the keys with Alt only if
    // it has registered them, and the application does not get those then: it
    // must have the ones that were not used, once.
    {
        const WORD semicolon = LOBYTE(VkKeyScanW(L';'));
        auto expectKeys = [](const char *name, std::vector<std::pair<UINT, WPARAM>> want,
                             int menus = 0) {
            std::erase_if(keysGot, [](const auto &key) { // (the modifiers)
                return key.second == VK_MENU || key.second == VK_CONTROL ||
                       key.second == VK_SHIFT;
            });
            if (keysGot == want && menusOpened == menus) {
                std::cout << "ok   keyboard: " << name << "\n";
            } else {
                std::cerr << "FAIL keyboard: " << name << ": the application got";
                for (const auto &[message, key] : keysGot) {
                    std::cerr << std::hex << " 0x" << message << "/0x" << key << std::dec;
                }
                std::cerr << ", its menu " << menusOpened << " times\n";
                ++failures;
            }
        };
        auto press = [](std::initializer_list<WORD> keys) {
            keysGot.clear();
            menusOpened = 0;
            pressTogether(keys);
        };
        clear(edit);
        for (const WORD letter : {'K', 'Y', 'O', 'U'}) {
            press({letter});
        }
        press({VK_F10});
        expectKeys("F10", {});
        press({VK_RETURN});
        check("keyboard: half-alpha", edit, L"kyou", 5000);
        press({VK_F10});
        expectKeys("F10 with nothing composed", {{WM_SYSKEYDOWN, VK_F10}}, 1);

        SetWindowTextW(edit, L"前にひらがなした");
        SendMessageW(edit, EM_SETSEL, 2, 6);
        pump(50);
        press({VK_MENU, semicolon});
        expectKeys("Alt+;", {});
        press({'2'});
        check("keyboard: katakana", edit, L"前にヒラガナした");
        press({VK_CONTROL, VK_BACK});
        check("keyboard: undo", edit, L"前にひらがなした");

        // Nothing to convert.
        const std::vector<std::pair<UINT, WPARAM>> passed = {{WM_SYSKEYDOWN, semicolon},
                                                             {WM_SYSCHAR, L';'}};
        const WORD quote = LOBYTE(VkKeyScanW(L'\''));
        const std::vector<std::pair<UINT, WPARAM>> quotePassed = {{WM_SYSKEYDOWN, quote},
                                                                  {WM_SYSCHAR, L'\''}};
        clear(edit);
        press({VK_MENU, semicolon}); // (the list of what else can be done)
        press({VK_ESCAPE});
        expectKeys("Alt+; with nothing there", {});
        press({VK_MENU, quote});
        expectKeys("Alt+' with nothing there", quotePassed);
        // (An application that asks TSF about its keys itself.)
        keysGot.clear();
        if (typist.altQuote()) {
            std::cerr << "FAIL keyboard: Alt+' taken with nothing there\n";
            ++failures;
        }
        expectKeys("Alt+' asked for", {});

        // Windows itself turns it off and on with Alt+`.
        press({VK_MENU, VK_OEM_3});
        press({'A'});
        expectKeys("off", {{WM_KEYDOWN, 'A'}});
        SendMessageW(edit, EM_SETSEL, 0, -1);
        press({VK_MENU, semicolon});
        expectKeys("off, Alt+;", passed);
        press({VK_MENU, VK_OEM_3});
        clear(edit);
        press({'A'});
        press({VK_RETURN});
        check("keyboard: on again", edit, L"あ", 5000);

        // Typed ahead, while it converts: Control is up again by the time that
        // the key is passed on.
        clear(edit);
        press({'A'});
        keysGot.clear();
        pressKeys({{VK_SPACE}, {VK_RETURN}, {VK_CONTROL, 'S'}});
        const auto got = [](WPARAM vk) {
            return std::any_of(keysGot.begin(), keysGot.end(),
                               [vk](const auto &key) { return key.second == vk; });
        };
        for (const ULONGLONG end = GetTickCount64() + 5000; !got('S') && GetTickCount64() < end;) {
            pump(50);
        }
        expectKeys("typed ahead", {{WM_KEYDOWN, 'S'}});

        // The second Return is for the application, and what is typed after it
        // comes after it: it must not commit that. Nor is it one with the Shift
        // that went down since.
        for (const bool shifted : {false, true}) {
            const std::string name =
                std::string("typed ahead, Return") + (shifted ? " and Shift" : "");
            clear(edit);
            press({'A'});
            keysGot.clear();
            shiftedReturns = 0;
            pressKeys({{VK_SPACE}, {VK_RETURN}, {VK_RETURN}, {'I'}}, shifted ? VK_SHIFT : 0);
            auto second = [&] {
                const std::wstring all = text(edit);
                const size_t at = all.find(L'\n');
                return at == std::wstring::npos || at < 2 ? std::wstring() : all.substr(at + 1);
            };
            for (const ULONGLONG end = GetTickCount64() + 5000;
                 second() != L"い" && GetTickCount64() < end;) {
                pump(50);
            }
            if (shifted) {
                sendKey(VK_SHIFT, false);
            }
            expectKeys(name.c_str(), {{WM_KEYDOWN, VK_RETURN}});
            press({VK_F7});
            press({VK_RETURN});
            pump(300);
            if (second() != L"イ" || shiftedReturns != 0) {
                std::cerr << "FAIL keyboard: " << name << ": the text '" << narrow(text(edit))
                          << "', with Shift " << shiftedReturns << " times\n";
                ++failures;
            }
        }
        // What was committed a moment ago is taken back, typed ahead or not.
        clear(edit);
        press({'A'});
        pressKeys({{VK_SPACE}, {VK_RETURN}, {VK_CONTROL, VK_BACK}, {VK_F7}, {VK_RETURN}});
        check("keyboard: undone ahead", edit, L"ア", 10000);
    }

    // A text too long to be changed (and to be read whole) stays: what was
    // read of it must not take its place.
    {
        std::wstring all;
        for (int i = 0; i < 150; ++i) {
            all += L"これは長い文章だ。\r"; // (as RichEdit has it)
        }
        SetWindowTextW(edit, all.c_str());
        SendMessageW(edit, EM_SETSEL, 0, -1);
        pump(50);
        const std::wstring before = text(edit);
        const bool took = typist.altQuote();
        typist.key(took ? VK_RETURN : VK_F7);
        pump(1000);
        if (took || text(edit) != before) {
            std::cerr << "FAIL selection: a long one, taken " << took << ", length "
                      << text(edit).size() << " of " << before.size() << "\n";
            ++failures;
        } else {
            std::cout << "ok   selection: long\n";
        }
    }

    // Letters typed with Aster off become kana in the same way.
    {
        SetWindowTextW(edit, L"前にkyouhaした");
        SendMessageW(edit, EM_SETSEL, 2, 8);
        pump(50);
        const bool took = typist.key(VK_CONVERT);
        typist.key(VK_F7);
        typist.key(VK_RETURN);
        check("reconvert: letters", edit, L"前にキョウハした");
        // What is selected goes to the user dictionary, and stays.
        SetWindowTextW(edit, L"前に嘔吐嘔吐した");
        SendMessageW(edit, EM_SETSEL, 2, 6);
        pump(50);
        const bool add = typist.control('D', true);
        bool added = false;
        for (int i = 0; i < 100 && !added; ++i) {
            pump(100);
            std::ifstream in(words, std::ios::binary);
            const std::string all((std::istreambuf_iterator<char>(in)),
                                  std::istreambuf_iterator<char>());
            added = all.find("おうとおうと\t嘔吐嘔吐") != std::string::npos;
        }
        check("add selected word", edit, L"前に嘔吐嘔吐した", 1000);
        // Looking at a text again takes the keys, and Escape ends it. (There
        // may be no dictionary here to find anything with.)
        pump(500);
        const bool looked = typist.control('H', true);
        typist.key(VK_ESCAPE);
        pump(3000);
        check("proofread: escape", edit, L"前に嘔吐嘔吐した", 1000);
        SendMessageW(edit, EM_SETSEL, 0, 0);
        pump(50);
        const bool without = typist.control('H', true);
        if (!took || !add || !added || !looked || without) {
            std::cerr << "FAIL selection: letters " << took << ", add " << add << ", added "
                      << added << ", proofread " << looked << ", with nothing selected "
                      << without << "\n";
            ++failures;
        } else {
            std::cout << "ok   selection\n";
        }
    }

    // Learning stopped (what the menu does, seen by every application):
    // nothing reaches the history.
    {
        auto setPaused = [&](LONG paused) {
            ITfCompartmentMgr *manager = nullptr;
            ITfCompartment *compartment = nullptr;
            VARIANT value;
            VariantInit(&value);
            value.vt = VT_I4;
            value.lVal = paused;
            const bool ok =
                SUCCEEDED(threadMgr->GetGlobalCompartment(&manager)) &&
                SUCCEEDED(manager->GetCompartment(kCompartmentLearningPaused, &compartment)) &&
                SUCCEEDED(compartment->SetValue(clientId, &value));
            if (compartment) {
                compartment->Release();
            }
            if (manager) {
                manager->Release();
            }
            return ok;
        };
        auto learned = [&history](const char *reading) {
            std::ifstream in(history, std::ios::binary);
            const std::string all((std::istreambuf_iterator<char>(in)),
                                  std::istreambuf_iterator<char>());
            return all.find(reading) != std::string::npos;
        };
        const bool set = setPaused(1);
        clear(edit);
        typist.type("sakura");
        typist.key(VK_F7);
        typist.key(VK_RETURN);
        check("pause commit", edit, L"サクラ", 5000);
        setPaused(0);
        clear(edit);
        typist.type("tsubaki");
        typist.key(VK_F7);
        typist.key(VK_RETURN);
        check("resume commit", edit, L"ツバキ", 5000);
        for (int i = 0; i < 50 && !learned("つばき"); ++i) {
            pump(100);
        }
        if (!set || learned("さくら") || !learned("つばき")) {
            std::cerr << "FAIL pause learning: set " << set << ", learned while paused "
                      << learned("さくら") << ", learned after " << learned("つばき") << "\n";
            ++failures;
        } else {
            std::cout << "ok   pause learning\n";
        }
    }

    oldFieldTests(threadMgr, clientId, window);
    untoldFieldTests(threadMgr, clientId, window);
    SetFocus(edit);
    pump(300);

    // config.ini changed (the settings window): read again when the text box
    // gets the focus. Kana input goes by the key.
    {
        auto refocus = [&](const char *config) {
            std::ofstream(settings, std::ios::binary) << config;
            SetFocus(window);
            pump(200);
            SetFocus(edit);
            pump(300);
            clear(edit);
        };
        refocus("[Aster]\r\nKanaInput=true\r\n");
        typist.type("t");
        typist.keyAt(0x1A); // right of P, @ on a JIS keyboard: ゛
        typist.type("3");
        typist.key(VK_RETURN);
        check("settings: kana input", edit, L"があ", 5000);
        // The input mode as an application sets it (the cells of Excel), and with a key.
        refocus("[Aster]\r\nKeyKatakanaMode=Control+k\r\n");
        const auto conversion = compartmentOf(ComPtr<ITfThreadMgr>(threadMgr), kCompartmentConversion);
        for (const auto &[mode, name, wanted] : {std::tuple{0x1B, "katakana", L"ガ"}, std::tuple{0x13, "half width", L"ｶﾞ"},
                                                 std::tuple{0x19, "hiragana", L"が"}, std::tuple{0, "by a key", L"ガ"}}) {
            clear(edit);
            if (mode == 0) {
                typist.control('K');
            } else if (VARIANT value{}; conversion) {
                value.vt = VT_I4;
                value.lVal = mode;
                conversion->SetValue(clientId, &value);
            }
            pump(100);
            typist.type("ga");
            typist.key(VK_RETURN);
            check(("input mode: " + std::string(name)).c_str(), edit, wanted, 5000);
        }
        typist.control('K');
        refocus("[Aster]\r\nRomajiTable=azik\r\n");
        typist.type("kzji");
        typist.key(VK_RETURN);
        check("settings: romaji table", edit, L"かんじ", 5000);
        // What was committed lately, also before there was a key for the list of it.
        refocus("[Aster]\r\nKeyRecentCommits=Alt+F8\r\n");
        const bool early = typist.send(VK_F8, {VK_MENU, VK_LMENU}) && typist.send(VK_ESCAPE);
        for (const char *word : {"aiu", "kaki"}) {
            typist.type(word);
            typist.key(VK_F7);
            typist.key(VK_RETURN);
        }
        check("recent commits: typed", edit, L"アイウカキ", 5000);
        pressTogether({VK_MENU, VK_F8});
        if (!early || !windowShown(true, 2000)) {
            std::cerr << "FAIL recent commits: the list is not there, but was before: " << early << "\n";
            ++failures;
        }
        typist.key('2');
        check("recent commits: put in again", edit, L"アイウカキアイウ", 5000);
        if (!typist.control(VK_BACK)) {
            std::cerr << "FAIL recent commits: it cannot be taken away\n";
            ++failures;
        }
        check("recent commits: taken away", edit, L"アイウカキ", 5000);
        // The user's own table, and the same once only its file was changed.
        const auto table = settings.parent_path() / "aster-tip-test-romaji.tsv";
        SetEnvironmentVariableW(L"ASTER_ROMAJI", table.wstring().c_str());
        std::ofstream(table, std::ios::binary) << "kq\tかい\n";
        refocus("[Aster]\r\nRomajiTable=romaji.tsv\r\n");
        typist.type("kqsha");
        typist.key(VK_RETURN);
        check("settings: own romaji table", edit, L"かいしゃ", 5000);
        std::ofstream(table, std::ios::binary) << "kq\tかく\n";
        SetFocus(window);
        pump(200);
        SetFocus(edit);
        pump(300);
        clear(edit);
        typist.type("kqsha");
        typist.key(VK_RETURN);
        check("settings: own romaji table changed", edit, L"かくしゃ", 5000);

        // Settings of this application's own, and those of another.
        refocus("[Aster]\r\nAppSettings=notepad = AlnumWidth=full; "
                "aster-tip-test, aster-tip-test-x64 = Punctuation=，．, FullWidthSpace=false\r\n");
        typist.type("a,.");
        typist.key(VK_RETURN);
        check("settings: of the application", edit, L"あ，．", 5000);
        if (typist.send(VK_SPACE)) {
            std::cerr << "FAIL settings: of the application: took Space\n";
            ++failures;
        }

        // Learning stopped with a key, which is told, and begun again.
        refocus("[Aster]\r\nKeyPauseLearning=Control+q\r\n");
        pump(3000); // (anything told before is gone)
        for (const char *what : {"stopped", "begun again"}) {
            const bool before = windowShown(false, 5000);
            const bool took = typist.control('Q');
            if (before || !took || !windowShown(true, 2000)) {
                std::cerr << "FAIL settings: learning " << what << ": taken " << took
                          << ", something told before " << before << "\n";
                ++failures;
            }
        }

        // A setting switched with a key: in another field as well, until the settings are saved.
        refocus("[Aster]\r\nKeyTogglePunctuation=Control+q\r\n");
        typist.control('Q');
        for (const wchar_t *want : {L"あ，．", L"あ、。"}) {
            typist.type("a,.");
            typist.key(VK_RETURN);
            check("settings: switched", edit, want, 5000);
            refocus("[Aster]\r\nKeyTogglePunctuation=Control+w\r\n");
        }

        // A key with Alt that turns it off and on.
        refocus("[Aster]\r\nKeyToggle=Alt+j\r\n");
        pressTogether({VK_MENU, 'J'});
        const bool stoppedByKey = !typist.send('A');
        pressTogether({VK_MENU, 'J'});
        typist.type("a");
        typist.key(VK_RETURN);
        check("settings: toggle", edit, L"あ", 5000);
        if (!stoppedByKey) {
            std::cerr << "FAIL settings: toggle: still on\n";
            ++failures;
        }

        // An arrow pressed again and again while Alt is held. The application
        // gets those that are not used, but not as the digits of the keypad,
        // which type a character once Alt goes up.
        refocus("[Aster]\r\nKeyRephrase=Alt+Up Alt+Down Alt+Left Alt+Right Alt+h\r\n");
        auto pressHeld = [&](WORD vk, int times, bool extended, bool letGo = false) {
            keysGot.clear();
            charactersGot.clear();
            sendKey(VK_MENU, true);
            for (int i = 0; i < times; ++i) {
                if (letGo && i > 0) {
                    sendKey(VK_MENU, false);
                    sendKey(VK_MENU, true);
                }
                sendKey(vk, true, extended);
                sendKey(vk, false, extended);
            }
            sendKey(VK_MENU, false);
            pump(100);
        };
        auto expectNoText = [&](const std::string &name, WORD vk, int times,
                                const std::wstring &want) {
            const auto got = std::count(keysGot.begin(), keysGot.end(),
                                        std::pair<UINT, WPARAM>(WM_SYSKEYDOWN, vk));
            if (charactersGot.empty() && text(edit) == want && got == times) {
                std::cout << "ok   " << name << "\n";
                return;
            }
            std::cerr << "FAIL " << name << ": the characters";
            for (const wchar_t ch : charactersGot) {
                std::cerr << " " << static_cast<unsigned>(ch);
            }
            std::cerr << ", the text '" << narrow(text(edit)) << "', the key " << got
                      << " times\n";
            ++failures;
        };
        for (const auto &[vk, name] : {std::pair<WORD, const char *>{VK_UP, "Up"},
                                       {VK_DOWN, "Down"},
                                       {VK_LEFT, "Left"},
                                       {VK_RIGHT, "Right"}}) {
            for (int times = 1; times <= 5; ++times) {
                clear(edit);
                pressHeld(vk, times, true);
                expectNoText("Alt+" + std::string(name) + " " + std::to_string(times) + " times",
                             vk, times, L"");
            }
            clear(edit);
            pressHeld(vk, 3, true, true);
            expectNoText("Alt+" + std::string(name) + ", Alt let go each time", vk, 3, L"");
        }
        clear(edit);
        pressHeld('H', 3, false);
        expectNoText("Alt+h 3 times", 'H', 3, L"");
        // Used: it opens the other words for the selected one.
        SetWindowTextW(edit, L"前に重要な点だ");
        SendMessageW(edit, EM_SETSEL, 2, 5);
        pump(50);
        pressHeld(VK_UP, 1, true);
        expectNoText("Alt+Up used", VK_UP, 0, L"前に重要な点だ");
        typist.key(VK_RETURN);
        check("Alt+Up: another word", edit, L"前に大事な点だ");

        // Repeated consonants stay, with the standard table and with an own one
        // that says the doubling in a rule. Two are still a small tsu.
        refocus("[Aster]\r\nKeepRepeatedLetters=true\r\n");
        typist.type("wwwww");
        typist.key(VK_RETURN);
        check("settings: repeated letters", edit, L"wwwww", 5000);
        clear(edit);
        typist.type("gakkou");
        typist.key(VK_RETURN);
        check("settings: repeated letters, doubled", edit, L"がっこう", 5000);
        std::ofstream(table, std::ios::binary)
            << "a\tあ\ni\tい\nu\tう\ne\tえ\no\tお\nwa\tわ\nww\tっ\tw\n";
        refocus("[Aster]\r\nRomajiTable=romaji.tsv\r\nKeepRepeatedLetters=true\r\n");
        typist.type("wwwww");
        typist.key(VK_RETURN);
        check("settings: repeated letters, own table", edit, L"wwwww", 5000);
        clear(edit);
        typist.type("awwa");
        typist.key(VK_RETURN);
        check("settings: repeated letters, own table, doubled", edit, L"あっわ", 5000);

        // Emoji shortcodes: of Unicode 18.0, with a skin tone, and by a reading
        // (data\emoji-shortcodes.tsv and data\mozc-extras.tsv).
        refocus("[Aster]\r\n");
        typist.typeShifted(":pickle:");
        typist.key(VK_RETURN);
        check("shortcode: unicode 18", edit, L"\U0001FADD", 5000);
        clear(edit);
        typist.typeShifted(":+1::skin-tone-2:");
        typist.key(VK_RETURN);
        check("shortcode: skin tone", edit, L"\U0001F44D\U0001F3FB", 5000);
        clear(edit);
        typist.typeShifted(":neko:");
        typist.key(VK_RETURN);
        check("shortcode: reading", edit, L"\U0001F408\uFE0F", 5000);

        // Thumb-shift input: the thumb key after the key, before it, the other
        // one, and a key alone.
        refocus("[Aster]\r\nThumbShift=true\r\n");
        typist.down('H', 0x23);
        typist.down(VK_CONVERT, 0x79);
        typist.up('H', 0x23);
        typist.up(VK_CONVERT, 0x79);
        typist.down(VK_CONVERT, 0x79);
        typist.down('K', 0x25);
        typist.up('K', 0x25);
        typist.up(VK_CONVERT, 0x79);
        typist.down(VK_NONCONVERT, 0x7B);
        typist.down('H', 0x23);
        typist.up('H', 0x23);
        typist.up(VK_NONCONVERT, 0x7B);
        typist.keyAt(0x23);
        typist.key(VK_RETURN);
        check("settings: thumb shift", edit, L"みのばは", 5000);

        // Keys that are down together: a syllable, and a word of the table of
        // chords that comes with Aster.
        refocus("[Aster]\r\nChordInput=true\r\nChordTable=standard\r\n");
        for (const char *keys : {"OK", "SD"}) {
            for (const char *key = keys; *key; ++key) {
                typist.down(static_cast<WPARAM>(*key), 0);
            }
            for (const char *key = keys; *key; ++key) {
                typist.up(static_cast<WPARAM>(*key), 0);
            }
        }
        typist.key(VK_RETURN);
        check("settings: chords", edit, L"こです", 5000);

        // A sentence goes in at its end, once it is converted; what is typed until
        // then is the next one.
        refocus("[Aster]\r\nLiveConversion=true\r\nCommitOnPeriod=true\r\n");
        typist.type("kyouhaiitenkidesune.a");
        check("settings: commit at the end of a sentence", edit, L"今日はいい天気ですね。あ", 60000);
        typist.key(VK_ESCAPE);
        check("settings: the next sentence", edit, L"今日はいい天気ですね。", 5000);

        // The caret is put between the brackets, and after them.
        refocus("[Aster]\r\nAutoCloseBrackets=true\r\n");
        typist.type("[");
        check("settings: brackets", edit, L"「」", 5000);
        typist.type("a");
        typist.key(VK_RETURN);
        check("settings: within brackets", edit, L"「あ」", 5000);
        typist.type("]");
        pump(200);
        typist.type("i");
        typist.key(VK_RETURN);
        check("settings: after brackets", edit, L"「あ」い", 5000);
        // Typed at once with what is within.
        clear(edit);
        typist.type("[");
        check("settings: brackets, at once", edit, L"「」", 5000);
        typist.type("a]");
        typist.key(VK_RETURN);
        pump(200);
        typist.type("i");
        typist.key(VK_RETURN);
        check("settings: within brackets, at once", edit, L"「あ」い", 5000);
        // And with more behind that: the one that was put there goes.
        clear(edit);
        typist.type("[");
        check("settings: brackets, for more", edit, L"「」", 5000);
        typist.type("a]i");
        typist.key(VK_RETURN);
        check("settings: brackets, typed on", edit, L"「あ」い", 5000);
        // The caret was moved since the last key: nothing to go over there.
        clear(edit);
        typist.type("[");
        check("settings: brackets again", edit, L"「」", 5000);
        SendMessageW(edit, EM_SETSEL, 2, 2);
        pump(100);
        typist.type("]");
        typist.key(VK_RETURN);
        check("settings: brackets, caret moved", edit, L"「」」", 5000);
        // The caret of an old field cannot be put between them: there are no others.
        for (const bool told : {true, false}) {
            OldField field(threadMgr, clientId, window, told ? L"EDIT" : MSFTEDIT_CLASS,
                           told ? "old field" : "untold field");
            field.set(L"前後", 1, 1);
            field.press({{keyOf(L'[')}, {'A'}, {VK_RETURN}});
            field.expect("brackets", L"前「あ後");
        }
        SetFocus(edit);
        pump(300);
        // A formula takes its bracket back.
        clear(edit);
        typist.typeShifted("(");
        check("settings: formula, bracket", edit, L"()", 5000);
        typist.typeShifted("1+2)*2=");
        check("settings: formula", edit, L"(1+2)*2=", 5000);
        typist.key(VK_SPACE);
        pump(3000); // the conversion
        typist.key(VK_SPACE);
        typist.key(VK_RETURN);
        check("settings: formula, value", edit, L"6", 5000);

        // A phrase with a line break.
        refocus("[Aster]\r\n");
        typist.type("teikeibunn");
        typist.key(VK_SPACE);
        typist.key(VK_RETURN);
        check("phrase with a line break", edit, L"一行目\r\n二行目");
        tellLeftOfCaret(threadMgr, clientId, edit);
        std::cout << "     undo taken: " << typist.control(VK_BACK) << std::endl;
        typist.key(VK_F7);
        typist.key(VK_RETURN);
        check("undo of a phrase", edit, L"テイケイブン", 5000);

        // What was just committed goes to the user dictionary.
        clear(edit);
        typist.type("zundamoti");
        typist.key(VK_F7);
        typist.key(VK_RETURN);
        check("word to add", edit, L"ズンダモチ", 5000);
        const bool taken = typist.control('D', true);
        auto added = [&words] {
            std::ifstream in(words, std::ios::binary);
            const std::string all((std::istreambuf_iterator<char>(in)),
                                  std::istreambuf_iterator<char>());
            return all.find("ずんだもち\tズンダモチ") != std::string::npos;
        };
        for (int i = 0; i < 50 && !added(); ++i) {
            pump(100);
        }
        if (!taken || !added()) {
            std::cerr << "FAIL add word: taken " << taken << ", added " << added() << "\n";
            ++failures;
        } else {
            std::cout << "ok   add word\n";
        }

        // What was written there before is offered after a commit. Tab takes
        // it; it goes when the caret moves.
        refocus("[Aster]\r\nPredictNext=true\r\n");
        auto katakana = [&](const char *keys) {
            typist.type(keys);
            typist.key(VK_F7);
            typist.key(VK_RETURN);
            pump(100);
        };
        katakana("kiritannpo");
        katakana("nabe");
        clear(edit);
        katakana("kiritannpo");
        check("next: before", edit, L"キリタンポ", 5000);
        const bool shown = windowShown(true, 30000);
        pump(2600); // (what tells of the word added above goes; this stays)
        const bool kept = windowShown(true, 0), chose = typist.key(VK_TAB);
        typist.key(VK_RETURN);
        check("next: chosen", edit, L"キリタンポナベ", 5000);
        clear(edit);
        katakana("kiritannpo");
        const bool again = windowShown(true, 30000);
        SendMessageW(edit, EM_SETSEL, 0, 0);
        const bool stays = windowShown(false, 3000), took = typist.key(VK_TAB);
        if (!shown || !kept || !chose || !again || stays || took) {
            std::cerr << "FAIL next: shown " << shown << ", kept " << kept << ", chosen " << chose << ", again " << again
                      << ", after the caret moved: shown " << stays << ", Tab taken " << took
                      << "\n";
            ++failures;
        } else {
            std::cout << "ok   next\n";
        }

        // Escape with nothing composed turns it off, and goes to the
        // application. A letter next to the caret tells so for a moment.
        refocus("[Aster]\r\nEscapeOffApps=aster-tip-test, aster-tip-test-x64\r\n");
        windowShown(false, 5000);
        typist.type("a");
        const bool cancelled = typist.send(VK_ESCAPE);
        const bool on = typist.send('A');
        typist.send(VK_ESCAPE);
        const bool passed = !typist.send(VK_ESCAPE);
        SIZE size{};
        const bool told = windowShown(true, 500, &size);
        const bool stopped = windowShown(false, 3000);
        const bool off = !typist.send('A');
        typist.key(VK_KANJI);
        const bool toldOn = windowShown(true, 500);
        typist.type("a");
        typist.key(VK_RETURN);
        check("on again", edit, L"あ", 5000);
        if (!cancelled || !on || !passed || !told || size.cx > 2 * size.cy || stopped || !off ||
            !toldOn) {
            std::cerr << "FAIL escape off: cancelled " << cancelled << ", still on " << on
                      << ", passed " << passed << ", told " << told << " (" << size.cx << "x"
                      << size.cy << "), stays " << stopped << ", off " << off << ", told on "
                      << toldOn << "\n";
            ++failures;
        } else {
            std::cout << "ok   escape off\n";
        }

        // Typed ahead of a conversion, such an Escape is given to the application
        // once that is committed, and so is what was typed after it.
        clear(edit);
        typist.type("a");
        keysGot.clear();
        pressKeys({{VK_SPACE}, {VK_RETURN}, {VK_ESCAPE}, {'S'}, {'T'}});
        auto ends = [edit] {
            const std::wstring all = text(edit);
            return all.size() > 2 && all.compare(all.size() - 2, 2, L"st") == 0;
        };
        for (const ULONGLONG end = GetTickCount64() + 10000; !ends() && GetTickCount64() < end;) {
            pump(50);
        }
        const decltype(keysGot) want = {
            {WM_KEYDOWN, VK_ESCAPE}, {WM_KEYDOWN, 'S'}, {WM_KEYDOWN, 'T'}};
        if (!ends() || keysGot != want) {
            std::cerr << "FAIL keyboard: typed ahead, Escape: the text '" << narrow(text(edit))
                      << "', and the application got";
            for (const auto &[message, key] : keysGot) {
                std::cerr << std::hex << " 0x" << message << "/0x" << key << std::dec;
            }
            std::cerr << "\n";
            ++failures;
        } else {
            std::cout << "ok   keyboard: typed ahead, Escape\n";
        }

        // An application that draws the candidates gets them, and there is no window.
        // (That Escape turned Aster off.)
        refocus("[Aster]\r\n");
        clear(edit);
        typist.key(VK_KANJI);
        windowShown(false, 5000);
        Drawer drawer(threadMgr);
        ITfSource *source = nullptr;
        DWORD cookie = 0;
        threadMgr->QueryInterface(__uuidof(ITfSource), reinterpret_cast<void **>(&source));
        const bool advised =
            source && SUCCEEDED(source->AdviseSink(__uuidof(ITfUIElementSink), &drawer, &cookie));
        typist.type("a");
        typist.key(VK_SPACE);
        for (const ULONGLONG end = GetTickCount64() + 5000;
             drawer.seen.find(L"あ|") == std::wstring::npos && GetTickCount64() < end;) {
            pump(50);
        }
        const bool window_ = windowShown(false, 300);
        const std::wstring seen = drawer.seen;
        typist.key(VK_RETURN);
        pump(200);
        if (source) {
            source->UnadviseSink(cookie);
            source->Release();
        }
        if (!advised || seen.find(L"あ|") == std::wstring::npos || window_ || !drawer.ended) {
            std::cerr << "FAIL drawn by the application: advised " << advised << ", seen '" << narrow(seen)
                      << "', a window " << window_ << ", ended " << drawer.ended << ", the text '"
                      << narrow(text(edit)) << "'\n";
            ++failures;
        } else {
            std::cout << "ok   drawn by the application\n";
        }
    }

    return finish();
}
