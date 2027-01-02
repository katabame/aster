// aster-tip-fake-test: types into fields through aster.dll, in an imitation of TSF
// (faketsf.h) and with an imitation of the conversion server.
//
//   aster-tip-fake-test <aster.dll>
//
// It needs neither the registered text service nor a window in front, so that it also runs
// under Wine. What the real TSF and real applications do is up to aster-tip-test.

#include "faketsf.h"
#include "pipe.h"
#include "protocol.h"
#include "request.h"
#include "segments.h"
#include "typedkeys.h"
#include "usage.h"
#include "utf8.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <mutex>
#include <optional>
#include <sstream>
#include <string_view>
#include <thread>

using namespace aster;
using namespace aster::win;

namespace {

int failures = 0;
std::string group; // what is tested now

bool check(const std::string &name, bool ok, const std::string &got = {}) {
    for (const auto &rule : std::exchange(fake::broken, {})) {
        std::cout << "FAIL " << group << ": " << name << ": " << rule << std::endl;
        ++failures;
    }
    if (ok) {
        std::cout << "ok   " << group << ": " << name << std::endl;
    } else {
        std::cout << "FAIL " << group << ": " << name << ": got '" << got << "'" << std::endl;
        ++failures;
    }
    return ok;
}

// The conversion server ------------------------------------------------------

// It converts each kana to a kanji of its own: あ to U+4E01, い to U+4E03 and so on (or, for
// a second candidate, to another one), knows how these and 嘔吐 are read, and always
// expects ます to come next.
constexpr char32_t kKana = U'ぁ', kLastKana = U'ゖ', kKanji = 0x4E00, kOtherKanji = 0x5000;

std::u32string converted(std::u32string text, char32_t to = kKanji) {
    for (char32_t &c : text) {
        c = c >= kKana && c <= kLastKana ? to + (c - kKana) : c;
    }
    return text;
}

std::u32string readingOf(const std::u32string &text) { // (empty: not known)
    std::u32string reading;
    for (const char32_t c : text) {
        if (c == U'嘔') {
            reading += U"おう";
        } else if (c == U'吐') {
            reading += U'と';
        } else if (c >= kKana && c <= kLastKana) {
            reading += c;
        } else if (c >= kKanji && c <= kKanji + (kLastKana - kKana)) {
            reading += kKana + (c - kKanji);
        } else {
            return {};
        }
    }
    return reading;
}

ConversionResult answerTo(const ConversionRequest &request) {
    ConversionResult answer;
    answer.id = request.id;
    answer.kind = request.kind;
    answer.kana = request.kana;
    answer.length = request.length;
    answer.modelAvailable = true;
    if (request.kind == RequestKind::Conversion) {
        const auto part = request.kana.substr(0, request.length);
        answer.candidates = {toU8(converted(part)), toU8(converted(part, kOtherKanji))};
        if (part == U"てがみ") { // (of the user's dictionary)
            answer.candidates.insert(answer.candidates.begin(), "拝啓、{cursor}様{br}敬具");
        }
    } else if (request.kind == RequestKind::Reading) {
        if (const auto reading = readingOf(request.kana); !reading.empty()) {
            answer.candidates = {toU8(reading)};
        }
    } else if (request.kind == RequestKind::Next) {
        answer.candidates = {"ます"};
        answer.learned = {"ます"};
    } else if (request.kind == RequestKind::English) {
        // A few words with a space between them, or nothing. (Those before begin with a
        // capital letter.)
        const std::string keys = TypedKeys::ofRequest(request.kana).keys;
        std::istringstream words(keys);
        for (std::string word; words >> word;) {
            const bool known = std::isupper(static_cast<unsigned char>(word[0])) != 0 ||
                               word == "push" || word == "it" || word == "now";
            if (!known) {
                answer.candidates.clear();
                break;
            }
            answer.candidates.push_back(word);
        }
        answer.learned = answer.candidates;
        answer.kana = toU32(keys);
        answer.length = keys.size();
    }
    return answer;
}

class Server {
public:
    Server() : thread_([this] { serve(); }) {}
    ~Server() {
        stop_ = true;
        if (auto *connection = connection_.load()) {
            connection->close();
        }
        thread_.join();
    }
    std::atomic<DWORD> delay{0}; // of each answer, in ms
    std::atomic<unsigned> received{0}, done{0};
    std::atomic<unsigned> characters{0}, conversions{0}; // as it was told of them
    std::atomic<unsigned> paced{0}; // characters that it knows the keys of
    std::atomic<unsigned> recorded{0}; // words to be learned
    // The text on both sides of the caret, as the last conversion got it.
    std::string context() {
        std::lock_guard lock(mutex_);
        return context_;
    }

private:
    void serve() {
        while (!stop_) {
            HANDLE pipe = createServerPipe(false);
            if (!pipe) {
                Sleep(5);
                continue;
            }
            OVERLAPPED ov{};
            ov.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
            bool connected =
                ConnectNamedPipe(pipe, &ov) || GetLastError() == ERROR_PIPE_CONNECTED;
            while (!connected && !stop_) {
                connected = WaitForSingleObject(ov.hEvent, 20) == WAIT_OBJECT_0;
            }
            if (!connected) {
                CancelIoEx(pipe, &ov);
            }
            CloseHandle(ov.hEvent);
            if (!connected) {
                CloseHandle(pipe);
                return;
            }
            PipeConnection connection(pipe);
            connection_ = &connection;
            for (protocol::Message message; !stop_ && connection.receive(message); ++done) {
                ++received;
                if (message.type == protocol::Type::Hello) {
                    connection.send(message);
                } else if (message.type == protocol::Type::Submit &&
                           message.request.kind == RequestKind::Pace) { // (nothing is answered)
                    const auto pace = parsePace(toU8(message.request.kana));
                    paced += pace ? static_cast<unsigned>(pace->characters) : 1000;
                } else if (message.type == protocol::Type::Submit) {
                    if (message.request.kind == RequestKind::Conversion) {
                        const auto &around = message.request.condition;
                        std::lock_guard lock(mutex_);
                        context_ = around.leftContext + "|" + around.rightContext;
                    }
                    Sleep(delay);
                    protocol::Message answer;
                    answer.type = protocol::Type::Result;
                    answer.result = answerTo(message.request);
                    connection.send(answer);
                } else if (message.type == protocol::Type::Record) {
                    ++recorded;
                } else if (message.type == protocol::Type::Usage) {
                    characters += message.characters;
                    conversions += message.conversions;
                }
            }
            connection_ = nullptr;
        }
    }

    std::atomic<bool> stop_{false};
    std::atomic<PipeConnection *> connection_{nullptr};
    std::mutex mutex_;
    std::string context_;
    std::thread thread_;
};

std::unique_ptr<Server> server;

// Messages and keys ----------------------------------------------------------

struct KeyEvent {
    WPARAM vk;
    int held; // Shift, Ctrl, Alt
    bool up;
};
enum { Shift = 1, Ctrl = 2, Alt = 4 };

// Those on their way: each comes once all messages were handled, as in Windows.
std::deque<KeyEvent> keysToCome;
std::function<void(const KeyEvent &)> handleKey;

// SendInput for the text service: its keys come here instead of to the desktop.
UINT WINAPI takeInput(UINT count, INPUT *inputs, int) {
    static int held = 0;
    for (UINT i = 0; i < count; ++i) {
        const auto &key = inputs[i].ki;
        const bool up = (key.dwFlags & KEYEVENTF_KEYUP) != 0;
        int modifier = 0;
        switch (key.wVk) {
        case VK_SHIFT: case VK_LSHIFT: case VK_RSHIFT: modifier = Shift; break;
        case VK_CONTROL: case VK_LCONTROL: case VK_RCONTROL: modifier = Ctrl; break;
        case VK_MENU: case VK_LMENU: case VK_RMENU: modifier = Alt; break;
        default: keysToCome.push_back({key.wVk, held, up}); break;
        }
        held = up ? held & ~modifier : held | modifier;
    }
    return count;
}

bool replaceSendInput(HMODULE dll) {
    auto *base = reinterpret_cast<BYTE *>(dll);
    const auto *dos = reinterpret_cast<IMAGE_DOS_HEADER *>(base);
    const auto *nt = reinterpret_cast<IMAGE_NT_HEADERS *>(base + dos->e_lfanew);
    const auto &imports = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    for (auto *from = reinterpret_cast<IMAGE_IMPORT_DESCRIPTOR *>(base + imports.VirtualAddress);
         from->Name; ++from) {
        const auto *names = reinterpret_cast<IMAGE_THUNK_DATA *>(base + from->OriginalFirstThunk);
        auto *functions = reinterpret_cast<IMAGE_THUNK_DATA *>(base + from->FirstThunk);
        for (; names->u1.AddressOfData; ++names, ++functions) {
            if (IMAGE_SNAP_BY_ORDINAL(names->u1.Ordinal)) {
                continue;
            }
            const auto *import =
                reinterpret_cast<IMAGE_IMPORT_BY_NAME *>(base + names->u1.AddressOfData);
            if (std::string_view(reinterpret_cast<const char *>(import->Name)) != "SendInput") {
                continue;
            }
            auto *function = &functions->u1.Function;
            DWORD before = 0;
            VirtualProtect(function, sizeof(*function), PAGE_READWRITE, &before);
            *function = reinterpret_cast<ULONG_PTR>(&takeInput);
            VirtualProtect(function, sizeof(*function), before, &before);
            return true;
        }
    }
    return false;
}

HWND window = nullptr;
constexpr UINT kDo = WM_APP + 100;

LRESULT CALLBACK windowProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam) {
    if (message == kDo) {
        const std::unique_ptr<std::function<void()>> what(
            reinterpret_cast<std::function<void()> *>(lParam));
        (*what)();
        return 0;
    }
    if (message == WM_TIMER) {
        KillTimer(hwnd, wParam);
        const std::unique_ptr<std::function<void()>> what(
            reinterpret_cast<std::function<void()> *>(wParam));
        (*what)();
        return 0;
    }
    return DefWindowProcW(hwnd, message, wParam, lParam);
}

// Has something done in a message, as old applications do.
void later(std::function<void()> what) {
    PostMessageW(window, kDo, 0,
                 reinterpret_cast<LPARAM>(new std::function<void()>(std::move(what))));
}
void after(DWORD ms, std::function<void()> what) {
    SetTimer(window, reinterpret_cast<UINT_PTR>(new std::function<void()>(std::move(what))), ms,
             nullptr);
}

// Handles what there is by now. Whether there was something.
bool handleMessages() {
    for (bool any = false;; any = true) {
        MSG message;
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
            any = any || message.message != WM_TIMER;
            DispatchMessageW(&message);
        }
        if (keysToCome.empty()) {
            return any;
        }
        const KeyEvent next = keysToCome.front();
        keysToCome.pop_front();
        handleKey(next);
    }
}

void pump(DWORD ms) {
    for (const ULONGLONG end = GetTickCount64() + ms; GetTickCount64() < end; Sleep(1)) {
        handleMessages();
    }
}

// Until nothing happens any more.
void settle() {
    // (Where other programs take the processor, the threads of the text service and of the server get
    // on later, too. That is seen by how long this one sleeps, and then nothing is to happen for
    // 40 ms. Not for so many times: on Windows each may be 15 ms, whether it is busy or not.)
    using Clock = std::chrono::steady_clock;
    static Clock::duration usual = std::chrono::seconds(1);
    static Clock::time_point busy;
    const auto start = Clock::now();
    auto last = start; // when something happened
    for (int quiet = 0; quiet < 3 || (last < busy && Clock::now() - last < std::chrono::milliseconds(40));) {
        if (Clock::now() - start > std::chrono::seconds(10)) {
            check("something happens again and again", false);
            return;
        }
        const unsigned before = server->received;
        const bool any = handleMessages();
        const auto slept = Clock::now();
        Sleep(1);
        const auto now = Clock::now();
        usual = std::min(usual, now - slept);
        if (now - slept > 2 * usual + std::chrono::milliseconds(2)) {
            busy = now + std::chrono::seconds(2);
        }
        if (any || server->received != before || server->done != before) {
            quiet = 0;
            last = now;
        } else {
            ++quiet;
        }
    }
}

// Applications ---------------------------------------------------------------

enum class Kind {
    Aware,      // has its text in TSF
    Browser,    // as well, but says that it is only for what is composed (Chromium)
    Old,        // knows nothing of TSF: Windows tells its text in another document
    OldDeletes, // and deletes what is selected when something is composed
    Untold,     // or does not tell it at all (what is not a text box of Windows)
};

struct Field {
    const Kind kind;
    ComPtr<fake::Document> document, parent;
    // Where text is composed, and where the text is.
    ComPtr<fake::Context> composed, whole;
    int shortcuts = 0; // keys with Ctrl or Alt that it got
    DWORD delay = 0;   // before an old one gets what was composed (INFINITE: never)

    explicit Field(Kind kindOfIt) : kind(kindOfIt) {
        document.attach(new fake::Document(kind == Kind::Aware ? 0 : TF_SS_TRANSITORY));
        whole = composed = document->context;
        if (kind == Kind::Aware || kind == Kind::Browser) {
            return;
        }
        parent.attach(new fake::Document);
        whole = parent->context;
        if (kind == Kind::Untold) {
            document->compartments->set(kCompartmentMadeUp, 1);
        } else {
            document->compartments->setObject(kCompartmentTransitoryParent,
                                              static_cast<ITfDocumentMgr *>(parent.get()));
        }
        // (Not at once: Windows turns it into messages when the edit is over, one for
        // each character.)
        composed->onComposed = [this](const std::wstring &text) {
            if (delay == INFINITE) {
                return;
            }
            const auto get = [this, text] {
                for (const wchar_t c : text) {
                    later([this, c] { put(std::wstring(1, c)); });
                }
            };
            delay ? after(delay, get) : later(get);
        };
        if (kind == Kind::OldDeletes) {
            composed->onComposing = [this] {
                later([this] {
                    if (whole->selectionStart != whole->selectionEnd) {
                        put(L"");
                    }
                });
            };
        }
    }
    ~Field() {
        if (composed->composition) {
            fake::breaks("a composition is left");
        }
        document->compartments->ClearCompartment(0, kCompartmentTransitoryParent);
        document->close();
        if (parent) {
            parent->close();
        }
    }
    bool old() const { return kind == Kind::Old || kind == Kind::OldDeletes; }
    bool tells() const { return kind != Kind::Untold; }

    const std::wstring &text() const { return whole->text; }
    std::string shown() const { return narrow(text()); }
    // What is composed now (- for nothing).
    std::string composing() const {
        if (!composed->composition) {
            return "-";
        }
        const auto &range = composed->composition->range;
        return narrow(composed->text.substr(static_cast<size_t>(range->start),
                                            static_cast<size_t>(range->end - range->start)));
    }
    void put(const std::wstring &with) {
        const LONG start = whole->selectionStart;
        const LONG after = start + static_cast<LONG>(with.size());
        whole->replace(start, whole->selectionEnd, with);
        move(after, after);
    }
    void move(LONG start, LONG end) {
        whole->select(start, end);
        whole->tell();
    }
    void set(const std::wstring &text, LONG start, LONG end) {
        whole->replace(0, static_cast<LONG>(whole->text.size()), text);
        move(start, end);
    }
    // A key that the text service left to it.
    void key(WPARAM vk, int held, wchar_t typed) {
        if (held & (Ctrl | Alt)) {
            ++shortcuts;
        } else if (vk == VK_RETURN) {
            put(L"\r\n");
        } else if (typed >= L' ') {
            put(std::wstring(1, typed));
        }
    }
};

class App {
public:
    App(HMODULE dll, std::filesystem::path config) : config_(std::move(config)) {
        using GetClass = HRESULT(WINAPI *)(REFCLSID, REFIID, void **);
        const auto getClass = reinterpret_cast<GetClass>(
            reinterpret_cast<void *>(GetProcAddress(dll, "DllGetClassObject")));
        ComPtr<IClassFactory> factory;
        getClass(kClsid, IID_IClassFactory, factory.putVoid());
        factory->CreateInstance(nullptr, __uuidof(ITfTextInputProcessorEx), service_.putVoid());
        manager.attach(new fake::ThreadMgr);
        handleKey = [this](const KeyEvent &key) { handle(key); };
    }
    ComPtr<fake::ThreadMgr> manager;

    void start() { service_->ActivateEx(manager.get(), 1, 0); }
    void stop() { service_->Deactivate(); }
    void focus(Field *to) {
        field_ = to;
        manager->SetFocus(to ? to->document.get() : nullptr);
        settle();
    }
    // The settings are read when a field gets the focus.
    void configure(const std::string &settings, Field *to) {
        focus(nullptr);
        write(settings);
        focus(to);
    }
    // The user's own romaji table.
    void writeTable(const std::string &text) const {
        const auto path = config_.parent_path() / "romaji.tsv";
        std::ofstream(path, std::ios::binary) << text;
        SetEnvironmentVariableW(L"ASTER_ROMAJI", path.c_str());
    }
    void write(const std::string &settings) {
        std::ofstream(config_, std::ios::binary)
            << "[Aster]\r\nEnableLearning=false\r\nShowMode=false\r\n" << settings;
        // (Not the time that it had before.)
        std::error_code ignored;
        std::filesystem::last_write_time(config_,
                                         std::filesystem::file_time_type::clock::now() +
                                             std::chrono::seconds(++written_),
                                         ignored);
    }
    // Another program has the file with the settings until this is closed.
    HANDLE hold() const {
        return CreateFileW(config_.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr);
    }
    bool on() const { return manager->compartments->number(kCompartmentOpenClose) != 0; }

    // Whether the text service took the key.
    bool press(WPARAM vk, int held = 0) {
        const bool taken = handle({vk, held, false});
        handle({vk, held, true});
        settle();
        return taken;
    }
    void press(std::initializer_list<WPARAM> keys) {
        for (const WPARAM vk : keys) {
            press(vk);
        }
    }
    void type(const std::string &text) {
        for (const char c : text) {
            press(LOBYTE(VkKeyScanW(static_cast<wchar_t>(c))));
        }
    }
    // Presses it without waiting for anything.
    static void send(WPARAM vk, int held = 0) {
        keysToCome.push_back({vk, held, false});
        keysToCome.push_back({vk, held, true});
    }

    // What the menu of the application does. Whether the range can be converted again:
    std::string canConvert(fake::Context *context, LONG start, LONG end) {
        const auto function = reconversion();
        if (!function) {
            return "no function";
        }
        ComPtr<ITfRange> range, found;
        range.attach(new fake::Range(context, start, end));
        BOOL can = TRUE, alone = TRUE;
        if (FAILED(function->QueryRange(range.get(), found.put(), &can)) ||
            FAILED(function->QueryRange(range.get(), nullptr, &alone)) || can != alone ||
            static_cast<bool>(found) != (can != FALSE)) {
            return "it contradicts itself";
        }
        return can ? "yes" : "no";
    }
    // And converting it.
    bool convert(fake::Context *context, LONG start, LONG end) {
        const auto function = reconversion();
        ComPtr<ITfRange> range;
        range.attach(new fake::Range(context, start, end));
        return function && SUCCEEDED(function->Reconvert(range.get()));
    }

private:
    ComPtr<ITfFnReconversion> reconversion() {
        ComPtr<ITfFunctionProvider> provider;
        ComPtr<IUnknown> function;
        ComPtr<ITfFnReconversion> found;
        if (SUCCEEDED(manager->GetFunctionProvider(kClsid, provider.put())) &&
            SUCCEEDED(provider->GetFunction(GUID{}, __uuidof(ITfFnReconversion),
                                            function.put()))) {
            function.as(found);
        }
        return found;
    }

    bool handle(const KeyEvent &key) {
        if (!field_) {
            return false;
        }
        BYTE state[256] = {};
        const bool shift = key.held & Shift, ctrl = key.held & Ctrl, alt = key.held & Alt;
        state[VK_SHIFT] = state[VK_LSHIFT] = shift ? 0x80 : 0;
        state[VK_CONTROL] = state[VK_LCONTROL] = ctrl ? 0x80 : 0;
        state[VK_MENU] = state[VK_LMENU] = alt ? 0x80 : 0;
        SetKeyboardState(state);
        const UINT vk = static_cast<UINT>(key.vk), scan = MapVirtualKeyW(vk, MAPVK_VK_TO_VSC);
        const LPARAM lParam = 1 | (static_cast<LPARAM>(scan) << 16);
        const ComPtr<fake::Context> context = field_->composed, whole = field_->whole;
        const ComPtr<ITfKeyEventSink> sink = manager->keys;
        BOOL taken = FALSE;
        context->inKey = whole->inKey = true;
        if (key.up) {
            const LPARAM released = lParam | (LPARAM{1} << 30) | (LPARAM{1} << 31);
            sink->OnTestKeyUp(context.get(), vk, released, &taken);
            if (taken) {
                sink->OnKeyUp(context.get(), vk, released, &taken);
            }
        } else if (const auto registered = registeredKey(vk, shift, ctrl, alt)) {
            sink->OnPreservedKey(context.get(), *registered, &taken);
        } else {
            sink->OnTestKeyDown(context.get(), vk, lParam, &taken);
            if (taken) {
                sink->OnKeyDown(context.get(), vk, lParam, &taken);
            }
        }
        context->inKey = whole->inKey = false;
        if (!key.up && !taken) {
            wchar_t typed[4] = {};
            const int length = ToUnicode(vk, scan, state, typed, 4, 0);
            field_->key(vk, key.held, length == 1 ? typed[0] : 0);
        }
        BYTE none[256] = {};
        SetKeyboardState(none);
        return taken != FALSE;
    }
    std::optional<GUID> registeredKey(UINT vk, bool shift, bool ctrl, bool alt) const {
        const UINT held = (shift ? TF_MOD_SHIFT : 0) | (ctrl ? TF_MOD_CONTROL : 0) |
                          (alt ? TF_MOD_ALT : 0);
        for (const auto &[guid, key] : manager->preserved) {
            if (key.uVKey == vk && key.uModifiers == held) {
                return guid;
            }
        }
        return std::nullopt;
    }

    ComPtr<ITfTextInputProcessorEx> service_;
    std::filesystem::path config_;
    int written_ = 0;
    Field *field_ = nullptr;
};

// The tests ------------------------------------------------------------------

std::string kanjiFor(const char32_t *kana) { return toU8(converted(kana)); }

// The text of the field, with nothing composed any more.
void expect(const std::string &name, const Field &field, const std::string &want) {
    // (Where other programs take the processor, something may still be on its way after settle().)
    for (int tries = 0; tries < 200 && (field.shown() != want || field.composing() != "-"); ++tries) {
        Sleep(5);
        settle();
    }
    check(name, field.shown() == want && field.composing() == "-",
          field.shown() + "', composing '" + field.composing());
}

// Katakana, as what is composed: it tells that it was that, whatever it was converted to.
void commitKatakana(App &app) { app.press({VK_F7, VK_RETURN}); }

void typingTests(App &app, Field &field) {
    field.set(L"前後", 1, 1);
    app.type("nihongo");
    check("composing", field.composing() == "にほんご", field.composing());
    app.press(VK_SPACE);
    const std::string word = kanjiFor(U"にほんご");
    check("converted", field.composing() == word, field.composing());
    check("context", server->context() == (field.tells() ? "前|後" : "|"), server->context());
    app.press(VK_RETURN);
    expect("committed", field, "前" + word + "後");
    app.type("ka");
    app.press(VK_SPACE);
    check("context, the next",
          server->context() == (field.tells() ? "前" + word + "|後" : word + "|"),
          server->context());
    app.press(VK_RETURN);
    if (field.tells()) { // (nobody knows it elsewhere)
        field.set(L"別の文", 1, 1);
        app.type("ki");
        app.press(VK_SPACE);
        check("context, elsewhere", server->context() == "別|の文", server->context());
        app.press({VK_ESCAPE, VK_ESCAPE});
        expect("given up", field, "別の文");
    }
}

void undoTests(App &app, Field &field) {
    field.set(L"前", 1, 1);
    for (const char *word : {"ai", "ue"}) {
        app.type(word);
        app.press(VK_RETURN);
    }
    expect("two words", field, "前あいうえ");
    field.shortcuts = 0;
    if (!field.tells()) {
        check("not taken back", !app.press(VK_BACK, Ctrl) && field.shortcuts == 1);
        return;
    }
    check("taken back", app.press(VK_BACK, Ctrl) && field.composing() == "うえ",
          field.composing());
    app.press(VK_BACK, Ctrl);
    commitKatakana(app);
    expect("taken back twice", field, "前アイウエ");
    // Typed ahead: before it is converted, and before an old field has got it.
    server->delay = 30;
    app.type("k");
    for (const WPARAM vk : {WPARAM{'A'}, WPARAM{VK_SPACE}, WPARAM{VK_RETURN}}) {
        App::send(vk);
    }
    App::send(VK_BACK, Ctrl);
    settle();
    server->delay = 0;
    commitKatakana(app);
    expect("taken back, typed ahead", field, "前アイウエカ");
    check("no key for the field", field.shortcuts == 0, std::to_string(field.shortcuts));
}

// A phrase that tells where the caret goes.
void phraseTests(App &app, Field &field) {
    field.set(L"前後", 1, 1);
    auto commit = [&] {
        app.type("tegami");
        app.press({VK_SPACE, VK_RETURN});
    };
    commit();
    if (field.old() || !field.tells()) { // (the caret cannot be moved there)
        expect("a phrase", field, "前拝啓、様\r\n敬具後");
        app.type("ka");
        app.press(VK_RETURN);
        expect("behind the phrase", field, "前拝啓、様\r\n敬具か後");
        return;
    }
    expect("a phrase", field, "前拝啓、様\r\n敬具後");
    check("a phrase: taken back",
          app.press(VK_BACK, Ctrl) && field.shown() == "前" + field.composing() + "後",
          field.shown());
    app.press({VK_ESCAPE, VK_ESCAPE, VK_ESCAPE});
    expect("a phrase: nothing left", field, "前後");
    commit();
    app.type("ka");
    app.press(VK_RETURN);
    expect("within the phrase", field, "前拝啓、か様\r\n敬具後");
}

void keyTests(App &app, Field &field) {
    field.set(L"前に嘔吐した", 2, 4);
    if (!field.tells()) {
        check("変換 is left to it", !app.press(VK_CONVERT));
        return;
    }
    check("変換", app.press(VK_CONVERT) && field.composing() == kanjiFor(U"おうと"),
          field.composing());
    commitKatakana(app);
    expect("変換: committed", field, "前にオウトした");
    field.set(L"前に嘔吐した", 2, 4);
    app.press({VK_CONVERT, VK_ESCAPE});
    expect("変換: given up", field, "前に嘔吐した");
    field.set(L"前のkyouhaの後", 8, 8);
    app.press(VK_CONVERT);
    commitKatakana(app);
    expect("変換: letters left of the caret", field, "前のキョウハの後");
    // The list of what can be done with a selected text: 2 is katakana.
    field.set(L"前にひらがなした", 2, 6);
    const bool taken = app.press(LOBYTE(VkKeyScanW(L';')), Alt);
    app.press('2');
    expect("Alt+;", field, "前にヒラガナした");
    check("Alt+;: taken back", taken && app.press(VK_BACK, Ctrl));
    expect("Alt+;: as it was", field, "前にひらがなした");
    // A picture among the text would be lost.
    field.set(L"前に嘔\uFFFC吐した", 2, 5);
    check("変換: a picture", !app.press(VK_CONVERT) &&
                                 app.canConvert(field.whole.get(), 2, 5) == "no");
}

// An application has a text converted again (ITfFnReconversion).
void menuTests(App &app, Field &field) {
    fake::Context *context = field.whole.get();
    const std::wstring text = L"前に嘔吐した";
    field.set(text, 6, 6); // (another place than what is asked for)
    check("menu: can", app.canConvert(context, 2, 4) == "yes" &&
                           app.canConvert(context, 0, 6) == "yes" &&
                           app.canConvert(context, 2, 2) == "no");
    // It is composed when the call returns.
    check("menu", app.convert(context, 2, 4) && field.composing() == "おうと", field.composing());
    check("menu: only once", app.canConvert(context, 0, 2) == "no" && !app.convert(context, 0, 2));
    settle();
    check("menu: converted", field.composing() == kanjiFor(U"おうと"), field.composing());
    commitKatakana(app);
    expect("menu: committed", field, "前にオウトした");
    // Letters, and with the input method off.
    field.set(L"前にkyouhaした", 2, 8);
    app.press(VK_KANJI);
    pump(200); // (Windows turns it on and off as well: a second time at once is that)
    const bool off = !app.on();
    check("menu: off", off && app.convert(context, 2, 8) && app.on());
    settle();
    commitKatakana(app);
    expect("menu: off, letters", field, "前にキョウハした");
    // It waits for the reading, but not for ever.
    for (const DWORD delay : {200, 1500}) {
        field.set(text, 2, 4);
        server->delay = delay;
        const ULONGLONG start = GetTickCount64();
        app.convert(context, 2, 4);
        const auto waited = static_cast<DWORD>(GetTickCount64() - start);
        const bool there = field.composing() == "おうと";
        check("menu: slow, " + std::to_string(delay) + " ms",
              there == (delay < 700) && waited < 1400,
              field.composing() + "', after " + std::to_string(waited) + " ms '");
        server->delay = 0;
        settle();
        commitKatakana(app);
        expect("menu: slow, committed", field, "前にオウトした");
    }
}

// Windows gives the text of an application that does not tell it for the time of the call.
void untoldMenuTests(App &app, Field &field) {
    fake::Context *context = field.composed.get();
    field.set(L"前に嘔吐した", 2, 4);
    context->replace(0, static_cast<LONG>(context->text.size()), L"前に嘔吐した");
    context->select(2, 4);
    if (!check("menu", app.canConvert(context, 2, 4) == "yes" && app.convert(context, 2, 4) &&
                           field.composing() == "おうと",
               field.composing())) {
        return;
    }
    const auto &range = context->composition->range;
    context->replace(range->end, static_cast<LONG>(context->text.size()), L"");
    context->replace(0, range->start, L"");
    settle();
    commitKatakana(app);
    expect("menu: committed", field, "前にオウトした");
    app.type("a");
    app.press(VK_RETURN);
    expect("menu: what comes next", field, "前にオウトあした");
}

void settingTests(App &app, Field &field) {
    // Brackets are only closed where the caret can go between them.
    app.configure("AutoCloseBrackets=true\r\n", &field);
    const bool closes = field.composed == field.whole;
    field.set(L"", 0, 0);
    app.type("[");
    check("brackets",
          field.shown() == (closes ? "「」" : "") && field.composing() == (closes ? "-" : "「"),
          field.shown() + field.composing());
    app.type("a]");
    app.press(VK_RETURN);
    expect("brackets: closed", field, "「あ」");
    check("brackets: the caret", field.whole->selectionStart == 3);
    // More is typed behind the closing one: the one that was put there goes.
    field.set(L"前後", 1, 1);
    app.type("[a]i");
    app.press(VK_RETURN);
    expect("brackets: typed on", field, "前「あ」い後");
    // What is on the clipboard, without its line break.
    app.configure("KeyPasteAs=Control+q\r\n", &field);
    field.set(L"前後", 1, 1);
    const wchar_t clip[] = L"二行の\r\n文章\r\n";
    if (HGLOBAL data = GlobalAlloc(GMEM_MOVEABLE, sizeof(clip)); data && OpenClipboard(nullptr)) {
        std::memcpy(GlobalLock(data), clip, sizeof(clip));
        GlobalUnlock(data);
        EmptyClipboard();
        SetClipboardData(CF_UNICODETEXT, data);
        CloseClipboard();
    }
    app.press('Q', Ctrl);
    app.press('2');
    expect("clipboard", field, "前二行の文章後");
    // A setting switched with a key, in this field and the next, until the settings are written.
    app.configure("KeyTogglePunctuation=Control+q\r\n", &field);
    app.press('Q', Ctrl);
    int again = 0;
    for (const char *want : {"あ，．", "あ，．", "あ、。"}) {
        field.set(L"", 0, 0);
        app.type("a,.");
        app.press(VK_RETURN);
        expect("switched", field, want);
        app.focus(nullptr);
        if (again++ == 1) {
            app.write("");
        }
        app.focus(&field);
    }
    // A romaji table of the user's own, with a symbol for one of its keys.
    app.writeTable("vk\tか\n");
    app.configure("RomajiTable=romaji.tsv\r\nSymbols=／\r\n", &field);
    field.set(L"", 0, 0);
    app.type("vk/");
    app.press(VK_RETURN);
    expect("its own table and symbols", field, "か／");
    app.configure("AutoCloseBrackets=true\r\n", &field);
    // The settings are changed, but cannot be read: all stays as it is until they can.
    app.focus(nullptr);
    app.write("");
    const HANDLE held = app.hold();
    check("settings: held", held != INVALID_HANDLE_VALUE);
    for (const bool can : {false, true}) {
        if (can) {
            CloseHandle(held);
        }
        app.focus(nullptr);
        app.focus(&field);
        field.set(L"", 0, 0);
        app.type("[");
        const bool still = closes && !can;
        check(can ? "settings: read again" : "settings: not to be read",
              field.shown() == (still ? "「」" : closes ? "「" : "") &&
                  field.composing() == (still ? "-" : "「"),
              field.shown() + field.composing());
        app.press(VK_RETURN);
    }
    // A space is put before the number, also when all of it is typed ahead.
    app.configure("SpaceAroundAlnum=true\r\n", &field);
    field.set(L"", 0, 0);
    server->delay = 30;
    for (const WPARAM vk : {WPARAM{'K'}, WPARAM{'A'}, WPARAM{VK_SPACE}, WPARAM{VK_RETURN},
                            WPARAM{'3'}, WPARAM{VK_RETURN}}) {
        App::send(vk);
    }
    settle();
    server->delay = 0;
    expect("a space, typed ahead", field, kanjiFor(U"か") + (field.tells() ? " 3" : "3"));
    // What may come next is offered until the caret goes elsewhere.
    app.configure("PredictNext=true\r\n", &field);
    field.set(L"", 0, 0);
    app.type("ka");
    app.press({VK_RETURN, VK_TAB, VK_RETURN});
    expect("the next word", field, "かます");
    if (field.tells()) {
        field.move(0, 0);
        settle();
        check("the next word: the caret moved", !app.press(VK_TAB));
    }
    app.configure("", &field);
}

// English that goes on from word to word: each space puts the word before the last one in,
// while that one is composed again.
void englishTests(App &app, Field &field) {
    for (const bool live : {false, true}) {
        const std::string name = live ? "english, live: " : "english: ";
        app.configure(live ? "LiveConversion=true\r\n" : "", &field);
        field.set(L"前後", 1, 1);
        app.type("push");
        app.press(VK_SPACE);
        app.type("it");
        check(name + "two words", field.composing() == "push it", field.composing());
        app.press(VK_SPACE);
        // (What is composed is in the text of some.)
        const bool within = field.composed == field.whole;
        check(name + "one put in",
              field.shown() == (within ? "前push it 後" : "前push 後") && field.composing() == "it ",
              field.shown() + "', composing '" + field.composing());
        app.type("now");
        app.press(VK_RETURN);
        expect(name + "all put in", field, "前push it now後");
        if (field.tells()) {
            check(name + "taken back", app.press(VK_BACK, Ctrl) && field.composing() == "it now",
                  field.composing());
            app.press(VK_RETURN);
            expect(name + "put in again", field, "前push it now後");
        }
        // All typed ahead.
        field.set(L"", 0, 0);
        server->delay = 20;
        for (const char c : std::string("push it now")) {
            App::send(c == ' ' ? VK_SPACE : static_cast<WPARAM>(c - 'a' + 'A'));
        }
        App::send(VK_RETURN);
        settle();
        server->delay = 0;
        expect(name + "typed ahead", field, "push it now");
        // Japanese after it: the space goes.
        field.set(L"", 0, 0);
        app.type("push");
        app.press(VK_SPACE);
        app.type("ka");
        app.press(VK_RETURN);
        const std::string word = live ? kanjiFor(U"か") : "か";
        expect(name + "Japanese after it", field, "push" + word);
    }
    app.configure("", &field);
}

void focusTests(App &app, Field &field) {
    Field other(Kind::Aware);
    field.set(L"", 0, 0);
    app.type("ka");
    app.focus(&other);
    expect("another field: committed", field, "か");
    app.type("ki");
    app.press(VK_RETURN);
    check("another field", other.shown() == "き" && field.shown() == "か", other.shown());
    app.focus(&field);
    // The application ends what is composed.
    app.type("ku");
    field.composed->terminate();
    settle();
    app.type("ke");
    app.press(VK_RETURN);
    check("ended by it", field.composing() == "-" && field.shown().ends_with("け"), field.shown());
    if (field.composed != field.whole) { // (its text stays where it was composed: not so really)
        field.composed->replace(0, static_cast<LONG>(field.composed->text.size()), L"");
    }
}

// A field that wants no input method (as those for passwords), and one for a password that
// does not say so.
void passwordTests(App &app, Field &field) {
    for (const GUID &which : {kCompartmentKeyboardDisabled, kCompartmentEmptyContext}) {
        field.composed->compartments->set(which, 1);
        field.set(L"", 0, 0);
        app.type("ab");
        expect("no input method", field, "ab");
        check("no input method: the toggle key", !app.press(VK_KANJI) && app.on());
        field.set(L"嘔吐", 0, 2);
        check("no input method: 変換", !app.press(VK_CONVERT) &&
                                           app.canConvert(field.whole.get(), 0, 2) == "no");
        field.composed->compartments->set(which, 0);
    }
    field.composed->scopes = {IS_PASSWORD};
    field.set(L"", 0, 0);
    app.type("ka");
    app.press(VK_RETURN);
    expect("a password", field, "か");
    check("a password: not taken back", !app.press(VK_BACK, Ctrl));
    field.set(L"嘔吐", 0, 2);
    check("a password: 変換", !app.press(VK_CONVERT));
    // (A window that keeps no history: only nothing is learned.)
    field.composed->scopes = {static_cast<InputScope>(61)}; // IS_PRIVATE
    field.set(L"", 0, 0);
    app.type("ka");
    app.press(VK_RETURN);
    expect("a private window", field, "か");
    if (field.kind != Kind::Untold) {
        check("a private window: taken back", app.press(VK_BACK, Ctrl) && field.composing() == "か", field.shown());
        app.press(VK_ESCAPE);
        app.press(VK_ESCAPE);
    }
    field.composed->scopes.clear();
}

// The input mode, as an application wants it (a cell of Excel that is for katakana), and with a key,
// which the application is told of.
void kanaModeTests(App &app) {
    Field field(Kind::Aware);
    app.configure("KeyKatakanaMode=Control+k\r\n", &field);
    const auto type = [&] {
        field.set(L"", 0, 0);
        app.type("ga");
        app.press(VK_RETURN);
        return field.shown();
    };
    for (const auto &[mode, wanted] : {std::pair{0x1b, "ガ"}, {0x13, "ｶﾞ"}, {0x19, "が"}, {0x10, "が"}}) {
        app.manager->compartments->set(kCompartmentConversion, mode);
        const std::string shown = type();
        check("mode " + std::to_string(mode), shown == wanted, shown);
    }
    app.press('K', Ctrl);
    std::string shown = type();
    check("mode by a key", shown == "ガ" && app.manager->compartments->number(kCompartmentConversion) == 0x1b, shown);
    // Turned off and on, it begins with hiragana; but not if the application has it otherwise.
    pump(200); // (one right after the other is the same key, told by the system)
    app.press(VK_KANJI);
    pump(200);
    app.press(VK_KANJI);
    shown = type();
    check("mode from off", app.on() && shown == "が" && app.manager->compartments->number(kCompartmentConversion) == 0x19, shown);
    pump(200);
    app.press(VK_KANJI);
    app.manager->compartments->set(kCompartmentConversion, 0x1b);
    app.manager->compartments->set(kCompartmentOpenClose, 1);
    shown = type();
    check("mode turned on with it", app.on() && shown == "ガ", shown);
    app.manager->compartments->set(kCompartmentConversion, 0x19);
    app.configure("", nullptr);
}

// The digits of the keypad.
void keypadTests(App &app) {
    Field field(Kind::Aware);
    for (const bool direct : {false, true}) {
        const std::string name = direct ? "direct: " : "composed: ";
        app.configure(direct ? "KeypadDirect=true\r\n" : "", &field);
        field.set(L"", 0, 0);
        const bool taken = app.press(VK_NUMPAD1);
        check(name + "taken", taken != direct);
        app.press(VK_ESCAPE);
        field.set(L"", 0, 0);
        app.type("ka");
        check(name + "with kana", app.press(VK_NUMPAD1) && field.composing() == "か1", field.composing());
        app.press(VK_ESCAPE);
    }
    app.configure("", nullptr);
}

// What is learned: nothing in a window that keeps no history.
void learningTests(App &app) {
    Field field(Kind::Aware);
    app.configure("EnableLearning=true\r\n", &field);
    for (const bool kept : {true, false, true}) {
        if (kept) {
            field.composed->scopes.clear();
        } else {
            field.composed->scopes = {static_cast<InputScope>(61)}; // IS_PRIVATE
        }
        server->recorded = 0;
        field.set(L"", 0, 0);
        app.type("ka");
        app.press(VK_SPACE);
        app.press(VK_RETURN);
        pump(50);
        check(kept ? "learned" : "not learned in a private window", (server->recorded > 0) == kept,
              std::to_string(server->recorded));
    }
    app.configure("", nullptr);
}

// A game that draws the candidates: it gets them, and there is no window.
void drawingTests(App &app) {
    Field field(Kind::Aware);
    const auto windowThere = [] {
        // (The same test for the other kind of processor may run beside this one.)
        for (HWND window = nullptr;
             (window = FindWindowExW(nullptr, window, L"AsterCandidateWindow", nullptr));) {
            DWORD process = 0;
            GetWindowThreadProcessId(window, &process);
            if (process == GetCurrentProcessId() && IsWindowVisible(window)) {
                return true;
            }
        }
        return false;
    };
    const auto listed = [&app] {
        std::string all;
        ComPtr<ITfCandidateListUIElementBehavior> list;
        if (!app.manager->element ||
            FAILED(app.manager->element->QueryInterface(__uuidof(ITfCandidateListUIElementBehavior), list.putVoid()))) {
            return std::string("none");
        }
        UINT count = 0, selection = 9, pages = 0, page = 9, first[4] = {9, 9, 9, 9};
        DWORD flags = 0;
        list->GetCount(&count);
        list->GetSelection(&selection);
        list->GetPageIndex(first, 4, &pages);
        list->GetCurrentPage(&page);
        list->GetUpdatedFlags(&flags);
        for (UINT i = 0; i < count; ++i) {
            BSTR text = nullptr;
            list->GetString(i, &text);
            all += (i == selection ? "*" : "") + narrow(std::wstring(text, SysStringLen(text))) + " ";
            SysFreeString(text);
        }
        return all + std::to_string(first[0]) + std::to_string(page) + (flags & TF_CLUIE_SELECTION ? "s" : "") +
               (pages > 0 ? "" : " no pages");
    };
    for (const bool draws : {false, true}) {
        app.manager->drawsCandidates = draws;
        app.configure("", &field);
        field.set(L"", 0, 0);
        const int begun = app.manager->begun, ended = app.manager->ended;
        app.type("ka");
        app.press(VK_SPACE);
        const std::string first = listed();
        check("candidates are told of", first.starts_with("*") && first.ends_with("00s"));
        check("their window", windowThere() != draws);
        app.press(VK_SPACE);
        const std::string second = listed();
        check("the second one is selected", second != first && !second.starts_with("*") &&
                                                second.find('*') != std::string::npos);
        app.press(VK_RETURN);
        check("they are gone", listed() == "none" && !windowThere() && app.manager->begun > begun &&
                                   app.manager->ended - ended == app.manager->begun - begun);
    }
    // The application chooses one.
    field.set(L"", 0, 0);
    app.type("ka");
    app.press(VK_SPACE);
    const std::string all = listed();
    ComPtr<ITfCandidateListUIElementBehavior> list;
    if (app.manager->element) {
        app.manager->element->QueryInterface(__uuidof(ITfCandidateListUIElementBehavior), list.putVoid());
    }
    if (list) {
        BSTR text = nullptr;
        list->GetString(1, &text);
        const std::string wanted = narrow(std::wstring(text ? text : L""));
        SysFreeString(text);
        list->SetSelection(1);
        list->Finalize();
        settle();
        expect("chosen by the application", field, wanted);
    }
    list.reset();
    app.manager->drawsCandidates = false;
    app.type("ka");
    app.press(VK_SPACE);
    app.press(VK_RETURN);
    check("a window again", !windowThere());
}

// A field for a mail address starts off, and the one after it is on again.
void fieldKindTests(App &app) {
    Field text(Kind::Aware), mail(Kind::Aware);
    mail.composed->scopes = {IS_EMAIL_SMTPEMAILADDRESS};
    app.configure("", &text);
    check("a field of text", app.on());
    app.configure("", &mail);
    check("a field for mail: off", !app.on());
    app.type("ka");
    expect("a field for mail", mail, "ka");
    app.configure("", &text);
    check("after the field for mail: on", app.on());
    app.configure("AsciiFields=none\r\n", &mail);
    check("a field for mail: not to be off", app.on());
    mail.composed->scopes.clear();
    app.configure("", &text);
}

// It lets nobody at its text but while a key is handled (Word), or change it.
void refusingTests(App &app) {
    Field field(Kind::Aware);
    app.configure("", &field);
    fake::Context &context = *field.composed.get();
    context.refuses = context.queues = true;
    auto goOn = [&] {
        for (int i = 0; i < 5; ++i) {
            context.runQueued();
            settle();
        }
        commitKatakana(app);
    };
    field.set(L"前に嘔吐した", 2, 4);
    check("the menu gets nothing", !app.convert(&context, 2, 4));
    app.press(VK_CONVERT);
    goOn();
    expect("変換", field, "前にオウトした");
    context.refuses = false;
    field.set(L"前に嘔吐した", 2, 4);
    check("the menu gets it", app.convert(&context, 2, 4));
    goOn();
    expect("menu", field, "前にオウトした");
    context.queues = false;
    context.readOnly = true;
    field.set(L"前に嘔吐した", 2, 4);
    check("only for reading", !app.convert(&context, 2, 4));
    expect("only for reading: the text", field, "前に嘔吐した");
    app.focus(nullptr);
}

// How much is written is told to the server while somebody wants to know that, but not of
// passwords. (Servers before 0.7.0 do not know the message.)
void usageTests(App &app) {
    Field field(Kind::Aware);
    auto written = [&] { // the characters and the conversions of か and of a converted word
        server->characters = server->conversions = server->paced = 0;
        app.type("ka");
        app.press(VK_RETURN);
        app.type("kasa");
        app.press(VK_SPACE);
        app.press(VK_RETURN);
        return std::to_string(server->characters) + "/" + std::to_string(server->conversions) +
               "/" + std::to_string(server->paced);
    };
    app.configure("", &field);
    check("usage: nobody wants it", written() == "0/0/0");
    app.configure("KeepUsage=true\r\n", &field);
    std::string told = written();
    check("usage: kept", told == "3/1/3", told);
    field.composed->scopes = {IS_PASSWORD};
    told = written();
    check("usage: a password", told == "0/0/0", told);
    field.composed->scopes.clear();
    app.configure("DiscordPresence=true\r\n", &field);
    told = written();
    check("usage: for Discord", told == "3/1/3", told);
    app.focus(nullptr);
}

// An old field that gets what was committed late, or not at all (one that only takes
// digits): a key that looks at its text waits for it, but not for ever.
void lateTests(App &app) {
    Field field(Kind::Old);
    app.configure("", &field);
    for (const DWORD delay : {DWORD{150}, DWORD{INFINITE}}) {
        const std::string name = delay == INFINITE ? "never: " : "late: ";
        field.set(L"前か", 2, 2);
        field.delay = delay;
        field.shortcuts = 0;
        app.type("ka");
        App::send(VK_RETURN);
        App::send(VK_BACK, Ctrl);
        pump(60);
        expect(name + "nothing yet", field, "前か");
        check(name + "the key waits", field.shortcuts == 0);
        pump(700);
        if (delay == INFINITE) {
            expect(name + "nothing was undone", field, "前か");
            check(name + "the key is for the field", field.shortcuts == 1);
        } else {
            check(name + "undone", field.shown() == "前か" && field.composing() == "か",
                  field.shown() + "', composing '" + field.composing());
            check(name + "the key was taken", field.shortcuts == 0);
            field.delay = 0;
            commitKatakana(app);
            expect(name + "committed again", field, "前かカ");
        }
    }
    app.focus(nullptr);
}

// The text service goes while something is on its way.
void stoppingTests(App &app) {
    for (const Kind kind : {Kind::Aware, Kind::Old}) {
        Field field(kind);
        app.configure("", &field);
        field.set(L"嘔吐", 0, 2);
        server->delay = 50;
        App::send(VK_CONVERT);
        handleMessages();
        app.stop();
        server->delay = 0;
        expect("the text stays", field, "嘔吐");
        check("the function goes", !app.manager->provider);
        app.start();
        app.focus(&field);
        app.type("ka");
        app.press(VK_RETURN);
        expect("and begins again", field, "か");
        app.focus(nullptr);
    }
}

} // namespace

int main(int argc, char **argv) {
    SetConsoleOutputCP(CP_UTF8);
    if (argc != 2) {
        std::cerr << "usage: aster-tip-fake-test <aster.dll>\n";
        return 2;
    }
    // A copy of the DLL: where there is an aster-server.exe beside it, it starts that.
    const std::wstring id = L"aster-tip-fake-test-" + std::to_wstring(GetCurrentProcessId());
    const auto directory = std::filesystem::temp_directory_path() / id;
    std::filesystem::create_directories(directory);
    std::filesystem::copy_file(argv[1], directory / "aster.dll",
                               std::filesystem::copy_options::overwrite_existing);
    const auto config = directory / "config.ini";
    SetEnvironmentVariableW(L"ASTER_INSTANCE", id.c_str());
    SetEnvironmentVariableW(L"ASTER_CONFIG", config.c_str());

    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    WNDCLASSW wc{};
    wc.lpfnWndProc = windowProc;
    wc.lpszClassName = id.c_str();
    wc.hInstance = GetModuleHandleW(nullptr);
    RegisterClassW(&wc);
    window = CreateWindowExW(0, wc.lpszClassName, L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr,
                             wc.hInstance, nullptr);
    const HMODULE dll = LoadLibraryW((directory / "aster.dll").c_str());
    if (!window || !dll || !replaceSendInput(dll)) {
        std::cerr << "cannot load " << argv[1] << " (" << GetLastError() << ")\n";
        return 2;
    }
    server = std::make_unique<Server>();
    {
        App app(dll, config);
        app.configure("", nullptr);
        app.start();
        const std::pair<Kind, const char *> kinds[] = {{Kind::Aware, "aware of TSF"},
                                                       {Kind::Browser, "browser"},
                                                       {Kind::Old, "old"},
                                                       {Kind::OldDeletes, "old, deletes at once"},
                                                       {Kind::Untold, "tells nothing"}};
        for (const auto &[kind, name] : kinds) {
            group = name;
            Field field(kind);
            app.configure("", &field);
            typingTests(app, field);
            undoTests(app, field);
            phraseTests(app, field);
            keyTests(app, field);
            if (field.tells()) {
                menuTests(app, field);
            } else {
                untoldMenuTests(app, field);
            }
            settingTests(app, field);
            englishTests(app, field);
            focusTests(app, field);
            passwordTests(app, field);
            app.focus(nullptr);
        }
        group = "refuses";
        fieldKindTests(app);
        group = "learning";
        learningTests(app);
        group = "keypad";
        keypadTests(app);
        group = "input mode";
        kanaModeTests(app);
    drawingTests(app);
    refusingTests(app);
        group = "old, slow";
        lateTests(app);
        group = "usage";
        usageTests(app);
        group = "stops";
        stoppingTests(app);
        app.stop();
        handleKey = nullptr;
        check("the thread manager is let go of", app.manager->references() == 1,
              std::to_string(app.manager->references()));
    }
    server.reset();
    using CanUnload = HRESULT(WINAPI *)();
    const auto canUnload = reinterpret_cast<CanUnload>(
        reinterpret_cast<void *>(GetProcAddress(dll, "DllCanUnloadNow")));
    check("nothing is left", canUnload() == S_OK && fake::objects == 0,
          std::to_string(fake::objects));
    FreeLibrary(dll);
    DestroyWindow(window);
    CoUninitialize();
    std::error_code ignored;
    std::filesystem::remove_all(directory, ignored);
    if (failures == 0) {
        std::cout << "all tests passed\n";
    }
    return failures ? 1 : 0;
}
