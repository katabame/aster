#include "engine.h"

#include "apps.h"
#include "utf8.h"

#include <emoji_public.h>
#include <cctype>
#include <notifications_public.h>
#include <fcitx-utils/misc.h>
#include <fcitx-utils/key.h>
#include <fcitx-utils/log.h>
#include <fcitx-utils/textformatflags.h>
#include <fcitx/candidatelist.h>
#include <fcitx/inputcontext.h>
#include <fcitx/inputcontextmanager.h>
#include <fcitx/inputpanel.h>
#include <fcitx/statusarea.h>
#include <fcitx/text.h>
#include <fcitx/userinterface.h>
#include <fcitx/userinterfacemanager.h>

#include <fcntl.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <tuple>
#include <utility>
#include <cerrno>
#include <csignal>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <thread>

namespace aster {

namespace {

constexpr const char *kConfigFile = "conf/aster.conf";
constexpr size_t kContextLength = 40;
// Key::code for the keys of the keypad, which type no kana.
constexpr unsigned kKeypadCode = 0x100;

class AsterCandidateWord : public fcitx::CandidateWord {
public:
    AsterCandidateWord(AsterEngine *engine, const std::string &text, int index,
                       const std::string &comment = {})
        : fcitx::CandidateWord(fcitx::Text(text)), engine_(engine), index_(index) {
        if (!comment.empty()) {
            setComment(fcitx::Text(comment));
        }
    }

    void select(fcitx::InputContext *ic) const override {
        engine_->state(ic)->session.selectCandidate(index_);
    }

private:
    AsterEngine *engine_;
    int index_;
};

Key toKey(const fcitx::Key &fkey) {
    using S = Key::Sym;
    Key key;
    key.native = fkey.sym();
    key.nativeState = static_cast<uint32_t>(fkey.states());
    const auto states = fkey.states();
    key.shift = states.test(fcitx::KeyState::Shift);
    key.ctrl = states.test(fcitx::KeyState::Ctrl);
    key.alt = states.test(fcitx::KeyState::Alt);
    key.super = states.testAny(fcitx::KeyStates{fcitx::KeyState::Super, fcitx::KeyState::Super2,
                                                fcitx::KeyState::Hyper});
    switch (fkey.sym()) {
    case FcitxKey_space: key.sym = S::Space; break;
    case FcitxKey_Return:
    case FcitxKey_KP_Enter: key.sym = S::Return; break;
    case FcitxKey_BackSpace: key.sym = S::BackSpace; break;
    case FcitxKey_Delete: key.sym = S::Delete; break;
    case FcitxKey_Left: key.sym = S::Left; break;
    case FcitxKey_Right: key.sym = S::Right; break;
    case FcitxKey_Up: key.sym = S::Up; break;
    case FcitxKey_Down: key.sym = S::Down; break;
    case FcitxKey_Home: key.sym = S::Home; break;
    case FcitxKey_End: key.sym = S::End; break;
    case FcitxKey_Page_Up: key.sym = S::PageUp; break;
    case FcitxKey_Page_Down: key.sym = S::PageDown; break;
    case FcitxKey_Tab: key.sym = S::Tab; break;
    case FcitxKey_ISO_Left_Tab: key.sym = S::Tab; key.shift = true; break;
    case FcitxKey_Escape: key.sym = S::Escape; break;
    case FcitxKey_Henkan: key.sym = S::Henkan; break;
    case FcitxKey_Muhenkan: key.sym = S::Muhenkan; break;
    case FcitxKey_F6: key.sym = S::F6; break;
    case FcitxKey_F7: key.sym = S::F7; break;
    case FcitxKey_F8: key.sym = S::F8; break;
    case FcitxKey_F9: key.sym = S::F9; break;
    case FcitxKey_F10: key.sym = S::F10; break;
    default:
        if (fkey.sym() >= FcitxKey_exclam && fkey.sym() <= FcitxKey_asciitilde) {
            key.sym = S::Char;
            key.ch = static_cast<char>(fkey.sym());
            if (hasModifier(key) && std::isalpha(static_cast<unsigned char>(key.ch))) {
                // Fcitx writes Control+k as Control+K: the letter, and Shift
                // only if it is held.
                key.ch = static_cast<char>(std::tolower(static_cast<unsigned char>(key.ch)));
            }
        }
        break;
    }
    return key;
}

// What a key of the keypad is on the main keyboard (None: not of the keypad).
fcitx::KeySym keypadSym(fcitx::KeySym sym) {
    if (sym >= FcitxKey_KP_0 && sym <= FcitxKey_KP_9) {
        return static_cast<fcitx::KeySym>(FcitxKey_0 + (sym - FcitxKey_KP_0));
    }
    switch (sym) {
    case FcitxKey_KP_Decimal: return FcitxKey_period;
    case FcitxKey_KP_Separator: return FcitxKey_comma;
    case FcitxKey_KP_Add: return FcitxKey_plus;
    case FcitxKey_KP_Subtract: return FcitxKey_minus;
    case FcitxKey_KP_Multiply: return FcitxKey_asterisk;
    case FcitxKey_KP_Divide: return FcitxKey_slash;
    case FcitxKey_KP_Equal: return FcitxKey_equal;
    case FcitxKey_KP_Space: return FcitxKey_space;
    case FcitxKey_KP_Tab: return FcitxKey_Tab;
    case FcitxKey_KP_Left: return FcitxKey_Left;
    case FcitxKey_KP_Right: return FcitxKey_Right;
    case FcitxKey_KP_Up: return FcitxKey_Up;
    case FcitxKey_KP_Down: return FcitxKey_Down;
    case FcitxKey_KP_Home: return FcitxKey_Home;
    case FcitxKey_KP_End: return FcitxKey_End;
    case FcitxKey_KP_Page_Up: return FcitxKey_Page_Up;
    case FcitxKey_KP_Page_Down: return FcitxKey_Page_Down;
    case FcitxKey_KP_Delete: return FcitxKey_Delete;
    default: return FcitxKey_None;
    }
}

} // namespace

// FcitxHost ----------------------------------------------------------------

// For deleting in Chrome, in microseconds.
constexpr uint64_t kSettleTime = 20000; // nothing more is told by then
constexpr uint64_t kMaxWait = 200000;

// For settle(), in microseconds.
constexpr uint64_t kMaxHeld = 2000000; // for the modifier keys to go up
constexpr uint64_t kReleased = 20000;  // the application knows that they did by then
constexpr uint64_t kMaxMove = 300000;  // for the application to tell that the caret moved
constexpr uint64_t kNextKey = 1000000; // the same, if it tells at the next key only (GTK 3)

// For press(), in microseconds: the application has the key by then (5 ms do).
constexpr uint64_t kKeyTime = 30000;

// For commits after a key (Wait::Passing), in microseconds.
constexpr uint64_t kRisky = 100000; // so long after what is composed changed
constexpr uint64_t kAnswer = 50000; // the application told of that by then
constexpr uint64_t kCalm = 2000;    // nothing to do for so long: all that was told is known

// Chrome, and what is made of it, tells what is selected on Wayland: but for a
// text longer than can be told (4,000 bytes; what is composed is left out).
constexpr std::string_view kChromiums =
    "chrome, google-chrome, chromium, chromium-browser, brave-browser, microsoft-edge, "
    "vivaldi-stable, opera, electron, code, code-insiders, codium, vscodium, cursor, slack, "
    "discord, obsidian, notion, signal, teams-for-linux, element";
constexpr std::string_view kFirefoxes =
    "firefox, firefox-esr, firefox-nightly, firefox-developer-edition, librewolf, waterfox, "
    "floorp, zen, zen-browser, icecat, thunderbird, betterbird, tor browser, mullvad browser";
constexpr size_t kLongText = 3000;
constexpr size_t kLongSelection = 1800; // half of that is told left of a caret
constexpr size_t kSameText = 8;         // characters that tell where a caret is

// (Some applications get the code rather than the symbol.)
static const fcitx::Key kLeftKey(FcitxKey_Left, fcitx::KeyStates(), 113);
static const fcitx::Key kRightKey(FcitxKey_Right, fcitx::KeyStates(), 114);
static const fcitx::Key kControlKey(FcitxKey_Control_L, fcitx::KeyState::Alt, 37);

void FcitxHost::commit(const std::string &text) {
    insertInto(text, "", [this, text] { ic_->commitString(text); });
}

// A commit through input-method-v2 names the last thing that Fcitx was told. The
// compositors made with wlroots (sway) leave it out if they told of something else
// since, and the text is lost. Applications tell of their text whenever what is
// composed changes: where Fcitx draws the candidates meanwhile, a key that came
// just before that is handled first. So its commit waits (Wait::Passing) until
// that is told and nothing else is left to do.
void FcitxHost::insertInto(const std::string &left, const std::string &right,
                           const std::function<void()> &insert) {
    const auto *around = surrounding();
    const uint64_t now = fcitx::now(CLOCK_MONOTONIC);
    if (inKey_ && !waiting() && now < changed_ + kRisky && ic_->frontendName() == "wayland_v2") {
        wait_ = Wait::Passing;
        passBy_ = now + kRisky;
        waitFor(kCalm);
    }
    const bool later = waiting() || wait_ == Wait::Passing;
    if (!around) {
        if (later) {
            waiting_.push_back([this, left, right, insert] { insertInto(left, right, insert); });
        } else {
            insert();
        }
        return;
    }
    const Around before = aroundOf(*around);
    std::u32string text = toU32(before.text);
    const size_t begin = std::min<size_t>(std::min(before.cursor, before.anchor), text.size());
    const size_t end = std::min<size_t>(std::max(before.cursor, before.anchor), text.size());
    text.replace(begin, end - begin, toU32(left + right));
    const auto caret = static_cast<unsigned int>(begin + toU32(left).size());
    Around after{toU8(text), caret, caret};
    if (later) {
        held_.setText(after.text, after.cursor, after.anchor);
        waiting_.push_back([this, left, right, insert] { insertInto(left, right, insert); });
        askToTell(left + right);
        return;
    }
    insert();
    expect(before, after);
    composition_ = {};
    composed_.reset(); // (it is told again as it was, if it was committed so)
    bare_ = std::move(after);
    if (std::exchange(deleted_, false) && onWayland() && listsApp(kFirefoxes, ic_->program())) {
        askAgain();
    }
}

// Chrome (159) tells what there is when the caret moves, and a commit alone
// does not move it: it stays where it was behind the composition. It deletes
// nothing while something is composed, and only what fits the text that it
// thinks there is, where it takes what was composed when it told last to be
// there still. So a character is composed (Wait::Asked: it tells), taken back
// (Wait::Cleared: that puts its idea of the text right) and committed
// (Wait::Inserted: that moves no caret either), to be deleted along with the
// rest. What was asked for after the deletion waits with it.
void FcitxHost::askToTell(const std::string &text) {
    if (wait_ != Wait::ToAsk || text.empty()) {
        return;
    }
    wait_ = Wait::Asked;
    probe_ = toU8(toU32(text).substr(0, 1));
    showPreedit(probe_);
}

void FcitxHost::showPreedit(const std::string &text) {
    fcitx::Text preedit(text, fcitx::TextFormatFlag::Underline);
    preedit.setCursor(static_cast<int>(text.size()));
    ic_->inputPanel().setClientPreedit(preedit);
    ic_->updatePreedit();
}

void FcitxHost::waitFor(uint64_t microseconds) {
    waitTimer_ = engine_->instance()->eventLoop().addTimeEvent(
        CLOCK_MONOTONIC, fcitx::now(CLOCK_MONOTONIC) + microseconds, 1,
        [this](fcitx::EventSourceTime *, uint64_t due) {
            const uint64_t now = fcitx::now(CLOCK_MONOTONIC);
            if (wait_ == Wait::Passing && now < passBy_ &&
                (now > due + kCalm / 2 || (asked_ && now < changed_ + kAnswer))) {
                waitFor(kCalm); // (there was something to do, or it has yet to tell)
            } else if (wait_ == Wait::Told) {
                wait_ = Wait::Cleared;
                showPreedit("");
                waitFor(kSettleTime);
            } else if (wait_ == Wait::Cleared) {
                wait_ = Wait::Inserted;
                ic_->commitString(probe_);
                waitFor(kSettleTime);
            } else {
                const bool passing = wait_ == Wait::Passing;
                goOn();
                if (passing && !pressing()) {
                    engine_->state(ic_)->session.keyArrived();
                }
            }
            return true;
        });
}

void FcitxHost::goOn() {
    const auto steps = std::exchange(waiting_, {});
    if (steps.empty()) {
        return;
    }
    const bool inKey = std::exchange(inKey_, false); // (they do not wait again)
    if (wait_ == Wait::Passing) {
        wait_ = Wait::No;
        for (const auto &step : steps) {
            step();
        }
        inKey_ = inKey;
        return;
    }
    if (wait_ == Wait::Asked || wait_ == Wait::Told) {
        showPreedit("");
    }
    // An application that told of the character deletes as much as it is asked.
    // (夏 alone and the 夏 put behind it end like 夏夏: it did not tell.)
    const std::u32string left = leftOf(aroundOf(ic_->surroundingText()));
    const std::u32string probe = toU32(probe_), want = leftOf(expected_);
    const bool counts =
        wait_ == Wait::Inserted && left != want && sameEnd(left, want + probe);
    wait_ = Wait::No;
    told_.clear();
    extra_ = counts ? static_cast<int>(probe.size()) : 0;
    settled_ = true;
    for (const auto &step : steps) {
        step();
    }
    settled_ = false;
    inKey_ = inKey;
}

// The application told what is around the caret (or Fcitx repeated it).
void FcitxHost::told() {
    const auto &cached = ic_->surroundingText();
    const Around now = aroundOf(cached);
    asked_ = false;
    if (wait_ == Wait::Passing && fcitx::now(CLOCK_MONOTONIC) < passBy_) {
        waitFor(kCalm); // (Firefox tells more than once)
    }
    if (!told_.empty() && !waiting() && !toldBefore(now)) {
        if (pressing_ && !(now == expected_)) {
            // It is not there yet. (Firefox even tells of 「」 or にほん|ご then, and
            // of nothing else until something is composed.)
            told_.push_back(now);
        } else {
            told_.clear(); // it tells by itself, as most do
        }
    }
    if (cached.isValid() && told_.empty()) {
        takeOutComposed(now);
    }
    if ((settle_ == Settle::Arrow || settle_ == Settle::Told) && cached.isValid()) {
        const std::u32string selected = toU32(selectedIn(place_));
        if (samePlace(now, moved(place_)) && leftOf(now).ends_with(selected)) {
            // (Not at once: what is asked for before the compositor is done with
            // telling it does not pass on.)
            settle_ = Settle::Told;
            settleIn(onWayland() ? kSettleTime : 0);
        } else if (settle_ == Settle::Told || !(now == before_)) {
            settle_ = Settle::Arrow; // something else; it may not be all yet
            settleIn(kMaxMove);
        }
        return;
    }
    if ((wait_ == Wait::Asked || wait_ == Wait::Told) && !told_.empty()) {
        if (!toldBefore(now) && now.cursor == now.anchor &&
            sameEnd(leftOf(now), leftOf(expected_))) {
            wait_ = Wait::Told;
            waitFor(kSettleTime);
        }
    }
}

// LibreOffice tells what is composed as a part of its text, where it would be the
// context of its own conversion: the Session gets the text without it. In other
// applications the text is what it was before, whatever is composed.
void FcitxHost::takeOutComposed(const Around &now) {
    if (composition_[0].text.empty()) {
        composed_.reset();
        bare_ = now;
        return;
    }
    if (composed_ && now == composed_->told) {
        return; // (told again)
    }
    composed_.reset();
    if (now == bare_) {
        return;
    }
    std::u32string text = toU32(now.text);
    // (It may not have the last change yet.)
    for (const auto &[composed, cursor] : composition_) {
        if (!composed.empty() && now.cursor == now.anchor && now.cursor >= cursor &&
            now.cursor <= text.size() &&
            text.compare(now.cursor - cursor, composed.size(), composed) == 0) {
            const auto caret = static_cast<unsigned int>(now.cursor - cursor);
            text.erase(caret, composed.size());
            composed_ = Seen{now, {toU8(text), caret, caret}, caret};
            return;
        }
    }
    bare_ = now;
}

// Firefox (162, on Wayland) composes what follows a deletion as if the caret were
// still where it was before it. What it tells after the commit is that much too
// far to the right; or, if that is behind the end of the text, it tells nothing,
// and nothing more as the caret moves. It tells again what there is, once it
// knows better, if an empty text is committed (which it leaves alone).
void FcitxHost::askAgain() {
    askTimer_ = engine_->instance()->eventLoop().addTimeEvent(
        CLOCK_MONOTONIC, fcitx::now(CLOCK_MONOTONIC) + kSettleTime, 1,
        [this](fcitx::EventSourceTime *, uint64_t) {
            if (ic_->inputPanel().clientPreedit().toString().empty()) {
                ic_->commitString("");
            }
            return true;
        });
}

// Most applications for Linux do not always tell that something is selected.
// Firefox and LibreOffice tell of a caret then, and so do GTK 3 and Kate if it
// is more than a line; Qt tells of other text if it is more than a paragraph;
// and Chrome and GTK 4 on Wayland tell nothing if it is more than 4,000 bytes,
// so that what was told before stands. Whatever is composed or committed then
// takes the place of all that is selected.
//
// An arrow key shows what there is, and undoes the selection, so that nothing
// is lost: a caret goes one to the left, or a selection becomes a caret at its
// end. Only if just that is told the text may be replaced. The Session does not
// see it: the caret or the selection is where it was for it (surrounding), and
// what it deletes counts from where the caret is (deleteSurrounding).
void FcitxHost::settle(std::function<void(bool)> then) {
    endSettling(false);
    const auto *around = surrounding();
    if (!around || tellsAll(aroundOf(*around))) {
        then(true);
        return;
    }
    then_ = std::move(then);
    place_ = aroundOf(*around);
    if (down_.empty() || ic_->frontendName() == "dbus") { // (gets the key without them)
        pressArrow();
        return;
    }
    settle_ = Settle::Keys; // (Alt+Left leaves the page in a browser)
    settleIn(kMaxHeld);
}

// The module for GTK 4 passes no keys on. (That for GTK 3 has the other flag, and
// those for Qt do not report repeated keys.)
bool FcitxHost::takesKeys() const {
    const auto flags = ic_->capabilityFlags();
    return ic_->frontendName() != "dbus" || flags.test(fcitx::CapabilityFlag::GetIMInfoOnFocus) ||
           !flags.test(fcitx::CapabilityFlag::ReportKeyRepeat) ||
           flags.test(fcitx::CapabilityFlag::KeyEventOrderFix);
}

// Whether what is told is right, or has to be taken as it is.
bool FcitxHost::tellsAll(const Around &around) const {
    if (waiting()) {
        return true;
    }
    const std::string selected = selectedIn(around);
    const auto flags = ic_->capabilityFlags();
    if (ic_->frontendName() == "dbus" && !flags.test(fcitx::CapabilityFlag::GetIMInfoOnFocus)) {
        // The modules for GTK (that for Qt has the flag). That for GTK 4 tells
        // all; that for GTK 3 does not tell of some selections, but those that it
        // tells of are right.
        return !takesKeys() || !selected.empty();
    }
    if (!onWayland()) {
        return false;
    }
    const bool chromium = listsApp(kChromiums, ic_->program());
    if (chromium && around.text.size() < kLongText) {
        return true;
    }
    // What was selected is deleted left of the caret, for which it is to be told
    // there: that is a line in GTK 4.
    return selected.size() > kLongSelection ||
           (!chromium && selected.find('\n') != std::string::npos);
}

void FcitxHost::settleIn(uint64_t microseconds) {
    settleTimer_ = engine_->instance()->eventLoop().addTimeEvent(
        CLOCK_MONOTONIC, fcitx::now(CLOCK_MONOTONIC) + microseconds, 1,
        [this](fcitx::EventSourceTime *, uint64_t) {
            if (settle_ == Settle::Keys && down_.empty()) {
                pressArrow();
            } else if (settle_ == Settle::Told) {
                seen_ = Seen{aroundOf(ic_->surroundingText()), place_, moved(place_).cursor};
                endSettling(true);
            } else { // nothing was told, or something else
                if (settle_ == Settle::Arrow && place_.cursor == place_.anchor &&
                    aroundOf(ic_->surroundingText()) == before_) {
                    press(kRightKey);
                }
                endSettling(false);
            }
            return true;
        });
}

void FcitxHost::pressArrow() {
    before_ = aroundOf(ic_->surroundingText());
    settle_ = Settle::Arrow;
    settleIn(ic_->frontendName() == "dbus" ? kNextKey : kMaxMove);
    press(place_.cursor == place_.anchor ? kLeftKey : kRightKey);
}

// Where the caret is after that, in the same text.
FcitxHost::Around FcitxHost::moved(Around place) {
    if (place.cursor != place.anchor) {
        place.cursor = place.anchor = std::max(place.cursor, place.anchor);
    } else if (place.cursor > 0) {
        place.anchor = --place.cursor;
    }
    return place;
}

std::string FcitxHost::selectedIn(const Around &around) {
    fcitx::SurroundingText text;
    text.setText(around.text, around.cursor, around.anchor);
    return text.selectedText();
}

void FcitxHost::endSettling(bool safe) {
    settle_ = Settle::No;
    if (const auto then = std::exchange(then_, nullptr)) {
        then(safe);
    }
}

// Nothing was replaced after all.
void FcitxHost::unsettle() {
    if (surrounding() && seen_ && seen_->right.cursor == seen_->right.anchor &&
        seen_->caret < seen_->right.cursor) {
        press(kRightKey);
        seen_.reset();
    }
}

void FcitxHost::send(const fcitx::Key &key) {
    ic_->forwardKey(key, false);
    ic_->forwardKey(key, true);
}

// Applications take such a key from a queue of their own. What is committed or
// composed right after it gets there before it: a line breaks too late or not at
// all, and あ is typed behind the 「」 that the caret was to be moved into. (Chrome
// has it in order.)
void FcitxHost::press(const fcitx::Key &key) {
    send(key);
    pressing_ = true;
    keyTimer_ = engine_->instance()->eventLoop().addTimeEvent(
        CLOCK_MONOTONIC, fcitx::now(CLOCK_MONOTONIC) + kKeyTime, 1,
        [this](fcitx::EventSourceTime *, uint64_t) {
            pressing_ = false;
            if (const auto view = std::exchange(behind_, std::nullopt)) {
                update(*view);
            }
            engine_->state(ic_)->session.keyArrived();
            return true;
        });
}

// A key was taken that was pressed with Alt. The application does not know of it,
// and Alt alone opens the menu in many (Firefox, VS Code, those of KDE): it gets
// another one.
void FcitxHost::hideAlt() { send(kControlKey); }

// Keeps which modifier keys are held.
void FcitxHost::noteKey(const fcitx::KeyEvent &event) {
    const fcitx::Key &key = event.rawKey();
    const fcitx::KeyStates held{fcitx::KeyState::Shift, fcitx::KeyState::Ctrl,
                                fcitx::KeyState::Alt,   fcitx::KeyState::Super,
                                fcitx::KeyState::Hyper, fcitx::KeyState::Meta};
    if (!key.isModifier()) {
        if (!event.isRelease() && !key.states().testAny(held)) {
            down_.clear();
        } else if (!event.isRelease() && down_.empty()) {
            down_.insert(0); // it went down before this field got the keys
        }
    } else if (event.isRelease()) {
        down_.erase(key.code());
        down_.erase(0);
        if (down_.empty() && settle_ == Settle::Keys) {
            settleIn(kReleased);
        }
    } else {
        down_.insert(key.code());
    }
}

// Whether both are carets, with the same text on both sides, as far as it is
// told: that may depend on where the caret is (three words on both sides at
// least in GTK 4, 4,000 bytes around it in Chrome).
bool FcitxHost::samePlace(const Around &a, const Around &b) {
    const auto one = toU32(a.text), other = toU32(b.text);
    if (a.cursor != a.anchor || b.cursor != b.anchor || a.cursor > one.size() ||
        b.cursor > other.size()) {
        return false;
    }
    const size_t after = one.size() - a.cursor, alsoAfter = other.size() - b.cursor;
    const size_t left = std::min<size_t>({a.cursor, b.cursor, kContextLength});
    const size_t right = std::min({after, alsoAfter, kContextLength});
    if (one.compare(a.cursor - left, left + right, other, b.cursor - left, left + right) != 0) {
        return false;
    }
    if (a.cursor == b.cursor && after == alsoAfter) {
        return true;
    }
    return left + right >= kSameText && (a.cursor == 0) == (b.cursor == 0) &&
           (after == 0) == (alsoAfter == 0);
}

std::u32string FcitxHost::leftOf(const Around &around) {
    const auto text = toU32(around.text);
    return text.substr(0, std::min<size_t>(around.cursor, text.size()));
}

// (An application tells a part of a long text.)
bool FcitxHost::sameEnd(const std::u32string &a, const std::u32string &b) {
    const size_t length = std::min({a.size(), b.size(), kContextLength});
    return length != 0 && a.substr(a.size() - length) == b.substr(b.size() - length);
}

// `before` was changed to `after`. Chrome tells what is around the caret only
// once the next text is composed, and Fcitx repeats what it told last at every
// key: until something else is told, it is known from what was done.
void FcitxHost::expect(const Around &before, Around after) {
    auto &cached = ic_->surroundingText();
    const Around now = aroundOf(cached);
    const bool same = now == before || (seen_ && now == seen_->told) ||
                      (composed_ && now == composed_->told);
    seen_.reset();
    if (!cached.isValid() || !same) {
        told_.clear(); // it told already
        return;
    }
    if (told_.empty()) {
        told_ = {now};
    }
    cached.setText(after.text, after.cursor, after.anchor);
    expected_ = std::move(after);
}

void FcitxHost::commitAround(const std::string &left, const std::string &right) {
    insertInto(left, right, [this, left, right] {
        if (ic_->capabilityFlags().test(fcitx::CapabilityFlag::CommitStringWithCursor)) {
            ic_->commitStringWithCursor(left + right, toU32(left).size());
            return;
        }
        ic_->commitString(left + right);
        for (size_t i = 0; i < toU32(right).size(); ++i) {
            press(kLeftKey);
        }
    });
}

void FcitxHost::moveRight() {
    goOn();
    const auto *around = surrounding();
    const Around before = around ? aroundOf(*around) : Around();
    press(kRightKey);
    if (around) {
        Around after = before;
        after.cursor = after.anchor = before.cursor + 1;
        expect(before, std::move(after));
    }
}

void FcitxHost::forwardKey(const Key &key) {
    engine_->state(ic_)->session.keyPassed(key); // (what was committed is still known)
    goOn();
    forgetExpected();
    // (The letters of a chord come as characters, which are their key symbols.)
    const fcitx::Key fkey(static_cast<fcitx::KeySym>(key.native != 0 ? key.native : key.ch),
                          fcitx::KeyStates(static_cast<uint32_t>(key.nativeState)));
    press(fkey);
    engine_->keyPassed(key, ic_);
}

bool FcitxHost::escapeTurnsOff() const { return engine_->escapeTurnsOff(ic_->program()); }

std::optional<std::string> FcitxHost::surroundingText() {
    const auto *around = surrounding();
    if (!around) {
        return std::nullopt;
    }
    const auto &surrounding = *around;
    const auto text = toU32(surrounding.text());
    // (What is typed takes the place of a selection, so its text is no context.)
    const size_t cursor = std::min<size_t>(std::min(surrounding.cursor(), surrounding.anchor()),
                                           text.size());
    const size_t begin = cursor > kContextLength ? cursor - kContextLength : 0;
    return toU8(text.substr(begin, cursor - begin));
}

std::string FcitxHost::textAfterCaret() {
    const auto *around = surrounding();
    if (!around) {
        return {};
    }
    const auto &surrounding = *around;
    const auto text = toU32(surrounding.text());
    const size_t end = std::min<size_t>(std::max(surrounding.cursor(), surrounding.anchor()),
                                        text.size());
    return toU8(text.substr(end, kContextLength));
}

bool FcitxHost::sensitive() const {
    return ic_->capabilityFlags().testAny(fcitx::CapabilityFlag::PasswordOrSensitive);
}

bool FcitxHost::onWayland() const { return ic_->frontendName().substr(0, 7) == "wayland"; }

const fcitx::SurroundingText *FcitxHost::surrounding() {
    auto &cached = ic_->surroundingText();
    if (!ic_->capabilityFlags().test(fcitx::CapabilityFlag::SurroundingText) ||
        !cached.isValid()) {
        told_.clear();
        return nullptr;
    }
    if (waiting()) {
        return &held_;
    }
    if (seen_ && !(aroundOf(cached) == seen_->told)) {
        seen_.reset();
    }
    if (const auto &seen = seen_ ? seen_ : composed_; seen && aroundOf(cached) == seen->told) {
        shown_.setText(seen->right.text, seen->right.cursor, seen->right.anchor);
        return &shown_;
    }
    if (!told_.empty()) {
        const Around now = aroundOf(cached);
        if (toldBefore(now)) {
            cached.setText(expected_.text, expected_.cursor, expected_.anchor);
        } else if (!(now == expected_)) {
            told_.clear();
        }
    }
    return &cached;
}

void FcitxHost::deleteSurrounding(int offset, unsigned int size) {
    const auto *around = surrounding();
    if (!around) {
        return;
    }
    if (const int extra = settled_ ? std::exchange(extra_, 0) : 0; extra != 0) {
        offset -= extra;
        size += static_cast<unsigned int>(extra);
    }
    const Around before = aroundOf(*around);
    fcitx::SurroundingText left;
    left.setText(before.text, before.cursor, before.anchor);
    left.deleteText(offset, size);
    if (waiting() ||
        (onWayland() && !told_.empty() && !settled_ && !listsApp(kFirefoxes, ic_->program()))) {
        if (!waiting()) {
            wait_ = Wait::ToAsk;
            waitFor(kMaxWait); // it may not tell at all
        }
        held_ = left;
        waiting_.push_back([this, offset, size] { deleteSurrounding(offset, size); });
        return;
    }
    if (seen_) {
        offset += static_cast<int>(before.cursor) - static_cast<int>(seen_->caret);
    }
    ic_->deleteSurroundingText(offset, size);
    deleted_ = true;
    bare_ = aroundOf(left);
    expect(before, bare_);
}

std::optional<std::string> FcitxHost::textBeforeCaret(size_t length) {
    const auto *around = surrounding();
    if (!around || around->cursor() != around->anchor()) {
        return std::nullopt;
    }
    const auto text = toU32(around->text());
    const size_t cursor = std::min<size_t>(around->cursor(), text.size());
    const size_t begin = cursor > length ? cursor - length : 0;
    return toU8(text.substr(begin, cursor - begin));
}

void FcitxHost::deleteBeforeCaret(const std::string &text) {
    const auto length = toU32(text).size();
    deleteSurrounding(-static_cast<int>(length), static_cast<unsigned int>(length));
}

void FcitxHost::deleteAround(const std::string &left, const std::string &right) {
    const auto before = toU32(left).size(), after = toU32(right).size();
    deleteSurrounding(-static_cast<int>(before), static_cast<unsigned int>(before + after));
}

std::string FcitxHost::selectedText() {
    const auto *around = surrounding();
    return around ? around->selectedText() : std::string();
}

void FcitxHost::deleteSelection() {
    const auto *around = surrounding();
    if (onWayland() && !seen_) {
        // What is composed takes its place. (The lengths to delete do not
        // count what is selected: Chrome would delete that much more.)
        return;
    }
    if (around) {
        const unsigned int cursor = around->cursor(), anchor = around->anchor();
        const unsigned int begin = std::min(cursor, anchor);
        deleteSurrounding(static_cast<int>(begin) - static_cast<int>(cursor),
                          std::max(cursor, anchor) - begin);
    }
}

bool FcitxHost::learningDisabled() const { return engine_->learningDisabled(ic_->program()); }

std::optional<std::string> FcitxHost::profile() const { return engine_->profileOf(ic_->program()); }

std::string FcitxHost::program() const { return ic_->program(); }

bool FcitxHost::turnsOn(const Key &key) const { return engine_->turnsOn(key); }

void FcitxHost::notify(const std::string &text) { engine_->showNotice(text, ic_); }

// Starts aster-settings (which a build may not have) with the word on its standard
// input: arguments can be seen by other users.
bool FcitxHost::editWord(const std::string &reading, const std::string &stored) {
    const std::string line = reading + "\t" + stored + "\n";
    int input[2], status[2];
    if (line.size() > 4096 || ::pipe2(input, O_CLOEXEC) != 0) { // (a pipe takes that much)
        return false;
    }
    const bool written = ::write(input[1], line.data(), line.size()) ==
                         static_cast<ssize_t>(line.size());
    ::close(input[1]);
    if (!written || ::pipe2(status, O_CLOEXEC) != 0) {
        ::close(input[0]);
        return false;
    }
    char program[] = "aster-settings", option[] = "--edit-word";
    char *const arguments[] = {program, option, nullptr};
    const pid_t child = ::fork();
    if (child == 0) {
        // Twice, so that it belongs to init and there is nothing to wait for.
        if (const pid_t second = ::fork(); second != 0) {
            ::_exit(second < 0);
        }
        ::setsid();
        sigset_t none;
        ::sigemptyset(&none);
        ::sigprocmask(SIG_SETMASK, &none, nullptr);
        ::dup2(input[0], STDIN_FILENO);
        ::execvp(program, arguments);
        [[maybe_unused]] const auto told = ::write(status[1], "x", 1);
        ::_exit(127);
    }
    ::close(input[0]);
    ::close(status[1]);
    int exited = -1;
    while (child > 0 && ::waitpid(child, &exited, 0) < 0 && errno == EINTR) {
    }
    // Closed without a word once the program runs.
    char failed = 0;
    ssize_t got = 0;
    while ((got = ::read(status[0], &failed, 1)) < 0 && errno == EINTR) {
    }
    ::close(status[0]);
    return child > 0 && exited == 0 && got == 0;
}

bool FcitxHost::learningPaused() const { return engine_->learningPaused(); }

void FcitxHost::setLearningPaused(bool paused) { engine_->setLearningPaused(paused, ic_); }

std::vector<std::string> FcitxHost::lookupEmoji(const std::vector<std::string> &keys) {
    return engine_->lookupEmoji(keys);
}

std::vector<Extra> FcitxHost::lookupExtras(const std::string &key) {
    return engine_->extras().lookup(key);
}

std::vector<std::pair<std::string, std::string>>
FcitxHost::lookupEmojiStartingWith(const std::string &prefix, size_t limit) {
    return engine_->extras().emojiStartingWith(prefix, limit);
}

std::vector<std::pair<std::string, int>>
FcitxHost::lookupTranslations(const std::string &word) {
    std::vector<std::pair<std::string, int>> found;
    for (auto &entry : engine_->translations().lookup(word, 3)) {
        found.emplace_back(std::move(entry.word), entry.cost);
    }
    return found;
}

std::vector<std::string> FcitxHost::lookupSynonyms(const std::string &word) {
    std::vector<std::string> found;
    for (auto &entry : engine_->synonyms().lookup(word, 20)) {
        found.push_back(std::move(entry.word));
    }
    return found;
}

std::vector<KanjiParts::Found> FcitxHost::lookupKanjiParts(const std::u32string &reading) {
    return engine_->kanjiParts().lookup(reading);
}

std::vector<std::string> FcitxHost::lookupPostalCode(const std::string &code) {
    std::vector<std::string> out;
    for (auto &entry : engine_->postalCodes().lookup(code, 100)) {
        out.push_back(std::move(entry.word));
    }
    return out;
}

std::vector<std::pair<std::string, std::string>>
FcitxHost::lookupShortcodes(const std::string &prefix, size_t limit) {
    return engine_->shortcodes().complete(prefix, limit);
}

std::string FcitxHost::describe(const std::string &text) {
    return engine_->meanings().describe(text);
}

std::vector<std::string> FcitxHost::completeEnglish(const std::string &prefix, size_t limit) {
    return engine_->englishWords().complete(prefix, limit);
}

BlockList *FcitxHost::blockList() {
    BlockList &list = engine_->blockList();
    list.refresh();
    return &list;
}

bool FcitxHost::isSymbol(const std::string &text) { return engine_->extras().isSymbol(text); }

std::optional<size_t> FcitxHost::englishRank(const std::string &word) {
    return engine_->englishWords().rank(word);
}

void FcitxHost::update(const SessionView &view) {
    if (waiting()) {
        waiting_.push_back([this, view] { update(view); });
        askToTell(view.preeditText());
        return;
    }
    behind_.reset();
    if (pressing_ && !view.preedit.empty()) {
        behind_ = view;
        return;
    }
    auto &panel = ic_->inputPanel();
    panel.reset();
    if (!view.preedit.empty()) {
        surrounding(); // (what is expected is taken for told until then)
        forgetExpected(); // it tells now
    }

    fcitx::Text preedit;
    for (const auto &segment : view.preedit) {
        if (segment.highlighted) {
            preedit.append(segment.text, fcitx::TextFormatFlags{fcitx::TextFormatFlag::HighLight,
                                                                fcitx::TextFormatFlag::Underline});
        } else {
            preedit.append(segment.text, fcitx::TextFormatFlag::Underline);
        }
    }
    preedit.setCursor(static_cast<int>(view.cursor));

    if (!view.candidates.empty()) {
        auto list = std::make_unique<fcitx::CommonCandidateList>();
        list->setPageSize(view.pageSize);
        list->setLayoutHint(fcitx::CandidateLayoutHint::Vertical);
        for (int i = 0; i < static_cast<int>(view.candidates.size()); ++i) {
            list->append<AsterCandidateWord>(engine_, view.candidates[i].text, i,
                                             view.candidates[i].comment);
        }
        if (view.conversion) {
            // (Without them there are no numbers. Where digits type text, in
            // predictions, there are to be none.)
            static const auto digits = fcitx::Key::keyListFromString("1 2 3 4 5 6 7 8 9 0");
            list->setSelectionKey(digits);
            list->setCursorPositionAfterPaging(fcitx::CursorPositionAfterPaging::DonotChange);
            list->setPage(view.selected / view.pageSize);
            list->setGlobalCursorIndex(view.selected);
        }
        panel.setCandidateList(std::move(list));
    }
    if (!view.aux.empty()) {
        panel.setAuxUp(fcitx::Text(view.aux));
    }
    if (!view.description.empty()) {
        panel.setAuxDown(fcitx::Text(view.description));
    }

    if (ic_->capabilityFlags().test(fcitx::CapabilityFlag::Preedit)) {
        panel.setClientPreedit(preedit);
        const std::string text = view.preeditText();
        Composed composed{toU32(text), toU32(text.substr(0, view.cursor)).size()};
        if (composed.text != composition_[0].text) {
            composition_[1] = std::move(composition_[0]);
            changed_ = fcitx::now(CLOCK_MONOTONIC);
            asked_ = true;
        }
        composition_[0] = std::move(composed);
    } else {
        panel.setPreedit(preedit);
    }
    ic_->updatePreedit();
    ic_->updateUserInterface(fcitx::UserInterfaceComponent::InputPanel);
}

AsterState::AsterState(AsterEngine *engine, fcitx::InputContext *ic)
    : host(engine, ic), session(engine->backend(), host, engine->sessionConfig()) {}

// AsterEngine ----------------------------------------------------------------

AsterEngine::AsterEngine(fcitx::Instance *instance)
    : instance_(instance),
      factory_([this](fcitx::InputContext &ic) { return new AsterState(this, &ic); }) {
    dispatcher_.attach(&instance_->eventLoop());
    backend_ = std::make_unique<LocalBackend>(
        // Both callbacks run on the worker thread; hop to the main thread.
        [this](ConversionResult result) {
            dispatcher_.schedule(
                [this, result = std::move(result)]() mutable { onResult(std::move(result)); });
        },
        [this](const std::string &error) {
            dispatcher_.schedule([error]() { FCITX_ERROR() << "aster: " << error; });
        });
    presence_ = std::make_unique<discord::Presence>(update::currentVersion());
    backend_->setUsageCallback([this](size_t characters, size_t conversions) {
        presence_->note(characters, conversions);
    });
    learningAction_.setShortText("学習を止める");
    learningAction_.setLongText("Aster の学習を一時的に止めます");
    learningAction_.setIcon("media-playback-pause");
    learningAction_.setCheckable(true);
    learningAction_.connect<fcitx::SimpleAction::Activated>(
        [this](fcitx::InputContext *ic) {
            setLearningPaused(!learningPaused_, ic);
            showNotice(learningPaused_ ? "学習停止中" : "学習を再開しました", ic);
        });
    learningAction_.registerAction("aster-pause-learning", &instance_->userInterfaceManager());
    instance_->inputContextManager().registerProperty("asterState", &factory_);
    surroundingWatch_ = instance_->watchEvent(
        fcitx::EventType::InputContextSurroundingTextUpdated,
        fcitx::EventWatcherPhase::PostInputMethod, [this](fcitx::Event &event) {
            auto *ic = static_cast<fcitx::InputContextEvent &>(event).inputContext();
            state(ic)->host.told();
            state(ic)->session.checkOffer();
        });
    reloadConfig();

    if (const char *xdg = std::getenv("XDG_DATA_HOME"); xdg && *xdg) {
        backend_->setUserDictionaryPath(std::string(xdg) + "/aster/user-dictionary.tsv");
        backend_->setHistoryPath(std::string(xdg) + "/aster/history.tsv");
        blockList_.setPath(std::string(xdg) + "/aster/blocked.tsv");
        backend_->setBlockedPath(blockList_.path());
    } else if (const char *home = std::getenv("HOME")) {
        backend_->setUserDictionaryPath(std::string(home) +
                                        "/.local/share/aster/user-dictionary.tsv");
        backend_->setHistoryPath(std::string(home) + "/.local/share/aster/history.tsv");
        blockList_.setPath(std::string(home) + "/.local/share/aster/blocked.tsv");
        backend_->setBlockedPath(blockList_.path());
    }
    updateThread_ = std::thread([this] { updateLoop(); });
}

namespace {

// A path of the settings: ~/ is the home directory.
std::string expandHome(const std::string &path) {
    const char *home = std::getenv("HOME");
    return home && path.compare(0, 2, "~/") == 0 ? home + path.substr(1) : path;
}

// A file of what the user was told already ("": no home directory).
std::string statePathOf(const char *name) {
    if (const char *xdg = std::getenv("XDG_DATA_HOME"); xdg && *xdg) {
        return std::string(xdg) + "/aster/" + name;
    }
    if (const char *home = std::getenv("HOME")) {
        return std::string(home) + "/.local/share/aster/" + name;
    }
    return {};
}

std::string updateStatePath() { return statePathOf("update-notified"); }

// Changes when a file is put in the place of another (aster-download-model).
std::string stampOf(const std::string &path) {
    struct stat found {};
    if (path.empty() || ::stat(path.c_str(), &found) != 0) {
        return "-;";
    }
    return std::to_string(found.st_ino) + "," + std::to_string(found.st_size) + "," +
           std::to_string(found.st_mtim.tv_sec) + "." + std::to_string(found.st_mtim.tv_nsec) + ";";
}

bool inPath(const std::string &program) {
    const char *path = std::getenv("PATH");
    std::istringstream directories(path ? path : "");
    for (std::string directory; std::getline(directories, directory, ':');) {
        if (::access((directory + "/" + program).c_str(), X_OK) == 0) {
            return true;
        }
    }
    return false;
}

} // namespace

void AsterEngine::updateLoop() {
    int wait = update::kFirstCheckDelaySeconds;
    for (;;) {
        {
            std::unique_lock lock(updateMutex_);
            if (updateWake_.wait_for(lock, std::chrono::seconds(wait),
                                     [this] { return updateStopping_; })) {
                return;
            }
        }
        wait = update::kCheckIntervalSeconds;
        if (!checkForUpdates_) {
            continue;
        }
        if (auto latest = updateFetcher_.fetchLatest()) {
            dispatcher_.schedule([this, latest = *latest] { notifyUpdate(latest); });
        }
    }
}

void AsterEngine::notifyUpdate(const update::Release &release) {
    const std::string statePath = updateStatePath();
    if (!checkForUpdates_ || statePath.empty() ||
        !update::shouldNotify(release, update::currentVersion(),
                              update::readNotified(statePath))) {
        return;
    }
    auto *addon = notifications();
    if (!addon) {
        return; // told next time, when there may be a way to tell
    }
    const std::string url = release.url;
    addon->call<fcitx::INotifications::sendNotification>(
        "Aster", 0, "fcitx-aster", "Aster " + release.version + " が公開されました",
        std::string("お使いのバージョンは ") + update::currentVersion() + " です。",
        std::vector<std::string>{"open", "リリースを開く"}, -1,
        [url](const std::string &action) {
            if (action == "open") {
                fcitx::startProcess({"xdg-open", url});
            }
        },
        nullptr);
    update::writeNotified(statePath, release.version);
    FCITX_INFO() << "aster: new release " << release.version << " (" << url << ")";
}

void AsterEngine::notifyNoModel() {
    modelMissing_ = false; // (at most once while this runs)
    const std::string statePath = statePathOf("model-notified");
    std::error_code ec;
    if (statePath.empty() || std::filesystem::exists(statePath, ec)) {
        return;
    }
    auto *addon = notifications();
    if (!addon) {
        return;
    }
    const bool window = inPath("aster-settings");
    addon->call<fcitx::INotifications::sendNotification>(
        "Aster", 0, "fcitx-aster", "Aster の変換モデルがありません",
        window ? "設定画面の「データ」で取得すると、変換の精度が上がります。"
               : "端末で aster-download-model を実行し、Fcitx5 を再起動してください。",
        window ? std::vector<std::string>{"open", "設定画面を開く"} : std::vector<std::string>{}, -1,
        [](const std::string &action) {
            if (action == "open") {
                fcitx::startProcess({"aster-settings", "--data"});
            }
        },
        nullptr);
    std::filesystem::create_directories(std::filesystem::path(statePath).parent_path(), ec);
    std::ofstream(statePath) << "told\n";
}

AsterEngine::~AsterEngine() {
    {
        std::lock_guard lock(updateMutex_);
        updateStopping_ = true;
    }
    updateWake_.notify_all();
    updateFetcher_.cancel();
    if (updateThread_.joinable()) {
        updateThread_.join();
    }
    backend_.reset(); // joins the worker thread
    presence_.reset();
    dispatcher_.detach();
}

AsterState *AsterEngine::state(fcitx::InputContext *ic) { return ic->propertyFor(&factory_); }

void AsterEngine::reloadConfig() {
    fcitx::readAsIni(config_, kConfigFile);
    applyConfig();
}

void AsterEngine::setConfig(const fcitx::RawConfig &config) {
    config_.load(config, true);
    fcitx::safeSaveAsIni(config_, kConfigFile);
    applyConfig();
}

std::string AsterEngine::resolveDataFile(const std::string &configured, const char *env,
                                         const std::string &fileName) const {
    namespace fs = std::filesystem;
    if (!configured.empty()) {
        return expandHome(configured);
    }
    if (const char *value = std::getenv(env); value && *value) {
        return value;
    }
    std::vector<std::string> candidates;
    if (const char *xdg = std::getenv("XDG_DATA_HOME"); xdg && *xdg) {
        candidates.push_back(std::string(xdg) + "/aster/" + fileName);
    } else if (const char *home = std::getenv("HOME")) {
        candidates.push_back(std::string(home) + "/.local/share/aster/" + fileName);
    }
    candidates.push_back("/usr/local/share/aster/" + fileName);
    candidates.push_back("/usr/share/aster/" + fileName);
    for (const auto &path : candidates) {
        std::error_code ec;
        if (fs::exists(path, ec)) {
            return path;
        }
    }
    return {};
}

std::string AsterEngine::tablePath(const std::string &name, std::string_view bundled,
                                   const char *env, const std::string &fileName) const {
    return name.find('/') != std::string::npos ? expandHome(name)
           : name == bundled                   ? resolveDataFile("", env, fileName)
                                               : resolveDataFile("", "", name);
}

// The table of chords. It is a text file that the user may be changing.
void AsterEngine::loadChords() {
    const std::string &name = *config_.chordTable;
    const std::string path =
        name.empty() ? std::string()
                     : tablePath(name, kStandardChordTable, "ASTER_CHORDS", "chords-standard.tsv");
    const std::string now = name + '\n' + path + '\n' + stampOf(path);
    if (now == chordsPath_) {
        return;
    }
    chordsPath_ = now;
    sessionConfig_.chordTable = name.empty() ? nullptr : ChordTable::load(path);
    if (!name.empty() && !sessionConfig_.chordTable) {
        FCITX_WARN() << "aster: failed to load the table of chords " << name;
    }
}

void AsterEngine::applyKeys() {
    const AsterKeyConfig &keys = *config_.keys;
    const std::pair<KeyAction, const fcitx::KeyListOption *> options[] = {
        {KeyAction::Convert, &keys.convert},
        {KeyAction::Predict, &keys.predict},
        {KeyAction::Commit, &keys.commit},
        {KeyAction::Cancel, &keys.cancel},
        {KeyAction::Backspace, &keys.backspace},
        {KeyAction::Delete, &keys.del},
        {KeyAction::Left, &keys.left},
        {KeyAction::Right, &keys.right},
        {KeyAction::Home, &keys.home},
        {KeyAction::End, &keys.end},
        {KeyAction::NextCandidate, &keys.nextCandidate},
        {KeyAction::PrevCandidate, &keys.prevCandidate},
        {KeyAction::NextPage, &keys.nextPage},
        {KeyAction::PrevPage, &keys.prevPage},
        {KeyAction::Shrink, &keys.shrink},
        {KeyAction::Expand, &keys.expand},
        {KeyAction::Hiragana, &keys.hiragana},
        {KeyAction::Katakana, &keys.katakana},
        {KeyAction::HalfKatakana, &keys.halfKatakana},
        {KeyAction::FullAlpha, &keys.fullAlpha},
        {KeyAction::HalfAlpha, &keys.halfAlpha},
        {KeyAction::PrevSegment, &keys.prevSegment},
        {KeyAction::NextSegment, &keys.nextSegment},
        {KeyAction::Forget, &keys.forget},
        {KeyAction::PauseLearning, &keys.pauseLearning},
        {KeyAction::UndoCommit, &keys.undoCommit},
        {KeyAction::Reconvert, &keys.reconvert},
        {KeyAction::AddWord, &keys.addWord},
        {KeyAction::Block, &keys.block},
        {KeyAction::Furigana, &keys.furigana},
        {KeyAction::FixCommit, &keys.fixCommit},
        {KeyAction::Restyle, &keys.restyle},
        {KeyAction::Respell, &keys.respell},
        {KeyAction::Rephrase, &keys.rephrase},
        {KeyAction::EditSelection, &keys.editSelection},
    };
    static_assert(std::size(options) == kKeyActionCount);
    for (const auto &[action, option] : options) {
        std::vector<KeyBinding> bindings;
        for (const fcitx::Key &fkey : option->value()) {
            const Key key = toKey(fkey);
            if (key.sym != Key::Sym::Other) {
                bindings.push_back(bindingOf(key));
            }
        }
        sessionConfig_.keymap.set(action, std::move(bindings));
    }
}

void AsterEngine::applyConfig() {
    sessionConfig_.profile = *config_.profile;
    sessionConfig_.useContext = *config_.useContext;
    sessionConfig_.numCandidates = *config_.numCandidates;
    sessionConfig_.pageSize = *config_.pageSize;
    sessionConfig_.enablePrediction = *config_.enablePrediction;
    sessionConfig_.numPredictions = *config_.numPredictions;
    sessionConfig_.enableLearning = *config_.enableLearning;
    sessionConfig_.enableEmoji = *config_.enableEmoji;
    sessionConfig_.fullWidthSpace = *config_.fullWidthSpace;
    parsePunctuation(AsterPunctuationToString(*config_.punctuation), sessionConfig_);
    sessionConfig_.predictNext = *config_.predictNext;
    sessionConfig_.predictPhrases = *config_.predictPhrases;
    sessionConfig_.checkHomophones = *config_.checkHomophones;
    sessionConfig_.suggestWords = *config_.suggestWords;
    sessionConfig_.enableRomaji = *config_.enableRomaji;
    sessionConfig_.furiganaStyle =
        parseFuriganaStyle(AsterFuriganaStyleToString(*config_.furiganaStyle));
    sessionConfig_.alnumWidth = parseAlnumWidth(AsterAlnumWidthToString(*config_.alnumWidth));
    sessionConfig_.autoCloseBrackets = *config_.autoCloseBrackets;
    sessionConfig_.spaceAroundAlnum = *config_.spaceAroundAlnum;
    checkForUpdates_ = *config_.checkForUpdates;
    if (presence_) {
        presence_->configure(*config_.discordPresence, *config_.discordClientId,
                             *config_.discordAlways);
    }
    sessionConfig_.enableEnglishCompletion = *config_.enableEnglishCompletion;

    sessionConfig_.showMeanings = *config_.showMeanings;
    sessionConfig_.showMeaningList = *config_.showMeaningList;
    sessionConfig_.enableEmojiShortcodes = *config_.enableEmojiShortcodes;
    sessionConfig_.enableSymbols = *config_.enableSymbols;
    sessionConfig_.enableSingleKanji = *config_.enableSingleKanji;
    sessionConfig_.enableDateTime = *config_.enableDateTime;
    sessionConfig_.enableCalculator = *config_.enableCalculator;
    sessionConfig_.enablePostalCode = *config_.enablePostalCode;
    sessionConfig_.enableTranslations = *config_.enableTranslations;
    sessionConfig_.enableKanjiParts = *config_.enableKanjiParts;
    sessionConfig_.correctKeyShift = *config_.correctKeyShift;
    sessionConfig_.correctTypos = *config_.correctTypos;
    sessionConfig_.correctEnglish = *config_.correctEnglish;
    sessionConfig_.keepTyped = *config_.keepTyped;
    sessionConfig_.chordInput = *config_.chordInput;
    sessionConfig_.liveConversion = *config_.liveConversion;
    sessionConfig_.kanaInput = *config_.kanaInput;
    sessionConfig_.thumbShift = *config_.thumbShift;
    sessionConfig_.thumbShiftTime = *config_.thumbShiftTime;
    for (const auto &[option, binding, fallback] :
         {std::tuple{&*config_.thumbLeftKey, &sessionConfig_.thumbLeft, Key::Sym::Muhenkan},
          std::tuple{&*config_.thumbRightKey, &sessionConfig_.thumbRight, Key::Sym::Henkan}}) {
        const auto parsed = parseKeyBinding(*option);
        if (!parsed) {
            FCITX_WARN() << "aster: unknown thumb key " << *option;
        }
        *binding = parsed.value_or(KeyBinding{fallback});
    }
    sessionConfig_.keepRepeats = *config_.keepRepeatedLetters;
    sessionConfig_.romajiTable = nullptr;
    if (const std::string &name = *config_.romajiTable; !name.empty()) {
        sessionConfig_.romajiTable =
            RomajiTable::load(tablePath(name, "azik", "ASTER_AZIK", "romaji-azik.tsv"),
                              sessionConfig_.keepRepeats);
        if (!sessionConfig_.romajiTable) {
            FCITX_WARN() << "aster: failed to load the romaji table " << name;
        }
    }
    loadChords();
    setSymbols(*config_.symbols, *config_.halfWidthSymbols, *config_.waveDash, sessionConfig_);
    sessionConfig_.notation = !config_.notation->empty();
    applyKeys();

    const std::string extrasPath = resolveDataFile("", "ASTER_EXTRAS", "mozc-extras.tsv");
    if (extrasPath != extrasPath_) {
        extras_ = std::make_unique<Extras>();
        if (!extrasPath.empty() && !extras_->load(extrasPath)) {
            FCITX_WARN() << "aster: failed to load " << extrasPath;
        }
        extrasPath_ = extrasPath;
    }

    const std::string postalCodesPath =
        resolveDataFile("", "ASTER_POSTAL_CODES", "postal-codes.tsv");
    if (postalCodesPath != postalCodesPath_) {
        postalCodes_ = std::make_unique<Dictionary>();
        if (!postalCodesPath.empty() && !postalCodes_->load(postalCodesPath)) {
            FCITX_WARN() << "aster: failed to load " << postalCodesPath;
        }
        postalCodesPath_ = postalCodesPath;
    }

    const std::string translationsPath =
        resolveDataFile("", "ASTER_TRANSLATIONS", "translations.tsv");
    if (translationsPath != translationsPath_) {
        translations_ = std::make_unique<Dictionary>();
        if (!translationsPath.empty() && !translations_->load(translationsPath)) {
            FCITX_WARN() << "aster: failed to load " << translationsPath;
        }
        translationsPath_ = translationsPath;
    }

    const std::string synonymsPath = resolveDataFile("", "ASTER_SYNONYMS", "synonyms.tsv");
    if (synonymsPath != synonymsPath_) {
        synonyms_ = std::make_unique<Dictionary>();
        if (!synonymsPath.empty() && !synonyms_->load(synonymsPath)) {
            FCITX_WARN() << "aster: failed to load " << synonymsPath;
        }
        synonymsPath_ = synonymsPath;
    }

    const std::string kanjiPartsPath = resolveDataFile("", "ASTER_KANJI_PARTS", "kanji-parts.tsv");
    if (kanjiPartsPath != kanjiPartsPath_) {
        kanjiParts_ = std::make_unique<KanjiParts>();
        if (!kanjiPartsPath.empty() && !kanjiParts_->load(kanjiPartsPath)) {
            FCITX_WARN() << "aster: failed to load " << kanjiPartsPath;
        }
        kanjiPartsPath_ = kanjiPartsPath;
    }

    const std::string shortcodesPath =
        resolveDataFile("", "ASTER_SHORTCODES", "emoji-shortcodes.tsv");
    if (shortcodesPath != shortcodesPath_) {
        shortcodes_ = Shortcodes();
        if (!shortcodesPath.empty() && !shortcodes_.load(shortcodesPath)) {
            FCITX_WARN() << "aster: failed to load " << shortcodesPath;
        }
        shortcodesPath_ = shortcodesPath;
    }

    // Meanings and English words (optional, like the dictionary).
    const std::string meaningsPath = resolveDataFile("", "ASTER_MEANINGS", "meanings.tsv");
    const std::string japaneseMeaningsPath =
        resolveDataFile("", "ASTER_WIKTIONARY", "wiktionary-meanings.tsv");
    const std::string meaningsNow = meaningsPath + '\n' + japaneseMeaningsPath + '\n' +
                                    stampOf(meaningsPath) + stampOf(japaneseMeaningsPath);
    if (meaningsNow != meaningsPath_) {
        meanings_ = std::make_unique<Meanings>();
        if (!meaningsPath.empty() && !meanings_->load(meaningsPath)) {
            FCITX_WARN() << "aster: failed to load " << meaningsPath;
        }
        if (!japaneseMeaningsPath.empty() && !meanings_->loadJapanese(japaneseMeaningsPath)) {
            FCITX_WARN() << "aster: failed to load " << japaneseMeaningsPath;
        }
        meaningsPath_ = meaningsNow;
    }
    const std::string englishPath = resolveDataFile("", "ASTER_ENGLISH", "english.txt");
    if (englishPath + '\n' + stampOf(englishPath) != englishWordsPath_) {
        englishWords_ = WordList();
        if (!englishPath.empty() && !englishWords_.load(englishPath)) {
            FCITX_WARN() << "aster: failed to load " << englishPath;
        }
        englishWordsPath_ = englishPath + '\n' + stampOf(englishPath);
    }

    ZenzOptions options;
    for (const char *name : kModelFileNames) {
        options.modelPath = resolveDataFile(*config_.modelPath, "ASTER_MODEL", name);
        if (!options.modelPath.empty()) {
            break;
        }
    }
    options.dictionaryPath =
        resolveDataFile(*config_.dictionaryPath, "ASTER_DICTIONARY", "dictionary.tsv");
    options.extrasPath = extrasPath;
    options.findEnglish = *config_.correctEnglish;
    options.findTokens = *config_.keepTyped;
    if (options.findEnglish || options.findTokens) {
        options.englishPath = englishPath;
        options.englishNamesPath =
            resolveDataFile("", "ASTER_ENGLISH_NAMES", "english-names.tsv");
    }
    options.threads = *config_.threads;
    options.beamWidth = *config_.beamWidth;
    options.gpu = *config_.useGpu;
    options.stamp = stampOf(options.modelPath) + stampOf(options.dictionaryPath) +
                    stampOf(options.englishPath) + stampOf(options.englishNamesPath);
    modelMissing_ = options.modelPath.empty();
    backend_->setOptions(options);
    backend_->setNotation(resolveDataFile("", "ASTER_NOTATION", "notation.tsv"), *config_.notation);
    backend_->setAppDictionaries(*config_.appDictionaries);
    backend_->setKeepContexts(*config_.useContext);
    backend_->setSyncFolder(expandHome(*config_.syncFolder));
}

void AsterEngine::setLearningPaused(bool paused, fcitx::InputContext *ic) {
    learningPaused_ = paused;
    learningAction_.setChecked(paused);
    if (ic) {
        learningAction_.update(ic);
    }
}

bool AsterEngine::learningDisabled(const std::string &program) const {
    return listsApp(*config_.noLearningApps, program);
}

std::optional<std::string> AsterEngine::profileOf(const std::string &program) const {
    return profileFor(*config_.appProfiles, program);
}

void AsterEngine::showNotice(const std::string &text, fcitx::InputContext *ic) {
    instance_->showCustomInputMethodInformation(ic, text);
}

// Once Fcitx is done with what it does now.
void AsterEngine::turnOff(fcitx::InputContext *ic) {
    dispatcher_.scheduleWithContext(ic->watch(), [this, ic] {
        if (instance_->lastFocusedInputContext() == ic) {
            state(ic)->session.giveBackQueued(); // (typed after the Escape)
            instance_->deactivate();
        }
    });
}

bool AsterEngine::escapeTurnsOff(const std::string &program) const {
    return listsApp(*config_.escapeOffApps, program);
}

// (Fcitx keeps the key only while the input method is off.)
bool AsterEngine::turnsOn(const Key &key) const {
    const fcitx::Key pressed(static_cast<fcitx::KeySym>(key.native),
                             fcitx::KeyStates(static_cast<uint32_t>(key.nativeState)));
    return pressed.checkKeyList(instance_->globalConfig().activateKeys());
}

void AsterEngine::keyPassed(const Key &key, fcitx::InputContext *ic) {
    if (isEscape(key) && escapeTurnsOff(ic->program())) {
        turnOff(ic);
    }
}

void AsterEngine::activate(const fcitx::InputMethodEntry &, fcitx::InputContextEvent &event) {
    auto *ic = event.inputContext();
    if (!std::exchange(state(ic)->activated, true) &&
        event.type() == fcitx::EventType::InputContextFocusIn &&
        listsApp(*config_.offApps, ic->program())) {
        // The first time in this field, and not because the user turned the
        // input method on.
        turnOff(ic);
    }
    if (*config_.enableLearning) {
        event.inputContext()->statusArea().addAction(fcitx::StatusGroup::InputMethod,
                                                     &learningAction_);
    }
    if (modelMissing_) {
        notifyNoModel();
    }
    loadChords();
    // Load the model in the background so the first conversion is fast.
    backend_->preload();
}

void AsterEngine::deactivate(const fcitx::InputMethodEntry &,
                             fcitx::InputContextEvent &event) {
    auto &session = state(event.inputContext())->session;
    auto &host = state(event.inputContext())->host;
    host.goOn();
    session.reset();
    session.forgetCommit();
    host.forgetExpected();
    host.forgetKeys();
}

void AsterEngine::reset(const fcitx::InputMethodEntry &, fcitx::InputContextEvent &event) {
    auto *state = this->state(event.inputContext());
    if (!state->host.settling() && !state->host.pressing()) { // (GTK 3: a key moved the caret)
        state->session.reset();
        state->host.forgetExpected();
    }
}

void AsterEngine::keyEvent(const fcitx::InputMethodEntry &, fcitx::KeyEvent &keyEvent) {
    state(keyEvent.inputContext())->host.noteKey(keyEvent);
    if (keyEvent.isRelease()) {
        // Chorded input types a chord when one of its keys goes up, and a
        // thumb key pressed alone does what it does otherwise.
        Key released = toKey(keyEvent.key());
        const int code = keyEvent.rawKey().code();
        released.code = code > 8 ? static_cast<unsigned>(code - 8) : 0;
        released.time = static_cast<uint32_t>(keyEvent.time());
        if (state(keyEvent.inputContext())->session.releaseKey(released)) {
            keyEvent.filterAndAccept();
        }
        return;
    }
    if (keyEvent.rawKey().isModifier() &&
        state(keyEvent.inputContext())->session.busy()) {
        keyEvent.filterAndAccept(); // (it types nothing; Alt passed on later opens a menu)
        return;
    }
    Key key = toKey(keyEvent.key());
    // Which key it is: XKB's key codes are those of Linux and 8.
    const int code = keyEvent.rawKey().code();
    key.code = code > 8 ? static_cast<unsigned>(code - 8) : 0;
    key.time = static_cast<uint32_t>(keyEvent.time());
    if (key.sym == Key::Sym::Char && hasModifier(key)) {
        // The normalized key drops Shift from Control+Shift+K.
        key.shift = keyEvent.rawKey().states().test(fcitx::KeyState::Shift);
    }
    if ((sessionConfig_.kanaInput || sessionConfig_.thumbShift) &&
        (key.sym == Key::Sym::Char || key.sym == Key::Sym::Other)) {
        // It also drops Shift from a key that types a character with it (#),
        // and the small kana go by Shift.
        key.shift = keyEvent.rawKey().states().test(fcitx::KeyState::Shift);
    }
    if (keyEvent.rawKey().check(FcitxKey_KP_Enter)) {
        key = toKey(fcitx::Key(FcitxKey_Return));
    }
    if (key.sym == Key::Sym::Other && state(keyEvent.inputContext())->session.composing()) {
        // The keypad types into the composition (with nothing composed, its
        // keys are the application's).
        if (const auto sym = keypadSym(keyEvent.key().sym()); sym != FcitxKey_None) {
            key = toKey(fcitx::Key(sym, keyEvent.key().states()));
            key.code = kKeypadCode;
        }
    }
    auto &host = state(keyEvent.inputContext())->host;
    host.setInKey(true);
    const bool taken = state(keyEvent.inputContext())->session.processKey(key);
    host.setInKey(false);
    if (taken) {
        keyEvent.filterAndAccept();
        if (key.alt) {
            host.hideAlt();
        }
    } else if (!keyEvent.key().isModifier()) {
        host.goOn();
        host.forgetExpected(); // it may change the text
        keyPassed(key, keyEvent.inputContext());
    }
}

void AsterEngine::onResult(ConversionResult result) {
    instance_->inputContextManager().foreach([this, &result](fcitx::InputContext *ic) {
        return !state(ic)->session.onResult(result);
    });
}

std::vector<std::string> AsterEngine::lookupEmoji(const std::vector<std::string> &keys) {
    constexpr size_t kMaxEmoji = 10;
    std::vector<std::string> found;
    auto *addon = emoji();
    if (!addon) {
        return found;
    }
    // CLDR keywords are a mix of kanji, hiragana and katakana (猫, すし, ネコ),
    // so every conversion candidate of the reading serves as a key.
    for (const auto &key : keys) {
        for (const auto &e : addon->call<fcitx::IEmoji::query>("ja", key, false)) {
            if (found.size() >= kMaxEmoji) {
                return found;
            }
            if (std::find(found.begin(), found.end(), e) == found.end()) {
                found.push_back(e);
            }
        }
    }
    return found;
}

} // namespace aster

FCITX_ADDON_FACTORY(aster::AsterEngineFactory);
