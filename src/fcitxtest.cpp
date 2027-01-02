// Integration test: loads the aster addon into an in-process Fcitx5 instance
// with the test frontend and feeds key events.
#include "languagemodel.h"
#include "settingfields.h"
#include "testserver.h"
#include "utf8.h"

#include <clipboard_public.h>
#include <testfrontend_public.h>
#include <fcitx-utils/eventdispatcher.h>
#include <fcitx-utils/log.h>
#include <fcitx-utils/standardpaths.h>
#include <fcitx-utils/stringutils.h>
#include <fcitx-utils/testing.h>
#include <fcitx-utils/utf8.h>
#include <fcitx/addonmanager.h>
#include <fcitx/inputcontextmanager.h>
#include <fcitx/inputmethodgroup.h>
#include <fcitx/inputmethodmanager.h>
#include <fcitx/instance.h>

#include <fcitx-utils/event.h>
#include <fcitx/inputpanel.h>
#include <fcitx/statusarea.h>
#include <fcitx/userinterfacemanager.h>
#include <fcitx/action.h>

#include <cstdlib>
#include <deque>
#include <functional>
#include <iterator>
#include <memory>
#include <vector>
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <utility>

using namespace fcitx;

namespace {

void typeString(AddonInstance *frontend, ICUUID uuid, const std::string &keys) {
    for (char c : keys) {
        std::string name(1, c);
        if (c == '-') name = "minus";
        else if (c == ',') name = "comma";
        else if (c == '.') name = "period";
        FCITX_ASSERT(frontend->call<ITestFrontend::sendKeyEvent>(uuid, Key(name), false));
    }
}

void key(AddonInstance *frontend, ICUUID uuid, const char *name) {
    FCITX_ASSERT(frontend->call<ITestFrontend::sendKeyEvent>(uuid, Key(name), false))
        << "key not handled: " << name;
}

// The same as from a keyboard: with the key for Alt, which goes up last.
void altKey(AddonInstance *frontend, ICUUID uuid, const char *name) {
    frontend->call<ITestFrontend::sendKeyEvent>(uuid, Key("Alt_L"), false);
    key(frontend, uuid, (std::string("Alt+") + name).c_str());
    frontend->call<ITestFrontend::sendKeyEvent>(uuid, Key("Alt+Alt_L"), true);
}

// What is told for a moment (until Fcitx 5.1.22 in the place of auxUp).
template <typename Panel>
std::string noticeOf(const Panel &panel) {
    if constexpr (requires { panel.overlayMessage(); }) {
        return panel.overlayMessage().toString();
    } else {
        return panel.auxUp().toString();
    }
}

// An application that is connected directly through Wayland, on a compositor made
// with wlroots: this leaves out what Fcitx sent before it knew of all that the
// application told. That is whenever the text of what is composed changes, and takes
// a while. (What is sent at the same time as that goes through.)
class WaylandContext : public InputContext {
public:
    WaylandContext(Instance *instance, EventDispatcher &dispatcher,
                   const char *program = "wayland-app")
        : InputContext(instance->inputContextManager(), program), instance_(instance),
          dispatcher_(dispatcher), loop_(instance->eventLoop()) {
        created();
        setCapabilityFlags({CapabilityFlag::Preedit, CapabilityFlag::SurroundingText});
        tell();
    }
    ~WaylandContext() override { destroy(); }
    const char *frontend() const override { return shell ? "ibus" : "wayland_v2"; }
    bool shell = false; // (behind GNOME Shell)
    void type(const std::string &names) { // separated by spaces
        std::istringstream in(names);
        for (std::string name; in >> name;) {
            KeyEvent event(this, Key(name), false);
            FCITX_ASSERT(keyEvent(event)) << "key not handled: " << name;
        }
    }
    void press(const Key &key, bool release = false) {
        KeyEvent event(this, key, release);
        keyEvent(event);
        if (key.sym() == FcitxKey_Shift_L) {
            holdShift(!release);
        }
    }
    void holdShift(bool held) { // (alone: Fcitx may keep the key to itself)
        shift_ = held;
        instance_->updateXkbStateMask(display(), held ? 1 : 0, 0, 0);
    }
    // With so many characters behind the caret.
    void start(const std::string &with, size_t behind = 0) {
        text = with;
        behind_ = behind;
        selected_ = 0;
        given.clear();
    }
    // The characters behind the caret: as Firefox does, it tells of a caret only.
    void select(size_t length) {
        selected_ = length;
        tell();
    }
    // As LibreOffice does, it tells of the sentence that the caret is in, with what is composed,
    // and not that the caret was moved.
    bool office = false;
    void moveTo(size_t behind) { behind_ = behind; }
    // It tells nothing from now on.
    void becomeTerminal() {
        terminal_ = true;
        surroundingText().invalidate();
        setCapabilityFlags({CapabilityFlag::Preedit, CapabilityFlag::Terminal});
    }
    std::string text, composed, given; // (the keys that it got)
    int lost = 0;
    // As Firefox does, it goes on telling of what was composed when that is gone, and does not
    // tell of what is committed right after that.
    bool tellsGone = false;
    // As Firefox does, it tells of the text without as many characters behind the caret as
    // are composed, and once more without as many as there are more than before (or with as
    // many of these as there are fewer).
    bool leavesOut = false;
    // As Firefox does, it tells of the paragraph that the caret is in; and after a commit with
    // nothing composed, of what there was before that, until an empty text is committed. GTK
    // counts what is to be deleted in what it told last.
    bool keepsOld = false;

private:
    // As GTK 4 does: at once, and again when it has drawn it.
    void tell() {
        ++busy_;
        dispatcher_.scheduleWithContext(watch(), [this] {
            --busy_;
            told_ += 2;
            send();
            after(9000, [this] { send(); });
        });
    }
    std::string told() const {
        std::string all = text;
        if (leavesOut && !composed.empty()) {
            const size_t now = utf8::length(composed), out = 2 * now - std::min(2 * now, before_);
            const size_t end = std::min(caret() + out, utf8::length(text) + now);
            all.insert(utf8::ncharByteLength(all.begin(), caret()), composed);
            const auto begin = utf8::ncharByteLength(all.begin(), caret());
            all.erase(begin, utf8::ncharByteLength(all.begin(), end) - begin);
        }
        return all;
    }
    std::pair<std::string, size_t> sentence() const {
        std::u32string all = aster::toU32(text);
        all.insert(caret(), aster::toU32(composed));
        const size_t at = caret() + utf8::length(composed);
        const size_t before = at == 0 ? std::u32string::npos : all.rfind(U'。', at - 1);
        const size_t begin = before == std::u32string::npos ? 0 : before + 1;
        const size_t end = std::min(all.find(U'。', at), all.size() - 1) + 1;
        return {aster::toU8(all.substr(begin, end - begin)), at - begin};
    }
    std::pair<std::string, size_t> paragraph() const {
        const std::u32string all = aster::toU32(text);
        const size_t before = caret() < 2 ? std::u32string::npos : all.rfind(U'\n', caret() - 2);
        const size_t begin = before == std::u32string::npos ? 0 : before + 1;
        const size_t end = std::min(all.find(U'\n', caret()), all.size());
        return {aster::toU8(all.substr(begin, end - begin)), caret() - begin};
    }
    void send() {
        if (!gone_.empty()) {
            std::string all = text;
            all.insert(utf8::ncharByteLength(all.begin(), caret()), gone_);
            onTheirWay_.emplace_back(all, caret());
        } else if (keepsOld && composed.empty()) {
            last_ = old_ ? *old_ : paragraph();
            onTheirWay_.push_back(last_);
        } else if (office) {
            onTheirWay_.push_back(sentence());
        } else {
            onTheirWay_.emplace_back(told(), caret());
        }
        after(8000, [this] {
            const auto [all, caret] = onTheirWay_.front();
            onTheirWay_.pop_front();
            ++known_;
            if (!terminal_) {
                surroundingText().setText(all, caret, caret);
                updateSurroundingText();
            }
        });
    }
    void after(uint64_t time, std::function<void()> what) {
        timers_.push_back(loop_.addTimeEvent(CLOCK_MONOTONIC, now(CLOCK_MONOTONIC) + time, 1,
                                             [what](EventSourceTime *, uint64_t) {
                                                 what();
                                                 return true;
                                             }));
    }
    void commitStringImpl(const std::string &committed) override {
        if (known_ != told_) {
            ++lost;
            return;
        }
        FCITX_ASSERT(gone_.empty()) << text << "|" << committed;
        commits_ = composed == committed;
        loseSelected();
        if (committed.empty()) {
            old_.reset();
        } else if (keepsOld && composed.empty()) {
            old_ = paragraph();
        }
        text.insert(utf8::ncharByteLength(text.begin(), caret()), committed);
        tell();
    }
    void loseSelected() { // (to what is typed)
        const auto begin = utf8::ncharByteLength(text.begin(), caret());
        text.erase(begin, utf8::ncharByteLength(text.begin(), caret() + selected_) - begin);
        behind_ -= std::exchange(selected_, 0);
    }
    // (Before it is done with what is composed, it would delete something else.)
    void deleteSurroundingTextImpl(int offset, unsigned int size) override {
        if (known_ != told_ || busy_ != 0) {
            ++lost;
            return;
        }
        const auto at = static_cast<int>(caret()), from = at + offset, to = from + static_cast<int>(size);
        FCITX_ASSERT(composed.empty() && selected_ == 0 && offset <= 0 && from >= 0 && to >= at &&
                     to <= static_cast<int>(utf8::length(text)))
            << text << "|" << composed << " " << offset << " " << size;
        FCITX_ASSERT(!keepsOld || (last_ == paragraph() && static_cast<int>(last_.second) + offset >= 0))
            << text << " " << offset << ", told: " << last_.first;
        const auto begin = utf8::ncharByteLength(text.begin(), from);
        text.erase(begin, utf8::ncharByteLength(text.begin(), to) - begin);
        behind_ -= static_cast<size_t>(to - at);
        gone_.clear();
        tell();
    }
    void forwardKeyImpl(const ForwardKeyEvent &event) override {
        const auto sym = event.rawKey().sym();
        if (!event.isRelease() && sym != FcitxKey_Control_L) { // (that hides Alt)
            // (It gets it along with the modifier keys that are held.)
            given += (shift_ ? "Shift+" : "") + event.rawKey().toString() +
                     (composed.empty() ? " " : "! ");
            if (sym == FcitxKey_Left && (selected_ != 0 || behind_ < utf8::length(text))) {
                behind_ += std::exchange(selected_, 0) == 0 ? 1 : 0;
                tell();
            } else if (sym == FcitxKey_Right && behind_ > 0) {
                behind_ -= std::max<size_t>(std::exchange(selected_, 0), 1);
                tell();
            } else if (sym == FcitxKey_BackSpace && office && caret() > 0) {
                const auto at = utf8::ncharByteLength(text.begin(), caret() - 1);
                text.erase(at, utf8::ncharByteLength(text.begin(), caret()) - at);
            }
        }
    }
    void updatePreeditImpl() override {
        if (const auto now = inputPanel().clientPreedit().toString(); now != composed) {
            if (!now.empty()) {
                loseSelected();
            }
            before_ = utf8::length(composed);
            const bool committed = std::exchange(commits_, false);
            gone_ = tellsGone && now.empty() && !committed ? composed : std::string();
            composed = now;
            old_.reset();
            tell();
        }
    }
    size_t caret() const { return utf8::length(text) - behind_; }
    Instance *instance_;
    EventDispatcher &dispatcher_;
    EventLoop &loop_;
    size_t behind_ = 0;   // characters right of the caret
    size_t selected_ = 0; // of these
    size_t before_ = 0;   // characters composed before the last change
    std::deque<std::pair<std::string, size_t>> onTheirWay_;
    std::optional<std::pair<std::string, size_t>> old_; // with keepsOld: what it goes on telling
    std::pair<std::string, size_t> last_;               // and what it told last
    std::vector<std::unique_ptr<EventSourceTime>> timers_;
    int busy_ = 0, told_ = 0, known_ = 0;
    bool terminal_ = false, shift_ = false;
    bool commits_ = false; // what is composed
    std::string gone_;     // with tellsGone
};

// LibreOffice with the module for GTK 3. It tells at its next key, of the sentence that
// the caret is in, or of what is selected alone. An arrow key goes on from there.
class OfficeContext : public InputContext {
public:
    explicit OfficeContext(Instance *instance)
        : InputContext(instance->inputContextManager(), "soffice.bin") {
        created();
        setCapabilityFlags({CapabilityFlag::Preedit, CapabilityFlag::SurroundingText,
                            CapabilityFlag::ReportKeyRepeat, CapabilityFlag::KeyEventOrderFix});
    }
    ~OfficeContext() override { destroy(); }
    const char *frontend() const override { return "dbus"; }
    void press(const Key &key, bool release = false) {
        tell();
        KeyEvent event(this, key, release);
        keyEvent(event);
    }
    void select(size_t from, size_t to) { // (a caret is at the latter)
        anchor_ = from;
        caret_ = to;
    }
    std::u32string text;
    std::string given;

private:
    void tell() { // (with what is composed)
        const std::u32string composed = aster::toU32(inputPanel().clientPreedit().toString());
        const std::u32string was = text;
        const size_t caret = caret_, anchor = anchor_;
        if (!composed.empty()) {
            replace(std::min(anchor_, caret_), std::max(anchor_, caret_), composed);
        }
        tellText();
        text = was, caret_ = caret, anchor_ = anchor;
    }
    void tellText() {
        const auto [begin, end] = std::minmax(anchor_, caret_);
        std::u32string told = text.substr(begin, end - begin);
        size_t at = 0;
        if (told.empty()) {
            const size_t from = sentence();
            const size_t to = text.empty() ? 0 : std::min(text.find(U'。', begin), text.size() - 1) + 1;
            told = text.substr(from, to - from);
            at = begin - from;
        }
        if (std::pair now{aster::toU8(told), at}; now != told_) { // (nothing that is as it was)
            told_ = now;
            surroundingText().setText(now.first, static_cast<unsigned int>(at), static_cast<unsigned int>(at));
            updateSurroundingText();
        }
    }
    size_t sentence() const { // where that of the caret begins
        const size_t before = caret_ == 0 ? std::u32string::npos : text.rfind(U'。', caret_ - 1);
        return before == std::u32string::npos ? 0
               : before + 1 < text.size()     ? before + 1
               : before == 0                  ? 0
                                              : text.rfind(U'。', before - 1) + 1; // (none follows)
    }
    void replace(size_t begin, size_t end, const std::u32string &with) {
        text.replace(begin, end - begin, with);
        anchor_ = caret_ = begin + with.size();
    }
    void commitStringImpl(const std::string &committed) override {
        replace(std::min(anchor_, caret_), std::max(anchor_, caret_), aster::toU32(committed));
    }
    void deleteSurroundingTextImpl(int offset, unsigned int size) override {
        FCITX_ASSERT(anchor_ == caret_ && static_cast<int>(caret_) + offset >= 0) << offset;
        if (caret_ + offset >= sentence()) {
            replace(caret_ + offset, caret_ + offset + size, U"");
        }
    }
    void forwardKeyImpl(const ForwardKeyEvent &event) override {
        const auto sym = event.rawKey().sym();
        if (!event.isRelease() && (sym == FcitxKey_Left || sym == FcitxKey_Right)) {
            given += event.rawKey().toString() + " ";
            caret_ += sym == FcitxKey_Right ? 1 : -1;
            anchor_ = caret_;
        } else if (!event.isRelease() && sym == FcitxKey_BackSpace && caret_ > 0) {
            given += "< ";
            replace(caret_ - 1, caret_, U"");
        }
    }
    void updatePreeditImpl() override {}
    size_t anchor_ = 0, caret_ = 0;
    std::pair<std::string, size_t> told_;
};

// Firefox with the module for GTK 3, and with the caret at the end of its text: it tells of
// the paragraph that the caret is in, and of nothing more if something is committed right
// after a deletion.
class ModuleContext : public InputContext {
public:
    explicit ModuleContext(Instance *instance)
        : InputContext(instance->inputContextManager(), "firefox"), loop_(instance->eventLoop()) {
        created();
        setCapabilityFlags({CapabilityFlag::Preedit, CapabilityFlag::SurroundingText});
    }
    ~ModuleContext() override { destroy(); }
    const char *frontend() const override { return "dbus"; }
    bool press(const Key &key, bool release = false) {
        KeyEvent event(this, key, release);
        return keyEvent(event);
    }
    void start(const std::u32string &with, size_t length) { // selected, up to the end
        text = with;
        selected_ = length;
        tell();
    }
    void breakDown() {
        surroundingText().invalidate();
        setCapabilityFlags({CapabilityFlag::Preedit});
        broken = true;
    }
    std::u32string text;
    bool broken = false;

private:
    void tell() {
        if (broken) {
            return;
        }
        const size_t caret = text.size() - selected_;
        const size_t before = caret < 2 ? std::u32string::npos : text.rfind(U'\n', caret - 2);
        const size_t begin = before == std::u32string::npos ? 0 : before + 1;
        surroundingText().setText(aster::toU8(text.substr(begin)), caret - begin, caret - begin);
        updateSurroundingText();
    }
    void commitStringImpl(const std::string &committed) override {
        text += aster::toU32(committed);
        if (now(CLOCK_MONOTONIC) < deletedAt_ + 40000) {
            breakDown();
        }
        tell();
    }
    void deleteSurroundingTextImpl(int offset, unsigned int size) override {
        FCITX_ASSERT(selected_ == 0 && offset == -static_cast<int>(size) && size <= text.size()) << offset;
        text.resize(text.size() - size);
        deletedAt_ = now(CLOCK_MONOTONIC);
    }
    void forwardKeyImpl(const ForwardKeyEvent &event) override {
        if (!event.isRelease() && event.rawKey().sym() == FcitxKey_Right) {
            timer_ = loop_.addTimeEvent(CLOCK_MONOTONIC, now(CLOCK_MONOTONIC) + 5000, 1,
                                        [this](EventSourceTime *, uint64_t) {
                                            selected_ = 0;
                                            tell();
                                            return true;
                                        });
        }
    }
    void updatePreeditImpl() override {}
    EventLoop &loop_;
    std::unique_ptr<EventSourceTime> timer_;
    size_t selected_ = 0;
    uint64_t deletedAt_ = 0;
};

struct TestRunner {
    Instance *instance;
    EventDispatcher *dispatcher;
    AddonInstance *frontend = nullptr;
    ICUUID uuid{};
    InputContext *ic = nullptr;
    // The application, for the keys that are passed on to it.
    std::unique_ptr<HandlerTableEntry<EventHandler>> application;
    unsigned int hidden = 0; // characters selected right of the caret: it does not tell
    int arrows = 0, controls = 0, alts = 0; // that it got
    std::string given;                      // the names of all
    // A step returns false to be run again later (used to wait for something).
    std::vector<std::function<bool()>> steps;
    size_t next = 0;
    std::unique_ptr<EventSourceTime> timer;

    bool busy() const { return ic->inputPanel().auxUp().toString() == "変換中…"; }

    // An arrow key moves its caret, or leaves what is selected; it tells a
    // little later.
    void pressed(const Key &key) {
        controls += key.sym() == FcitxKey_Control_L;
        alts += key.sym() == FcitxKey_Alt_L;
        const bool left = key.sym() == FcitxKey_Left;
        if (!left && key.sym() != FcitxKey_Right) {
            return;
        }
        ++arrows;
        dispatcher->schedule([this, left] {
            auto &text = ic->surroundingText();
            unsigned int caret = left ? std::min(text.cursor(), text.anchor())
                                      : std::max(text.cursor(), text.anchor());
            if (hidden != 0) {
                caret += left ? 0 : hidden;
                hidden = 0;
            } else if (text.cursor() == text.anchor()) {
                caret += left ? -1 : 1;
            }
            const std::string all = text.text();
            text.setText(all, caret, caret);
            ic->updateSurroundingText();
        });
    }

    // Runs the next step once the engine is idle (no background conversion).
    void poll() {
        timer = instance->eventLoop().addTimeEvent(
            CLOCK_MONOTONIC, now(CLOCK_MONOTONIC) + 5000, 1,
            [this](EventSourceTime *, uint64_t) {
                if (busy()) {
                    poll();
                    return true;
                }
                if (next == steps.size()) {
                    FCITX_INFO() << "aster fcitx integration test passed";
                    dispatcher->schedule([this]() {
                        dispatcher->detach();
                        instance->exit();
                    });
                    return true;
                }
                if (steps[next]()) {
                    ++next;
                }
                poll();
                return true;
            });
    }
};

void setup(TestRunner &t) {
    auto *instance = t.instance;
    auto *aster = instance->addonManager().addon("aster", true);
    FCITX_ASSERT(aster) << "failed to load aster addon";

    auto group = instance->inputMethodManager().currentGroup();
    group.inputMethodList().clear();
    group.inputMethodList().push_back(InputMethodGroupItem("testim"));
    group.inputMethodList().push_back(InputMethodGroupItem("aster"));
    group.setDefaultInputMethod("");
    instance->inputMethodManager().setGroup(group);

    t.frontend = instance->addonManager().addon("testfrontend", true);
    FCITX_ASSERT(t.frontend) << "testfrontend addon not found (install the fcitx5 package)";
    t.uuid = t.frontend->call<ITestFrontend::createInputContext>("testapp");
    t.ic = instance->inputContextManager().findByUUID(t.uuid);
    FCITX_ASSERT(t.ic);
    t.ic->focusIn();
    instance->setCurrentInputMethod(t.ic, "aster", false);
    FCITX_ASSERT(instance->inputMethod(t.ic) == "aster");

    auto step = [](std::function<void()> body) -> std::function<bool()> {
        return [body] {
            body();
            return true;
        };
    };
    auto *f = t.frontend;
    auto u = t.uuid;
    auto expect = [f](const char *text) {
        f->call<ITestFrontend::pushCommitExpectation>(text);
    };

    t.application = instance->watchEvent(
        EventType::InputContextForwardKey, EventWatcherPhase::Default, [&t](Event &event) {
            const auto &key = static_cast<ForwardKeyEvent &>(event);
            if (!key.isRelease()) {
                t.given += key.rawKey().toString() + " ";
                t.pressed(key.rawKey());
            }
        });
    // Waits until a key that Aster pressed is with the application (FcitxHost::press):
    // what is typed after it does until then.
    auto arrive = [](uint64_t after = 40000) -> std::function<bool()> {
        return [after, until = std::make_shared<uint64_t>(0)] {
            const uint64_t time = now(CLOCK_MONOTONIC);
            if (*until == 0) {
                *until = time + after;
            }
            return time >= *until;
        };
    };
    // Waits until the application has the text, and such a key.
    auto has = [arrive, ic = t.ic](const char *text) -> std::function<bool()> {
        return [ic, text, arrived = arrive(), tries = std::make_shared<int>(0)] {
            FCITX_ASSERT(++*tries < 4000) << ic->surroundingText().text() << " is not " << text;
            return arrived() && ic->surroundingText().text() == text;
        };
    };

    // 1. Plain hiragana commit with Return.
    t.steps.push_back(step([=] {
        expect("おはよう");
        typeString(f, u, "ohayou");
        key(f, u, "Return");
    }));
    // 2. Zenzai conversion; Return is typed ahead while the conversion runs
    //    in the background and is replayed when the result arrives.
    t.steps.push_back(step([=] {
        expect("日本語入力方式");
        typeString(f, u, "nihongonyuuryokuhoushiki");
        key(f, u, "space");
        key(f, u, "Return");
    }));
    // 3. F7 → katakana (no model involved).
    t.steps.push_back(step([=] {
        expect("アスター");
        typeString(f, u, "asuta-");
        key(f, u, "F7");
        key(f, u, "Return");
    }));
    // 4. Shrinking the conversion target with Shift+Left, then the rest is
    //    converted automatically after the first commit. All keys typed ahead.
    t.steps.push_back(step([=] {
        expect("橋を");
        expect("渡る");
        typeString(f, u, "hashiwowataru");
        key(f, u, "space");
        key(f, u, "Shift+Left");
        key(f, u, "Shift+Left");
        key(f, u, "Shift+Left");
        key(f, u, "Return");
        key(f, u, "Return");
    }));
    // 5. Escape during a background conversion cancels it; BackSpace edits.
    t.steps.push_back(step([=] {
        typeString(f, u, "aiu");
        key(f, u, "space");
        key(f, u, "Escape");
        key(f, u, "BackSpace");
        expect("あい");
        key(f, u, "Return");
    }));
    // 5a. Control+BackSpace deletes a word: here all, as no words are known. What is typed
    //     meanwhile comes after that.
    t.steps.push_back(step([=] {
        typeString(f, u, "aiu");
        key(f, u, "Control+BackSpace");
        typeString(f, u, "eo");
        expect("えお");
        key(f, u, "Return");
    }));
    //     (That it waits for where the words are is not shown: the next step would begin.)
    t.steps.push_back([=, ic = t.ic, tries = std::make_shared<int>(0)] {
        FCITX_ASSERT(++*tries < 4000) << ic->inputPanel().preedit().toString();
        return ic->inputPanel().preedit().empty();
    });
    // 6. Number key selects a candidate (the 2nd one, whichever the model says).
    t.steps.push_back(step([=] {
        typeString(f, u, "aisu");
        key(f, u, "space");
    }));
    t.steps.push_back(step([=, ic = t.ic] {
        const auto list = ic->inputPanel().candidateList();
        FCITX_ASSERT(list && list->size() >= 2);
        FCITX_ASSERT(list->label(1).toString() == "2. ") << list->label(1).toString();
        expect(list->candidate(1).text().toString().c_str());
        key(f, u, "2");
    }));
    // 7. Shift+letter starts an English word; Space ends it, and the English
    //    word survives conversion.
    t.steps.push_back(step([=] {
        expect("Linuxのカーネル");
        key(f, u, "Shift+L");
        typeString(f, u, "inux");
        key(f, u, "space"); // leaves English word mode
        typeString(f, u, "noka-neru");
        key(f, u, "space"); // converts
        key(f, u, "Return");
    }));
    // 8. Shift+Space inserts a space inside English text; Space ends it.
    t.steps.push_back(step([=] {
        expect("New Yorkに");
        key(f, u, "Shift+N");
        typeString(f, u, "ew");
        key(f, u, "Shift+space");
        key(f, u, "Shift+Y");
        typeString(f, u, "ork");
        key(f, u, "space");
        typeString(f, u, "ni");
        key(f, u, "Return");
    }));
    // 9. Predictions: wait until they are shown while typing, then Tab
    //    selects them.
    t.steps.push_back(step([=] { typeString(f, u, "arigato"); }));
    t.steps.push_back([ic = t.ic] { return ic->inputPanel().candidateList() != nullptr; });
    t.steps.push_back(step([=, ic = t.ic] {
        const std::string first =
            ic->inputPanel().candidateList()->candidate(0).text().toString();
        FCITX_ASSERT(first.rfind("ありがと", 0) == 0) << "prediction: " << first;
        // (Digits type text here: no numbers.)
        FCITX_ASSERT(ic->inputPanel().candidateList()->label(0).empty());
        expect(first.c_str());
        key(f, u, "Tab");
        key(f, u, "Return");
    }));
    // 10. Tab before the predictions arrive waits for them; Return is queued.
    t.steps.push_back(step([=] {
        expect("お疲れ様でした");
        typeString(f, u, "otsukaresama");
        key(f, u, "Tab");
        key(f, u, "Return");
    }));
    // 11. Emoji are offered for the reading (ねこ → 猫 / ネコ → 🐱 ...): Mozc's
    //     first (mozc-extras.tsv), then those of Fcitx5's emoji addon.
    t.steps.push_back(step([=] {
        typeString(f, u, "neko");
        key(f, u, "space");
    }));
    t.steps.push_back([=, ic = t.ic] {
        const auto *list = ic->inputPanel().candidateList().get();
        FCITX_ASSERT(list);
        const auto *all = list->toBulk();
        FCITX_ASSERT(all);
        int emojiIndex = -1;
        for (int i = 0; i < all->totalSize(); ++i) {
            const auto &word = all->candidateFromAll(i);
            if (word.comment().toString() == "絵文字") {
                FCITX_ASSERT(emojiIndex >= 0 || word.text().toString() == "🐈‍⬛")
                    << "Mozc's emoji not first: " << word.text().toString();
                emojiIndex = i;
                if (word.text().toString() == "🐱") {
                    break;
                }
            }
        }
        FCITX_ASSERT(emojiIndex >= 0) << "no emoji candidate for ねこ";
        const std::string emoji = all->candidateFromAll(emojiIndex).text().toString();
        FCITX_INFO() << "emoji candidate: " << emoji;
        expect(emoji.c_str());
        all->candidateFromAll(emojiIndex).select(ic);
        return true;
    });
    // 12. Learning: choose the second candidate of えもじ (whatever the model
    //     ranks there) ...
    auto learned = std::make_shared<std::string>();
    t.steps.push_back(step([=] {
        typeString(f, u, "emoji");
        key(f, u, "space");
    }));
    t.steps.push_back([=, ic = t.ic] {
        const auto *all = ic->inputPanel().candidateList()->toBulk();
        FCITX_ASSERT(all && all->totalSize() >= 2);
        *learned = all->candidateFromAll(1).text().toString();
        FCITX_INFO() << "learning: えもじ → " << *learned;
        expect(learned->c_str());
        all->candidateFromAll(1).select(ic);
        return true;
    });
    // ... the next time it comes first,
    t.steps.push_back(step([=] {
        typeString(f, u, "emoji");
        key(f, u, "space");
    }));
    t.steps.push_back([=, ic = t.ic] {
        const auto *all = ic->inputPanel().candidateList()->toBulk();
        FCITX_ASSERT(all->candidateFromAll(0).text().toString() == *learned);
        expect(learned->c_str());
        key(f, u, "Return");
        return true;
    });
    // ... and it is predicted from its beginning.
    t.steps.push_back(step([=] { typeString(f, u, "emo"); }));
    t.steps.push_back([ic = t.ic] { return ic->inputPanel().candidateList() != nullptr; });
    t.steps.push_back([=, ic = t.ic] {
        const auto *all = ic->inputPanel().candidateList()->toBulk();
        FCITX_ASSERT(all->candidateFromAll(0).text().toString() == *learned);
        expect(learned->c_str());
        key(f, u, "Tab");
        key(f, u, "Return");
        return true;
    });
    // 13. Dictionary words join the candidates (おうと → 嘔吐).
    t.steps.push_back(step([=] {
        typeString(f, u, "outo");
        key(f, u, "space");
    }));
    t.steps.push_back([=, ic = t.ic] {
        const auto *all = ic->inputPanel().candidateList()->toBulk();
        for (int i = 0; i < all->totalSize(); ++i) {
            if (all->candidateFromAll(i).text().toString() == "嘔吐") {
                expect("嘔吐");
                for (int k = 0; k < i; ++k) {
                    key(f, u, "Down");
                }
                // The meaning of the selected candidate is shown below.
                const auto meaning = ic->inputPanel().auxDown().toString();
                FCITX_ASSERT(meaning == "食べた物を吐くこと") << "meaning: " << meaning;
                key(f, u, "Return");
                return true;
            }
        }
        FCITX_ASSERT(false) << "嘔吐 (from the dictionary) not among the candidates";
        return true;
    });
    // 14. English words are completed, with their meaning.
    t.steps.push_back(step([=, ic = t.ic] {
        expect("Help");
        key(f, u, "Shift+H");
        typeString(f, u, "el");
        key(f, u, "Tab");
        const auto meaning = ic->inputPanel().auxDown().toString();
        FCITX_ASSERT(meaning == "《他》手伝う") << "meaning: " << meaning;
        key(f, u, "Return"); // takes the completion
        key(f, u, "Return"); // commits
    }));
    // 15. Emoji shortcodes (":+1:" → 👍).
    t.steps.push_back(step([=] {
        expect("👍");
        key(f, u, "colon");
        key(f, u, "plus");
        typeString(f, u, "1");
        key(f, u, "colon");
        key(f, u, "Return");
    }));
    // 16. Symbols for the reading (ひだり → ←).
    t.steps.push_back(step([=] {
        typeString(f, u, "hidari");
        key(f, u, "space");
    }));
    t.steps.push_back([=, ic = t.ic] {
        const auto *all = ic->inputPanel().candidateList()->toBulk();
        for (int i = 0; i < all->totalSize(); ++i) {
            if (all->candidateFromAll(i).text().toString() == "←") {
                FCITX_ASSERT(all->candidateFromAll(i).comment().toString() == "矢印 左");
                expect("←");
                all->candidateFromAll(i).select(ic);
                return true;
            }
        }
        FCITX_ASSERT(false) << "← not among the candidates for ひだり";
        return true;
    });
    // 17. Keys set in the configuration (Control+k converts, Control+j
    //     commits).
    t.steps.push_back(step([=] {
        RawConfig config;
        config.setValueByPath("Keys/Convert/0", "space");
        config.setValueByPath("Keys/Convert/1", "Control+k");
        config.setValueByPath("Keys/Commit/0", "Return");
        config.setValueByPath("Keys/Commit/1", "Control+j");
        aster->setConfig(config);
        typeString(f, u, "nihongo");
        key(f, u, "Control+k");
    }));
    t.steps.push_back([=, ic = t.ic] {
        const auto *all = ic->inputPanel().candidateList()->toBulk();
        FCITX_ASSERT(all && all->totalSize() > 0) << "Control+k did not convert";
        expect(all->candidateFromAll(0).text().toString().c_str());
        key(f, u, "Control+j");
        return true;
    });
    // 18. Chorded input: K and O pressed together make こ when one comes up.
    t.steps.push_back(step([=] {
        RawConfig config;
        config.setValueByPath("ChordInput", "True");
        aster->setConfig(config);
        expect("こ");
        auto send = [f, u](const char *name, bool release) {
            FCITX_ASSERT(f->call<ITestFrontend::sendKeyEvent>(u, Key(name), release))
                << "key not handled: " << name << (release ? " (release)" : "");
        };
        send("k", false);
        send("o", false);
        send("o", true);
        send("k", true);
        key(f, u, "Return");
        config.setValueByPath("ChordInput", "False");
        aster->setConfig(config);
    }));
    // 19. Live conversion: the composition shows converted, and Return
    //     (typed before the conversion arrives) commits it.
    t.steps.push_back(step([=] {
        RawConfig config;
        config.setValueByPath("LiveConversion", "True");
        aster->setConfig(config);
        expect("日本語入力");
        typeString(f, u, "nihongonyuuryoku");
        key(f, u, "Return");
    }));
    //     So does 。, if that is switched on, and more of these after it; but not
    //     that of 3.14. (Typed ahead, too.)
    t.steps.push_back(step([=] {
        RawConfig config;
        config.setValueByPath("CommitOnPeriod", "True");
        aster->setConfig(config);
        expect("日本語入力です。");
        expect("！");
        expect("3.14です。");
        expect("英語");
        typeString(f, u, "nihongonyuuryokudesu.!3.14desu.eigo");
        key(f, u, "Return");
    }));
    t.steps.push_back(step([=] {
        RawConfig config;
        config.setValueByPath("CommitOnPeriod", "False");
        config.setValueByPath("LiveConversion", "False");
        aster->setConfig(config);
    }));
    // 20. The keypad types into the composition; with nothing composed it is
    //     the application's.
    t.steps.push_back(step([=] {
        FCITX_ASSERT(!f->call<ITestFrontend::sendKeyEvent>(u, Key("KP_1"), false));
        expect("か12");
        typeString(f, u, "ka");
        key(f, u, "KP_1");
        key(f, u, "KP_2");
        key(f, u, "Return");
    }));
    // 21. A word of the user's dictionary, inside a sentence too (the model
    //     does not know how it reads).
    t.steps.push_back(step([=] {
        expect("弓水橋");
        typeString(f, u, "yumizubashi");
        key(f, u, "space");
        key(f, u, "Return");
    }));
    // 22. Learning is stopped from the status area: 弓水橋 was learned in the
    //     last step and Control+Delete has nothing to forget now.
    t.steps.push_back(step([=, ic = t.ic] {
        bool found = false;
        for (auto *action : ic->statusArea().allActions()) {
            if (action->name() == "aster-pause-learning") {
                found = true;
                action->activate(ic);
                FCITX_ASSERT(action->isChecked(ic));
                typeString(f, u, "a");
                FCITX_ASSERT(ic->inputPanel().auxUp().toString().find("学習停止中") !=
                             std::string::npos);
                key(f, u, "Escape");
                action->activate(ic);
                FCITX_ASSERT(!action->isChecked(ic));
                break;
            }
        }
        FCITX_ASSERT(found) << "no action to stop learning";
    }));
    //     The input mode, from the status area: what is typed is katakana until it is turned back.
    t.steps.push_back(step([=, ic = t.ic] {
        auto choose = [=](const char *name) {
            auto *action = instance->userInterfaceManager().lookupAction(name);
            FCITX_ASSERT(action) << name;
            action->activate(ic);
            return action;
        };
        auto *katakana = choose("aster-kana-1");
        FCITX_ASSERT(katakana->isChecked(ic));
        expect("テレビ");
        typeString(f, u, "terebi");
        key(f, u, "Return");
        choose("aster-kana-2");
        expect("ｶﾞ");
        typeString(f, u, "ga");
        key(f, u, "Return");
        FCITX_ASSERT(!katakana->isChecked(ic));
        choose("aster-kana-0");
        expect("が");
        typeString(f, u, "ga");
        key(f, u, "Return");
        bool shown = false;
        for (auto *action : ic->statusArea().allActions()) {
            shown = shown || (action->name() == "aster-kana" && action->shortText(ic) == "入力モード: ひらがな");
        }
        FCITX_ASSERT(shown);
    }));
    // 23. The address of a postal code, right after the number.
    t.steps.push_back(step([=] {
        expect("東京都千代田区千代田");
        typeString(f, u, "100-0001");
        key(f, u, "space");
        key(f, u, "space");
        key(f, u, "Return");
    }));
    //     How a result was written is remembered, for others too.
    t.steps.push_back(step([=] {
        typeString(f, u, "5*60=");
        key(f, u, "space");
    }));
    t.steps.push_back([=, ic = t.ic] {
        const auto *all = ic->inputPanel().candidateList()->toBulk();
        FCITX_ASSERT(all->candidateFromAll(1).text().toString() == "300");
        FCITX_ASSERT(all->candidateFromAll(2).text().toString() == "5*60=300");
        expect("5*60=300");
        all->candidateFromAll(2).select(ic);
        return true;
    });
    t.steps.push_back(step([=] {
        typeString(f, u, "5*70=");
        key(f, u, "space");
    }));
    t.steps.push_back([=, ic = t.ic] {
        const auto *all = ic->inputPanel().candidateList()->toBulk();
        FCITX_ASSERT(all->candidateFromAll(1).text().toString() == "5*70=350");
        FCITX_ASSERT(all->candidateFromAll(2).text().toString() == "350");
        expect("350"); // (and that comes first again)
        all->candidateFromAll(2).select(ic);
        std::ifstream in(std::filesystem::path(getenv("XDG_DATA_HOME")) / "aster" / "forms.tsv");
        const std::string text{std::istreambuf_iterator<char>(in), {}};
        FCITX_ASSERT(text.find("\nresult\t1234\t=\n") != std::string::npos) << text;
        return true;
    });
    // 24. Control+BackSpace takes back the last commit, where the application
    //     tells what is left of the caret.
    t.steps.push_back(step([=, ic = t.ic] {
        auto flags = ic->capabilityFlags();
        ic->setCapabilityFlags(flags | CapabilityFlag::SurroundingText);
        expect("あいう");
        typeString(f, u, "aiu");
        key(f, u, "Return");
        FCITX_ASSERT(!f->call<ITestFrontend::sendKeyEvent>(u, Key("Control+BackSpace"), false))
            << "taken without knowing the text";
        ic->surroundingText().setText("前", 1, 1);
        ic->updateSurroundingText();
        expect("あいう");
        typeString(f, u, "aiu");
        key(f, u, "Return");
        ic->surroundingText().setText("前あいう", 4, 4);
        ic->updateSurroundingText();
        key(f, u, "Control+BackSpace");
        FCITX_ASSERT(ic->inputPanel().clientPreedit().toString() == "あいう" ||
                     ic->inputPanel().preedit().toString() == "あいう");
        FCITX_ASSERT(ic->surroundingText().text() == "前") << ic->surroundingText().text();
        expect("あいうえ");
        typeString(f, u, "e");
        key(f, u, "Return");
        // Chrome says nothing after a commit until the next text is composed.
        FCITX_ASSERT(ic->surroundingText().text() == "前あいうえ") << ic->surroundingText().text();
        FCITX_ASSERT(ic->surroundingText().cursor() == 5);
        // Fcitx repeats what was told last at every key.
        ic->surroundingText().setText("前", 1, 1);
        ic->updateSurroundingText();
        key(f, u, "Control+BackSpace");
        FCITX_ASSERT(ic->surroundingText().text() == "前") << ic->surroundingText().text();
        expect("あいうえ");
        key(f, u, "Return");
        // In the place of a selection.
        ic->surroundingText().setText("前後", 2, 1);
        ic->updateSurroundingText();
        expect("い");
        typeString(f, u, "i");
        key(f, u, "Return");
        FCITX_ASSERT(ic->surroundingText().text() == "前い") << ic->surroundingText().text();
        // A key of the application may have changed it: what it tells counts.
        FCITX_ASSERT(!f->call<ITestFrontend::sendKeyEvent>(u, Key("Left"), false));
        ic->surroundingText().setText("前後", 2, 1);
        ic->updateSurroundingText();
        FCITX_ASSERT(!f->call<ITestFrontend::sendKeyEvent>(u, Key("Control+BackSpace"), false));
        FCITX_ASSERT(ic->surroundingText().text() == "前後") << ic->surroundingText().text();
    }));
    // 24a. The key again takes back the commit before it as well, and both are
    //      converted as one, with what they were as a candidate. An application
    //      that shows itself what is composed has to know that nothing is before
    //      its text is deleted. In a terminal, which tells nothing, BackSpaces do
    //      that.
    enum class App { Plain, Composing, Terminal };
    for (const App kind : {App::Plain, App::Composing, App::Terminal}) {
        const bool terminal = kind == App::Terminal;
        t.steps.push_back(step([=, &t, ic = t.ic] {
            t.given.clear();
            if (kind == App::Composing) {
                ic->setCapabilityFlags(ic->capabilityFlags() | CapabilityFlag::Preedit);
            }
            ic->surroundingText().setText("前", 1, 1);
            ic->updateSurroundingText();
            if (terminal) {
                ic->surroundingText().invalidate();
                ic->setCapabilityFlags(ic->capabilityFlags() | CapabilityFlag::Terminal);
            }
            expect("アイウ");
            typeString(f, u, "aiu");
            key(f, u, "F7");
            key(f, u, "Return");
            expect("えお");
            typeString(f, u, "eo");
            key(f, u, "Return");
            key(f, u, "Control+BackSpace");
        }));
        t.steps.push_back(arrive());
        t.steps.push_back(step([=, &t, ic = t.ic] {
            const auto &panel = ic->inputPanel();
            auto composed = [&] {
                return (kind == App::Composing ? panel.clientPreedit() : panel.preedit())
                    .toString();
            };
            FCITX_ASSERT(composed() == "えお") << composed();
            FCITX_ASSERT(terminal ? t.given == "BackSpace BackSpace "
                                  : ic->surroundingText().text() == "前アイウ")
                << t.given << ic->surroundingText().text();
            key(f, u, "Control+BackSpace");
            FCITX_ASSERT(kind != App::Composing ||
                         (composed().empty() && ic->surroundingText().text() == "前アイウ"))
                << composed() << "|" << ic->surroundingText().text();
        }));
        t.steps.push_back(arrive());
        t.steps.push_back([=, &t, ic = t.ic, tries = std::make_shared<int>(0)] {
            const auto list = ic->inputPanel().candidateList();
            if (!list || ic->inputPanel().auxUp().toString().find("あいうえお") != 0) {
                FCITX_ASSERT(++*tries < 4000) << "no conversion of both";
                return false;
            }
            FCITX_ASSERT(terminal ? t.given == "BackSpace BackSpace BackSpace BackSpace BackSpace "
                                  : ic->surroundingText().text() == "前")
                << t.given << ic->surroundingText().text();
            FCITX_ASSERT(list->size() > 1);
            const bool first = list->candidate(0).text().toString() == "アイウえお";
            FCITX_ASSERT(first ||
                         list->candidate(1).text().toString().find("アイウえお") == 0)
                << list->candidate(1).text().toString();
            expect("アイウえお");
            key(f, u, first ? "1" : "2");
            // What went to the application since is right of it.
            f->call<ITestFrontend::sendKeyEvent>(u, Key("Left"), false);
            if (terminal) {
                FCITX_ASSERT(
                    !f->call<ITestFrontend::sendKeyEvent>(u, Key("Control+BackSpace"), false));
            }
            ic->setCapabilityFlags(ic->capabilityFlags()
                                       .unset(CapabilityFlag::Terminal)
                                       .unset(CapabilityFlag::Preedit));
            return true;
        });
    }
    // 24b. No key of a command at the beginning of a message is taken in a terminal: it is
    //      typed as it is, and may be completed there.
    t.steps.push_back(step([=, ic = t.ic] {
        auto taken = [&](const char *name) {
            return f->call<ITestFrontend::sendKeyEvent>(u, Key(name), false);
        };
        ic->surroundingText().invalidate();
        ic->setCapabilityFlags(ic->capabilityFlags() | CapabilityFlag::Terminal);
        FCITX_ASSERT(!taken("Return"));
        for (const char *name : {"slash", "c", "l", "BackSpace", "space"}) {
            FCITX_ASSERT(!taken(name)) << name;
        }
        FCITX_ASSERT(taken("a"));
        expect("あ");
        key(f, u, "Return"); // (first it is asked whether that is English)
        return true;
    }));
    t.steps.push_back([ic = t.ic] { return ic->inputPanel().empty(); });
    t.steps.push_back(step([=, ic = t.ic] {
        auto taken = [&](const char *name) {
            return f->call<ITestFrontend::sendKeyEvent>(u, Key(name), false);
        };
        FCITX_ASSERT(!taken("at") && !taken("a") && !taken("space") && !taken("Return"));
        RawConfig config;
        config.setValueByPath("CommandApps", "none");
        aster->setConfig(config);
        FCITX_ASSERT(taken("slash"));
        key(f, u, "Escape");
        config.setValueByPath("CommandApps", "terminal");
        aster->setConfig(config);
        ic->setCapabilityFlags(ic->capabilityFlags().unset(CapabilityFlag::Terminal));
    }));
    // 25. 変換 converts the selected text again.
    t.steps.push_back(step([=, ic = t.ic] {
        ic->surroundingText().setText("前に嘔吐した", 2, 4); // selected from right to left
        ic->updateSurroundingText();
        key(f, u, "Henkan_Mode");
    }));
    t.steps.push_back([=, ic = t.ic, tries = std::make_shared<int>(0)] {
        if (ic->inputPanel().auxUp().toString().find("おうと") == std::string::npos) {
            FCITX_ASSERT(++*tries < 4000) << "no reconversion";
            return false;
        }
        FCITX_ASSERT(ic->surroundingText().text() == "前にした") << ic->surroundingText().text();
        expect("嘔吐"); // Escape: as it was
        key(f, u, "Escape");
        ic->surroundingText().invalidate();
        return true;
    });
    // 25a. With nothing selected Alt+; and 変換 convert what is left of the
    //      caret. A key that turns the input method on (which Fcitx leaves to it
    //      while it is on) does not.
    for (const char *with : {"Alt+semicolon", "Henkan_Mode"}) {
        const bool alt = with[0] == 'A';
        t.steps.push_back(step([=, &t, ic = t.ic] {
            ic->surroundingText().setText("前。嘔吐。後", 4, 4);
            ic->updateSurroundingText();
            t.controls = 0;
            FCITX_ASSERT(!f->call<ITestFrontend::sendKeyEvent>(u, Key("Super+semicolon"), false));
            RawConfig keys;
            keys.setValueByPath("Hotkey/ActivateKeys/0", with);
            instance->globalConfig().load(keys, true);
            FCITX_ASSERT(instance->globalConfig().activateKeys().size() == 1);
            FCITX_ASSERT(!f->call<ITestFrontend::sendKeyEvent>(u, Key(with), false));
            RawConfig none;
            none.setValueByPath("Hotkey/ActivateKeys/0", "Hangul_Hanja");
            instance->globalConfig().load(none, true);
            FCITX_ASSERT(t.controls == 0);
            if (alt) {
                altKey(f, u, "semicolon");
            } else {
                key(f, u, with);
            }
            // (The application is not to open its menu for Alt alone.)
            FCITX_ASSERT(t.controls == (alt ? 1 : 0)) << t.controls;
        }));
        t.steps.push_back([=, ic = t.ic, tries = std::make_shared<int>(0)] {
            if (ic->inputPanel().auxUp().toString().find("おうと") == std::string::npos) {
                FCITX_ASSERT(++*tries < 4000) << "no reconversion with " << with;
                return false;
            }
            FCITX_ASSERT(ic->surroundingText().text() == "前。。後") << ic->surroundingText().text();
            expect("嘔吐"); // Escape: as it was
            key(f, u, "Escape");
            FCITX_ASSERT(ic->surroundingText().text() == "前。嘔吐。後")
                << ic->surroundingText().text();
            ic->surroundingText().invalidate();
            return true;
        });
    }
    // 25a. Alt pressed while a conversion runs is not passed on when it is done.
    t.steps.push_back(step([=, &t] {
        t.alts = 0;
        expect("電車");
        typeString(f, u, "densha");
        key(f, u, "space");
        key(f, u, "Return");
        f->call<ITestFrontend::sendKeyEvent>(u, Key("Alt_L"), false);
        f->call<ITestFrontend::sendKeyEvent>(u, Key("Alt+Alt_L"), true);
    }));
    t.steps.push_back(step([&t] { FCITX_ASSERT(t.alts == 0) << t.alts; }));
    // 25a'. The application tells of a caret, but 重要な is selected there: it
    //       stays. (Left takes the selection away, and moves no caret.)
    t.steps.push_back(step([=, &t, ic = t.ic] {
        ic->surroundingText().setText("前。これは重要な話。後", 5, 5);
        ic->updateSurroundingText();
        t.hidden = 3;
        t.arrows = 0;
        altKey(f, u, "semicolon");
    }));
    t.steps.push_back([=, &t, ic = t.ic, tries = std::make_shared<int>(0)] {
        if (t.arrows < 2) { // (and back, in case that it did not tell)
            FCITX_ASSERT(++*tries < 4000) << "no arrow key: " << t.arrows;
            return false;
        }
        FCITX_ASSERT(ic->surroundingText().text() == "前。これは重要な話。後");
        FCITX_ASSERT(ic->inputPanel().preedit().toString().empty());
        // What is typed next is typed as ever.
        ic->surroundingText().invalidate();
        expect("あい");
        typeString(f, u, "ai");
        key(f, u, "Return");
        return true;
    });
    // 25a''. LibreOffice tells what is composed as a part of its text. That is
    //        no context of its own conversion (for which it stays がっこう).
    auto tell = [ic = t.ic] {
        const std::string composed = ic->inputPanel().preedit().toString();
        const auto caret = static_cast<unsigned int>(utf8::length(composed));
        ic->surroundingText().setText(composed, caret, caret);
        ic->updateSurroundingText();
    };
    t.steps.push_back(arrive());
    t.steps.push_back(step([=, ic = t.ic] {
        ic->setCapabilityFlags(ic->capabilityFlags() | CapabilityFlag::Preedit);
        tell();
        for (const char c : std::string("gakkou")) {
            typeString(f, u, std::string(1, c));
            tell();
        }
        key(f, u, "space");
    }));
    t.steps.push_back([=, ic = t.ic, tries = std::make_shared<int>(0)] {
        const auto list = ic->inputPanel().candidateList();
        if (!list || ic->inputPanel().auxUp().toString().find("がっこう") != 0) {
            FCITX_ASSERT(++*tries < 4000) << "no conversion";
            return false;
        }
        FCITX_ASSERT(list->candidate(0).text().toString() == "学校")
            << list->candidate(0).text().toString();
        tell();
        // Committed as it was, which it tells in the same way.
        expect("学校");
        key(f, u, "Return");
        FCITX_ASSERT(ic->surroundingText().text() == "学校") << ic->surroundingText().text();
        ic->updateSurroundingText();
        key(f, u, "Control+BackSpace");
        FCITX_ASSERT(ic->surroundingText().text().empty()) << ic->surroundingText().text();
        key(f, u, "Escape");
        key(f, u, "Escape");
        FCITX_ASSERT(ic->inputPanel().preedit().toString().empty());
        ic->surroundingText().invalidate();
        ic->setCapabilityFlags(ic->capabilityFlags().unset(CapabilityFlag::Preedit));
        return true;
    });
    // 25b. Alt+; with a word selected: other words for it, before what it means.
    t.steps.push_back(step([=, ic = t.ic] {
        ic->surroundingText().setText("前。重要な点。後", 5, 2);
        ic->updateSurroundingText();
        altKey(f, u, "semicolon");
        const auto list = ic->inputPanel().candidateList();
        FCITX_ASSERT(list && list->size() > 3 &&
                     list->candidate(list->size() - 4).text().toString().find("言い換え") == 0);
        key(f, u, std::to_string(list->size() - 3).c_str());
        FCITX_ASSERT(ic->inputPanel().auxUp().toString() == "「重要な」の言い換え")
            << ic->inputPanel().auxUp().toString();
        FCITX_ASSERT(ic->inputPanel().candidateList()->size() == 2);
        expect("大切な");
        key(f, u, "1");
        FCITX_ASSERT(ic->surroundingText().text() == "前。重要な点。後"); // (not yet)
    }));
    t.steps.push_back(has("前。大切な点。後"));
    // ... Control+BackSpace puts it back.
    t.steps.push_back(step([=, ic = t.ic] {
        expect("重要な");
        key(f, u, "Control+BackSpace");
        FCITX_ASSERT(ic->surroundingText().text() == "前。重要な点。後")
            << ic->surroundingText().text();
        ic->surroundingText().invalidate();
    }));
    // 25c. Control+Shift+H looks at the selected text again. (The dictionary here
    //      is too small to find anything: the text stays.)
    t.steps.push_back(step([=, ic = t.ic] {
        ic->surroundingText().setText("前。明日は雨の確立が高い。後", 13, 2);
        ic->updateSurroundingText();
        key(f, u, "Control+Shift+H");
        FCITX_ASSERT(ic->inputPanel().auxUp().toString().find("見直しています") == 0)
            << ic->inputPanel().auxUp().toString();
    }));
    t.steps.push_back([=, ic = t.ic, tries = std::make_shared<int>(0)] {
        if (ic->inputPanel().auxUp().toString().find("見直しています") == 0) {
            FCITX_ASSERT(++*tries < 4000) << "still looking";
            return false;
        }
        FCITX_ASSERT(ic->surroundingText().text() == "前。明日は雨の確立が高い。後");
        ic->surroundingText().invalidate();
        return true;
    });
    // 25d. A language model on this computer (here only something in the place of
    //      one) rewrites what is selected: that is shown, and Return takes it.
    auto model = std::make_shared<std::unique_ptr<aster::TestServer>>();
    static const char *const kRewritten = "検討した。\n2\n3\n4\n5\n6\n7\n8\n9\n10\n11";
    const auto assistant = [aster](const std::string &url) {
        RawConfig config;
        config.setValueByPath("AssistantUrl", url);
        aster->setConfig(config);
    };
    t.steps.push_back(step([=, ic = t.ic] {
        *model = std::make_unique<aster::TestServer>([](const aster::TestServer::Request &) {
            return aster::TestServer::Reply{200,
                                            "{\"data\":[{\"id\":\"m\"}],\"choices\":[{\"message\":{\"content\":\"" +
                                                stringutils::replaceAll(kRewritten, "\n", "\\n") + "\"}}]}",
                                            ""};
        });
        assistant((*model)->address());
        ic->surroundingText().setText("前。検当した。後", 7, 2);
        ic->updateSurroundingText();
        altKey(f, u, "semicolon");
        const auto list = ic->inputPanel().candidateList();
        FCITX_ASSERT(list && list->size() > 3 &&
                     list->candidate(list->size() - 4).text().toString() == "LLM で書き換える");
        key(f, u, "Up");
        key(f, u, "Up");
        key(f, u, "Up");
        key(f, u, "Up");
        key(f, u, "Return");
        FCITX_ASSERT(ic->inputPanel().candidateList()->size() == 5 &&
                     ic->inputPanel().candidateList()->candidate(0).text().toString() == "誤字を直す");
        key(f, u, "1");
        FCITX_ASSERT(ic->inputPanel().auxUp().toString().find("LLM が書き換えています") == 0)
            << ic->inputPanel().auxUp().toString();
    }));
    t.steps.push_back([=, ic = t.ic, tries = std::make_shared<int>(0)] {
        if (ic->inputPanel().auxUp().toString().find("LLM が書き換えています") == 0) {
            FCITX_ASSERT(++*tries < 4000) << "no answer";
            return false;
        }
        const auto list = ic->inputPanel().candidateList();
        FCITX_ASSERT(list && list->candidate(0).text().toString() == "検討した。")
            << ic->inputPanel().auxUp().toString();
        for (int i = 0; i < list->size(); ++i) { // (what shows them asks for the labels)
            FCITX_ASSERT(list->label(i).toString().empty());
        }
        FCITX_ASSERT(ic->surroundingText().text() == "前。検当した。後"); // (not yet)
        expect(kRewritten);
        key(f, u, "Return");
        return true;
    });
    t.steps.push_back(has("前。検討した。\n2\n3\n4\n5\n6\n7\n8\n9\n10\n11後"));
    //      Not without the setting, nor with an address of another computer.
    t.steps.push_back(step([=, ic = t.ic] {
        // (Other texts than before: that one would be taken for one told late.)
        for (const auto &[url, text] : {std::pair("", "前。検討する。後"),
                                        std::pair("http://example.com", "前。検算する。後")}) {
            assistant(url);
            ic->surroundingText().setText(text, 7, 2);
            ic->updateSurroundingText();
            altKey(f, u, "semicolon");
            const auto list = ic->inputPanel().candidateList();
            for (int i = 0; list && i < list->size(); ++i) {
                FCITX_ASSERT(list->candidate(i).text().toString().find("LLM") == std::string::npos) << url;
            }
            key(f, u, "Escape");
        }
        assistant("");
        ic->surroundingText().invalidate();
        model->reset();
    }));
    // 26. An application to start in with the input method off; the user can
    //     still turn it on.
    t.steps.push_back(step([=, ic = t.ic] {
        RawConfig config;
        config.setValueByPath("OffApps", "offapp");
        instance->addonManager().addon("aster", true)->setConfig(config);
        // New fields start with the input method on.
        RawConfig global;
        instance->globalConfig().save(global);
        global.setValueByPath("Behavior/ActiveByDefault", "True");
        instance->globalConfig().load(global, true);
        ic->focusOut();
        auto *on = instance->inputContextManager().findByUUID(
            f->call<ITestFrontend::createInputContext>("onapp"));
        on->focusIn();
        FCITX_ASSERT(instance->inputMethod(on) == "aster") << instance->inputMethod(on);
        on->focusOut();
        auto *other = instance->inputContextManager().findByUUID(
            f->call<ITestFrontend::createInputContext>("offapp"));
        other->focusIn();
    }));
    t.steps.push_back(step([=, ic = t.ic] {
        auto *other = instance->lastFocusedInputContext();
        FCITX_ASSERT(other && other->program() == "offapp");
        FCITX_ASSERT(instance->inputMethod(other) == "testim") << instance->inputMethod(other);
        instance->activate();
        FCITX_ASSERT(instance->inputMethod(other) == "aster");
        other->focusOut();
        other->focusIn();
    }));
    t.steps.push_back(step([=, ic = t.ic] {
        auto *other = instance->lastFocusedInputContext();
        FCITX_ASSERT(instance->inputMethod(other) == "aster") << "turned off again";
        other->focusOut();
        ic->focusIn();
        instance->setCurrentInputMethod(ic, "aster", false);
        FCITX_ASSERT(instance->inputMethod(ic) == "aster");
    }));
    // 26b. A field for a mail address starts off; it is on again in the next one, which may be
    //      the same input context.
    const auto email = fcitx::CapabilityFlag::Email;
    t.steps.push_back(step([=, ic = t.ic] {
        ic->setCapabilityFlags(ic->capabilityFlags() | email);
    }));
    t.steps.push_back(step([=, ic = t.ic] {
        FCITX_ASSERT(instance->inputMethod(ic) == "testim") << instance->inputMethod(ic);
        ic->setCapabilityFlags(ic->capabilityFlags().unset(email));
    }));
    t.steps.push_back(step([=, ic = t.ic] {
        FCITX_ASSERT(instance->inputMethod(ic) == "aster") << instance->inputMethod(ic);
        ic->setCapabilityFlags(ic->capabilityFlags() | email);
    }));
    t.steps.push_back(step([=, ic = t.ic] {
        instance->activate(); // (the user wants it there)
        ic->focusOut();
        ic->focusIn();
    }));
    t.steps.push_back(step([=, ic = t.ic] {
        FCITX_ASSERT(instance->inputMethod(ic) == "aster") << "turned off again";
        ic->setCapabilityFlags(ic->capabilityFlags().unset(email));
    }));
    t.steps.push_back(step([=, ic = t.ic] {
        FCITX_ASSERT(instance->inputMethod(ic) == "aster");
    }));
    // 26c. Where the fields of a program share whether it is on, those of another one have nothing
    //      to do with it: neither does it go on there, nor is it forgotten.
    auto share = [instance](const char *how, fcitx::PropertyPropagatePolicy policy) {
        RawConfig global;
        instance->globalConfig().save(global);
        global.setValueByPath("Behavior/ShareInputState", how);
        instance->globalConfig().load(global, true);
        instance->inputContextManager().setPropertyPropagatePolicy(policy);
    };
    t.steps.push_back(step([=, ic = t.ic] {
        share("Program", fcitx::PropertyPropagatePolicy::Program);
        ic->setCapabilityFlags(ic->capabilityFlags() | email);
    }));
    t.steps.push_back(step([=, ic = t.ic] {
        FCITX_ASSERT(instance->inputMethod(ic) == "testim") << instance->inputMethod(ic);
        ic->focusOut();
        auto *other = instance->inputContextManager().findByUUID(
            f->call<ITestFrontend::createInputContext>("plainapp"));
        other->focusIn();
        instance->deactivate(); // (the user has it off there)
        other->focusOut();
        other->focusIn();
    }));
    t.steps.push_back(step([=, ic = t.ic] {
        auto *other = instance->lastFocusedInputContext();
        FCITX_ASSERT(other && other->program() == "plainapp");
        FCITX_ASSERT(instance->inputMethod(other) == "testim") << "turned on in another program";
        other->focusOut();
        ic->focusIn();
        ic->setCapabilityFlags(ic->capabilityFlags().unset(email));
    }));
    t.steps.push_back(step([=, ic = t.ic] {
        FCITX_ASSERT(instance->inputMethod(ic) == "aster") << "not turned on again";
        share("No", fcitx::PropertyPropagatePolicy::No);
    }));
    // 27. Escape with nothing composed turns the input method off there, and
    //     still goes to the application; also when it was typed ahead, and with
    //     it what was typed after it.
    t.steps.push_back(step([=, ic = t.ic] {
        RawConfig config;
        config.setValueByPath("EscapeOffApps", "vimapp");
        instance->addonManager().addon("aster", true)->setConfig(config);
        FCITX_ASSERT(!f->call<ITestFrontend::sendKeyEvent>(u, Key("Escape"), false));
        ic->focusOut();
        auto *vim = instance->inputContextManager().findByUUID(
            f->call<ITestFrontend::createInputContext>("vimapp"));
        vim->focusIn();
        FCITX_ASSERT(instance->inputMethod(vim) == "aster") << instance->inputMethod(vim);
        typeString(f, vim->uuid(), "a");
        key(f, vim->uuid(), "Escape"); // nothing is typed any more
    }));
    t.steps.push_back(step([=] {
        auto *vim = instance->lastFocusedInputContext();
        FCITX_ASSERT(vim && vim->program() == "vimapp");
        FCITX_ASSERT(instance->inputMethod(vim) == "aster") << instance->inputMethod(vim);
        FCITX_ASSERT(
            !f->call<ITestFrontend::sendKeyEvent>(vim->uuid(), Key("Control+bracketleft"), false));
    }));
    t.steps.push_back(step([=, &t] {
        auto *vim = instance->lastFocusedInputContext();
        FCITX_ASSERT(instance->inputMethod(vim) == "testim") << instance->inputMethod(vim);
        instance->activate();
        expect("日本語");
        typeString(f, vim->uuid(), "nihongo");
        key(f, vim->uuid(), "space");
        key(f, vim->uuid(), "Return");
        key(f, vim->uuid(), "Escape");
        typeString(f, vim->uuid(), "dw");
        t.given.clear();
    }));
    t.steps.push_back([=, &t, tries = std::make_shared<int>(0)] {
        auto *vim = instance->lastFocusedInputContext();
        if (instance->inputMethod(vim) != "testim") {
            FCITX_ASSERT(++*tries < 4000) << "still on after Escape";
            return false;
        }
        FCITX_ASSERT(t.given == "Escape d w ") << t.given;
        return true;
    });
    // (Where it is not listed, Escape did nothing.)
    t.steps.push_back(step([=, ic = t.ic] {
        instance->lastFocusedInputContext()->focusOut();
        ic->focusIn();
        FCITX_ASSERT(instance->inputMethod(ic) == "aster") << instance->inputMethod(ic);
    }));
    // (The settings are in Japanese in fcitx5-configtool, choices and all.)
    t.steps.push_back(step([=] {
        RawConfig all;
        aster->getConfig()->dumpDescription(all);
        int options = 0;
        for (const auto &type : all.subItems()) {
            for (const auto &name : all.get(type)->subItems()) {
                const auto *text = all.valueByPath(type + "/" + name + "/Description");
                FCITX_ASSERT(text && std::any_of(text->begin(), text->end(), [](char c) {
                                 return static_cast<unsigned char>(c) >= 0x80;
                             }))
                    << name;
                ++options;
            }
        }
        FCITX_ASSERT(options > 80) << options;
        const auto *choice = all.valueByPath("AsterConfig/AlnumWidth/EnumI18n/1");
        const auto *saved = all.valueByPath("AsterConfig/AlnumWidth/Enum/1");
        FCITX_ASSERT(choice && *choice == "半角にそろえる" && saved && *saved == "half");
        // (The settings windows have the same ones, from a table.)
        const auto own = all.get("AsterConfig")->subItems();
        size_t shared = 0;
        for (const auto &field : ::aster::settingFields()) {
            const std::string at = std::string("AsterConfig/") + field.key + "/";
            auto of = [&](const std::string &name) {
                const auto *text = all.valueByPath(at + name);
                return text ? *text : std::string();
            };
            FCITX_ASSERT(std::find(own.begin(), own.end(), field.key) != own.end()) << field.key;
            const std::string fallback = field.fallback;
            FCITX_ASSERT(of("DefaultValue") == (of("Type") != "Boolean" ? fallback
                                                : fallback == "true"    ? "True"
                                                                        : "False"))
                << field.key << " " << of("DefaultValue");
            if (field.kind == ::aster::SettingKind::Number) {
                FCITX_ASSERT(of("IntMin") == std::to_string(field.min) &&
                             of("IntMax") == std::to_string(field.max))
                    << field.key;
            }
            if (field.kind == ::aster::SettingKind::Choice) {
                const auto choices = ::aster::choicesOf(field);
                for (size_t i = 0; i < choices.size(); ++i) {
                    FCITX_ASSERT(of("Enum/" + std::to_string(i)) == choices[i].value) << field.key;
                }
                FCITX_ASSERT(of("Enum/" + std::to_string(choices.size())).empty()) << field.key;
            }
            ++shared;
        }
        FCITX_ASSERT(shared + 1 == own.size()) << shared << " " << own.size(); // (Keys)
    }));
    // 27. Kana input goes by the key, not by what the layout makes of it, and
    //     a romaji table of the user's.
    t.steps.push_back(step([=, ic = t.ic] {
        ic->focusIn();
        instance->activate();
        RawConfig config;
        config.setValueByPath("KanaInput", "True");
        aster->setConfig(config);
        expect("がろ");
        for (const auto &k : {Key(FcitxKey_t, KeyStates(), 28), Key(FcitxKey_at, KeyStates(), 34),
                              Key(FcitxKey_backslash, KeyStates(), 97)}) {
            FCITX_ASSERT(f->call<ITestFrontend::sendKeyEvent>(u, k, false));
        }
        key(f, u, "Return");
        // With Shift: the small kana, also where the layout has a symbol.
        expect("ぁぃを");
        for (const auto &k : {Key(FcitxKey_numbersign, KeyState::Shift, 12),
                              Key(FcitxKey_E, KeyState::Shift, 26),
                              Key(FcitxKey_parenright, KeyState::Shift, 19)}) {
            FCITX_ASSERT(f->call<ITestFrontend::sendKeyEvent>(u, k, false));
        }
        key(f, u, "Return");
        config.setValueByPath("KanaInput", "False");
        config.setValueByPath("RomajiTable", "~/aster/my-table.tsv");
        aster->setConfig(config);
        expect("かい");
        typeString(f, u, "kq");
        key(f, u, "Return");
        // That of the settings window, and once more after it was changed there.
        const auto own = std::filesystem::path(getenv("XDG_DATA_HOME")) / "aster" / "romaji.tsv";
        std::ofstream(own) << "# base: standard\nkq\tかう\n";
        config.setValueByPath("RomajiTable", "romaji.tsv");
        aster->setConfig(config);
        expect("かうっか");
        typeString(f, u, "kqkka");
        key(f, u, "Return");
        std::ofstream(own) << "# base: standard\nkq\tかく\n";
        aster->setConfig(config); // (reads the table again, as reloadConfig does)
        expect("かくっか");
        typeString(f, u, "kqkka");
        key(f, u, "Return");
        config.setValueByPath("RomajiTable", "");
        aster->setConfig(config);
        // Punctuation as the user sets it.
        config.setValueByPath("Punctuation", "，．");
        config.setValueByPath("HalfWidthSymbols", "True");
        aster->setConfig(config);
        expect("はい，え．?");
        typeString(f, u, "hai,e.?");
        key(f, u, "Return");
        config.setValueByPath("Punctuation", "、。");
        config.setValueByPath("HalfWidthSymbols", "False");
        aster->setConfig(config);
    }));
    // Brackets are closed, and digits are written alike. The caret gets between them
    // with an arrow key: what is typed right after them waits for that.
    t.steps.push_back(step([=, ic = t.ic] {
        RawConfig config;
        config.setValueByPath("AutoCloseBrackets", "True");
        config.setValueByPath("AlnumWidth", "full");
        aster->setConfig(config);
        expect("「」");
        key(f, u, "bracketleft");
        typeString(f, u, "12");
        ic->reset(); // (GTK 3, as the caret moves)
        key(f, u, "Return");
        FCITX_ASSERT(ic->inputPanel().preedit().empty());
        expect("１２");
    }));
    t.steps.push_back(arrive());
    t.steps.push_back(step([=, ic = t.ic] {
        RawConfig config;
        config.setValueByPath("AlnumWidth", "keep");
        aster->setConfig(config);
        // A formula takes its bracket back from an application that tells.
        auto flags = ic->capabilityFlags();
        ic->setCapabilityFlags(flags | CapabilityFlag::SurroundingText);
        ic->surroundingText().setText("前後", 1, 1);
        ic->updateSurroundingText();
        expect("()");
        typeString(f, u, "(1+2)*2=");
        key(f, u, "space");
    }));
    t.steps.push_back(arrive());
    t.steps.push_back(step([=, ic = t.ic] {
        FCITX_ASSERT(ic->surroundingText().text() == "前後") << ic->surroundingText().text();
        expect("6");
        key(f, u, "space");
        key(f, u, "Return");
        ic->surroundingText().invalidate();
        // Another does not: the value goes between the brackets.
        expect("()");
        typeString(f, u, "(1+2)*3=");
        key(f, u, "space");
    }));
    t.steps.push_back(arrive());
    t.steps.push_back(step([=, ic = t.ic] {
        expect("9");
        key(f, u, "space");
        key(f, u, "Return");
        // More is typed after a closing bracket: the one that is there goes.
        ic->surroundingText().setText("前後", 1, 1);
        ic->updateSurroundingText();
        expect("「」");
        key(f, u, "bracketleft");
    }));
    t.steps.push_back(arrive());
    t.steps.push_back(step([=, ic = t.ic] {
        typeString(f, u, "a]i");
        FCITX_ASSERT(ic->surroundingText().text() == "前「」後") << ic->surroundingText().text();
        expect("あ」い");
        key(f, u, "Return");
    }));
    t.steps.push_back(arrive());
    t.steps.push_back(step([=, ic = t.ic] {
        FCITX_ASSERT(ic->inputPanel().preedit().empty());
        FCITX_ASSERT(ic->surroundingText().text() == "前「あ」い後") << ic->surroundingText().text();
        // A part of what is converted goes over the bracket. The rest is composed
        // once the caret is there.
        ic->surroundingText().setText("「」", 1, 1);
        ic->updateSurroundingText();
        typeString(f, u, "a]i");
        key(f, u, "space");
    }));
    t.steps.push_back(step([=] { key(f, u, "Shift+Left"); }));
    t.steps.push_back(step([=, ic = t.ic] {
        const std::string chosen = ic->inputPanel().candidateList()->candidate(0).text().toString();
        FCITX_ASSERT(chosen.size() > 3 && chosen.ends_with("」")) << chosen;
        const std::string composed = ic->inputPanel().preedit().toString();
        expect(chosen.substr(0, chosen.size() - 3).c_str());
        key(f, u, "Return");
        FCITX_ASSERT(ic->inputPanel().preedit().toString() == composed);
    }));
    t.steps.push_back(arrive());
    t.steps.push_back(step([=, ic = t.ic] {
        FCITX_ASSERT(ic->inputPanel().preedit().toString().size() == 3)
            << ic->inputPanel().preedit().toString();
        key(f, u, "Escape");
        key(f, u, "Escape");
        ic->surroundingText().invalidate();
        RawConfig config;
        config.setValueByPath("AutoCloseBrackets", "False");
        aster->setConfig(config);
    }));
    // 28. Thumb-shift input: a kana alone, one with a thumb key after it, one
    //     before, and the thumb key alone (変換) converts.
    t.steps.push_back(step([=] {
        RawConfig config;
        config.setValueByPath("ThumbShift", "True");
        aster->setConfig(config);
        auto press = [=](KeySym sym, int code, bool release) {
            return f->call<ITestFrontend::sendKeyEvent>(u, Key(sym, KeyStates(), code), release);
        };
        expect("はみば");
        FCITX_ASSERT(press(FcitxKey_h, 43, false));
        press(FcitxKey_h, 43, true);
        FCITX_ASSERT(press(FcitxKey_h, 43, false));
        FCITX_ASSERT(press(FcitxKey_Henkan, 100, false));
        press(FcitxKey_h, 43, true);
        FCITX_ASSERT(press(FcitxKey_Henkan, 100, true));
        FCITX_ASSERT(press(FcitxKey_Muhenkan, 102, false));
        FCITX_ASSERT(press(FcitxKey_h, 43, false));
        press(FcitxKey_h, 43, true);
        FCITX_ASSERT(press(FcitxKey_Muhenkan, 102, true));
        key(f, u, "Return");
        config.setValueByPath("ThumbShift", "False");
        aster->setConfig(config);
    }));
    // 29. A phrase with a line break.
    t.steps.push_back(step([=] {
        expect("一行目\n二行目");
        typeString(f, u, "teikeibunn");
        key(f, u, "space");
        key(f, u, "Return");
    }));
    // 30. What was just committed goes to the user dictionary, and the folder
    //     for other devices gets it.
    t.steps.push_back(step([=] {
        expect("ズンダモチ");
        typeString(f, u, "zundamoti");
        key(f, u, "F7");
        key(f, u, "Return");
        key(f, u, "Control+Shift+D");
        key(f, u, "Control+Shift+D"); // again: to change it
        RawConfig config;
        config.setValueByPath("SyncFolder", "~/shared");
        std::filesystem::create_directories(std::string(std::getenv("HOME")) + "/shared");
        aster->setConfig(config);
    }));
    t.steps.push_back([=] {
        const std::string home = std::getenv("HOME");
        auto contains = [](const std::filesystem::path &path, const std::string &text) {
            std::ifstream in(path);
            const std::string all((std::istreambuf_iterator<char>(in)), {});
            return all.find(text) != std::string::npos;
        };
        FCITX_ASSERT(contains(home + "/aster/user-dictionary.tsv", "ずんだもち\tズンダモチ"));
        if (!contains(home + "/edited", "--edit-word ずんだもち\tズンダモチ\n")) {
            return false;
        }
        for (const auto &file : std::filesystem::directory_iterator(home + "/shared")) {
            if (contains(file.path(), "word\tずんだもち\tズンダモチ")) {
                RawConfig config;
                config.setValueByPath("SyncFolder", "");
                aster->setConfig(config);
                return true;
            }
        }
        return false;
    });
    // 31. Keys pass through when nothing is being composed.
    t.steps.push_back(step([=] {
        FCITX_ASSERT(!f->call<ITestFrontend::sendKeyEvent>(u, Key("Return"), false));
    }));
    // 31. What was written there before is offered after a commit: Return is
    //     the application's and takes it away, Tab chooses it.
    t.steps.push_back(step([=] {
        RawConfig config;
        config.setValueByPath("PredictNext", "True");
        config.setValueByPath("CheckHomophones", "True");
        aster->setConfig(config);
        for (const auto &[keys, text] : {std::pair("kiritannpo", "キリタンポ"),
                                         std::pair("nabe", "ナベ"),
                                         std::pair("kiritannpo", "キリタンポ")}) {
            expect(text);
            typeString(f, u, keys);
            key(f, u, "F7");
            key(f, u, "Return");
        }
    }));
    auto offered = [ic = t.ic](const char *first) {
        const auto list = ic->inputPanel().candidateList();
        if (!list || list->empty()) {
            return false;
        }
        FCITX_ASSERT(ic->inputPanel().preedit().empty());
        FCITX_ASSERT(list->candidate(0).text().toString() == first)
            << list->candidate(0).text().toString();
        return true;
    };
    t.steps.push_back([=, ic = t.ic] {
        if (!offered("ナベ")) {
            return false;
        }
        FCITX_ASSERT(!f->call<ITestFrontend::sendKeyEvent>(u, Key("Return"), false));
        FCITX_ASSERT(!ic->inputPanel().candidateList());
        FCITX_ASSERT(!f->call<ITestFrontend::sendKeyEvent>(u, Key("Tab"), false));
        expect("キリタンポ");
        typeString(f, u, "kiritannpo");
        key(f, u, "F7");
        key(f, u, "Return");
        return true;
    });
    t.steps.push_back([=] {
        if (!offered("キリタンポ")) { // written after itself just now
            return false;
        }
        key(f, u, "Tab");
        key(f, u, "Tab");
        expect("ナベ");
        key(f, u, "Return");
        RawConfig config;
        config.setValueByPath("PredictNext", "False");
        config.setValueByPath("CheckHomophones", "False");
        aster->setConfig(config);
        return true;
    });
    // 32. A sentence written twice in two pieces is predicted as a whole.
    //     (The test frontend does not tell what is left of the caret: what
    //     Aster committed is, and a sentence begins after 。.)
    t.steps.push_back(step([=] {
        RawConfig config;
        config.setValueByPath("PredictPhrases", "True");
        aster->setConfig(config);
        expect("。");
        typeString(f, u, ".");
        key(f, u, "Return");
        for (int i = 0; i < 2; ++i) {
            expect("よろしく");
            typeString(f, u, "yorosiku");
            key(f, u, "Return");
            expect("オネガイシマス。");
            typeString(f, u, "onegaisimasu.");
            key(f, u, "F7");
            key(f, u, "Return");
        }
    }));
    t.steps.push_back(step([=] { typeString(f, u, "yorosi"); }));
    auto tries = std::make_shared<int>(0);
    t.steps.push_back([=, ic = t.ic] {
        const auto list = ic->inputPanel().candidateList();
        bool found = false;
        for (int i = 0; list && i < list->size(); ++i) {
            found = found || list->candidate(i).text().toString() == "よろしくオネガイシマス。";
        }
        if (!found && ++*tries < 4000) {
            return false; // (the predictions come a while after)
        }
        FCITX_ASSERT(found) << "the sentence is not predicted";
        key(f, u, "Escape");
        return true;
    });
    // 33. One that Return ends, typed while the last piece was still being
    //     converted: the key is given back to the application.
    for (int i = 0; i < 2; ++i) {
        t.steps.push_back(step([=] {
            expect("。");
            typeString(f, u, ".");
            key(f, u, "Return");
            expect("よろしく");
            typeString(f, u, "yorosiku");
            key(f, u, "Return");
            expect("日本語入力方式");
            typeString(f, u, "nihongonyuuryokuhoushiki");
            key(f, u, "space");
            key(f, u, "Return");
            key(f, u, "Return");
        }));
    }
    t.steps.push_back(step([=] { typeString(f, u, "yorosi"); }));
    t.steps.push_back([=, ic = t.ic, tries = std::make_shared<int>(0)] {
        const auto list = ic->inputPanel().candidateList();
        bool found = false;
        for (int i = 0; list && i < list->size(); ++i) {
            found = found || list->candidate(i).text().toString() == "よろしく日本語入力方式";
        }
        if (!found && ++*tries < 4000) {
            return false;
        }
        FCITX_ASSERT(found) << "the line is not predicted";
        key(f, u, "Escape");
        RawConfig config;
        config.setValueByPath("PredictPhrases", "False");
        config.setValueByPath("Keys/PauseLearning/0", "Control+q");
        config.setValueByPath("Keys/TogglePunctuation/0", "Control+l");
        aster->setConfig(config);
        return true;
    });
    // 34. What is told is there after the key.
    t.steps.push_back(step([=, ic = t.ic] {
        for (const char *told : {"学習停止中", "学習を再開しました"}) {
            key(f, u, "Control+q");
            FCITX_ASSERT(noticeOf(ic->inputPanel()).find(told) == 0) << noticeOf(ic->inputPanel());
        }
        // (And settings that are switched. They are as before once they are set again.)
        for (const char *told : {"句読点: ，．", "句読点: 、。"}) {
            key(f, u, "Control+l");
            FCITX_ASSERT(noticeOf(ic->inputPanel()).find(told) == 0) << noticeOf(ic->inputPanel());
        }
        key(f, u, "Control+l");
        expect("あ，");
        typeString(f, u, "a,");
        key(f, u, "Return");
        RawConfig same;
        same.setValueByPath("PredictPhrases", "False");
        aster->setConfig(same);
        expect("あ、");
        typeString(f, u, "a,");
        key(f, u, "Return");
        expect("ズンダモチ");
        typeString(f, u, "zunndamoti");
        key(f, u, "F7");
        key(f, u, "Return");
        key(f, u, "Control+Shift+D");
        FCITX_ASSERT(noticeOf(ic->inputPanel()).find("ズンダモチ") != std::string::npos)
            << noticeOf(ic->inputPanel());
    }));
    //     Settings of an application's own, also when they change while it runs.
    t.steps.push_back(step([=, ic = t.ic] {
        auto set = [aster](const char *settings) {
            RawConfig config;
            config.setValueByPath("AppSettings", settings);
            aster->setConfig(config);
        };
        auto type = [=](const ICUUID &uuid, const char *committed) {
            expect(committed);
            typeString(f, uuid, "a,.");
            key(f, uuid, "Return");
        };
        set("testapp = Punctuation=，．; ownapp = Punctuation=，。");
        type(u, "あ，．");
        ic->focusOut();
        auto *own = instance->inputContextManager().findByUUID(
            f->call<ITestFrontend::createInputContext>("ownapp"));
        own->focusIn();
        instance->setCurrentInputMethod(own, "aster", false);
        type(own->uuid(), "あ，。");
        set("ownapp = PredictNext=true");
        type(own->uuid(), "あ、。");
        own->focusOut();
        ic->focusIn();
        type(u, "あ、。");
        set("");
    }));
    //     What was committed lately is put in again, also what was typed in another
    //     application; but no password.
    t.steps.push_back(step([=, ic = t.ic] {
        RawConfig config;
        config.setValueByPath("Keys/RecentCommits/0", "Alt+r");
        aster->setConfig(config);
        auto type = [=](const ICUUID &uuid, const char *keys, const char *committed) {
            expect(committed);
            typeString(f, uuid, keys);
            key(f, uuid, "F7");
            key(f, uuid, "Return");
        };
        ic->focusOut();
        auto *own = instance->inputContextManager().findByUUID(
            f->call<ITestFrontend::createInputContext>("ownapp"));
        own->focusIn();
        instance->setCurrentInputMethod(own, "aster", false);
        type(own->uuid(), "zunndamoti", "ズンダモチ");
        // (Nor what goes into a window that keeps no history, where all the rest works.)
        own->setCapabilityFlags(CapabilityFlags{CapabilityFlag::Sensitive, CapabilityFlag::SurroundingText});
        own->surroundingText().setText("前", 1, 1);
        own->updateSurroundingText();
        type(own->uuid(), "himitu", "ヒミツ");
        own->surroundingText().setText("前ヒミツ", 4, 4);
        own->updateSurroundingText();
        key(f, own->uuid(), "Control+BackSpace");
        FCITX_ASSERT(own->surroundingText().text() == "前") << own->surroundingText().text();
        FCITX_ASSERT(own->inputPanel().preedit().toString() == "ヒミツ" ||
                     own->inputPanel().clientPreedit().toString() == "ヒミツ")
            << own->inputPanel().preedit().toString();
        key(f, own->uuid(), "Escape");
        key(f, own->uuid(), "Escape");
        own->setCapabilityFlags(CapabilityFlag::Password);
        FCITX_ASSERT(!f->call<ITestFrontend::sendKeyEvent>(own->uuid(), Key("Alt+r"), false));
        own->focusOut();
        ic->focusIn();
        type(u, "aiueo", "アイウエオ");
        altKey(f, u, "r");
        const auto list = ic->inputPanel().candidateList();
        // (The second may be the whole of what was typed here, in many steps.)
        FCITX_ASSERT(list && list->size() > 3 && list->candidate(0).text().toString() == "アイウエオ");
        const int at = list->candidate(1).text().toString() == "ズンダモチ" ? 1 : 2;
        FCITX_ASSERT(list->candidate(at).text().toString() == "ズンダモチ" &&
                     list->label(at).toString().find(static_cast<char>('1' + at)) == 0)
            << list->candidate(1).text().toString();
        FCITX_ASSERT(ic->inputPanel().auxUp().toString().find("最近の確定（Ctrl+Delete で一覧から消す）") == 0)
            << ic->inputPanel().auxUp().toString();
        expect("ズンダモチ");
        key(f, u, at == 1 ? "2" : "3");
        FCITX_ASSERT(!ic->inputPanel().candidateList());
        config = RawConfig();
        config.setValueByPath("Keys/RecentCommits", "");
        aster->setConfig(config);
        FCITX_ASSERT(!f->call<ITestFrontend::sendKeyEvent>(u, Key("Alt+r"), false));
    }));
    //     What is on the clipboard, without its line break.
    t.steps.push_back(step([=, ic = t.ic] {
        RawConfig config;
        config.setValueByPath("Keys/PasteAs/0", "Alt+r");
        aster->setConfig(config);
        auto *clipboard = instance->addonManager().addon("clipboard", true);
        FCITX_ASSERT(clipboard);
        clipboard->call<IClipboard::setClipboard>("", "二行の\n文章\n");
        altKey(f, u, "r");
        const auto list = ic->inputPanel().candidateList();
        FCITX_ASSERT(list && list->size() > 2 &&
                     list->candidate(1).text().toString().find("改行を取る") == 0);
        expect("二行の文章");
        key(f, u, "2");
        config = RawConfig();
        config.setValueByPath("Keys/PasteAs", "");
        aster->setConfig(config);
        FCITX_ASSERT(!f->call<ITestFrontend::sendKeyEvent>(u, Key("Alt+r"), false));
    }));
    //     What is typed goes in in English, once there is a model for that: by another program,
    //     in the place of aster-cli here, that says the same of all.
    t.steps.push_back(step([=, ic = t.ic] {
        RawConfig config;
        config.setValueByPath("Keys/Translate/0", "Alt+r");
        aster->setConfig(config);
        typeString(f, u, "neko");
        altKey(f, u, "r");
        FCITX_ASSERT(ic->inputPanel().preedit().toString() == "ねこ") << ic->inputPanel().preedit().toString();
        key(f, u, "Escape");
        std::ofstream(std::string(std::getenv("XDG_DATA_HOME")) + "/aster/cat-translate-0.8b.gguf") << "model";
        typeString(f, u, "neko");
        altKey(f, u, "r");
        expect("Hello, you.");
        key(f, u, "Return"); // (waits for it, as does what comes next)
        typeString(f, u, "a");
    }));
    t.steps.push_back([=, ic = t.ic, tries = std::make_shared<int>(0)] {
        FCITX_ASSERT(++*tries < 4000) << ic->inputPanel().preedit().toString()
                                      << ic->inputPanel().auxUp().toString();
        return ic->inputPanel().preedit().toString() == "あ";
    });
    t.steps.push_back(step([=] {
        key(f, u, "Escape");
        std::filesystem::remove(std::string(std::getenv("XDG_DATA_HOME")) + "/aster/cat-translate-0.8b.gguf");
        RawConfig config;
        config.setValueByPath("Keys/Translate", "");
        aster->setConfig(config);
        FCITX_ASSERT(!f->call<ITestFrontend::sendKeyEvent>(u, Key("Alt+r"), false));
    }));
    // 35. Return comes before Fcitx knows what the application told of the last
    //     letter: the commit waits for that, and the next keys wait for it.
    auto app = std::make_shared<std::unique_ptr<WaylandContext>>();
    t.steps.push_back(step([=, &t] {
        *app = std::make_unique<WaylandContext>(instance, *t.dispatcher);
        (*app)->focusIn();
        instance->setCurrentInputMethod(app->get(), "aster", false);
        (*app)->type("n e k o");
    }));
    t.steps.push_back(step([=] {
        (*app)->type("Return a");
        FCITX_ASSERT((*app)->text.empty() && (*app)->lost == 0) << (*app)->text << (*app)->lost;
    }));
    t.steps.push_back([=, tries = std::make_shared<int>(0)] {
        FCITX_ASSERT(++*tries < 4000 && (*app)->lost == 0)
            << (*app)->text << "|" << (*app)->composed << ", lost: " << (*app)->lost;
        return (*app)->text == "ねこ" && (*app)->composed == "あ";
    });
    //     A while later it does not.
    t.steps.push_back(arrive(120000));
    t.steps.push_back(step([=, &t] {
        (*app)->type("Return");
        FCITX_ASSERT((*app)->text == "ねこあ" && (*app)->lost == 0) << (*app)->text;
    }));
    //     Taking back two commits, one after the other: what is composed goes
    //     before the text is deleted, and the application is to know that.
    for (const uint64_t between : {150000, 0}) {
        t.steps.push_back(arrive(150000));
        t.steps.push_back(step([=] {
            (*app)->start("前");
            (*app)->type("n e k o Return i n u Return");
        }));
        t.steps.push_back(arrive(200000));
        t.steps.push_back(step([=] {
            FCITX_ASSERT((*app)->text == "前ねこいぬ" && (*app)->lost == 0)
                << (*app)->text << "|" << (*app)->composed << ", lost: " << (*app)->lost;
            (*app)->press(Key("Control+BackSpace"));
        }));
        t.steps.push_back(arrive(between));
        t.steps.push_back(step([=] { (*app)->press(Key("Control+BackSpace")); }));
        t.steps.push_back(arrive(400000));
        t.steps.push_back(step([=] {
            FCITX_ASSERT((*app)->text == "前" && utf8::length((*app)->composed) >= 2 &&
                         (*app)->lost == 0)
                << (*app)->text << "|" << (*app)->composed << ", lost: " << (*app)->lost;
            (*app)->press(Key("Escape"));
            (*app)->press(Key("Escape"));
            (*app)->press(Key("Escape"));
        }));
    }
    //     A chord is typed when a key of it goes up, and commits what was converted
    //     until just now.
    t.steps.push_back(arrive(150000));
    const auto set = [aster](const std::string &name, bool on) {
        RawConfig config;
        config.setValueByPath(name, on ? "True" : "False");
        aster->setConfig(config);
    };
    t.steps.push_back(step([=] {
        set("ChordInput", true);
        (*app)->start("前");
        for (const auto &[consonant, vowel] : {std::pair("n", "e"), std::pair("k", "o")}) {
            (*app)->press(Key(consonant));
            (*app)->press(Key(vowel));
            (*app)->press(Key(consonant), true);
            (*app)->press(Key(vowel), true);
        }
        (*app)->press(Key("space"));
        (*app)->press(Key("space"), true);
    }));
    t.steps.push_back([=, tries = std::make_shared<int>(0)] {
        FCITX_ASSERT(++*tries < 4000) << (*app)->composed;
        if ((*app)->composed.empty() || (*app)->composed == "ねこ") {
            return false;
        }
        (*app)->press(Key("a"));
        (*app)->press(Key("a"), true);
        return true;
    });
    t.steps.push_back([=, tries = std::make_shared<int>(0)] {
        FCITX_ASSERT(++*tries < 4000 && (*app)->lost == 0)
            << (*app)->text << "|" << (*app)->composed << ", lost: " << (*app)->lost;
        return (*app)->text != "前" && (*app)->composed == "あ";
    });
    t.steps.push_back(step([=] {
        (*app)->press(Key("Escape"));
        set("ChordInput", false);
    }));
    //     The end of a sentence commits it some milliseconds after it was shown
    //     converted, when the server has told that it is no name (main.cpp).
    t.steps.push_back(arrive(150000));
    t.steps.push_back(step([=] {
        set("LiveConversion", true);
        set("CommitOnPeriod", true);
        (*app)->start("前");
        (*app)->type("n i h o n g o d e s u . n e k o");
    }));
    t.steps.push_back([=, tries = std::make_shared<int>(0)] {
        FCITX_ASSERT(++*tries < 4000 && (*app)->lost == 0)
            << (*app)->text << "|" << (*app)->composed << ", lost: " << (*app)->lost;
        return (*app)->text == "前日本語です。" && !(*app)->composed.empty();
    });
    t.steps.push_back(step([=] {
        (*app)->press(Key("Escape"));
        set("CommitOnPeriod", false);
        set("LiveConversion", false);
    }));
    //     The GPU is wanted, and not any more, while Fcitx goes on. There may be none, but
    //     Aster converts either way, and keeps what became of it as long as it is wanted.
    const auto gpuState = [] {
        std::ifstream in(std::filesystem::path(getenv("XDG_DATA_HOME")) / "aster" / "gpu-state.txt");
        std::string kind;
        std::getline(in, kind, '\t');
        return kind;
    };
    for (const bool wanted : {true, false}) {
        t.steps.push_back(arrive(150000));
        t.steps.push_back(step([=] {
            set("UseGpu", wanted);
            FCITX_ASSERT(gpuState().empty()) << gpuState();
            (*app)->start("前");
            (*app)->type("n i h o n g o space");
        }));
        t.steps.push_back([=, tries = std::make_shared<int>(0)] {
            FCITX_ASSERT(++*tries < 8000) << (*app)->composed;
            return (*app)->composed == "日本語";
        });
        t.steps.push_back(step([=] {
            const std::string state = gpuState();
            FCITX_ASSERT(wanted ? state == "gpu" || state == "cpu" : state.empty()) << state;
            (*app)->press(Key("Escape"));
            (*app)->press(Key("Escape"));
            (*app)->press(Key("Escape"));
        }));
    }
    //     So is the language model. Without its file, or with another one in its place, Aster
    //     converts as it does without it.
    for (const int how : {0, 1, 2}) {
        t.steps.push_back(arrive(150000));
        t.steps.push_back(step([=] {
            const auto file = std::filesystem::path(getenv("XDG_DATA_HOME")) / "aster" / ::aster::kLanguageModelFile;
            if (how == 1) {
                std::ofstream(file) << "not a model";
            } else {
                std::filesystem::remove(file);
            }
            set("UseLanguageModel", how < 2);
            (*app)->start("前");
            (*app)->type("n i h o n g o space");
        }));
        t.steps.push_back([=, tries = std::make_shared<int>(0)] {
            FCITX_ASSERT(++*tries < 8000) << (*app)->composed;
            return (*app)->composed == "日本語";
        });
        t.steps.push_back(step([=] {
            (*app)->press(Key("Escape"));
            (*app)->press(Key("Escape"));
            (*app)->press(Key("Escape"));
        }));
    }
    //     A closing bracket that is put behind the caret, and the arrow key for
    //     that, wait until Shift is up, which ( is typed with: along with it, the
    //     key would select the bracket. What is typed until then goes there at
    //     once, and leaves it out.
    const auto same = [](const std::string &text, const std::string &expected) {
        return stringutils::replaceAll(stringutils::replaceAll(text, "（", "("), "）", ")") ==
               expected;
    };
    const Key open(FcitxKey_parenleft, KeyState::Shift, 18);
    const Key close(FcitxKey_parenright, KeyState::Shift, 19);
    const Key letter(FcitxKey_A, KeyState::Shift, 38);
    struct Brackets {
        std::vector<Key> keys;
        std::string before, after, given, composed;
    };
    const Brackets brackets[] = {{{open}, "(", "()", "Left ", "あ"},
                                 {{open, open}, "((", "(())", "Left Left ", "あ"},
                                 {{open, close}, "()", "()", "", "あ"},
                                 {{open, open, close}, "(()", "(())", "Left ", "あ"},
                                 {{open, letter}, "(", "(", "", "Aa"}};
    for (size_t i = 0; i < 2 * std::size(brackets); ++i) {
        const Brackets c = brackets[i / 2];
        const uint64_t between = i % 2 == 0 ? 0 : 30000;
        t.steps.push_back(arrive(150000));
        t.steps.push_back(step([=] {
            set("AutoCloseBrackets", true);
            (*app)->start("");
            (*app)->press(Key(FcitxKey_Shift_L, KeyStates(), 50));
        }));
        for (const Key &key : c.keys) {
            t.steps.push_back(step([=] { (*app)->press(key); }));
            t.steps.push_back(arrive(between));
        }
        t.steps.push_back(arrive(150000));
        t.steps.push_back(step([=] {
            FCITX_ASSERT(same((*app)->text, c.before) && (*app)->given.empty())
                << (*app)->text << " " << (*app)->given;
            (*app)->press(Key(FcitxKey_Shift_L, KeyState::Shift, 50), true);
        }));
        t.steps.push_back(arrive(25000));
        t.steps.push_back(step([=] { (*app)->press(Key("a")); }));
        t.steps.push_back(arrive(200000));
        t.steps.push_back(step([=] {
            FCITX_ASSERT(same((*app)->text, c.after) && (*app)->given == c.given &&
                         (*app)->composed == c.composed && (*app)->lost == 0)
                << (*app)->text << " " << (*app)->given << "|" << (*app)->composed;
            (*app)->press(Key("Escape"));
            set("AutoCloseBrackets", false);
        }));
    }
    //     Two that are gone over, with Shift up for a moment between them. (Fcitx
    //     does not tell before 5.1.22 that it goes down.)
    t.steps.push_back(arrive(150000));
    const auto withShift = [=, &t](const Key &key) {
        t.steps.push_back(step([=] { (*app)->holdShift(true); }));
        t.steps.push_back(arrive(30000));
        t.steps.push_back(step([=] { (*app)->press(key); }));
        t.steps.push_back(arrive(10000));
        t.steps.push_back(
            step([=] { (*app)->press(Key(FcitxKey_Shift_L, KeyState::Shift, 50), true); }));
    };
    t.steps.push_back(step([=] {
        set("AutoCloseBrackets", true);
        (*app)->start("");
    }));
    withShift(open);
    withShift(open);
    t.steps.push_back(arrive(150000));
    t.steps.push_back(step([=] {
        FCITX_ASSERT(same((*app)->text, "(())") && (*app)->given == "Left Left ")
            << (*app)->text << " " << (*app)->given;
    }));
    withShift(close);
    withShift(close);
    t.steps.push_back(arrive(250000));
    t.steps.push_back(step([=] {
        FCITX_ASSERT(same((*app)->text, "(())") && (*app)->given == "Left Left Right Right " &&
                     (*app)->composed.empty() && (*app)->lost == 0)
            << (*app)->text << " " << (*app)->given << "|" << (*app)->composed;
        set("AutoCloseBrackets", false);
    }));
    //     A terminal gets the BackSpaces that take back a commit once Control is
    //     up (Fcitx cannot press a key without it before that), and not before
    //     what they are for.
    for (const bool ahead : {false, true}) {
        t.steps.push_back(step([=] {
            (*app)->becomeTerminal();
            (*app)->given.clear();
            (*app)->type("n e k o Return");
        }));
        t.steps.push_back(arrive(ahead ? 0 : 150000));
        t.steps.push_back(step([=] {
            (*app)->press(Key(FcitxKey_Control_L, KeyStates(), 37));
            (*app)->press(Key(FcitxKey_BackSpace, KeyState::Ctrl, 22));
        }));
        t.steps.push_back(arrive(ahead ? 0 : 100000));
        t.steps.push_back(step([=] {
            FCITX_ASSERT((*app)->given.empty()) << (*app)->given;
            (*app)->press(Key(FcitxKey_Control_L, KeyState::Ctrl, 37), true);
        }));
        t.steps.push_back(arrive(200000));
        t.steps.push_back(step([=] {
            FCITX_ASSERT((*app)->given == "BackSpace BackSpace " && (*app)->composed == "ねこ" &&
                         (*app)->lost == 0)
                << (*app)->given << "|" << (*app)->composed;
            (*app)->text = "ねこあ"; // (they delete)
            (*app)->press(Key("Escape"));
        }));
    }
    //     Twice, one right after the other: Control is down again before it was seen to be up.
    t.steps.push_back(step([=] {
        (*app)->text = "";
        (*app)->given.clear();
        (*app)->type("n e k o Return i n u Return");
    }));
    t.steps.push_back(arrive(150000));
    t.steps.push_back(step([=] {
        for (int i = 0; i < 2; ++i) {
            (*app)->press(Key(FcitxKey_Control_L, KeyStates(), 37));
            (*app)->press(Key(FcitxKey_BackSpace, KeyState::Ctrl, 22));
            (*app)->press(Key(FcitxKey_Control_L, KeyState::Ctrl, 37), true);
        }
    }));
    t.steps.push_back(arrive(300000));
    t.steps.push_back(step([=] {
        FCITX_ASSERT((*app)->given == "BackSpace BackSpace BackSpace BackSpace " && (*app)->lost == 0)
            << (*app)->given << "|" << (*app)->composed;
        (*app)->press(Key("Escape"));
        (*app)->press(Key("Escape"));
    }));
    //     LibreOffice, connected so: a sentence goes with BackSpaces, where the caret is as it was. It
    //     does not tell that it was moved (by a click): something is composed there to be told of.
    for (const bool moved : {false, true}) {
        t.steps.push_back(step([=, &t] {
            *app = std::make_unique<WaylandContext>(instance, *t.dispatcher, "libreoffice-writer");
            (*app)->office = true;
            (*app)->focusIn();
            instance->setCurrentInputMethod(app->get(), "aster", false);
            (*app)->start("前の文。後の文。", 4);
            (*app)->type("a i period F6 Return");
        }));
        t.steps.push_back(arrive(250000));
        t.steps.push_back(step([=] {
            FCITX_ASSERT((*app)->text == "前の文。あい。後の文。") << (*app)->text;
            if (moved) {
                (*app)->moveTo(9);
            }
            (*app)->press(Key(FcitxKey_Control_L, KeyStates(), 37));
            (*app)->press(Key(FcitxKey_BackSpace, KeyState::Ctrl, 22));
            (*app)->press(Key(FcitxKey_Control_L, KeyState::Ctrl, 37), true);
        }));
        t.steps.push_back(arrive(400000));
        t.steps.push_back(step([=] {
            FCITX_ASSERT((*app)->text == (moved ? "前の文。あい。後の文。" : "前の文。後の文。") &&
                         (*app)->composed == (moved ? "" : "あい。") && (*app)->lost == 0 &&
                         (*app)->given == (moved ? "" : "BackSpace BackSpace BackSpace "))
                << (*app)->text << "|" << (*app)->composed << "|" << (*app)->given << (*app)->lost;
            (*app)->press(Key("Escape"));
            (*app)->press(Key("Escape"));
        }));
        t.steps.push_back(arrive(100000));
    }
    // 36. Firefox tells of a caret where something is selected: what that is comes from
    //     the primary selection, and an arrow key shows whether it is still selected.
    const auto select = [=](const std::string &text, size_t behind, size_t length) {
        (*app)->start(text, behind);
        (*app)->select(length);
    };
    const auto opens = [=](const std::string &selected) { // (empty: there is no list)
        (*app)->press(Key("Alt+semicolon"));
        const std::string shown = (*app)->inputPanel().auxUp().toString(), of = "選択した文字列を: ";
        FCITX_ASSERT(selected.empty() ? shown.find(of) == std::string::npos : shown == of + selected)
            << shown;
    };
    t.steps.push_back(step([=, &t] {
        *app = std::make_unique<WaylandContext>(instance, *t.dispatcher, "firefox");
        (*app)->focusIn();
        instance->setCurrentInputMethod(app->get(), "aster", false);
        instance->addonManager().addon("clipboard", true)->call<IClipboard::setPrimary>(
            "", "ひらがな");
        select("前のひらがなの後", 6, 4);
    }));
    t.steps.push_back(arrive(100000));
    t.steps.push_back(step([=] {
        opens("ひらがな");
        (*app)->press(Key("2"));
    }));
    t.steps.push_back([=, tries = std::make_shared<int>(0)] {
        FCITX_ASSERT(++*tries < 4000 && (*app)->lost == 0)
            << (*app)->text << " " << (*app)->given << (*app)->inputPanel().auxUp().toString();
        return (*app)->text == "前のヒラガナの後" && (*app)->given == "Right ";
    });
    //     So is a whole line: where the caret is at the end of it, it tells no more of the one
    //     before that.
    t.steps.push_back(arrive(150000));
    t.steps.push_back(step([=] {
        (*app)->keepsOld = true;
        select("前。\nひらがな\n後", 6, 4);
    }));
    t.steps.push_back(arrive(100000));
    t.steps.push_back(step([=] {
        opens("ひらがな");
        (*app)->press(Key("2"));
    }));
    t.steps.push_back([=, tries = std::make_shared<int>(0)] {
        FCITX_ASSERT(++*tries < 4000 && (*app)->lost == 0)
            << (*app)->text << " " << (*app)->given << (*app)->inputPanel().auxUp().toString();
        return (*app)->text == "前。\nヒラガナ\n後" && (*app)->given == "Right ";
    });
    t.steps.push_back(arrive(150000));
    t.steps.push_back(step([=] { (*app)->keepsOld = false; }));
    //     By its module, it gets what takes the place of a deleted text a while later. Where it
    //     tells nothing any more all the same, the key that takes it back is not for it.
    auto module = std::make_shared<std::unique_ptr<ModuleContext>>();
    for (const bool breaks : {false, true}) {
        t.steps.push_back(step([=] {
            *module = std::make_unique<ModuleContext>(instance);
            (*module)->focusIn();
            instance->setCurrentInputMethod(module->get(), "aster", false);
            (*module)->start(U"前。\nひらがな", 4);
            FCITX_ASSERT((*module)->press(Key("Alt+semicolon")) && (*module)->press(Key("2")));
        }));
        t.steps.push_back(arrive(300000));
        t.steps.push_back(step([=] {
            FCITX_ASSERT((*module)->text == U"前。\nヒラガナ" && !(*module)->broken)
                << aster::toU8((*module)->text) << (*module)->broken;
            if (breaks) {
                (*module)->breakDown();
            }
            FCITX_ASSERT((*module)->press(Key("Control+BackSpace")));
        }));
        t.steps.push_back(arrive(300000));
        t.steps.push_back(step([=] {
            FCITX_ASSERT((*module)->text == (breaks ? U"前。\nヒラガナ" : U"前。\nひらがな"))
                << aster::toU8((*module)->text);
            module->reset();
        }));
    }
    //     Given up before the application told of the arrow key: the caret goes back.
    t.steps.push_back(arrive(150000));
    t.steps.push_back(step([=] { select("いろは", 0, 0); }));
    t.steps.push_back(arrive(100000));
    t.steps.push_back(step([=] {
        opens("");
        (*app)->press(Key("Alt+Alt_L"), true);
    }));
    t.steps.push_back([=, tries = std::make_shared<int>(0)] {
        FCITX_ASSERT(++*tries < 4000);
        if ((*app)->given.empty()) {
            return false;
        }
        (*app)->press(Key("Escape"));
        return true;
    });
    t.steps.push_back(arrive(300000));
    t.steps.push_back(step([=] {
        FCITX_ASSERT((*app)->text == "いろは" && (*app)->given == "Left Right " &&
                     (*app)->composed.empty() && (*app)->lost == 0)
            << (*app)->text << " " << (*app)->given << "|" << (*app)->composed;
    }));
    //     It is not any more: the text stays, and the caret goes back. The next time it
    //     is known (what is left of the caret is meant then).
    t.steps.push_back(arrive(150000));
    t.steps.push_back(step([=] { select("前のひらがなの後", 6, 0); }));
    t.steps.push_back(arrive(100000));
    t.steps.push_back(step([=] {
        opens("ひらがな");
        (*app)->press(Key("2"));
    }));
    t.steps.push_back(arrive(700000));
    t.steps.push_back(step([=] {
        FCITX_ASSERT((*app)->text == "前のひらがなの後" && (*app)->given == "Right Left " &&
                     (*app)->composed.empty() && (*app)->lost == 0)
            << (*app)->text << " " << (*app)->given;
        opens("");
    }));
    t.steps.push_back(arrive(700000));
    t.steps.push_back(step([=] { (*app)->press(Key("Escape")); }));
    //     Neither is it where something was just committed before it, or where it has
    //     more than one line.
    t.steps.push_back(arrive(150000));
    t.steps.push_back(step([=] { select("前のひらがなの後", 6, 0); }));
    t.steps.push_back(arrive(100000));
    t.steps.push_back(step([=] { (*app)->type("n e k o Return"); }));
    t.steps.push_back(arrive(300000));
    t.steps.push_back(step([=] {
        FCITX_ASSERT((*app)->text == "前のねこひらがなの後") << (*app)->text;
        opens("");
    }));
    t.steps.push_back(arrive(300000));
    t.steps.push_back(step([=, &t] {
        FCITX_ASSERT((*app)->text == "前のひらがなの後" && !(*app)->composed.empty() &&
                     (*app)->lost == 0) // (ねこ, or 猫)
            << (*app)->text << "|" << (*app)->composed;
        app->reset();
        *app = std::make_unique<WaylandContext>(instance, *t.dispatcher, "firefox");
        (*app)->focusIn();
        instance->setCurrentInputMethod(app->get(), "aster", false);
        instance->addonManager().addon("clipboard", true)->call<IClipboard::setPrimary>(
            "", "ひら\nがな");
        select("前のひら\nがなの後", 7, 5);
    }));
    t.steps.push_back(arrive(100000));
    t.steps.push_back(step([=] { opens(""); }));
    t.steps.push_back(arrive(700000));
    t.steps.push_back(step([=, &t] {
        FCITX_ASSERT((*app)->text == "前のひら\nがなの後") << (*app)->text;
        app->reset();
    }));
    //     (What was selected follows the caret there: it is no place where it goes on.)
    t.steps.push_back(step([=, &t] {
        *app = std::make_unique<WaylandContext>(instance, *t.dispatcher, "firefox");
        (*app)->focusIn();
        instance->setCurrentInputMethod(app->get(), "aster", false);
        instance->addonManager().addon("clipboard", true)->call<IClipboard::setPrimary>(
            "", "」と");
        set("AutoCloseBrackets", true);
        (*app)->start("「」と", 2);
        (*app)->type("n e k o Return");
    }));
    t.steps.push_back(arrive(300000));
    t.steps.push_back(step([=] { (*app)->press(Key("bracketright")); }));
    t.steps.push_back(arrive(100000));
    t.steps.push_back(step([=, &t] {
        FCITX_ASSERT((*app)->text == "「ねこ」と" && (*app)->given == "Right " &&
                     (*app)->composed.empty() && (*app)->lost == 0)
            << (*app)->text << " " << (*app)->given << "|" << (*app)->composed;
        set("AutoCloseBrackets", false);
        app->reset();
    }));
    //     It tells of less text behind the caret than there is, or with the end of what is
    //     composed. きょう」は gets shorter as it is converted: the bracket that was put
    //     there goes all the same.
    t.steps.push_back(step([=, &t] {
        *app = std::make_unique<WaylandContext>(instance, *t.dispatcher, "firefox");
        (*app)->focusIn();
        instance->setCurrentInputMethod(app->get(), "aster", false);
        set("AutoCloseBrackets", true);
        (*app)->leavesOut = true;
        (*app)->start("前後", 1);
        (*app)->type("bracketleft");
    }));
    t.steps.push_back(arrive(200000));
    t.steps.push_back(step([=] {
        FCITX_ASSERT((*app)->text == "前「」後") << (*app)->text;
        (*app)->type("k y o u bracketright h a space");
    }));
    t.steps.push_back([=, tries = std::make_shared<int>(0)] {
        FCITX_ASSERT(++*tries < 4000) << (*app)->composed;
        return (*app)->inputPanel().candidateList() != nullptr;
    });
    t.steps.push_back(arrive(150000));
    const auto converted = std::make_shared<std::string>();
    t.steps.push_back(step([=] {
        *converted = (*app)->composed;
        FCITX_ASSERT(utf8::length(*converted) < 5) << *converted;
        (*app)->type("Return");
    }));
    t.steps.push_back(arrive(300000));
    t.steps.push_back(step([=, &t] {
        FCITX_ASSERT((*app)->text == "前「" + *converted + "後" && (*app)->composed.empty() &&
                     (*app)->lost == 0)
            << (*app)->text << "|" << (*app)->composed << ", lost: " << (*app)->lost;
        set("AutoCloseBrackets", false);
        app->reset();
    }));
    //     Behind GNOME Shell nobody tells that it is Firefox, but what it tells is known: two
    //     commits are taken back, in the middle of the text and at its end.
    for (const size_t behind : {1, 0}) {
        t.steps.push_back(step([=, &t] {
            *app = std::make_unique<WaylandContext>(instance, *t.dispatcher, "gnome-shell");
            (*app)->shell = (*app)->leavesOut = (*app)->tellsGone = true;
            (*app)->start("前後", behind);
            (*app)->focusIn();
            instance->setCurrentInputMethod(app->get(), "aster", false);
        }));
        for (int i = 0; i < 2; ++i) {
            t.steps.push_back(arrive(150000));
            t.steps.push_back(step([=] { (*app)->type("k a Return"); }));
        }
        t.steps.push_back(arrive(300000));
        for (int i = 0; i < 2; ++i) {
            t.steps.push_back(step([=] {
                FCITX_ASSERT(i != 0 || (*app)->text == (behind ? "前かか後" : "前後かか")) << (*app)->text;
                (*app)->type("Control+BackSpace");
            }));
            t.steps.push_back(arrive(400000));
        }
        t.steps.push_back(step([=] {
            FCITX_ASSERT((*app)->text == "前後" && !(*app)->composed.empty() && (*app)->lost == 0)
                << (*app)->text << "|" << (*app)->composed << ", lost: " << (*app)->lost;
            app->reset();
        }));
    }
    //     What was put in with nothing composed before it (from the clipboard) it does not
    //     tell of until it is asked again, and then of the last line only: a line is taken
    //     back; two of them stay, since what is left of them cannot be counted.
    for (const bool lines : {false, true}) {
        t.steps.push_back(step([=, &t] {
            *app = std::make_unique<WaylandContext>(instance, *t.dispatcher, "firefox");
            (*app)->keepsOld = true;
            (*app)->start("foo 前。後", 1);
            (*app)->focusIn();
            instance->setCurrentInputMethod(app->get(), "aster", false);
            RawConfig config;
            config.setValueByPath("Keys/PasteAs/0", "Alt+r");
            aster->setConfig(config);
            instance->addonManager().addon("clipboard", true)->call<IClipboard::setClipboard>(
                "", lines ? "一行目\n二行目" : "今日は");
        }));
        t.steps.push_back(arrive(100000));
        t.steps.push_back(step([=] { (*app)->type("Alt+r 1"); }));
        t.steps.push_back(arrive(200000));
        t.steps.push_back(step([=] {
            FCITX_ASSERT((*app)->text == (lines ? "foo 前。一行目\n二行目後" : "foo 前。今日は後"))
                << (*app)->text;
            (*app)->type("Control+BackSpace");
        }));
        t.steps.push_back(arrive(300000));
        t.steps.push_back(step([=] {
            FCITX_ASSERT((*app)->text == (lines ? "foo 前。一行目\n二行目後" : "foo 前。後") &&
                         (*app)->composed.empty() && (*app)->lost == 0)
                << (*app)->text << "|" << (*app)->composed << ", lost: " << (*app)->lost;
            app->reset();
            RawConfig config;
            config.setValueByPath("Keys/PasteAs", "");
            aster->setConfig(config);
        }));
    }
    //     LibreOffice tells of the selected text alone: it is a part of the sentence that
    //     it told of before. An arrow key into it shows whether it is.
    auto office = std::make_shared<std::unique_ptr<OfficeContext>>();
    const Key arrow("Shift+Right");
    for (const bool backwards : {false, true}) {
        const size_t from = backwards ? 10 : 7, to = backwards ? 6 : 11;
        t.steps.push_back(step([=] {
            *office = std::make_unique<OfficeContext>(instance);
            (*office)->focusIn();
            instance->setCurrentInputMethod(office->get(), "aster", false);
            (*office)->text = backwards ? U"前の文です。ひらがなの文。後の文。"
                                        : U"前の文。これはひらがなの文。後の文。";
            (*office)->select(from, from);
            (*office)->press(arrow);
            (*office)->select(from, to);
            (*office)->press(arrow, true);
            (*office)->press(Key("Alt+semicolon"));
            const std::string shown = (*office)->inputPanel().auxUp().toString();
            FCITX_ASSERT(shown == "選択した文字列を: ひらがな") << shown;
            (*office)->press(Key("2"));
        }));
        t.steps.push_back(arrive(50000));
        t.steps.push_back(step([=] { (*office)->press(Key("2"), true); }));
        t.steps.push_back([=, tries = std::make_shared<int>(0)] {
            FCITX_ASSERT(++*tries < 4000 && (*office)->given == (backwards ? "Right " : "Left "))
                << aster::toU8((*office)->text) << (*office)->given;
            return (*office)->text == (backwards ? U"前の文です。ヒラガナの文。後の文。"
                                                 : U"前の文。これはヒラガナの文。後の文。");
        });
        //     The same words are selected in another sentence, which it did not tell of
        //     (a double click): they stay, and so do these.
        t.steps.push_back(step([=] {
            (*office)->text = U"次もひらがなの文。後のひらがなの文。";
            (*office)->select(2, 2);
            (*office)->press(arrow);
            (*office)->select(backwards ? 15 : 11, backwards ? 11 : 15);
            (*office)->press(arrow, true);
            (*office)->given.clear();
            (*office)->press(Key("Alt+semicolon"));
            (*office)->press(Key("2"));
        }));
        t.steps.push_back(arrive(50000));
        t.steps.push_back(step([=] { (*office)->press(Key("2"), true); }));
        t.steps.push_back(arrive(400000));
        t.steps.push_back(step([=] {
            FCITX_ASSERT((*office)->text == U"次もひらがなの文。後のひらがなの文。" &&
                         (*office)->given == "Left ")
                << aster::toU8((*office)->text) << " " << (*office)->given;
        }));
    }
    //     It deletes within the sentence that the caret is in, which is the next one after a whole
    //     sentence: that goes with BackSpaces, and so do two of them.
    for (const bool two : {false, true}) {
        const std::u32string written = two ? U"あ。いう。" : U"あい。";
        t.steps.push_back(step([=] {
            (*office)->text = U"前の文。後の文。";
            (*office)->select(4, 4);
            (*office)->press(Key("Shift_L"));
            (*office)->given.clear();
            for (const char c : std::string(two ? "a.iu." : "ai.")) {
                (*office)->press(Key(std::string(1, c)));
            }
            (*office)->press(Key("F6"));
            (*office)->press(Key("Return"));
            FCITX_ASSERT((*office)->text == U"前の文。" + written + U"後の文。") << aster::toU8((*office)->text);
            (*office)->press(Key("Control+BackSpace"));
        }));
        t.steps.push_back(arrive(200000));
        t.steps.push_back(step([=] {
            const std::string composed = (*office)->inputPanel().clientPreedit().toString();
            FCITX_ASSERT((*office)->text == U"前の文。後の文。" && composed == aster::toU8(written) &&
                         (*office)->given.size() == 2 * written.size())
                << aster::toU8((*office)->text) << "|" << composed << "|" << (*office)->given;
            (*office)->press(Key("Return"));
            FCITX_ASSERT((*office)->text == U"前の文。" + written + U"後の文。") << aster::toU8((*office)->text);
            //     And what was committed before it, of which it does not tell then.
            for (const char *const name : {"o", "period", "F6", "Return", "Control+BackSpace"}) {
                (*office)->press(Key(name));
            }
        }));
        t.steps.push_back(arrive(200000));
        t.steps.push_back(step([=] {
            const std::string composed = (*office)->inputPanel().clientPreedit().toString();
            FCITX_ASSERT((*office)->text == U"前の文。" + written + U"後の文。" && composed == "お。")
                << aster::toU8((*office)->text) << "|" << composed;
            (*office)->press(Key("Control+BackSpace"));
        }));
        t.steps.push_back(arrive(300000));
        t.steps.push_back(step([=] {
            FCITX_ASSERT((*office)->text == U"前の文。後の文。") << aster::toU8((*office)->text);
            (*office)->press(Key("Escape"));
            (*office)->press(Key("Escape"));
            //     Nothing is selected where something was composed.
            for (const char *const name : {"a", "Escape", "Alt+semicolon"}) {
                (*office)->press(Key(name));
            }
            const std::string shown = (*office)->inputPanel().auxUp().toString();
            FCITX_ASSERT(shown.starts_with("操作")) << shown;
            (*office)->press(Key("Escape"));
        }));
    }
    //     How much is written is kept in a file while that is wanted (some seconds later,
    //     and when it is switched off): the numbers of the day.
    t.steps.push_back(step([=, &t] {
        office->reset();
        t.ic->focusIn();
        const auto file = std::filesystem::path(getenv("XDG_DATA_HOME")) / "aster" / "usage.tsv";
        auto type = [=](const char *keys, const char *committed) {
            expect(committed);
            typeString(f, u, keys);
            key(f, u, "F7");
            key(f, u, "Return");
        };
        auto kept = [=] {
            std::ifstream in(file);
            std::string text{std::istreambuf_iterator<char>(in), {}};
            text.erase(0, 10); // (without the date, and the time and keys that it took)
            FCITX_ASSERT(std::count(text.begin(), text.end(), '\t') == 6) << text;
            for (int i = 0; i < 3; ++i) {
                text.erase(text.rfind('\t'));
            }
            return text;
        };
        FCITX_ASSERT(!std::filesystem::exists(file));
        set("KeepUsage", true);
        type("aiueo", "アイウエオ");
        type("neko", "ネコ");
        set("KeepUsage", false);
        FCITX_ASSERT(kept() == "\t7\t2\t7") << kept();
        type("inu", "イヌ");
        set("KeepUsage", true);
        type("hato", "ハト");
        set("KeepUsage", false);
        FCITX_ASSERT(kept() == "\t9\t3\t9") << kept();
    }));
}

} // namespace

int main() {
    // Keep the user's real Fcitx configuration untouched.
    const auto tmp = std::filesystem::temp_directory_path() / "aster-fcitx-test";
    std::filesystem::remove_all(tmp); // start without learned history
    std::filesystem::create_directories(tmp);
    if (!std::getenv("ASTER_MODEL")) {
        if (const char *home = std::getenv("HOME")) {
            const std::string data = std::string(home) + "/.local/share/aster/";
            for (const char *name : {"zenz-v3.2-small.gguf", "zenz-v3.1-small.gguf"}) {
                if (std::filesystem::exists(data + name)) {
                    setenv("ASTER_MODEL", (data + name).c_str(), 1);
                    break;
                }
            }
        }
    }
    // A tiny word dictionary: the model alone does not produce 嘔吐 for おうと.
    {
        std::ofstream dict(tmp / "dictionary.tsv");
        dict << "おうと\t嘔吐\t4872\n";
        // (Costs, which are then kept as numbers below $XDG_CACHE_HOME.)
        std::ofstream(tmp / "mozc-connection.txt") << "1\n0\n";
        std::ofstream(tmp / "mozc-pos.txt") << "0 BOS/EOS,*,*,*,*,*,*\n";
    }
    setenv("ASTER_DICTIONARY", (tmp / "dictionary.tsv").c_str(), 1);
    // English words and meanings, found in $XDG_DATA_HOME/aster.
    std::filesystem::create_directories(tmp / "aster");
    {
        std::ofstream table(tmp / "aster" / "my-table.tsv");
        table << "kq\tかい\n";
        std::ofstream words(tmp / "aster" / "english.txt");
        words << "help\nhello\n";
        std::ofstream meanings(tmp / "aster" / "meanings.tsv");
        meanings << "help\t《他》手伝う\t0\n嘔吐\t口から胃の内容を放出する\t0\n";
        // Preferred for Japanese words (and so the test does not see the
        // installed one in /usr/share/aster).
        std::ofstream japanese(tmp / "aster" / "wiktionary-meanings.tsv");
        japanese << "嘔吐\t食べた物を吐くこと\t1\n";
        std::ofstream shortcodes(tmp / "aster" / "emoji-shortcodes.tsv");
        shortcodes << "+1\t👍\nthumbsup\t👍\n";
        std::ofstream user(tmp / "aster" / "user-dictionary.tsv");
        user << "ゆみずばし\t弓水橋\t地名\nていけいぶん\t一行目{br}二行目\t短縮よみ\n";
        std::ofstream postal(tmp / "aster" / "postal-codes.tsv");
        postal << "1000001\t東京都千代田区千代田\t0\n";
        std::ofstream synonyms(tmp / "aster" / "synonyms.tsv");
        synonyms << "重要な\t大切な\t0\n重要な\t必要な\t1\n";
        std::ofstream extras(tmp / "aster" / "mozc-extras.tsv");
        extras << "ねこ\t🐈‍⬛\t200001\temoji\t\nひだり\t←\t1\tsymbol\t矢印 左\n";
    }
    setenv("XDG_CONFIG_HOME", tmp.c_str(), 1);
    setenv("XDG_DATA_HOME", tmp.c_str(), 1);
    setenv("XDG_CACHE_HOME", (tmp / "cache").c_str(), 1);
    setenv("HOME", tmp.c_str(), 1); // for ~/ in the settings
    // In the place of the settings window.
    {
        std::filesystem::create_directories(tmp / "bin");
        std::ofstream(tmp / "bin" / "aster-settings")
            << "#!/bin/sh\nread -r word\nprintf '%s %s\\n' \"$1\" \"$word\" > \"$HOME/edited\"\n";
        std::filesystem::permissions(tmp / "bin" / "aster-settings",
                                     std::filesystem::perms::owner_all);
        // And of the program that translates: the length of what it says, and that.
        std::ofstream(tmp / "bin" / "aster-cli")
            << "#!/bin/sh\n[ \"$1\" = --translator ] || exit 1\nprintf '\\014\\000\\000\\000+Hello, you.'\n"
               "exec cat > \"$HOME/translated\"\n";
        std::filesystem::permissions(tmp / "bin" / "aster-cli", std::filesystem::perms::owner_all);
        setenv("PATH", ((tmp / "bin").string() + ":" + std::getenv("PATH")).c_str(), 1);
    }

    // The system data directory provides the emoji dictionaries.
    setupTestingEnvironmentPath(ASTER_TEST_BINARY_DIR, {"addon-lib"},
                                {"test", StandardPaths::fcitxPath("pkgdatadir")});
    char arg0[] = "aster-fcitx-test";
    char arg1[] = "--disable=all";
    char arg2[] = "--enable=testim,testfrontend,testui,emoji,clipboard,aster";
    char *argv[] = {arg0, arg1, arg2};
    fcitx::Log::setLogRule("default=4");
    Instance instance(FCITX_ARRAY_SIZE(argv), argv);
    instance.addonManager().registerDefaultLoader(nullptr);
    EventDispatcher dispatcher;
    dispatcher.attach(&instance.eventLoop());
    TestRunner runner{&instance, &dispatcher};
    dispatcher.schedule([&runner]() {
        setup(runner);
        runner.poll();
    });
    return instance.exec();
}
