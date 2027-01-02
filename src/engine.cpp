#include "engine.h"

#include "apps.h"
#include "autobackup.h"
#include "ownnotation.h"
#include "utf8.h"

#include <clipboard_public.h>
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
#include <ctime>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <thread>

namespace aster {

namespace {

constexpr const char *kConfigFile = "conf/aster.conf";
constexpr size_t kContextLength = 40;
// The input modes, as they are called in the status area.
struct KanaModeName {
    KanaMode mode;
    const char *name;
};
constexpr KanaModeName kKanaModes[] = {
    {KanaMode::Hiragana, "ひらがな"}, {KanaMode::Katakana, "カタカナ"}, {KanaMode::HalfKatakana, "半角カナ"}};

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

// And back. (One that was not pressed, such as a letter of a chord, has no key of Fcitx's: a
// character is its own key symbol.)
fcitx::Key fromKey(const Key &key) {
    using S = Key::Sym;
    static constexpr std::pair<S, fcitx::KeySym> kSyms[] = {
        {S::Space, FcitxKey_space},   {S::Return, FcitxKey_Return}, {S::BackSpace, FcitxKey_BackSpace},
        {S::Delete, FcitxKey_Delete}, {S::Left, FcitxKey_Left},     {S::Right, FcitxKey_Right},
        {S::Up, FcitxKey_Up},         {S::Down, FcitxKey_Down},     {S::Home, FcitxKey_Home},
        {S::End, FcitxKey_End},       {S::PageUp, FcitxKey_Page_Up}, {S::PageDown, FcitxKey_Page_Down},
        {S::Tab, FcitxKey_Tab},       {S::Escape, FcitxKey_Escape}, {S::Henkan, FcitxKey_Henkan},
        {S::Muhenkan, FcitxKey_Muhenkan}, {S::F6, FcitxKey_F6},     {S::F7, FcitxKey_F7},
        {S::F8, FcitxKey_F8},         {S::F9, FcitxKey_F9},         {S::F10, FcitxKey_F10}};
    auto sym = static_cast<fcitx::KeySym>(key.native != 0 ? key.native : key.ch);
    for (const auto &[named, native] : kSyms) {
        if (key.native == 0 && named == key.sym) {
            sym = native;
        }
    }
    return fcitx::Key(sym, fcitx::KeyStates(static_cast<uint32_t>(key.nativeState)));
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
constexpr uint64_t kDropped = 100000; // what was composed is gone for all by then

// For settle(), in microseconds.
constexpr uint64_t kMaxHeld = 2000000; // for the modifier keys to go up
constexpr uint64_t kReleased = 20000;  // the application knows that they did by then
constexpr uint64_t kMaxMove = 300000;  // for the application to tell that the caret moved
constexpr uint64_t kNextKey = 1000000; // the same, if it tells at the next key only (GTK 3)

// For press(), in microseconds: the application has the key by then (5 ms do).
constexpr uint64_t kEachKey = 3000; // for each BackSpace after the first, on top of:
constexpr uint64_t kKeyTime = 30000;

// For commits in a key or an answer (Wait::Passing), in microseconds.
constexpr uint64_t kRisky = 100000; // so long after what is composed changed, or a commit
constexpr uint64_t kAnswer = 50000; // the application told of that by then
constexpr uint64_t kFrame = 25000;  // and where the caret is, once it has drawn (GTK 4)
constexpr uint64_t kCalm = 8000;    // nothing to do for so long: all that was told is known

// Chrome, and what is made of it, tells what is selected on Wayland: but for a
// text longer than can be told (4,000 bytes; what is composed is left out).
constexpr std::string_view kChromiums =
    "chrome, google-chrome, chromium, chromium-browser, brave-browser, microsoft-edge, "
    "vivaldi-stable, opera, electron, code, code-insiders, codium, vscodium, cursor, slack, "
    "discord, obsidian, notion, signal, teams-for-linux, element";
constexpr std::string_view kFirefoxes =
    "firefox, firefox-esr, firefox-nightly, firefox-developer-edition, librewolf, waterfox, "
    "floorp, zen, zen-browser, icecat, thunderbird, betterbird, tor browser, mullvad browser";
constexpr std::string_view kLibreOffices = "soffice, soffice.bin, libreoffice";
constexpr std::string_view kLibreOfficeWindows = // (without the module, by the name of the window)
    "libreoffice-writer, libreoffice-calc, libreoffice-impress, libreoffice-draw, libreoffice-math, "
    "libreoffice-base";
constexpr const char *kProbe = "・"; // composed to be told what is around it
constexpr std::u32string_view kSentenceEnds = U".!?。．！？｡‼⁇⁈⁉\n";
constexpr size_t kLongText = 3000;
constexpr size_t kLongSelection = 1800; // half of that is told left of a caret
constexpr size_t kSameText = 8;         // characters that tell where a caret is

// (Some applications get the code rather than the symbol.)
static const fcitx::Key kLeftKey(FcitxKey_Left, fcitx::KeyStates(), 113);
static const fcitx::Key kRightKey(FcitxKey_Right, fcitx::KeyStates(), 114);
static const fcitx::Key kBackSpaceKey(FcitxKey_BackSpace, fcitx::KeyStates(), 22);
static const fcitx::Key kControlKey(FcitxKey_Control_L, fcitx::KeyState::Alt, 37);

void FcitxHost::commit(const std::string &text) {
    leaveOpen();
    insertInto(text, "", [this, text] { ic_->commitString(text); });
}

// A commit through input-method-v2 names the last thing that Fcitx was told. The
// compositors made with wlroots (sway) leave it out if they told of something else
// since, and the text is lost. Applications tell of their text whenever what is
// composed changes: where Fcitx draws the candidates meanwhile, a key that came
// just before that is handled first, and an answer may take less time than they do
// (RequestKind::Period). So the commit waits (Wait::Passing) until that is told and
// nothing else is left to do.
void FcitxHost::insertInto(const std::string &left, const std::string &right,
                           const std::function<void()> &insert) {
    const auto *around = surrounding();
    const bool later = waitsToPass();
    const auto put = [this, &insert, around] {
        insert();
        committed_ = fcitx::now(CLOCK_MONOTONIC);
        asked_ = true;
        toldThen_ = around != nullptr;
    };
    if (!around) {
        if (later) {
            waiting_.push_back([this, left, right, insert] { insertInto(left, right, insert); });
        } else {
            put();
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
    put();
    if (told_.empty()) {
        replaced_.clear();
    }
    for (const Composed &composed : composition_) {
        if (!composed.text.empty() && composed.text != toU32(left)) {
            replaced_.push_back(leftOf(before) + composed.text);
        }
    }
    expect(before, after);
    const bool alone = !std::exchange(composing_, false);
    dropped_ = 0;
    composition_ = {};
    composed_.reset(); // (it is told again as it was, if it was committed so)
    bare_ = std::move(after);
    if (std::exchange(deleted_, false) || alone) {
        askAgain();
    }
}

// Whether what is asked for in an event waits (Wait::Passing) until the application told
// of what was asked for just before that. (What waits already goes first.) So does what
// follows a deletion in Firefox by its module: where that was at the end of the text, it
// would not tell anything any more until the text is edited.
bool FcitxHost::waitsToPass() {
    const uint64_t now = fcitx::now(CLOCK_MONOTONIC);
    if (!waiting() && now < deletedAt_ + kDropped && firefox() && ic_->frontendName() == "dbus") {
        wait_ = Wait::Passing;
        passBy_ = deletedAt_ + kDropped;
        waitFor(kDropped);
    } else if (inEvent_ && !waiting() && now < std::max(changed_, committed_) + kRisky &&
               ic_->frontendName() == "wayland_v2") {
        wait_ = Wait::Passing;
        passBy_ = now + kRisky;
        waitFor(kCalm);
    }
    return waiting() || wait_ == Wait::Passing;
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
            const uint64_t since = std::max(changed_, committed_);
            if ((wait_ == Wait::Passing || wait_ == Wait::Dropped) && now < passBy_ &&
                (now > due + kCalm / 2 || now < since + (asked_ ? kAnswer : kFrame))) {
                waitFor(kCalm); // (there was something to do, or it has yet to tell)
            } else if (wait_ == Wait::Told) {
                wait_ = Wait::Cleared;
                showPreedit("");
                waitFor(kSettleTime);
            } else if (wait_ == Wait::Cleared ||
                       (wait_ == Wait::Dropped && !probe_.empty())) {
                const bool tells = wait_ == Wait::Dropped && tells_;
                wait_ = Wait::Inserted;
                ic_->commitString(probe_);
                waitFor(tells ? kMaxWait : kSettleTime);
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
    const bool inEvent = std::exchange(inEvent_, false); // (they do not wait again)
    if (wait_ == Wait::Passing) {
        wait_ = Wait::No;
        for (const auto &step : steps) {
            step();
        }
        inEvent_ = inEvent;
        return;
    }
    if (wait_ == Wait::Asked || wait_ == Wait::Told) {
        showPreedit("");
    }
    if (wait_ == Wait::Dropped) { // (Firefox may have told of what was composed)
        ic_->surroundingText().setText(expected_.text, expected_.cursor, expected_.anchor);
    }
    // An application that told of the character deletes as much as it is asked.
    extra_ = wait_ == Wait::Inserted && toldOfProbe() ? static_cast<int>(toU32(probe_).size()) : 0;
    wait_ = Wait::No;
    told_.clear();
    settled_ = true;
    for (const auto &step : steps) {
        step();
    }
    settled_ = false;
    inEvent_ = inEvent;
}

// Whether it told of the character that was put there (Wait::Inserted).
// (夏 alone and the 夏 put behind it end like 夏夏: it did not.)
bool FcitxHost::toldOfProbe() const {
    const std::u32string left = leftOf(aroundOf(ic_->surroundingText()));
    const std::u32string want = leftOf(expected_);
    return left != want && sameEnd(left, want + toU32(probe_));
}

// The application told what is around the caret (or Fcitx repeated it).
void FcitxHost::told() {
    auto &cached = ic_->surroundingText();
    const Around now = aroundOf(cached);
    asked_ = false;
    if ((settle_ == Settle::Probed || settle_ == Settle::Seen) && cached.isValid()) {
        const std::u32string left = leftOf(place_), probe = toU32(kProbe);
        if (settle_ == Settle::Probed && leftOf(now).ends_with(probe)) {
            there_ = isSentenceAt(now, left + probe, toU32(place_.text).substr(left.size()));
            settle_ = Settle::Seen;
            showPreedit("");
            settleIn(kSettleTime);
        }
        told_.push_back(now); // (what is known stays)
        expected_ = place_;
        cached.setText(place_.text, place_.cursor, place_.anchor);
        return;
    }
    if (wait_ == Wait::Dropped && inGnomeShell() && !droppedText_.empty() &&
        now.cursor == expected_.cursor && now.cursor == now.anchor &&
        toU32(now.text) == leftOf(expected_) + droppedText_ +
                               toU32(expected_.text).substr(leftOf(expected_).size())) {
        likeFirefox_ = true;
        probe_.clear(); // (it would not count that)
    }
    if (wait_ == Wait::Passing && fcitx::now(CLOCK_MONOTONIC) < passBy_) {
        waitFor(kCalm); // (Firefox tells more than once)
    }
    if (wait_ == Wait::Inserted && toldOfProbe()) {
        waitFor(kSettleTime);
    }
    if (!told_.empty() && !composing_ && now == expected_ && !toldBefore(now)) {
        tells_ = true;
    }
    if (!told_.empty() && !waiting() && !toldBefore(now)) {
        const bool late = toldLate(now);
        if (late || (pressing_ && !(now == expected_)) || (firefox() && (deleted_ || composing_))) {
            // It is not there yet. (Firefox even tells of 「」 or にほん|ご then, of
            // nothing else until something is composed, and then of a wrong place.)
            told_.push_back(now);
            if (late) {
                askAgain();
            }
        } else {
            told_.clear(); // it tells by itself, as most do
        }
    }
    if (cached.isValid() && told_.empty()) {
        const bool known = now == bare_; // (what was composed there is gone)
        takeOutComposed(now);
        notePicked(now, known || (composed_ && now == composed_->told));
    }
    if ((settle_ == Settle::Arrow || settle_ == Settle::Told) && cached.isValid()) {
        if (arrivedAt(now)) {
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
        // (LibreOffice counts what is composed there.)
        if (!toldBefore(now) && now.cursor == now.anchor &&
            (sameEnd(leftOf(now), leftOf(expected_)) ||
             (wait_ == Wait::Asked &&
              sameEnd(leftOf(now), leftOf(expected_) + toU32(probe_))))) {
            wait_ = Wait::Told;
            waitFor(kSettleTime);
        }
    }
}

// Firefox tells of what was composed, or some of it, as a part of its text, if that
// was committed as soon as it was converted or typed, or of the text without it where
// only the caret has moved; and of nothing else until something is composed.
bool FcitxHost::toldLate(const Around &now) const {
    if (now.text == expected_.text) {
        // (It did not notice that an arrow key moved the caret before it.)
        return firefox() && !(now == expected_) &&
               fcitx::now(CLOCK_MONOTONIC) < committed_ + kDropped;
    }
    const std::u32string text = toU32(now.text), left = leftOf(now);
    const bool here = text.starts_with(leftOf(expected_));
    return std::any_of(told_.begin(), told_.end(),
                       [&](const Around &before) {
                           return before.text == now.text || (!here && leftOf(before) == left);
                       }) ||
           (!here && std::any_of(replaced_.begin(), replaced_.end(),
                                 [&](const std::u32string &with) { return text.starts_with(with); }));
}

// Whether that is what is told of a caret between these two by an application that tells of the
// sentence that it is in.
bool FcitxHost::isSentenceAt(const Around &now, const std::u32string &left, const std::u32string &right) {
    const std::u32string text = toU32(now.text);
    if (now.cursor != now.anchor || now.cursor > text.size() || text.empty()) {
        return false;
    }
    const std::u32string before = text.substr(0, now.cursor), behind = text.substr(now.cursor);
    const auto ends = [](const std::u32string &part) {
        const size_t last = part.find_last_not_of(U" 　");
        return last == std::u32string::npos || kSentenceEnds.find(part[last]) != std::u32string::npos;
    };
    return left.ends_with(before) && right.starts_with(behind) &&
           ends(left.substr(0, left.size() - before.size())) &&
           (behind.size() == right.size() || (!behind.empty() && ends(behind)));
}

// LibreOffice tells what is composed as a part of its text, where it would be the
// context of its own conversion: the Session gets the text without it. In other
// applications the text is what it was before, whatever is composed.
void FcitxHost::takeOutComposed(const Around &now) {
    std::u32string text = toU32(now.text);
    const bool composing = !composition_[0].text.empty();
    if (tellsSentences() && !(now == bare_)) {
        // (With or without what is composed, which may end a sentence: what is left of that is known.)
        const std::u32string left = leftOf(bare_), right = toU32(bare_.text).substr(left.size());
        for (const auto &[composed, cursor] : {composition_[0], composition_[1], Composed{}}) {
            if (isSentenceAt(now, left + composed.substr(0, cursor), composed.substr(cursor) + right)) {
                composed_ = Seen{now, bare_, now.cursor};
                return;
            }
        }
    }
    if (inGnomeShell() && !likeFirefox_ && composing && now.cursor == now.anchor &&
        now.cursor == bare_.cursor && leftOf(now) == leftOf(bare_)) {
        const std::u32string there = toU32(bare_.text);
        likeFirefox_ = text.size() < there.size() && text.size() >= now.cursor &&
                       there.ends_with(text.substr(now.cursor));
    }
    if (firefox() && (composing || dropping()) && !(now == bare_) && now.cursor == now.anchor &&
        now.cursor == bare_.cursor && leftOf(now) == leftOf(bare_)) {
        // (It leaves out as many characters behind the caret as are composed, and once more
        // as many as there are more than before. Where there are fewer, the end of what is
        // composed is left there: は behind 今日は for きょうは.)
        const auto rightOf = [&now](const std::u32string &all) {
            return all.substr(std::min<size_t>(now.cursor, all.size()));
        };
        const std::u32string right = rightOf(text), there = rightOf(toU32(bare_.text));
        if (there.ends_with(right) ||
            (right.ends_with(there) &&
             composition_[0].text.ends_with(right.substr(0, right.size() - there.size())))) {
            composed_ = Seen{now, bare_, now.cursor};
            return;
        }
    }
    if (!composing) {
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
    // (It may not have the last change yet.)
    for (const auto &[composed, cursor] : composition_) {
        if (!composed.empty() && now.cursor == now.anchor && now.cursor >= cursor &&
            now.cursor <= text.size() &&
            text.compare(now.cursor - cursor, composed.size(), composed) == 0) {
            likeOffice_ = likeOffice_ || inGnomeShell(); // (no other does)
            const auto caret = static_cast<unsigned int>(now.cursor - cursor);
            text.erase(caret, composed.size());
            composed_ = Seen{now, {toU8(text), caret, caret}, caret};
            return;
        }
    }
    bare_ = now;
}

// (In GNOME Shell only from what it tells: without some of the text while something is composed,
// or with what was composed when that is gone.)
bool FcitxHost::firefox() const { return likeFirefox_ || listsApp(kFirefoxes, ic_->program()); }

bool FcitxHost::libreOffice() const { return listsApp(kLibreOffices, ic_->program()); }

bool FcitxHost::tellsSentences() const {
    return (likeOffice_ && !likeFirefox_) || libreOffice() || listsApp(kLibreOfficeWindows, ic_->program());
}

// LibreOffice tells of the sentence that the caret is in or, if some text in one
// paragraph is selected, of that alone, with a caret before it. If that is a part of the
// sentence that it told of before, at the caret, it is where it was selected.
// (`caret`: it is known to be one.)
void FcitxHost::notePicked(const Around &now, bool caret) {
    if (!libreOffice() || (picked_ && now == picked_->first)) {
        return;
    }
    picked_.reset();
    const std::u32string text = toU32(now.text), all = toU32(sentence_.text);
    const size_t at = sentence_.cursor;
    if (!caret && composition_[0].text.empty() && now.cursor == 0 && now.anchor == 0 && !text.empty() &&
        text.size() < all.size() && at <= all.size()) {
        // (Made from there, or up to there; or around it, by a double click.)
        const size_t first = at - std::min(at, text.size());
        const size_t begin = all.compare(at, text.size(), text) == 0 ? at : all.find(text, first);
        if (begin <= at) {
            const auto from = static_cast<unsigned int>(begin);
            const auto to = static_cast<unsigned int>(begin + text.size());
            // (The caret is at the end that was moved: the left one if it was up to there.)
            picked_.emplace(now, to == at ? Around{sentence_.text, from, to}
                                          : Around{sentence_.text, to, from});
            return;
        }
    }
    sentence_ = now;
}

// The text around the caret with what is selected where the application tells of a caret
// only: that is not sure before an arrow key was pressed (settle).
//
// Firefox has the caret where the selection begins. What was selected last is known to
// Fcitx, whatever application that was in: it is that if the text goes on with it.
std::optional<FcitxHost::Around> FcitxHost::supposed() {
    const auto *around = surrounding();
    if (!around || waiting() || around->cursor() != around->anchor()) {
        return std::nullopt;
    }
    const Around now = aroundOf(*around);
    if (picked_ && now == picked_->first) {
        return picked_->second;
    }
    if (!firefox() || (untouched_ && samePlace(now, *untouched_))) {
        return std::nullopt;
    }
    const std::u32string selected = toU32(engine_->lastSelected(ic_)), text = toU32(now.text);
    if (selected.empty() || now.cursor > text.size() ||
        text.compare(now.cursor, selected.size(), selected) != 0 ||
        selected.find(U'\n') != std::u32string::npos) { // (it deletes in one line only)
        return std::nullopt;
    }
    return Around{now.text, now.cursor, now.cursor + static_cast<unsigned int>(selected.size())};
}

// The same, or as it was told.
std::optional<FcitxHost::Around> FcitxHost::aroundSelected() {
    if (auto place = supposed()) {
        return place;
    }
    const auto *around = surrounding();
    return around ? std::optional(aroundOf(*around)) : std::nullopt;
}

// Firefox (162) composes what follows a deletion as if the caret were still where
// it was before it. What it tells until the commit, and on Wayland after that, is
// that much too far to the right; or, if that is behind the end of the text, it
// tells nothing, and nothing more as the caret moves. After a commit with nothing composed
// before it, it tells what there was before that, and no more: GTK goes by what it told last
// when it counts the characters to be deleted, and would take others along. It tells again
// what there is, once it knows better, if an empty text is committed (which it leaves alone).
void FcitxHost::askAgain() {
    if (!onWayland() || !firefox()) {
        return;
    }
    askTimer_ = engine_->instance()->eventLoop().addTimeEvent(
        CLOCK_MONOTONIC, fcitx::now(CLOCK_MONOTONIC) + kSettleTime, 1,
        [this](fcitx::EventSourceTime *, uint64_t) {
            if (ic_->inputPanel().clientPreedit().toString().empty()) {
                ic_->commitString("");
                changed_ = fcitx::now(CLOCK_MONOTONIC);
                asked_ = true;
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
//
// What is only supposed to be selected (supposed) has to be so by then: a caret alone would
// go one character to the right.
// BackSpaces follow, which would be other keys with those that are held.
void FcitxHost::whenReleased(std::function<void(bool)> then) {
    endSettling(false);
    if (wait_ == Wait::Passing) { // (what they are to delete is not there yet)
        waiting_.push_back([this, then = std::move(then)] { whenReleased(then); });
        return;
    }
    then_ = std::move(then);
    if (down_.empty() || !onWayland()) {
        probe();
        return;
    }
    settle_ = Settle::Released;
    heldBy_ = fcitx::now(CLOCK_MONOTONIC) + kMaxHeld;
    settleIn(kMaxHeld);
}

// LibreOffice does not tell on Wayland that the caret was moved (by a click), but of the sentence
// where something is composed: BackSpaces are for where that fits what is known.
void FcitxHost::probe() {
    const auto *around = surrounding();
    if (!onWayland() || terminal() || !around || dropping()) {
        endSettling(true);
        return;
    }
    place_ = aroundOf(*around);
    settle_ = Settle::Probed;
    settleIn(kMaxWait);
    showPreedit(kProbe);
}

void FcitxHost::settle(const std::string &selected, std::function<void(bool)> then) {
    if (terminal()) { // (nothing is told, but BackSpaces follow)
        whenReleased(std::move(then));
        return;
    }
    endSettling(false);
    const auto *around = surrounding();
    if (seen_ && !selected.empty() && selectedIn(seen_->right) == selected) {
        then(true); // (it was asked about since)
        return;
    }
    const auto place = supposed();
    supposed_ = place && !selected.empty() && selectedIn(*place) == selected;
    if (!around || (!supposed_ && tellsAll(aroundOf(*around)))) {
        then(true);
        return;
    }
    then_ = std::move(then);
    place_ = supposed_ ? *place : aroundOf(*around);
    if (down_.empty() || ic_->frontendName() == "dbus") { // (gets the key without them)
        pressArrow();
        return;
    }
    settle_ = Settle::Keys; // (Alt+Left leaves the page in a browser)
    heldBy_ = fcitx::now(CLOCK_MONOTONIC) + kMaxHeld;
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
            const uint64_t time = fcitx::now(CLOCK_MONOTONIC);
            if ((settle_ == Settle::Released || settle_ == Settle::Keys) && !down_.empty() && time < heldBy_) {
                settleIn(heldBy_ - time); // (it was up for a moment: the same key twice)
            } else if (settle_ == Settle::Released) {
                if (down_.empty()) {
                    probe();
                } else {
                    endSettling(false);
                }
            } else if (settle_ == Settle::Probed || settle_ == Settle::Seen) {
                endSettling(settle_ == Settle::Seen && there_);
            } else if (settle_ == Settle::Keys && down_.empty()) {
                pressArrow();
            } else if (settle_ == Settle::Told) {
                const Around now = aroundOf(ic_->surroundingText());
                seen_ = Seen{now, place_, arrivedAt(now).value_or(0)};
                endSettling(true);
            } else { // nothing was told, or something else
                const Around now = aroundOf(ic_->surroundingText());
                if (settle_ == Settle::Arrow && place_.cursor == place_.anchor && now == before_) {
                    press(kRightKey);
                } else if (settle_ == Settle::Arrow && supposed_ && firefox() &&
                           isThere(now, {place_.text, place_.cursor + 1, place_.cursor + 1})) {
                    untouched_ = before_; // it was a caret: back there
                    press(kLeftKey);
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
    // (LibreOffice goes on from the end that the caret is at, and tells of the sentence
    // where that is: so it goes into what is selected.)
    const bool right = libreOffice() ? place_.cursor < place_.anchor
                                     : place_.cursor != place_.anchor;
    press(right ? kRightKey : kLeftKey);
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

// Where the caret is in that text, if it tells of the place where the arrow key takes it.
std::optional<unsigned int> FcitxHost::arrivedAt(const Around &now) const {
    if (supposed_ && libreOffice()) {
        // (It may have been the other end after all.)
        const auto next = [right = place_.cursor < place_.anchor](unsigned int end) {
            return right ? end + 1 : std::max(end, 1U) - 1;
        };
        return now.text == place_.text && now.cursor == now.anchor &&
                       (now.cursor == next(place_.cursor) || now.cursor == next(place_.anchor))
                   ? std::optional(now.cursor)
                   : std::nullopt;
    }
    const Around there = moved(place_);
    return isThere(now, there) && leftOf(now).ends_with(toU32(selectedIn(place_)))
               ? std::optional(there.cursor)
               : std::nullopt;
}

std::string FcitxHost::selectedIn(const Around &around) {
    fcitx::SurroundingText text;
    text.setText(around.text, around.cursor, around.anchor);
    return text.selectedText();
}

void FcitxHost::endSettling(bool safe) {
    if (std::exchange(settle_, Settle::No) == Settle::Probed) {
        showPreedit("");
    }
    if (const auto then = std::exchange(then_, nullptr)) {
        then(safe);
    }
}

// Nothing was replaced after all: the caret goes back to where it was (or to an end of
// what was selected).
void FcitxHost::unsettle() {
    if (settle_ == Settle::Keys || settle_ == Settle::Released) { // (no arrow key was pressed)
        endSettling(false);
    } else if (settling()) { // (once it is told of where the caret is)
        then_ = [this](bool safe) {
            if (safe) {
                unsettle();
            }
        };
    } else if (surrounding() && seen_) {
        const unsigned int now = seen_->caret, one = seen_->right.cursor,
                           other = seen_->right.anchor;
        if (now != one && now != other) {
            press(now + 1 == one || now + 1 == other ? kRightKey : kLeftKey);
        }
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
//
// On Wayland they get it along with the modifier keys that are held: Shift, which
// ( is typed with, would select the ) rather than move the caret, and what is typed
// next would take its place. It waits until they are up.
void FcitxHost::press(const fcitx::Key &key) {
    pressing_ = true;
    if (onWayland() && (!down_.empty() || !toPress_.empty())) {
        if (toPress_.empty()) {
            pressBy_ = fcitx::now(CLOCK_MONOTONIC) + kMaxHeld;
        }
        toPress_.push_back(key);
        keyIn(down_.empty() ? kReleased : kMaxHeld);
        return;
    }
    send(key);
    keyIn(kKeyTime);
}

void FcitxHost::keyIn(uint64_t microseconds) {
    keyTimer_ = engine_->instance()->eventLoop().addTimeEvent(
        CLOCK_MONOTONIC, fcitx::now(CLOCK_MONOTONIC) + microseconds, 1,
        [this](fcitx::EventSourceTime *, uint64_t) {
            if (const uint64_t now = fcitx::now(CLOCK_MONOTONIC); !down_.empty()) {
                if (!pressing_) {
                    return true; // (Shift went down again)
                }
                if (!toPress_.empty() && now < pressBy_) {
                    keyIn(pressBy_ - now);
                    return true;
                }
            }
            if (!closeLater_.empty() && inEvent([&] {
                    commitAround("", std::exchange(closeLater_, {}));
                    return pressing();
                })) {
                return true;
            }
            const auto keys = std::exchange(toPress_, {});
            for (const auto &key : keys) {
                if (down_.empty() || (key.sym() != FcitxKey_Left && key.sym() != FcitxKey_Right)) {
                    send(key);
                }
            }
            if (!keys.empty()) {
                keyIn(kKeyTime);
                return true;
            }
            pressing_ = false;
            if (!told_.empty()) {
                askAgain();
            }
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
            if (!std::exchange(down_, {}).empty()) { // (that they went up was not told)
                leaveOpen();
            }
        } else if (!event.isRelease() && down_.empty()) {
            down_.insert(0); // it went down before this field got the keys
        }
    } else if (event.isRelease()) {
        down_.erase(key.code());
        down_.erase(0);
        noteReleased();
    } else {
        down_.insert(key.code());
    }
}

void FcitxHost::noteModifiers(bool held) {
    if (held && down_.empty()) {
        down_.insert(0);
    } else if (!held && down_ == std::set<int>{0}) {
        down_.clear();
        noteReleased();
    }
}

void FcitxHost::noteReleased() {
    if (!down_.empty()) {
        return;
    }
    if (settle_ == Settle::Keys || settle_ == Settle::Released) {
        settleIn(kReleased);
    }
    if (!toPress_.empty() || !closeLater_.empty()) {
        keyIn(kReleased);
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

// What Firefox tells where the caret is there: the paragraph that it is in, with the one
// before it if it is at its beginning.
FcitxHost::Around FcitxHost::paragraphOf(const Around &around) {
    const std::u32string text = toU32(around.text);
    const size_t caret = std::min<size_t>(around.cursor, text.size());
    const size_t before = caret < 2 ? std::u32string::npos : text.rfind(U'\n', caret - 2);
    const size_t begin = before == std::u32string::npos ? 0 : before + 1;
    const size_t end = std::min(text.find(U'\n', caret), text.size());
    const auto cursor = static_cast<unsigned int>(caret - begin);
    return {toU8(text.substr(begin, end - begin)), cursor, cursor};
}

// Whether the caret is where it is to be by what is told now.
bool FcitxHost::isThere(const Around &now, const Around &there) const {
    return samePlace(now, there) || (firefox() && now == paragraphOf(there));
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
    untouched_ = after;
    seen_.reset();
    if (!cached.isValid() || !same) {
        told_.clear(); // it told already
        return;
    }
    for (const Around &was : {now, before}) { // (it told less than there is, maybe)
        if (!toldBefore(was)) {
            told_.push_back(was);
        }
    }
    cached.setText(after.text, after.cursor, after.anchor);
    expected_ = std::move(after);
}

//
// What Shift is still held for (NASA behind a bracket) is typed without waiting for
// the arrow key: it is there without the other bracket then (press).
void FcitxHost::commitAround(const std::string &left, const std::string &right) {
    if (onWayland() && !down_.empty() &&
        !ic_->capabilityFlags().test(fcitx::CapabilityFlag::CommitStringWithCursor)) {
        insertInto(left, "", [this, left] { ic_->commitString(left); });
        closeLater_ = right + closeLater_;
        return;
    }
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

// With arrow keys if there is no other way: not over too much, nor while Shift is held (they
// would select).
bool FcitxHost::placesCaret(const std::string &right) const {
    constexpr size_t kMostKeys = 100;
    if (terminal() || !takesKeys()) {
        return false;
    }
    if (ic_->capabilityFlags().test(fcitx::CapabilityFlag::CommitStringWithCursor)) {
        return true;
    }
    std::u32string plain = toU32(right);
    std::erase(plain, U'\n');
    return toU32(right).size() <= kMostKeys && takesOneKeyEach(plain) &&
           !(onWayland() && !down_.empty());
}

void FcitxHost::leaveOpen() { leftOut_ += toU32(std::exchange(closeLater_, {})).size(); }

void FcitxHost::moveRight() {
    if (!closeLater_.empty()) { // (it is typed before it was put there)
        const std::u32string later = toU32(closeLater_);
        const std::string bracket = toU8(later.substr(0, 1));
        closeLater_ = toU8(later.substr(1));
        insertInto(bracket, "", [this, bracket] { ic_->commitString(bracket); });
        return;
    }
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
    passOn(key);
}

void FcitxHost::passOn(const Key &key) {
    if (waiting()) {
        keyWaits_ = true;
        waiting_.push_back([this, key] {
            keyWaits_ = false;
            passOn(key);
        });
        return;
    }
    forgetExpected();
    press(fromKey(key));
    engine_->keyPassed(key, ic_);
}

bool FcitxHost::escapeTurnsOff() const { return engine_->escapeTurnsOff(ic_->program()); }

bool FcitxHost::takesCommands() const {
    return engine_->takesCommands(ic_->program(), terminal());
}

std::optional<std::string> FcitxHost::surroundingText() {
    const auto around = aroundSelected();
    if (!around) {
        return std::nullopt;
    }
    const auto text = toU32(around->text);
    // (What is typed takes the place of a selection, so its text is no context.)
    const size_t cursor = std::min<size_t>(std::min(around->cursor, around->anchor), text.size());
    const size_t begin = cursor > kContextLength ? cursor - kContextLength : 0;
    return toU8(text.substr(begin, cursor - begin));
}

std::string FcitxHost::textAfterCaret() {
    const auto around = aroundSelected();
    if (!around) {
        return closeLater_;
    }
    const auto text = toU32(around->text);
    const size_t end = std::min<size_t>(std::max(around->cursor, around->anchor), text.size());
    return closeLater_ + toU8(text.substr(end, kContextLength));
}

// (A field that is only private, as all of them in a window that keeps no history, is none to be
// without the input method's help: learningDisabled.)
bool FcitxHost::sensitive() const {
    return ic_->capabilityFlags().test(fcitx::CapabilityFlag::Password);
}

// (GNOME Shell stands between the applications of Wayland and Fcitx5, as a client of IBus: all
// of them are one, and which it is nobody tells.)
bool FcitxHost::inGnomeShell() const {
    return ic_->frontendName() == "ibus" && ic_->program() == "gnome-shell";
}

bool FcitxHost::onWayland() const {
    return ic_->frontendName().starts_with("wayland") || inGnomeShell();
}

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
    if (!settled_ && !waiting() && dropsComposed()) {
        expected_ = before;
        // (Something of it, so that nothing else can stay.)
        const std::u32string text = toU32(before.text);
        const int64_t first = static_cast<int64_t>(before.cursor) + offset;
        probe_ = onWayland() && !firefox() && first >= 0 &&
                         first < static_cast<int64_t>(text.size())
                     ? toU8(text.substr(static_cast<size_t>(first), 1))
                     : std::string();
        wait_ = Wait::Dropped;
        passBy_ = dropped_ + kDropped;
        waitFor(kSettleTime);
        askTimer_.reset();
        held_ = left;
        waiting_.push_back([this, offset, size] { deleteSurrounding(offset, size); });
        return;
    }
    const bool asks = onWayland() && !told_.empty() && !settled_ && !firefox();
    if (waiting() || asks || waitsToPass()) {
        if (!waiting() && asks) {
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
    deletedAt_ = fcitx::now(CLOCK_MONOTONIC);
    askTimer_.reset();
    bare_ = aroundOf(left);
    expect(before, bare_);
}

// Applications delete the wrong text, or none, while something is composed, or was
// until just now: they count from the end of that (Firefox, Chrome, LibreOffice).
// Whether it is so; nothing is composed then.
bool FcitxHost::dropsComposed() {
    if (composing_) {
        composing_ = false;
        dropped_ = changed_ = fcitx::now(CLOCK_MONOTONIC);
        asked_ = true;
        droppedText_ = composition_[0].text;
        composition_ = {};
        showPreedit("");
    }
    return dropping();
}

bool FcitxHost::dropping() const {
    return dropped_ != 0 && fcitx::now(CLOCK_MONOTONIC) < dropped_ + kDropped;
}

// Whether it says so, or is known to be one. (Konsole tells of the line that the caret
// is in, but not where; and none of them deletes when asked to.)
bool FcitxHost::terminal() const {
    return takesKeys() && (ic_->capabilityFlags().test(fcitx::CapabilityFlag::Terminal) ||
                           isTerminal(ic_->program()));
}

bool FcitxHost::backspace(size_t count) {
    if (const auto *around = terminal() ? nullptr : surrounding()) {
        const Around before = aroundOf(*around);
        std::u32string text = toU32(before.text);
        const size_t end = std::min<size_t>(before.cursor, text.size());
        const size_t caret = end - std::min(end, count);
        text.erase(caret, end - caret);
        bare_ = {toU8(text), static_cast<unsigned int>(caret), static_cast<unsigned int>(caret)};
        expect(before, bare_);
    }
    for (size_t i = 0; i < count; ++i) {
        press(kBackSpaceKey);
    }
    if (count > 1 && toPress_.empty()) {
        keyIn(kKeyTime + (count - 1) * kEachKey);
    }
    return true;
}

// LibreOffice deletes what is asked for within the sentence that the caret is in, and nothing if
// it is more; and where a sentence was committed, the caret is in the next one.
bool FcitxHost::erasesWithKeys(const std::string &text) {
    return terminal() || (tellsSentences() && takesKeys() &&
                          toU32(text).find_first_of(kSentenceEnds) != std::u32string::npos);
}

std::optional<std::string> FcitxHost::textBeforeCaret(size_t length) {
    const auto *around = surrounding();
    if (!around || around->cursor() != around->anchor() || terminal()) {
        return std::nullopt;
    }
    const auto text = toU32(around->text());
    const size_t cursor = std::min<size_t>(around->cursor(), text.size());
    const size_t begin = cursor > length ? cursor - length : 0;
    return toU8(text.substr(begin, cursor - begin));
}

bool FcitxHost::tellsNoMore() {
    return toldThen_ && !terminal() &&
           (!ic_->capabilityFlags().test(fcitx::CapabilityFlag::SurroundingText) ||
            !ic_->surroundingText().isValid());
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
    const auto around = aroundSelected();
    return around ? selectedIn(*around) : std::string();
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

bool FcitxHost::checksBeforeSend() const {
    return engine_->checksBeforeSend(ic_->program(), terminal());
}

bool FcitxHost::learningDisabled() const {
    return ic_->capabilityFlags().test(fcitx::CapabilityFlag::Sensitive) ||
           engine_->learningDisabled(ic_->program());
}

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

void FcitxHost::switchSettings(const Switched &what) { engine_->switchSettings(what); }

void FcitxHost::kanaModeChanged(KanaMode mode) { engine_->showKanaMode(mode, ic_); }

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

std::vector<Synonym> FcitxHost::lookupSynonyms(const std::string &word) {
    std::vector<Synonym> found;
    for (auto &entry : engine_->synonyms().lookup(word, 20)) {
        found.push_back({std::move(entry.word), std::move(entry.extra)});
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

std::optional<Towns::Address> FcitxHost::addressIn(const std::u32string &text) {
    return engine_->towns().addressIn(text);
}

std::vector<std::pair<std::string, std::string>>
FcitxHost::lookupShortcodes(const std::string &prefix, size_t limit) {
    return engine_->shortcodes().complete(prefix, limit);
}

std::optional<Slips::Found> FcitxHost::findSlip(const std::u32string &reading) {
    return engine_->slips().find(reading);
}

std::string FcitxHost::shortcodeOf(const std::string &emoji, const std::string &prefix) {
    return engine_->shortcodes().codeOf(emoji, prefix);
}

std::string FcitxHost::describe(const std::string &text) {
    return engine_->meanings().describe(text);
}

std::string FcitxHost::compare(const std::string &text) {
    return engine_->meanings().compare(text);
}

std::vector<std::string> FcitxHost::senses(const std::string &text, size_t limit) {
    return engine_->meanings().senses(text, limit);
}

std::vector<std::string> FcitxHost::completeEnglish(const std::string &prefix, size_t limit) {
    return engine_->englishWords().complete(prefix, limit);
}

BlockList *FcitxHost::blockList() {
    BlockList &list = engine_->blockList();
    list.refresh();
    return &list;
}

Forms *FcitxHost::forms() {
    Forms &forms = engine_->forms();
    forms.refresh();
    return &forms;
}

EmojiUse *FcitxHost::emojiUse() {
    EmojiUse &used = engine_->emojiUse();
    used.refresh();
    return &used;
}

RecentCommits *FcitxHost::recentCommits() { return &engine_->recentCommits(); }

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
        if (!isBracket(view.preeditText())) { // (it goes in front of them, or over one)
            leaveOpen();
        }
        surrounding(); // (what is expected is taken for told until then)
        seen_.reset();
        // (What it tells may be from before the last commit; Qt does not tell of the
        // last one of several that come at once.)
        if (!firefox() && fcitx::now(CLOCK_MONOTONIC) >= committed_ + kAnswer) {
            told_.clear(); // it tells now
        }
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
        if (composed.text.empty() && composing_) {
            dropped_ = fcitx::now(CLOCK_MONOTONIC);
            droppedText_ = composition_[1].text;
            deleted_ = false;
            askAgain(); // (it told of what was composed)
        }
        composing_ = !composed.text.empty();
        composition_[0] = std::move(composed);
    } else {
        panel.setPreedit(preedit);
    }
    ic_->updatePreedit();
    ic_->updateUserInterface(fcitx::UserInterfaceComponent::InputPanel);
}

AsterState::AsterState(AsterEngine *engine, fcitx::InputContext *ic)
    : host(engine, ic), session(engine->backend(), host, engine->sessionConfig(ic->program())) {}

// AsterEngine ----------------------------------------------------------------

namespace {

// Fcitx keeps it to itself that Shift goes down, which is one of its own keys: only what
// the keyboard has pressed tells. (There is no such signal before Fcitx 5.1.22.)
template <typename Fcitx, typename Handler>
fcitx::Connection watchModifiers(Fcitx &instance, Handler handler) {
    if constexpr (requires { typename Fcitx::XkbStateMaskChanged; }) {
        return instance.template connect<typename Fcitx::XkbStateMaskChanged>(
            [handler](const std::string &display, const auto &, const auto &mask) {
                // Shift, Control, Alt (Mod1) and Super (Mod4)
                constexpr uint32_t modifiers = 1U << 0 | 1U << 2 | 1U << 3 | 1U << 6;
                handler(display, mask && (std::get<0>(*mask) & modifiers) != 0);
            });
    }
    return {};
}

} // namespace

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
    presence_ = std::make_unique<discord::Presence>(update::currentVersion(), usage_);
    backend_->setUsageCallback(
        [this](size_t characters, size_t conversions) {
            usage_.note(characters, conversions);
            presence_->note();
        },
        [this](const Pace &pace) { usage_.note(pace); });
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
    for (size_t i = 0; i < kanaActions_.size(); ++i) {
        fcitx::SimpleAction &action = kanaActions_[i];
        action.setShortText(kKanaModes[i].name);
        action.setCheckable(true);
        action.connect<fcitx::SimpleAction::Activated>([this, mode = kKanaModes[i].mode](fcitx::InputContext *ic) {
            state(ic)->session.setKanaMode(mode);
            showKanaMode(mode, ic); // (also if it is that already: the tick stays)
        });
        action.registerAction(std::string("aster-kana-") + std::to_string(i), &instance_->userInterfaceManager());
        kanaMenu_.addAction(&action);
    }
    kanaAction_.setLongText("変換せずに確定したときの、かなの種類");
    kanaAction_.setMenu(&kanaMenu_);
    kanaAction_.registerAction("aster-kana", &instance_->userInterfaceManager());
    instance_->inputContextManager().registerProperty("asterState", &factory_);
    surroundingWatch_ = instance_->watchEvent(
        fcitx::EventType::InputContextSurroundingTextUpdated,
        fcitx::EventWatcherPhase::PostInputMethod, [this](fcitx::Event &event) {
            auto *ic = static_cast<fcitx::InputContextEvent &>(event).inputContext();
            state(ic)->host.told();
            state(ic)->session.checkOffer();
        });
    auto entered = [this](fcitx::Event &event) {
        fieldEntered(static_cast<fcitx::InputContextEvent &>(event).inputContext());
    };
    focusWatch_ = instance_->watchEvent(fcitx::EventType::InputContextFocusIn,
                                        fcitx::EventWatcherPhase::PostInputMethod, entered);
    // (Applications of Wayland have one input context for all of their fields.)
    capabilityWatch_ = instance_->watchEvent(fcitx::EventType::InputContextCapabilityChanged,
                                             fcitx::EventWatcherPhase::PostInputMethod, entered);
    modifiersWatch_ = watchModifiers(*instance_, [this](const std::string &display, bool held) {
        auto *ic = instance_->lastFocusedInputContext();
        const auto *entry = ic ? instance_->inputMethodEntry(ic) : nullptr;
        if (entry && entry->addon() == "aster" && ic->display() == display) {
            state(ic)->host.noteModifiers(held);
        }
    });
    const char *xdg = std::getenv("XDG_DATA_HOME"), *home = std::getenv("HOME");
    const std::string data = xdg && *xdg ? xdg
                             : home      ? std::string(home) + "/.local/share"
                                         : std::string();
    if (!data.empty()) {
        usagePath_ = data + "/aster/usage.tsv";
    }
    reloadConfig();
    if (!data.empty()) {
        backend_->setUserDictionaryPath(data + "/aster/user-dictionary.tsv");
        backend_->setHistoryPath(data + "/aster/history.tsv");
        blockList_.setPath(data + "/aster/blocked.tsv");
        backend_->setBlockedPath(blockList_.path());
        forms_.setPath(data + "/aster/forms.tsv");
        emojiUse_.setPath(data + "/aster/emoji-used.tsv");
    }
    updateThread_ = std::thread([this] { updateLoop(); });
}

namespace {

// A path of the settings: ~/ is the home directory.
std::string expandHome(const std::string &path) {
    const char *home = std::getenv("HOME");
    return home && path.compare(0, 2, "~/") == 0 ? home + path.substr(1) : path;
}

// A file next to the user's dictionary ("": no home directory).
std::string statePathOf(const char *name) {
    if (const char *xdg = std::getenv("XDG_DATA_HOME"); xdg && *xdg) {
        return std::string(xdg) + "/aster/" + name;
    }
    if (const char *home = std::getenv("HOME")) {
        return std::string(home) + "/.local/share/aster/" + name;
    }
    return {};
}

// Of what can be made again at any time.
std::string cachePathOf(const char *name) {
    if (const char *xdg = std::getenv("XDG_CACHE_HOME"); xdg && *xdg) {
        return std::string(xdg) + "/aster/" + name;
    }
    const char *home = std::getenv("HOME");
    return home ? std::string(home) + "/.cache/aster/" + name : std::string();
}

std::string ownNotationPath() { return statePathOf(kOwnNotation); }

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

std::string FcitxHost::clipboardText() { return engine_->clipboardText(ic_); }

bool FcitxHost::canTranslate() { return engine_->canTranslate(); }

bool FcitxHost::knowsLanguages() { return engine_->knowsLanguages(); }

bool FcitxHost::openSettings() {
    for (const char *program : {"aster-settings", "fcitx5-configtool"}) {
        if (inPath(program)) {
            fcitx::startProcess({program});
            return true;
        }
    }
    return false;
}

bool FcitxHost::openHandwriting() {
    if (!inPath("aster-settings")) {
        return false;
    }
    fcitx::startProcess({"aster-settings", "--handwriting"});
    return true;
}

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
        if (const auto paths = backup::pathsHere(); autoBackup_ && !paths.history.empty() &&
            !backup::backUpIfDue(paths, backup::autoFolder(paths.history), std::time(nullptr))) {
            FCITX_WARN() << "aster: the backup could not be made";
        }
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
    const bool window = inPath("aster-settings");
    addon->call<fcitx::INotifications::sendNotification>(
        "Aster", 0, "fcitx-aster", "Aster " + release.version + " が公開されました",
        std::string("お使いのバージョンは ") + update::currentVersion() + " です。",
        std::vector<std::string>{"open", window ? "変更点と更新のしかた" : "リリースを開く"}, -1,
        [url, window](const std::string &action) {
            if (action == "open" && window) {
                fcitx::startProcess({"aster-settings", "--updates"});
            } else if (action == "open") {
                fcitx::startProcess({"xdg-open", url});
            }
        },
        nullptr);
    update::writeNotified(statePath, release.version);
    FCITX_INFO() << "aster: new release " << release.version << " (" << url << ")";
}

void AsterEngine::notifyMissing() {
    const bool window = inPath("aster-settings");
    struct Missing {
        bool &is;
        const char *state; // the file that says that it was told
        const char *title, *fetch, *command;
    };
    for (const auto &missing :
         {Missing{modelMissing_, "model-notified", "Aster の変換モデルがありません",
                  "設定画面の「データ」で取得すると、変換の精度が上がります。",
                  "端末で aster-download-model を実行し、Fcitx5 を再起動してください。"},
          Missing{namesMissing_, "names-notified", "Aster の固有名詞の辞書がありません",
                  "設定画面の「データ」で取得すると、名前の変換に使います。",
                  "端末で aster-download-model --only names を実行し、Fcitx5 を再起動してください。"}}) {
        const std::string statePath = statePathOf(missing.state);
        std::error_code ec;
        if (!std::exchange(missing.is, false) || // (at most once while this runs)
            statePath.empty() || std::filesystem::exists(statePath, ec)) {
            continue;
        }
        auto *addon = notifications();
        if (!addon) {
            return;
        }
        addon->call<fcitx::INotifications::sendNotification>(
            "Aster", 0, "fcitx-aster", missing.title, window ? missing.fetch : missing.command,
            window ? std::vector<std::string>{"open", "設定画面を開く"} : std::vector<std::string>{},
            -1,
            [](const std::string &action) {
                if (action == "open") {
                    fcitx::startProcess({"aster-settings", "--data"});
                }
            },
            nullptr);
        std::filesystem::create_directories(std::filesystem::path(statePath).parent_path(), ec);
        std::ofstream(statePath) << "told\n";
    }
}

void AsterEngine::notifyUnknownSettings() {
    std::string unknown;
    for (const auto &setting : unknownAppSettings(*config_.appSettings)) {
        (unknown += unknown.empty() ? "" : "、") += setting;
    }
    if (auto *addon = unknown.empty() ? nullptr : notifications()) {
        addon->call<fcitx::INotifications::sendNotification>(
            "Aster", 0, "fcitx-aster", "「アプリごとの設定」に分からないものがあります",
            unknown + "\n変えられる設定: " + appSettingNames(), std::vector<std::string>{}, -1,
            nullptr, nullptr);
    }
}

// A text is sent to no other computer.
void AsterEngine::notifyAssistantElsewhere() {
    const bool address = !config_.assistantUrl->empty() && !assistantAddress(*config_.assistantUrl);
    if (!address && (config_.assistantUrl->empty() || !runsElsewhere(*config_.assistantModel))) {
        return;
    }
    if (auto *addon = notifications()) {
        addon->call<fcitx::INotifications::sendNotification>(
            "Aster", 0, "fcitx-aster",
            address ? "LLM のサーバーの URL を使えません" : "LLM のモデルを使えません",
            address ? "このパソコンのもの（http://localhost:11434 など）だけを使えます: " +
                          *config_.assistantUrl
                    : "ollama が、文章をこのパソコンの外に送るモデルです: " + *config_.assistantModel,
            std::vector<std::string>{}, -1, nullptr, nullptr);
    }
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
    switched_ = {}; // (the settings are as they were chosen again)
    applyConfig();
}

void AsterEngine::setConfig(const fcitx::RawConfig &config) {
    config_.load(config, true);
    fcitx::safeSaveAsIni(config_, kConfigFile);
    switched_ = {}; // (the settings are as they were chosen again)
    applyConfig();
    notifyUnknownSettings();
    notifyAssistantElsewhere();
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
bool AsterEngine::loadChords() {
    const std::string &name = *config_.chordTable;
    const std::string path =
        name.empty() ? std::string()
                     : tablePath(name, kStandardChordTable, "ASTER_CHORDS", "chords-standard.tsv");
    const std::string now = name + '\n' + path + '\n' + stampOf(path);
    if (now == chordsPath_) {
        return false;
    }
    chordsPath_ = now;
    sessionConfig_.chordTable = name.empty() ? nullptr : ChordTable::load(path);
    if (!name.empty() && !sessionConfig_.chordTable) {
        FCITX_WARN() << "aster: failed to load the table of chords " << name;
    }
    return true;
}

const SessionConfig &AsterEngine::sessionConfig(const std::string &program) {
    const auto [config, isNew] = sessionConfigs_.try_emplace(program, sessionConfig_);
    if (isNew) {
        applyAppSettings(*config_.appSettings, program, config->second);
        switched_.apply(config->second);
    }
    return config->second;
}

void AsterEngine::updateSessionConfigs() {
    for (auto &[program, config] : sessionConfigs_) {
        config = sessionConfig_;
        applyAppSettings(*config_.appSettings, program, config);
        switched_.apply(config);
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
        {KeyAction::Rewrite, &keys.rewrite},
        {KeyAction::LookUp, &keys.lookUp},
        {KeyAction::Assist, &keys.assist},
        {KeyAction::EditSelection, &keys.editSelection},
        {KeyAction::RecentCommits, &keys.recentCommits},
        {KeyAction::ToggleLive, &keys.toggleLive},
        {KeyAction::TogglePunctuation, &keys.togglePunctuation},
        {KeyAction::WordLeft, &keys.wordLeft},
        {KeyAction::WordRight, &keys.wordRight},
        {KeyAction::DeleteWord, &keys.deleteWord},
        {KeyAction::Operations, &keys.operations},
        {KeyAction::OpenSettings, &keys.openSettings},
        {KeyAction::PasteAs, &keys.pasteAs},
        {KeyAction::Honorific, &keys.honorific},
        {KeyAction::Translate, &keys.translate},
        {KeyAction::Handwriting, &keys.handwriting},
        {KeyAction::Phrases, &keys.phrases},
        {KeyAction::GoOn, &keys.goOn},
        {KeyAction::Reply, &keys.reply},
        {KeyAction::OneCharacter, &keys.oneCharacter},
        {KeyAction::TranslateTo, &keys.translateTo},
        {KeyAction::HiraganaMode, &keys.hiraganaMode},
        {KeyAction::KatakanaMode, &keys.katakanaMode},
        {KeyAction::HalfKatakanaMode, &keys.halfKatakanaMode},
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
    sessionConfig_.hintHomophones = *config_.hintHomophones;
    sessionConfig_.checkHomophones = *config_.checkHomophones;
    sessionConfig_.suggestWords = *config_.suggestWords;
    sessionConfig_.enableRomaji = *config_.enableRomaji;
    sessionConfig_.furiganaStyle =
        parseFuriganaStyle(AsterFuriganaStyleToString(*config_.furiganaStyle));
    sessionConfig_.alnumWidth = parseAlnumWidth(AsterAlnumWidthToString(*config_.alnumWidth));
    sessionConfig_.autoCloseBrackets = *config_.autoCloseBrackets;
    sessionConfig_.spaceAroundAlnum = *config_.spaceAroundAlnum;
    checkForUpdates_ = *config_.checkForUpdates;
    autoBackup_ = *config_.autoBackup;
    usage_.setPath(*config_.keepUsage ? usagePath_ : std::string());
    if (presence_) {
        presence_->configure(*config_.discordPresence, *config_.discordClientId,
                             *config_.discordAlways, *config_.discordSpeed);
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
    sessionConfig_.chordTiming = ChordTiming::parse(*config_.chordTiming).value_or(ChordTiming());
    sessionConfig_.liveConversion = *config_.liveConversion;
    sessionConfig_.commitOnPeriod = *config_.commitOnPeriod;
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
    if (const std::string &name = *config_.kanaLayout; !name.empty()) {
        auto layout = KanaLayout::load(name.find('/') != std::string::npos ? expandHome(name)
                                                                           : statePathOf(name.c_str()));
        if (!layout) {
            FCITX_WARN() << "aster: failed to load the kana layout " << name;
        }
        setKanaLayout(std::move(layout), sessionConfig_);
    } else {
        sessionConfig_.kanaLayout = nullptr;
    }
    loadChords();
    setSymbols(*config_.symbols, *config_.halfWidthSymbols, *config_.waveDash, sessionConfig_);
    const auto own = OwnNotation::load(ownNotationPath());
    sessionConfig_.notation = !config_.notation->empty() || !own || !own->empty() ||
                              *config_.numberStyle != AsterNumberStyle::Keep;
    const bool assisted = assistantAddress(*config_.assistantUrl).has_value();
    sessionConfig_.assistantCommands =
        assisted ? assistantCommands(*config_.assistantCommands) : std::vector<AssistantCommand>{};
    if (!assisted && !config_.assistantUrl->empty()) {
        FCITX_WARN() << "aster: not on this computer: " << *config_.assistantUrl;
    }
    applyKeys();
    updateSessionConfigs();
    for (const auto &setting : unknownAppSettings(*config_.appSettings)) {
        FCITX_WARN() << "aster: unknown setting of an application: " << setting;
    }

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

    const std::string townsPath = resolveDataFile("", "ASTER_TOWNS", "towns.tsv");
    if (townsPath != townsPath_) {
        towns_ = std::make_unique<Towns>();
        if (!townsPath.empty() && !towns_->load(townsPath)) {
            FCITX_WARN() << "aster: failed to load " << townsPath;
        }
        townsPath_ = townsPath;
    }
    if (const std::string path = resolveDataFile("", "ASTER_CORRECTIONS", "corrections.tsv");
        path != slipsPath_) {
        slips_ = Slips();
        if (!path.empty() && !slips_.load(path)) {
            FCITX_WARN() << "aster: failed to load " << path;
        }
        slipsPath_ = path;
    }

    // Meanings and English words (optional, like the dictionary).
    const std::string meaningsPath = resolveDataFile("", "ASTER_MEANINGS", "meanings.tsv");
    const std::string japaneseMeaningsPath =
        resolveDataFile("", "ASTER_WIKTIONARY", "wiktionary-meanings.tsv");
    const std::string notesPath = resolveDataFile("", "ASTER_NOTES", "usage-notes.tsv");
    const std::string meaningsNow = meaningsPath + '\n' + japaneseMeaningsPath + '\n' + notesPath +
                                    '\n' + stampOf(meaningsPath) + stampOf(japaneseMeaningsPath) +
                                    stampOf(notesPath);
    if (meaningsNow != meaningsPath_) {
        meanings_ = std::make_unique<Meanings>();
        if (!meaningsPath.empty() && !meanings_->load(meaningsPath)) {
            FCITX_WARN() << "aster: failed to load " << meaningsPath;
        }
        if (!japaneseMeaningsPath.empty() && !meanings_->loadJapanese(japaneseMeaningsPath)) {
            FCITX_WARN() << "aster: failed to load " << japaneseMeaningsPath;
        }
        if (!notesPath.empty() && !meanings_->loadNotes(notesPath)) {
            FCITX_WARN() << "aster: failed to load " << notesPath;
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
    options.townsPath = townsPath;
    if (*config_.enableNames) {
        options.namesPath = resolveDataFile("", "ASTER_NAMES", "names.tsv");
    } else if (const auto told = statePathOf("names-notified"); !told.empty()) {
        std::error_code ec;
        std::filesystem::remove(told, ec); // (to be told again when they are turned on)
    }
    namesMissing_ = *config_.enableNames && options.namesPath.empty();
    options.threads = *config_.threads;
    options.beamWidth = *config_.beamWidth;
    options.gpu = *config_.useGpu;
    if (const auto state = statePathOf("gpu-state.txt"); options.gpu) {
        options.gpuState = state; // (the settings window shows it)
    } else if (!state.empty()) {
        std::error_code ec;
        std::filesystem::remove(state, ec); // (chosen again, it is tried again)
    }
    options.connectionCache = cachePathOf("mozc-connection.bin");
    options.stamp = stampOf(options.modelPath) + stampOf(options.dictionaryPath) +
                    stampOf(options.englishPath) + stampOf(options.englishNamesPath) +
                    stampOf(options.namesPath) + stampOf(options.townsPath);
    modelMissing_ = options.modelPath.empty();
    backend_->setOptions(options);
    backend_->setNotation(resolveDataFile("", "ASTER_NOTATION", "notation.tsv"), *config_.notation,
                          ownNotationPath(),
                          parseNumberStyle(AsterNumberStyleToString(*config_.numberStyle)),
                          resolveDataFile("", "ASTER_LATIN_NAMES", "latin-names.tsv"),
                          parseLatinStyle(AsterLatinNamesToString(*config_.latinNames)));
    backend_->setRomajiTable(sessionConfig_.romajiTable);
    backend_->setAppDictionaries(*config_.appDictionaries);
    backend_->setKeepContexts(*config_.useContext);
    canTranslate();
    backend_->setSyncFolder(expandHome(*config_.syncFolder));
}

void AsterEngine::showKanaMode(KanaMode mode, fcitx::InputContext *ic) {
    for (size_t i = 0; i < kanaActions_.size(); ++i) {
        kanaActions_[i].setChecked(kKanaModes[i].mode == mode);
        if (kKanaModes[i].mode == mode) {
            kanaAction_.setShortText(std::string("入力モード: ") + kKanaModes[i].name);
        }
        kanaActions_[i].update(ic);
    }
    kanaAction_.update(ic);
}

std::string AsterEngine::subModeLabelImpl(const fcitx::InputMethodEntry &, fcitx::InputContext &ic) {
    const KanaMode mode = state(&ic)->session.kanaMode();
    return mode == KanaMode::Katakana ? "カ" : mode == KanaMode::HalfKatakana ? "ｶ" : "";
}

void AsterEngine::setLearningPaused(bool paused, fcitx::InputContext *ic) {
    learningPaused_ = paused;
    learningAction_.setChecked(paused);
    if (ic) {
        learningAction_.update(ic);
    }
}

void AsterEngine::switchSettings(const Switched &what) {
    switched_.live = what.live ? what.live : switched_.live;
    switched_.western = what.western ? what.western : switched_.western;
    updateSessionConfigs();
}

bool AsterEngine::checksBeforeSend(const std::string &program, bool terminal) const {
    return listsAppOrTerminal(*config_.checkBeforeSend, program, terminal);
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

void AsterEngine::fieldEntered(fcitx::InputContext *ic) {
    if (!ic->hasFocus()) {
        return;
    }
    using Flag = fcitx::CapabilityFlag;
    const auto flags = ic->capabilityFlags();
    const FieldKind kind = flags.test(Flag::Email)                          ? FieldKind::Email
                           : flags.test(Flag::Dialable)                     ? FieldKind::Phone
                           : flags.testAny(fcitx::CapabilityFlags{Flag::Number, Flag::Digit})
                               ? FieldKind::Number
                           : flags.test(Flag::Url) ? FieldKind::Url
                                                   : FieldKind::Other;
    const auto *entry = instance_->inputMethodEntry(ic);
    const bool on = entry && entry->addon() == "aster" && !listsApp(*config_.offApps, ic->program());
    using Share = fcitx::PropertyPropagatePolicy;
    const Share share = instance_->globalConfig().shareInputState();
    auto &fields = share == Share::No ? state(ic)->fieldSwitch
                                      : fieldSwitches_[share == Share::Program ? ic->program() : std::string()];
    const auto turn = fields.enter(startsOffIn(*config_.asciiFields, kind), on);
    if (!turn) {
        return;
    }
    if (!*turn) {
        turnOff(ic);
        return;
    }
    dispatcher_.scheduleWithContext(ic->watch(), [this, ic] {
        if (instance_->lastFocusedInputContext() == ic) {
            instance_->activate();
        }
    });
}

bool AsterEngine::escapeTurnsOff(const std::string &program) const {
    return listsApp(*config_.escapeOffApps, program);
}

bool AsterEngine::takesCommands(const std::string &program, bool terminal) const {
    return listsAppOrTerminal(*config_.commandApps, program, terminal);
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
    ic->statusArea().addAction(fcitx::StatusGroup::InputMethod, &kanaAction_);
    showKanaMode(state(ic)->session.kanaMode(), ic);
    if (modelMissing_ || namesMissing_) {
        notifyMissing();
    }
    if (loadChords()) {
        updateSessionConfigs();
    }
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
    if (event.type() != fcitx::EventType::InputContextFocusOut) { // (turned off: it begins anew)
        session.setKanaMode(KanaMode::Hiragana);
    }
    host.forgetExpected();
    host.forgetKeys();
    host.enter();
}

void AsterEngine::reset(const fcitx::InputMethodEntry &, fcitx::InputContextEvent &event) {
    auto *state = this->state(event.inputContext());
    // (GTK 3: a key moved the caret. Firefox: what was composed is gone.)
    if (!state->host.settling() && !state->host.pressing() && !state->host.dropping()) {
        state->session.reset();
        state->host.forgetExpected();
    }
}

void AsterEngine::keyEvent(const fcitx::InputMethodEntry &, fcitx::KeyEvent &keyEvent) {
    FcitxHost &host = state(keyEvent.inputContext())->host;
    Session &session = state(keyEvent.inputContext())->session;
    host.noteKey(keyEvent);
    if (keyEvent.isRelease()) {
        // Chorded input types a chord when one of its keys goes up, and a
        // thumb key pressed alone does what it does otherwise.
        Key released = toKey(keyEvent.key());
        const int code = keyEvent.rawKey().code();
        released.code = code > 8 ? static_cast<unsigned>(code - 8) : 0;
        released.time = static_cast<uint32_t>(keyEvent.time());
        if (host.inEvent([&] { return session.releaseKey(released); })) {
            keyEvent.filterAndAccept();
        }
        return;
    }
    if (keyEvent.rawKey().isModifier() && (session.busy() || host.pressing())) {
        keyEvent.filterAndAccept(); // (it types nothing; Alt passed on later opens a menu)
        return;
    }
    Key key = toKey(keyEvent.key());
    key.modifier = keyEvent.rawKey().isModifier();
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
    if (key.sym == Key::Sym::Other && session.composing()) {
        // The keypad types into the composition (with nothing composed, its
        // keys are the application's).
        if (const auto sym = keypadSym(keyEvent.key().sym()); sym != FcitxKey_None) {
            key = toKey(fcitx::Key(sym, keyEvent.key().states()));
            key.code = kKeypadCode;
        }
    }
    if (host.inEvent([&] { return session.processKey(key); })) {
        keyEvent.filterAndAccept();
        if (key.alt) {
            host.hideAlt();
        }
    } else if (host.waiting() && !hasModifier(key) && !key.modifier) {
        keyEvent.filterAndAccept();
        host.passOn(key); // (in its turn)
    } else if (!keyEvent.key().isModifier()) {
        host.goOn();
        host.forgetExpected(); // it may change the text
        keyPassed(key, keyEvent.inputContext());
    }
}

void AsterEngine::onResult(ConversionResult result) {
    instance_->inputContextManager().foreach([this, &result](fcitx::InputContext *ic) {
        AsterState &its = *state(ic);
        return !its.host.inEvent([&] { return its.session.onResult(result); });
    });
}

std::string AsterEngine::lastSelected(const fcitx::InputContext *ic) {
    auto *addon = clipboard();
    return addon ? addon->call<fcitx::IClipboard::primary>(ic) : std::string();
}

std::string AsterEngine::clipboardText(const fcitx::InputContext *ic) {
    auto *addon = clipboard();
    return addon ? addon->call<fcitx::IClipboard::clipboard>(ic) : std::string();
}

// The best of the models that translate (empty: there is none).
std::string AsterEngine::translatorModel() const {
    for (const TranslatorModel &one : kTranslatorModels) {
        std::error_code ec;
        std::string path = resolveDataFile("", "ASTER_TRANSLATOR", one.file);
        if (std::filesystem::is_regular_file(path, ec)) {
            return path;
        }
    }
    return {};
}

bool AsterEngine::knowsLanguages() const { return aster::knowsLanguages(translatorModel()); }

bool AsterEngine::canTranslate() {
    const std::string model = translatorModel();
    AssistantOptions options;
    options.url = *config_.assistantUrl;
    options.model = *config_.assistantModel;
    if (!model.empty()) {
        const char *program = std::getenv("ASTER_CLI"); // (for tests)
        options.translator = {program && *program ? program : "aster-cli", kTranslatorOption, model,
                              std::to_string(*config_.threads)};
    }
    backend_->setAssistant(options);
    return !options.translator.empty();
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
