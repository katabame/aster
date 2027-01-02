// Unit tests: typing: keys, romaji, chords, symbols and widths.
#include "chordedit.h"
#include "tests.h"

#include "sessionsettings.h"

#include "chordfit.h"
#include "handwriting.h"

#include "kanachords.h"
#include "segments.h"

// Keys typed while something is waited for do what they would have done after it.
void typedAheadTests() {
    using aster::Key;
    using aster::RequestKind;
    using S = aster::Key::Sym;
    struct Case {
        FakeBackend backend;
        FakeHost host;
        aster::Session session;
        explicit Case(const aster::SessionConfig &config) : session(backend, host, config) {
            host.tells = true;
            host.passed = [this](const Key &key) { session.keyPassed(key); };
        }
        // Letters, _ for Space, / for Return, < for Tab, ! for Escape.
        void press(const std::string &keys) {
            for (const char c : keys) {
                session.processKey(c == '_'   ? Key::special(S::Space)
                                   : c == '/' ? Key::special(S::Return)
                                   : c == '<' ? Key::special(S::Tab)
                                   : c == '!' ? Key::special(S::Escape)
                                              : Key::character(c, c >= 'A' && c <= 'Z'));
            }
        }
        void answer(std::vector<std::string> candidates, std::vector<std::string> learned = {}) {
            auto result = resultFor(backend.submitted.back(), std::move(candidates), std::move(learned));
            session.onResult(result);
        }
        // The application got the key that it was given back.
        void arrive() {
            host.underway = false;
            if (host.forwardsLater) session.keyPassed(host.forwarded.back());
            session.keyArrived();
        }
        std::string state() const {
            return host.committed + "|" + host.view.preeditText() + "|" +
                   std::to_string(host.forwarded.size());
        }
    };
    aster::SessionConfig config;
    config.enablePrediction = false;
    for (const bool windows : {false, true}) {
        // A key that is given back takes a while to get there. What was typed
        // after it waits, and so does what is typed until then.
        Case c(config);
        c.host.slow = !windows;
        c.host.forwardsLater = windows;
        c.press("a_//i");
        c.answer({"亜"});
        expect("ahead-given-back", c.state(), "亜||1");
        expect("ahead-given-back-wants",
               c.session.wantsKey(Key::character('u')) && c.session.busy() ? "y" : "n", "y");
        c.press("u/");
        expect("ahead-waits", c.state(), "亜||1");
        c.arrive();
        expect("ahead-arrived", c.state() + (c.session.busy() ? "busy" : ""), "亜いう||1");
        expect("ahead-arrived-once", c.session.keyArrived() ? "y" : "n", "n");
        // One after the other. (The first commits.)
        c.press("e_///o");
        c.answer({"絵"});
        expect("ahead-two", c.state(), "亜いう絵||2");
        c.arrive();
        expect("ahead-two-second", c.state(), "亜いう絵||3");
        c.arrive();
        expect("ahead-two-arrived", c.state(), "亜いう絵|お|3");
        // Turned off meanwhile: nothing is waited for any more.
        c.session.reset();
        c.press("e_//u");
        c.answer({"絵"});
        expect("ahead-reset-before", c.session.busy() ? "y" : "n", "y");
        c.session.reset();
        expect("ahead-reset", c.session.busy() || c.session.keyArrived() ? "y" : "n", "n");
        // But the key is still on its way.
        c.press("i");
        expect("ahead-reset-next", c.state(), "亜いう絵お絵||4");
        c.arrive();
        expect("ahead-reset-arrived", c.state(), "亜いう絵お絵|い|4");
    }
    for (const bool windows : {false, true}) {
        // Escape pressed until then has nothing to cancel: it is a key as any other.
        Case c(config);
        c.host.slow = !windows;
        c.host.forwardsLater = windows;
        c.press("a_//");
        c.answer({"亜"});
        c.press("!");
        expect("ahead-escape-waits", c.state(), "亜||1");
        c.arrive();
        expect("ahead-escape", c.state(), "亜||2");
        c.arrive();
        c.press("a_//i");
        c.answer({"亜"});
        c.press("!u");
        c.arrive();
        expect("ahead-escape-composed", c.state(), "亜亜|う|3");
    }
    {
        // It got there while something else is waited for: that goes on.
        Case c(config);
        c.host.slow = true;
        c.press("a_//i");
        c.answer({"亜"});
        c.session.reset();
        c.host.underway = false;
        c.press("u_");
        expect("ahead-arrived-late", c.session.keyArrived() || !c.session.busy() ? "y" : "n", "n");
        c.answer({"鵜"});
        expect("ahead-arrived-late-answer", c.state(), "亜|鵜|1");
    }
    {
        // What was committed has yet to get to the application: a key that looks at
        // its text waits for that, and no other does.
        Case c(config);
        c.host.late = true;
        Key undo = Key::special(S::BackSpace);
        undo.ctrl = true;
        auto arrive = [&c] {
            c.host.arrived = c.host.committed;
            return c.session.keyArrived();
        };
        c.press("a_/");
        c.session.processKey(undo);
        c.press("/");
        c.answer({"亜"});
        expect("late-waits", c.state() + (c.session.busy() ? "busy" : ""), "亜||0busy");
        expect("late-arrived", (arrive() ? "" : "nothing ") + c.state(), "亜||0"); // (and once more)
        c.host.committed = c.host.arrived = "";
        c.press("a_/i_");
        c.answer({"亜"});
        expect("late-letter", c.state(), "亜|い|0");
        expect("late-letter-arrived", arrive() ? "y" : "n", "n");
        c.answer({"胃"});
        c.press("//u");
        expect("late-return", c.state(), "亜胃|う|0");
        // The key that comes next waits as well, but not for what is never taken: the same
        // text that was there before stays.
        for (const bool taken : {true, false}) {
            Case d(config);
            d.host.committed = d.host.arrived = "前あ";
            d.host.late = true;
            d.press("a/");
            d.session.processKey(undo);
            const std::string name = taken ? "late-taken" : "late-lost";
            expect(name + "-waits", d.state() + (d.session.busy() ? "busy" : ""), "前ああ||0busy");
            if (!taken) {
                d.host.committed = d.host.arrived;
                d.session.commitLost();
            }
            d.host.arrived = d.host.committed;
            d.session.keyArrived();
            expect(name, d.state(), taken ? "前あ|あ|0" : "前あ||1");
        }
        // After a word that was offered, and with nothing on its way.
        aster::SessionConfig next = config;
        next.predictNext = true;
        for (const bool late : {true, false}) {
            Case d(next);
            d.host.late = late;
            d.press("a/");
            d.host.arrived = d.host.committed;
            auto offered = resultFor(d.backend.submitted.back(), {"い"});
            offered.learned = {"い"};
            d.session.onResult(offered);
            d.press("<");
            d.session.processKey(undo);
            const std::string name = late ? "late-next" : "late-next-at-once";
            if (late) {
                expect(name + "-waits", d.state() + (d.session.busy() ? "busy" : ""), "あい||0busy");
                d.host.arrived = d.host.committed;
                d.session.keyArrived();
            }
            expect(name, d.state(), "あ|い|0");
        }
    }
    for (const bool later : {false, true}) {
        // Escape turns it off here: what is typed after it is for the application.
        // On Windows the key is on its way when more is typed; Fcitx turns it off
        // before that.
        for (const bool chords : {false, true}) {
            aster::SessionConfig with = config;
            with.chordInput = chords;
            Case c(with);
            c.host.escapes = true;
            c.host.slow = !later;
            c.host.forwardsLater = later;
            auto type = [&](const std::string &keys) {
                for (const char key : keys) {
                    c.press(std::string(1, key));
                    if (key != 'n') c.session.releaseKey(Key::character(key)); // (n stays down)
                }
            };
            type(later ? "a_/!k" : "a_/!kan");
            c.answer({"亜"});
            expect("ahead-off-waits", c.state(), "亜||1");
            if (later) type("an");
            c.session.giveBackQueued(); // (the host turns it off)
            c.session.reset();
            std::string keys;
            for (const Key &key : c.host.forwarded) keys += key.sym == S::Char ? key.ch : key.sym == S::Return ? '/' : '!';
            expect(std::string("ahead-off") + (later ? "-later" : "") + (chords ? "-chords" : ""),
                   c.state() + keys, "亜||4!kan");
            c.host.underway = false;
            expect("ahead-off-busy", c.session.keyArrived() || c.session.busy() ? "y" : "n", "n");
        }
    }
    {
        // Live conversion: Return waits for it, and is still the first to be
        // done (it was typed before 'u').
        aster::SessionConfig live = config;
        live.liveConversion = true;
        Case c(live);
        c.press("kyou_ai/u");
        c.answer({"今日"});
        expect("ahead-live-waits", c.state(), "今日|あい|0");
        c.answer({"愛"});
        expect("ahead-live", c.state(), "今日愛|う|0");
    }
    {
        // Tab before the predictions are there: they are waited for, also after
        // the live conversion, which goes first. Without any, it converts.
        aster::SessionConfig predicting;
        Case c(predicting);
        c.press("kyou<");
        c.answer({});
        expect("ahead-tab-none", c.backend.submitted.back().kind == RequestKind::Conversion ? "y" : "n", "y");
        c.answer({"今日", "京"});
        expect("ahead-tab-none-converted", candidateTexts(c.host.view).substr(0, 11), "今日,京,");
        predicting.liveConversion = true;
        Case d(predicting);
        d.press("kyou<");
        d.answer({"今日"});
        expect("ahead-tab-live", d.backend.submitted.back().kind == RequestKind::Prediction ? "y" : "n", "y");
        d.answer({"今日は", "京都"});
        expect("ahead-tab-live-chosen", d.host.view.conversion ? d.host.view.preeditText() : "", "今日は");
    }
    {
        // A capital letter typed before the English words were found asks for
        // nothing: what was asked is of the keys before it.
        aster::SessionConfig live;
        live.liveConversion = true;
        live.enablePrediction = false;
        Case c(live);
        c.host.words.assign("bskyuing\n");
        c.press("github");
        expect("ahead-english-asked", c.backend.submitted.back().kind == RequestKind::English ? "y" : "n", "y");
        c.press("Skyu/");
        auto found = resultFor(c.backend.submitted.back(), {"github"}, {"GitHub"});
        found.kana = U"github";
        found.length = 6;
        c.session.onResult(found);
        for (int i = 0; i < 5 && c.session.busy(); ++i) {
            expect("ahead-english-reading", c.backend.submitted.back().kana.empty() ? "empty" : "", "");
            c.answer({"ぎてゅb"});
        }
        expect("ahead-english", c.session.busy() ? "busy" : c.host.view.preeditText(), "");
    }
    {
        // Return that ends a sentence, as when it is not typed ahead.
        aster::SessionConfig phrases = config;
        phrases.predictPhrases = true;
        for (const bool later : {false, true}) {
            Case c(phrases);
            c.host.forwardsLater = later;
            c.press("yorosiku_");
            c.answer({"よろしく"});
            c.press("/onegaisimasu_//");
            c.answer({"お願いします"});
            if (later) c.arrive();
            expect(later ? "ahead-sentence-later" : "ahead-sentence",
                   c.backend.submitted.back().kind == RequestKind::Phrase ? "y" : "n", "y");
        }
    }
    {
        // A key that goes to the application is one after the commit too, also
        // where only wantsKey hears of it (Windows).
        for (const S sym : {S::F7, S::Return, S::Other}) {
            Case c(config);
            c.press("a/");
            Key undo = Key::special(S::BackSpace);
            undo.ctrl = true;
            const bool before = c.session.wantsKey(undo);
            c.session.keyPassed(Key::special(sym));
            expect("passed-forgets-" + std::to_string(static_cast<int>(sym)),
                   std::string(before ? "y" : "n") + (c.session.wantsKey(undo) ? "y" : "n"),
                   sym == S::Other ? "yy" : "yn"); // (Control going down)
        }
        // The key of the chord may still be down.
        aster::SessionConfig chords = config;
        chords.chordInput = true;
        Case c(chords);
        c.press("a/");
        c.session.keyPassed(Key::special(S::F7));
        Key undo = Key::special(S::BackSpace);
        undo.ctrl = true;
        c.session.processKey(undo);
        expect("passed-forgets-chord", c.state(), "あ||0");
    }
}

// 。, ！ and ？ commit the live conversion (設定 CommitOnPeriod).
void autoCommitTests() {
    using aster::Key;
    using aster::RequestKind;
    using S = aster::Key::Sym;
    aster::SessionConfig config;
    config.enablePrediction = false;
    config.liveConversion = config.commitOnPeriod = true;
    struct Host : FakeHost {
        void commitAround(const std::string &left, const std::string &right) override {
            committed += left;
            after = right + after;
        }
        void moveRight() override {
            const auto text = aster::toU32(after);
            committed += aster::toU8(text.substr(0, 1));
            after = aster::toU8(text.substr(1));
        }
    };
    // Converts to katakana; knows github, main.cpp and example.com/search? as they are
    // typed. `later`: it answers once everything is typed.
    struct Case {
        FakeBackend backend;
        Host host;
        aster::Session session;
        bool later;
        bool old = false; // a server that knows no RequestKind::Period
        size_t answered = 0, periods = 0;
        Case(const aster::SessionConfig &config, bool later)
            : session(backend, host, config), later(later) {
            host.tells = true;
            host.passed = [this](const Key &key) { session.keyPassed(key); };
        }
        void answerAll() {
            while (answered < backend.submitted.size()) {
                answered = backend.submitted.size();
                const auto request = backend.submitted.back();
                auto result = resultFor(request, {});
                if (request.kind == RequestKind::Period) {
                    ++periods;
                    if (old) {
                        result.kind = RequestKind::Conversion;
                        result.candidates = {"古い"};
                    } else if (request.kana.ends_with(U"main.")) {
                        result.candidates = {"main"};
                    }
                } else if (request.kind == RequestKind::English) {
                    std::string keys;
                    for (const char32_t c : request.kana) keys += c == 0xEE01 ? "" : std::string(1, static_cast<char>(c));
                    for (std::string word : {"github", "main.cpp", "example.com/search?"}) {
                        while (word.size() >= 6 && keys.find(word) == std::string::npos) {
                            word.pop_back(); // (it is being typed)
                        }
                        if (const size_t at = keys.find(word); word.size() >= 6) {
                            const std::string rest = keys.substr(at + word.size());
                            result.kana = aster::toU32(romaji(keys.substr(0, at)) + word + romaji(rest));
                            result.length = keys.size();
                            result.candidates = result.learned = {word};
                        }
                    }
                } else if (request.kind == RequestKind::Conversion) {
                    result.candidates = {aster::toU8(aster::hiraganaToKatakana(request.kana))};
                }
                session.onResult(result);
            }
        }
        // Letters, _ for Space, / for Return, < for BackSpace, { for Left, ~ for Escape, ^ for
        // the key that takes a commit back.
        void press(const std::string &keys) {
            for (const char c : keys) {
                Key key = c == '_'   ? Key::special(S::Space)
                          : c == '/' ? Key::special(S::Return)
                          : c == '<' ? Key::special(S::BackSpace)
                          : c == '{' ? Key::special(S::Left)
                          : c == '~' ? Key::special(S::Escape)
                          : c == '^' ? Key::special(S::BackSpace)
                                     : Key::character(c, c >= 'A' && c <= 'Z');
                key.ctrl = c == '^';
                type(key);
            }
        }
        void type(const Key &key) {
            if (!session.processKey(key)) host.forwarded.push_back(key); // (the application's)
            if (!later) answerAll();
        }
        std::string state() {
            answerAll();
            return host.committed + "|" + host.view.preeditText() + "|" +
                   std::to_string(host.forwarded.size());
        }
    };
    for (const bool later : {false, true}) {
        const std::string at = later ? "auto-later-" : "auto-";
        auto run = [&](const std::string &keys, const aster::SessionConfig &with) {
            Case c(with, later);
            c.press(keys);
            return c.state();
        };
        for (const auto &[keys, want] : {
                 std::pair("hai.", "ハイ。||0"), std::pair("hai!", "ハイ！||0"),
                 std::pair("hai?", "ハイ？||0"), std::pair("hai,", "|ハイ、|0"),
                 std::pair("hai.iie", "ハイ。|イイエ|0"), std::pair("hai.iie?a", "ハイ。イイエ？|あ|0"),
                 std::pair("n.", "ン。||0"), // (the period makes it ん)
                 // More of them, and the brackets after them.
                 std::pair("hai!?", "ハイ！？||0"), std::pair("hai...", "ハイ。。。||0"),
                 std::pair("hai.]", "ハイ。」||0"), std::pair("hai.)]iie", "ハイ。)」|イイエ|0"),
                 // A bracket after what ends no sentence; one that opens.
                 std::pair("hai/]", "ハイ|」|0"), std::pair("hai.[", "ハイ。|「|0"),
                 std::pair("[hai.]", "「ハイ。」||0"),
                 // After a commit that was asked for, and one by typing over candidates.
                 // (. may begin .env after the former.)
                 std::pair("hai/.", "ハイ|。|0"), std::pair("hai/!", "ハイ！||0"),
                 std::pair("hai/?!", "ハイ？！||0"), std::pair("hai_.", "ハイ。||0"),
                 std::pair("hai_]", "ハイ|」|0"), std::pair("hai._", "ハイ。　||0"),
                 // (Return goes to the application then.)
                 std::pair("hai./", "ハイ。||1"),
                 // Nothing but marks; not right after a commit.
                 std::pair(".", "|。|0"), std::pair("...", "|。。。|0"), std::pair("!?", "|！？|0"),
                 std::pair("...hai.", "。。。ハイ。||0"), std::pair("a<.", "|。|0"),
                 // Numbers and letters.
                 std::pair("3.", "|3。|0"), std::pair("ha3.14", "|ハ3.14|0"), std::pair("ha3!", "ハ3！||0"),
                 std::pair("haOK.", "|ハOK.|0"), std::pair("haOK_.", "|ハOK。|0"),
                 std::pair("hagithub.", "|ハgithub。|0"), std::pair("hagithub!", "ハgithub！||0"),
                 std::pair("hagithubha.", "ハgithubハ。||0"),
                 // A file whose name reads as kana; and what is in an address.
                 std::pair("hamain.", "|ハマイン。|0"), std::pair("hamain.cppha.", "ハmain.cppハ。||0"),
                 std::pair("hamain!", "ハマイン！||0"), std::pair("example.com/search?", "|example.com/search?|0"),
                 // Not where the caret is inside.
                 std::pair("hai{.", "|は。い|0"),
                 // It was taken back, and is edited.
                 std::pair("hai.^", "|ハイ。|0"), std::pair("hai.^<", "|ハイ|0"),
                 std::pair("hai.^<!", "ハイ！||0"), std::pair("hai.^.", "ハイ。。||0"),
                 std::pair("hai.iie.^", "ハイ。|イイエ。|0")}) {
            Case c(config, later);
            if (const std::string typed = keys; typed.starts_with("example")) { // (/ is no Return)
                for (const char key : typed) c.type(Key::character(key));
            } else {
                c.press(typed);
            }
            expect(at + keys, c.state(), want);
        }
        {
            aster::SessionConfig off = config;
            off.commitOnPeriod = false;
            expect(at + "off", run("hai.", off), "|ハイ。|0");
            off = config;
            off.liveConversion = false;
            expect(at + "not-live", run("hai.", off) + run("hai/.", off), "|はい。|0はい|。|0");
        }
        {
            // Without the names of files, there is nothing to ask.
            aster::SessionConfig other = config;
            other.keepTyped = false;
            Case c(other, later);
            c.press("hamain.");
            std::string state = c.state();
            expect(at + "main-not-kept", state + std::to_string(c.periods) + run("hai/.", other),
                   "ハマイン。||00ハイ。||0");
            Case d(config, later);
            d.old = true;
            d.press("hamain.");
            state = d.state();
            expect(at + "old-server", state + std::to_string(d.periods), "ハマイン。||01");
        }
        {
            // As the marks are written.
            aster::SessionConfig other = config;
            other.period = U'．';
            aster::setSymbols("", true, false, other);
            expect(at + "marks", run("hai.]iie!]", other), "ハイ．」イイエ!」||0");
        }
        {
            // Over the bracket that is there already.
            aster::SessionConfig other = config;
            other.autoCloseBrackets = true;
            Case c(other, later);
            c.press("[hai.");
            std::string states = c.state() + c.host.after + " ";
            c.press("]iie");
            states += c.state() + c.host.after;
            expect(at + "brackets", states, "「ハイ。||0」 「ハイ。」|イイエ|0");
        }
        {
            // Kana input.
            aster::SessionConfig other = config;
            other.kanaInput = true;
            Case c(other, later);
            for (const auto &[code, shift] : {std::pair(33u, false), std::pair(18u, false), std::pair(52u, true)}) {
                Key key = Key::character('x', shift);
                key.code = code;
                c.type(key);
            }
            const std::string state = c.state();
            expect(at + "kana-input", state + std::to_string(c.periods), "ハイ。||00");
        }
        {
            // A password: nothing is known of what was committed.
            Case c(config, later);
            c.host.isSensitive = true;
            c.press("hai.!");
            expect(at + "password", c.state(), "ハイ。|！|0");
        }
    }
    {
        // Escape while it is waited for leaves it to be edited.
        for (const std::string at : {"live", "period"}) {
            Case c(config, true);
            c.press("hai.");
            if (at == "period") {
                auto result = resultFor(c.backend.submitted.back(), {"灰。"});
                c.session.onResult(result);
            }
            expect("auto-escape-" + at + "-asked",
                   c.backend.submitted.back().kind == RequestKind::Period ? "period" : "live", at);
            c.press("i~");
            const bool busy = c.session.busy();
            c.answered = c.backend.submitted.size(); // (that is not wanted any more)
            c.press("i");
            expect("auto-escape-" + at, (busy ? "busy" : "") + c.state(), "|ハイ。イ|0");
        }
    }
    {
        // There is no conversion (the model is not there): it stays.
        Case c(config, true);
        c.press("hai.");
        auto none = resultFor(c.backend.submitted.back(), {});
        c.session.onResult(none);
        expect("auto-no-model", (c.session.busy() ? "busy" : "") + c.host.committed + c.host.view.preeditText(), "はい。");
    }
    {
        // Escape turns it off here: it goes there after the sentence, as typed.
        Case c(config, true);
        c.host.escapes = true;
        c.press("hai.~");
        expect("auto-escape-app", c.state(), "ハイ。||1");
        // What was typed ahead is given back, but not the end of the sentence.
        Case d(config, true);
        d.press("hai.x");
        d.session.giveBackQueued();
        expect("auto-given-back", std::to_string(d.host.forwarded.size()) + d.host.forwarded.back().ch, "1x");
    }
    {
        // Thumb shift: 。 is ぁ with the left thumb, pressed before the key goes up.
        aster::SessionConfig other = config;
        other.thumbShift = true;
        const std::string letters = "1234567890----qwertyuiop@[--asdfghjkl;----zxcvbnm,./";
        auto run = [&](const std::string &keys) { // as in thumbShiftTests
            Case c(other, false);
            uint32_t now = 1000;
            for (size_t i = 0; i < keys.size(); ++i) {
                const char ch = keys[i];
                if (ch == ' ') {
                    now += static_cast<uint32_t>(std::stoi(keys.substr(i + 1)));
                    i = keys.find_first_not_of("0123456789", i + 1) - 1;
                    continue;
                }
                Key key = ch == '<' ? Key::special(S::Muhenkan)
                          : ch == '>' ? Key::special(S::Henkan)
                          : ch == '!' ? Key::special(S::Return)
                                     : Key::character(ch);
                key.code = ch == '<' ? 94 : ch == '>' ? 92 : ch == '!' ? 28 : static_cast<unsigned>(letters.find(ch) + 2);
                key.time = now;
                if (i + 1 < keys.size() && keys[i + 1] == '^') {
                    ++i;
                    if (c.session.wantsRelease(key)) c.session.releaseKey(key);
                } else if (c.session.wantsKey(key)) {
                    c.session.processKey(key);
                }
                c.answerAll();
            }
            return c.state();
        };
        for (const auto &[keys, want] : {
                 std::pair("hh^ 200q", "|ハ。|0"), std::pair("hh^ 200q 80q^", "ハ。||0"),
                 std::pair("hh^ 200q 30< 50q^<^", "|ハァ|0"),
                 std::pair("hh^ 200q 30> 50q^>^", "ハ。||0"),    // (it has none with the right one)
                 std::pair("hh^ 200q 30h", "ハ。|は|0"),         // the next key comes before that
                 std::pair("hh^ 200q 60> 20h 20q^>^h^", "ハ。|み|0"), // the thumb is of the next
                 std::pair("hh^ 200q 150> 20q^>^", "ハ。||0"),
                 std::pair("hh^ 200q!", "ハ。||0"), // (Return is after it)
                 std::pair("hh^ 200!!^ 200q 50q^", "は。||0"), std::pair("qq^", "|。|0")}) {
            expect(std::string("auto-thumb ") + keys, run(keys), want);
        }
    }
}

// What is told: which key does it (the user may have others), and that it is not
// taken away at once.
void noticeTests() {
    using aster::Key;
    std::string names;
    for (const char *key : {"Control+Shift+h", "Alt+Up", "Henkan", "Shift+Tab", "Control+comma", "Super+F7"}) {
        names += aster::nameOf(*aster::parseKeyBinding(key)) + " ";
    }
    expect("key-names", names, "Ctrl+Shift+H Alt+↑ 変換 Shift+Tab Ctrl+, Super+F7 ");
    for (const auto &[keys, want] : {std::pair{"Tab Down", "Tab で予測を選択"},
                                     {"Control+n Tab", "Ctrl+N で予測を選択"},
                                     {"none", ""}}) {
        aster::SessionConfig config;
        config.keymap.set(aster::KeyAction::Predict, aster::parseKeyBindings(keys));
        FakeBackend backend;
        FakeHost host;
        aster::Session session(backend, host, config);
        typeKeys(session, "kyou");
        auto result = resultFor(backend.submitted.back(), {"今日", "京都"});
        session.onResult(result);
        expect(std::string("hint-") + keys, host.view.aux, want);
    }
    {
        // Two that look the same are one.
        aster::SessionConfig config;
        config.alnumWidth = aster::SessionConfig::AlnumWidth::Half;
        FakeBackend backend;
        FakeHost host;
        aster::Session session(backend, host, config);
        typeKeys(session, "dai3");
        auto result = resultFor(backend.submitted.back(), {"第3回", "大３", "第３回"}, {"第３"});
        session.onResult(result);
        expect("prediction-looks", candidateTexts(host.view), "第3,第3回,大3,");
    }
    {
        // Learning stopped and begun again with a key, with nothing composed.
        aster::SessionConfig config;
        config.enablePrediction = false;
        config.keymap.set(aster::KeyAction::PauseLearning, aster::parseKeyBindings("Control+q"));
        FakeBackend backend;
        FakeHost host;
        aster::Session session(backend, host, config);
        Key pause = Key::character('q');
        pause.ctrl = true;
        session.processKey(pause);
        std::string told = host.telling;
        session.processKey(pause);
        expect("pause-told", told + "|" + host.telling, "学習停止中|学習を再開しました");
        typeKeys(session, "a");
        session.processKey(pause);
        expect("pause-told-composing", host.view.aux + "|" + host.telling, "学習停止中|");
    }
}

// Escape typed ahead of a conversion: it takes that back, but not once Return
// was pressed where Escape turns the input method off.
void escapeTests() {
    using aster::Key;
    using S = aster::Key::Sym;
    Key bracket = Key::character('[');
    bracket.ctrl = true;
    Key shifted = Key::special(S::Escape, true), held = Key::special(S::Escape);
    held.ctrl = true;
    expect("escape-keys",
           std::to_string(aster::isEscape(Key::special(S::Escape))) +
               std::to_string(aster::isEscape(bracket)) + std::to_string(aster::isEscape(shifted)) +
               std::to_string(aster::isEscape(held)) +
               std::to_string(aster::isEscape(Key::character('['))),
           "11000");
    for (const bool live : {false, true}) {
        aster::SessionConfig config;
        config.enablePrediction = false;
        config.liveConversion = live;
        auto type = [&](bool escapes, const std::vector<Key> &keys) {
            FakeBackend backend;
            FakeHost host;
            host.escapes = escapes;
            aster::Session session(backend, host, config);
            typeKeys(session, "nihongo");
            for (const Key &key : keys) {
                session.processKey(key);
            }
            auto result = resultFor(backend.submitted.back(), {"日本語", "にほんご"});
            session.onResult(result);
            return host.committed + "|" + host.view.preeditText() + "|" +
                   std::to_string(host.forwarded.size());
        };
        const Key space = Key::special(S::Space), enter = Key::special(S::Return),
                  escape = Key::special(S::Escape);
        const std::string name = live ? "escape-live" : "escape";
        std::vector<Key> before = live ? std::vector<Key>{} : std::vector<Key>{space};
        auto with = [&](std::vector<Key> more) {
            more.insert(more.begin(), before.begin(), before.end());
            return more;
        };
        expect(name + "-committed", type(true, with({enter, escape})), "日本語||1");
        expect(name + "-committed-bracket", type(true, with({enter, bracket})), "日本語||1");
        expect(name + "-elsewhere", type(false, with({enter, escape})).substr(0, 1), "|");
        if (!live) {
            expect(name + "-pending", type(true, with({escape})), "|にほんご|0");
            // What is typed after the commit goes first.
            expect(name + "-composed", type(true, with({enter, Key::character('a'), escape})),
                   "日本語||0");
        }
    }
}

// Commands that go to the application as they are typed, and the marks of lines.
void directTests() {
    using aster::Key;
    using S = aster::Key::Sym;
    struct App {
        bool terminal = true, commands = true, tells = false, chords = false, live = false, keeps = true;
    };
    // What is in the application then, and what is composed. (Keys that go there do what they
    // say; \r is Shift+Enter, ^c Ctrl+C.) On Windows a key that is not wanted is only told of.
    auto type = [](const App &app, const std::string &keys) {
        std::string both;
        for (const bool windows : {false, true}) {
            FakeBackend backend;
            FakeHost host;
            host.isTerminal = app.terminal;
            host.commands = app.commands;
            host.tells = app.tells;
            aster::SessionConfig config;
            config.enablePrediction = false;
            config.chordInput = app.chords;
            config.liveConversion = app.live;
            config.keepTyped = app.keeps;
            aster::Session session(backend, host, config);
            for (size_t i = 0; i < keys.size(); ++i) {
                const char c = keys[i];
                Key key = c == '\n'   ? Key::special(S::Return)
                          : c == '\r' ? Key::special(S::Return, true)
                          : c == '\b' ? Key::special(S::BackSpace)
                          : c == '\t' ? Key::special(S::Tab)
                          : c == ' '  ? Key::special(S::Space)
                                      : Key::character(c);
                if (c == '^' && i + 1 < keys.size()) {
                    key = Key::character(keys[++i]);
                    key.ctrl = true;
                }
                bool taken = !windows || session.wantsKey(key);
                if (!taken) {
                    session.keyPassed(key);
                } else {
                    taken = session.processKey(key);
                }
                if (app.chords && key.sym == S::Char) {
                    session.releaseKey(key);
                }
                if (!taken && key.sym == S::BackSpace && !host.committed.empty()) {
                    host.committed.pop_back();
                } else if (!taken && !key.ctrl && key.sym != S::Tab) {
                    host.committed += c == '\r' ? '\n' : c;
                }
            }
            const std::string now = host.committed + "|" + host.view.preeditText();
            both = both.empty() || both == now ? now : both + " / " + now;
        }
        return both;
    };
    const App terminal;
    expect("direct-command", type(terminal, "/clear\n"), "/clear\n|");
    expect("direct-argument", type(terminal, "/effort max"), "/effort |まx");
    expect("direct-capital", type(terminal, "/Clear"), "/Clear|");
    expect("direct-deleted", type(terminal, "/cl\b\b\bka"), "|か");
    expect("direct-deleted-again", type(terminal, "/cl\b\b\b/a"), "/a|");
    expect("direct-within", type(terminal, "ka\n/a"), "か|・あ");
    expect("direct-after-message", type(terminal, "ka\n\n/a"), "か\n/a|");
    expect("direct-second-line", type(terminal, "ka\n\r/a"), "か\n|・あ");
    expect("direct-undone", type(terminal, "ka\n^c/a"), "か/a|");
    expect("direct-moved", type(terminal, "ka\n\t/a"), "か|・あ");
    expect("direct-deleted-kana", type(terminal, "a\n") + type(terminal, "/a\b\b- "), "あ|- |");
    expect("direct-name", type(terminal, "ka\n@src/a.cpp ni"), "か@src/a.cpp |に");
    expect("direct-line", type(terminal, "!ls -l\nka"), "!ls -l\n|か");
    expect("direct-line-within", type(terminal, "ka\n!a"), "か|！あ");
    App chords;
    chords.chords = true;
    expect("direct-chords", type(chords, "/ka ka"), "/ka |か");
    App chat; // that is in the list
    chat.terminal = false;
    chat.tells = true;
    expect("direct-chat", type(chat, "/me ka"), "/me |か");
    expect("direct-chat-signs", type(chat, "!a") + type(chat, "@a"), "|！あ|@あ");
    expect("direct-chat-within", type(chat, "ka\n/a"), "か|・あ");
    expect("direct-chat-second-line", type(chat, "ka\n\r/a"), "か\n|・あ");
    App other; // that is not
    other.commands = false;
    expect("direct-elsewhere", type(other, "/a") + type(other, "@a") + type(other, "!a"), "|・あ|@あ|！あ");
    // Its keys that were typed ahead of a conversion.
    {
        FakeBackend backend;
        FakeHost host;
        host.isTerminal = host.commands = true;
        aster::SessionConfig config;
        config.enablePrediction = false;
        aster::Session session(backend, host, config);
        host.passed = [&](const Key &key) { session.keyPassed(key); };
        typeKeys(session, "nihongo");
        for (const Key &key : {Key::special(S::Space), Key::special(S::Return), Key::special(S::Return)}) {
            session.processKey(key);
        }
        typeKeys(session, "/me");
        session.processKey(Key::special(S::Space));
        typeKeys(session, "a");
        auto result = resultFor(backend.submitted.back(), {"日本語"});
        session.onResult(result);
        std::string forwarded;
        for (const Key &key : host.forwarded) {
            forwarded += key.sym == S::Return ? '\n' : key.sym == S::Space ? ' ' : key.ch;
        }
        expect("direct-ahead", host.committed + "|" + forwarded + "|" + host.view.preeditText(),
               "日本語|\n/me |あ");
    }
    // And so with a layout and with thumb keys, where these keys are kana otherwise.
    for (const bool thumbs : {false, true}) {
        FakeBackend backend;
        FakeHost host;
        host.isTerminal = host.commands = true;
        aster::SessionConfig config;
        config.enablePrediction = false;
        config.thumbShift = thumbs;
        if (!thumbs) {
            aster::setKanaLayout(aster::KanaLayout::parse("[配列]\n名称=試し\n\n[ローマ字シフト無し]\n無\n無,無,た,無\n"
                                                          "の,無,無,無\n無,無,ひ,無,無,無,め\n"), config);
        }
        aster::Session session(backend, host, config);
        host.passed = [&](const Key &key) { session.keyPassed(key); };
        uint32_t now = 1000;
        auto press = [&](const std::string &keys, size_t held) { // the last ones stay down
            for (size_t i = 0; i < keys.size(); ++i) {
                Key key = Key::character(keys[i]);
                key.code = keys[i] == 'a' ? 30 : keys[i] == 'm' ? 50 : keys[i] == 'e' ? 18 : 53;
                key.time = now += 100;
                session.processKey(key);
                if (i + held < keys.size()) {
                    session.releaseKey(key);
                }
            }
        };
        press("a", 0);
        for (const S sym : {S::Space, S::Return, S::Return}) session.processKey(Key::special(sym));
        press("/me", 1);
        auto result = resultFor(backend.submitted.back(), {"卯"});
        session.onResult(result);
        std::string forwarded;
        for (const Key &key : host.forwarded) forwarded += key.sym == S::Return ? '\n' : key.ch;
        expect(thumbs ? "direct-ahead-thumb" : "direct-ahead-layout",
               host.committed + "|" + forwarded + "|" + host.view.preeditText(), "卯|\n/me|");
    }
    // And so where the keys after the sign are a chord that is still down.
    {
        FakeBackend backend;
        FakeHost host;
        host.isTerminal = host.commands = true;
        aster::SessionConfig config;
        config.enablePrediction = false;
        config.chordInput = true;
        aster::Session session(backend, host, config);
        host.passed = [&](const Key &key) { session.keyPassed(key); };
        auto press = [&](const std::string &keys, bool down) {
            for (const char c : keys) {
                down ? session.processKey(Key::character(c)) : session.releaseKey(Key::character(c));
            }
        };
        press("ka", true);
        press("ka", false);
        for (const S sym : {S::Space, S::Return, S::Return}) session.processKey(Key::special(sym));
        press("/me", true);
        auto result = resultFor(backend.submitted.back(), {"可"});
        session.onResult(result);
        press("me", false);
        std::string forwarded;
        for (const Key &key : host.forwarded) forwarded += key.sym == S::Return ? '\n' : key.ch;
        expect("direct-ahead-chord", host.committed + "|" + forwarded + "|" + host.view.preeditText(),
               "可|\n/me|");
    }

    // In another way to type kana the keys of these signs are kana (but for ・ on that of /).
    {
        const auto layout = aster::KanaLayout::parse("[配列]\n名称=試し\n\n[ローマ字シフト無し]\n無\n"
                                                     "そ,に,は,ら,ち,ぐ,ば,こ,が,ひ,、\n無\n"
                                                     "す,ま,き,る,つ,て,た,で,．,れ\n");
        const auto marks = aster::KanaLayout::parse("[配列]\n名称=試し\n\n[ローマ字シフト無し]\n無\n"
                                                    "そ\n無\nす,ま,き,る,つ,て,た,で,．,・\n");
        auto first = [](char ch, unsigned code, const std::function<void(aster::SessionConfig &)> &set) {
            FakeBackend backend;
            FakeHost host;
            host.isTerminal = host.commands = true;
            aster::SessionConfig config;
            config.enablePrediction = false;
            set(config);
            aster::Session session(backend, host, config);
            Key key = Key::character(ch);
            key.code = code;
            key.time = 1000;
            const std::string wanted = session.wantsKey(key) ? "" : "!";
            const bool taken = session.processKey(key);
            key.time = 1200;
            session.releaseKey(key);
            return wanted + (taken ? host.view.preeditText() : std::string(1, ch));
        };
        auto both = [&](const std::function<void(aster::SessionConfig &)> &set) {
            return first('@', 26, set) + first('/', 53, set);
        };
        expect("direct-romaji", both([](aster::SessionConfig &) {}), "!@!/");
        expect("direct-kana", both([](aster::SessionConfig &c) { c.kanaInput = true; }), "゛め");
        expect("direct-thumb", both([](aster::SessionConfig &c) { c.thumbShift = true; }), "、!/");
        expect("direct-layout", both([&](aster::SessionConfig &c) { aster::setKanaLayout(layout, c); }), "、れ");
        expect("direct-layout-mark", both([&](aster::SessionConfig &c) { aster::setKanaLayout(marks, c); }),
               "!@!/");
    }
    // A key that is on its way to the application may begin another line there.
    {
        FakeBackend backend;
        FakeHost host;
        host.commands = host.tells = host.slow = true;
        aster::SessionConfig config;
        config.enablePrediction = false;
        aster::Session session(backend, host, config);
        typeKeys(session, "a");
        session.processKey(Key::special(S::Space));
        session.processKey(Key::special(S::Return));
        session.processKey(Key::special(S::Return, true));
        auto result = resultFor(backend.submitted.back(), {"亜"});
        session.onResult(result);
        host.committed.clear();
        const bool taken = session.processKey(Key::character('/'));
        host.committed = "亜\n"; // (it is there now)
        host.underway = false;
        session.keyArrived();
        expect("direct-underway", (taken ? "y" : "n") + host.view.preeditText(), "y・");
    }

    // Lists, headings and quotations.
    for (const bool live : {false, true}) {
        App app = live ? chat : other;
        app.live = live;
        const std::string name = live ? "line-mark-live" : "line-mark";
        std::string all;
        for (const char *mark : {"- ", "* ", "+ ", "> ", "# ", "###### ", "1. ", "12. ", "3) "}) {
            const std::string now = type(app, mark);
            all += now == std::string(mark) + "|" ? "" : mark + now + "; ";
        }
        expect(name, all, "");
        expect(name + "-text", type(app, "- ka"), "- |か");
        expect(name + "-next", type(app, "- ka\n\r- ki"), "- か\n- |き");
        expect(name + "-within", type(app, "ka\n- ").substr(0, 4), "か|");
        expect(name + "-kana", type(app, "-ka"), "|ーか");
        expect(name + "-many", type(app, "####### ").substr(0, 1), "|");
        expect(name + "-year", type(app, "2026. ").substr(0, 1), "|");
        app.keeps = false;
        expect(name + "-off", type(app, "- ").substr(0, 1), "|");
    }
    {
        // Nor is it one where it is the end of something: with kana on the keys only the last one is
        // known as it was typed (9か-).
        FakeBackend backend;
        FakeHost host;
        aster::SessionConfig config;
        config.enablePrediction = false;
        config.thumbShift = true;
        aster::Session session(backend, host, config);
        uint32_t now = 1000;
        for (const auto &[ch, code] : {std::pair{'9', 10u}, {'w', 17u}, {'-', 12u}}) {
            Key key = Key::character(ch);
            key.code = code;
            key.time = now += 200;
            session.processKey(key);
            session.releaseKey(key);
        }
        const std::string typed = host.view.preeditText();
        session.processKey(Key::special(S::Space));
        const std::string asked = backend.submitted.empty() ? "" : aster::toU8(backend.submitted.back().kana);
        expect("line-mark-thumb", typed + "|" + host.committed + "|" + asked, "9かー||9かー");
    }
}

// The setting Symbols: symbols in the width they are listed in.
void symbolTests() {
    using aster::Key;
    using S = aster::Key::Sym;
    auto written = [](const char *list, const char *text, bool secret = false) {
        std::u32string out = aster::toU32(text);
        aster::SymbolForms::parse(list).apply(out, secret);
        return aster::toU8(out);
    };
    expect("symbols-wide", written("（）：", "(笑): (a)"), "（笑）： （a）");
    expect("symbols-narrow", written("():!?~\"", "（笑）：！？〜～＂"), "(笑):!?~~\"");
    expect("symbols-first", written("！!?？", "！？"), "！?");
    expect("symbols-others", written("”’￥", "\"a\" 'b' \\"), "”a” ’b’ ￥");
    expect("symbols-passed-over", written("ａa１1、。,.，． 　", "ａa１1、。,.，． 　"), "ａa１1、。,.，． 　");
    // Within words, times, dates and addresses they stay; brackets do not.
    expect("symbols-words", written("：＆＠’＋", "12:30 Q&A a@b.c it's 1+1 7: &a"),
           "12:30 Q&A a@b.c it's 1+1 7： ＆a");
    expect("symbols-date", written("／", "12／25 １２／２５ あ／い a/b"), "12/25 １２／２５ あ／い a/b");
    expect("symbols-address", written("：／＃？（）", "https://a.b/c_(d)?e#: は(a)"),
           "https://a.b/c_(d)?e#: は（a）");
    expect("symbols-shortcode", written("：", ":party_parrot: :a :1: あ: :+1::b:"),
           ":party_parrot: ：a ：1： あ： :+1::b：");
    expect("symbols-shortcodes", written("：", ":ab::cd:"), ":ab::cd:");
    // (！ and ・ are typed in full width: a ! is of an English word.)
    expect("symbols-typed-wide", written("！／［", "Hello! /usr [a"), "Hello! /usr [a");
    expect("symbols-wave", written("〜", "あ～ ~a"), "あ〜 ~a");
    expect("symbols-tilde", written("～", "あ〜"), "あ～");
    expect("symbols-secret", written("（!", "(！", true), "(!");

    struct Host : FakeHost {
        void commitAround(const std::string &left, const std::string &right) override {
            committed += left;
            after = right + after;
        }
        void moveRight() override {
            const auto text = aster::toU32(after);
            committed += aster::toU8(text.substr(0, 1));
            after = aster::toU8(text.substr(1));
        }
        std::optional<std::string> surroundingText() override {
            return tells ? std::optional<std::string>(committed) : std::nullopt;
        }
        std::string textAfterCaret() override { return tells ? after : ""; }
        void deleteAround(const std::string &left, const std::string &right) override {
            deleteBeforeCaret(left);
            after.erase(0, right.size());
        }
    };
    aster::SessionConfig config;
    config.enablePrediction = false;
    // What is shown before each key of "$" (Return), and committed.
    auto type = [&](const char *list, const std::string &keys, bool secret = false) {
        aster::SessionConfig with = config;
        aster::setSymbols(list, false, false, with);
        FakeBackend backend;
        Host host;
        host.tells = true;
        host.isSensitive = secret;
        aster::Session session(backend, host, with);
        std::string seen;
        for (const char c : keys) {
            if (c == '$') {
                seen += host.view.preeditText() + "=";
            }
            session.processKey(c == '$' ? Key::special(S::Return) : Key::character(c));
        }
        return seen + host.committed + (host.after.empty() ? "" : "|" + host.after);
    };
    expect("symbols-typed", type("（）：!?", "(a):!?$"), "（あ）：!?=（あ）：!?");
    expect("symbols-typed-time", type("：", "12:30$7:$"), "12:30=7：=12:307：");
    config.keepTyped = false; // (nothing to wait for)
    // (An unfinished n is ん once it is committed.)
    expect("symbols-typed-n", type("：", "ks:n$"), "ks：n=ks：ん");
    expect("symbols-typed-letter", type("：", "ks:k$"), "ks:k=ks:k");
    config.keepTyped = true;
    expect("symbols-key", type("／［］", "a/[i]z/$"), "あ／［い］・=あ／［い］・");
    expect("symbols-key-half", type("/[]", "a/[i]$"), "あ/[い]=あ/[い]");
    expect("symbols-key-date", type("／", "12/25$"), "12/25=12/25");
    expect("symbols-key-usual", type("・「」", "a/[$"), "あ・「=あ・「");
    expect("symbols-typed-secret", type("（", "(a$", true), "(あ=(あ");
    // A shortcode stays as it is typed; ":" alone is none.
    expect("symbols-typed-colon", type("：", ":$"), "：=：");
    expect("symbols-typed-shortcode", type("：（", "(:+1$"), "（:+1=（:+1");
    expect("symbols-english", type("！（", "Hello!(a$"), "Hello!（a=Hello!（a");
    {
        aster::SessionConfig width = config;
        width.alnumWidth = aster::SessionConfig::AlnumWidth::Full;
        aster::setSymbols("：", false, false, width);
        FakeBackend backend;
        FakeHost host;
        aster::Session session(backend, host, width);
        typeKeys(session, "12:30");
        expect("symbols-wide-digits", host.view.preeditText(), "１２：３０");
        session.processKey(Key::special(S::Left));
        session.processKey(Key::special(S::Left));
        expect("symbols-caret", host.view.preeditText().substr(0, host.view.cursor), "１２：");
        width.alnumWidth = aster::SessionConfig::AlnumWidth::Keep;
        session.processKey(Key::special(S::Left));
        session.processKey(Key::special(S::Right));
        expect("symbols-caret-time", host.view.preeditText().substr(0, host.view.cursor), "12:");
    }
    {
        // Candidates, but not emoticons; what is learned stays as it is.
        aster::SessionConfig with = config;
        aster::setSymbols("（）", true, false, with);
        FakeBackend backend;
        FakeHost host;
        host.tells = true;
        host.extras["わらい"] = {{aster::Extra::Kind::Emoticon, "(^^)!", "顔文字"}};
        aster::Session session(backend, host, with);
        typeKeys(session, "warai!");
        session.processKey(Key::special(S::BackSpace));
        session.processKey(Key::special(S::Space));
        auto result = resultFor(backend.submitted.back(), {"(笑)！", "笑い"});
        session.onResult(result);
        expect("symbols-candidates", candidateTexts(host.view).substr(0, 24), "（笑）!,笑い,(^^)!,");
        session.processKey(Key::special(S::Return));
        expect("symbols-committed", host.committed, "（笑）!");
        expect("symbols-learned", backend.recorded.back().second, "(笑)！");
        Key back = Key::special(S::BackSpace);
        back.ctrl = true;
        session.processKey(back);
        expect("symbols-undone", host.committed + "|" + host.view.preeditText(), "|（笑）!");
        session.processKey(Key::special(S::Escape));
        session.processKey(Key::special(S::Escape));
        typeKeys(session, "(a)");
        session.processKey(Key::special(S::F10));
        std::string wide = host.view.preeditText();
        session.processKey(Key::special(S::F9));
        expect("symbols-f10", wide + " " + host.view.preeditText(), "(a) （ａ）");
    }
    config.autoCloseBrackets = true;
    expect("symbols-brackets", type("（）", "(a$)"), "あ=（あ）");
    expect("symbols-brackets-together", type("（）", "(a)$"), "あ）=（あ）");
    expect("symbols-brackets-key", type("[]", "[a$"), "あ=[あ|]");
    expect("symbols-brackets-other", type("）", "(a$)$"), "あ=）=(あ）|)");
    expect("symbols-formula", type("（）", "(1+2)*2=$"), "（1+2）*2==（1+2）*2=");
    config.autoCloseBrackets = false;
    // With the other tables: a key that the user's table uses otherwise stays.
    config.keepRepeats = true;
    expect("symbols-repeats", type("／", "www/$"), "www／=www／");
    config.keepRepeats = false;
    config.romajiTable = aster::RomajiTable::parse("/\t÷\nkq\tかい\n");
    expect("symbols-table", type("／［", "kq/[$"), "かい÷［=かい÷［");
    config.romajiTable = nullptr;
    for (const bool changed : {false, true}) {
        // No correction for keys that are read in another way.
        aster::SessionConfig with = config;
        aster::setSymbols(changed ? "／" : "", false, false, with);
        FakeBackend backend;
        FakeHost host;
        aster::Session session(backend, host, with);
        typeKeys(session, "arigatuo/");
        session.processKey(Key::special(S::Space));
        auto result = resultFor(backend.submitted.back(), {"ありがつお"});
        session.onResult(result);
        expect("symbols-correction", std::to_string(changed) + (backend.submitted.back().kind ==
                                                                        aster::RequestKind::Correction
                                                                    ? "y"
                                                                    : "n"),
               changed ? "1n" : "0y");
    }
    // From the settings: what the keys of the user's own table are goes before the symbols.
    {
        const aster::SettingValue value = [](const std::string &key) {
            return std::string(key == "Symbols" ? "／" : "");
        };
        aster::SessionConfig config;
        aster::readSettings(value, config);
        config.enablePrediction = false;
        config.romajiTable = aster::RomajiTable::parse("vk\tか\n");
        aster::readSymbols(value, config);
        FakeBackend backend;
        FakeHost typed;
        aster::Session session(backend, typed, config);
        typeKeys(session, "vk/");
        expect("symbols-own-table", typed.view.preeditText(), "か／");
    }
}

void bracketTests() {
    using aster::Key;
    using S = aster::Key::Sym;
    struct Host : FakeHost {
        void commitAround(const std::string &left, const std::string &right) override {
            committed += left;
            after = right + after;
        }
        void moveRight() override {
            const auto text = aster::toU32(after);
            committed += aster::toU8(text.substr(0, 1));
            after = aster::toU8(text.substr(1));
        }
        void deleteAround(const std::string &left, const std::string &right) override {
            expect("bracket-hidden", view.preeditText(), "");
            deleteBeforeCaret(left);
            expect("bracket-there", after.substr(0, right.size()), right);
            after.erase(0, right.size());
        }
        std::optional<std::string> surroundingText() override { return committed; }
    };
    aster::SessionConfig config;
    config.enablePrediction = false;
    config.autoCloseBrackets = true;
    auto type = [&](const std::string &keys, bool secret = false) {
        FakeBackend backend;
        Host host;
        host.isSensitive = secret;
        aster::Session session(backend, host, config);
        for (const char c : keys) {
            session.processKey(c == '$' ? Key::special(S::Return) : Key::character(c));
        }
        return host.committed + "|" + host.after + "|" + host.view.preeditText();
    };
    expect("bracket-open", type("["), "「|」|");
    expect("bracket-within", type("[a$"), "「あ|」|");
    expect("bracket-over", type("[a$]"), "「あ」||");
    expect("bracket-nested", type("[(a$)]"), "「(あ)」||");
    expect("bracket-alone", type("]"), "||」");
    {
        // What is selected before the one that is there makes way for what is typed.
        FakeBackend backend;
        Host host;
        aster::Session session(backend, host, config);
        typeKeys(session, "[a");
        session.processKey(Key::special(S::Return));
        host.tells = true;
        host.selected = "あ";
        typeKeys(session, "]");
        expect("bracket-selected", host.committed + "|" + host.after + "|" + host.view.preeditText(),
               "「あ|」|」");
    }
    // Typed together with what is within, it is there only once too.
    expect("bracket-over-together", type("[a]$"), "「あ」||");
    expect("bracket-over-next", type("[a]$i"), "「あ」||い");
    expect("bracket-together-own", type("[a[i]$"), "「あ「い」|」|");
    expect("bracket-over-two", type("[(a)]$"), "「(あ)」||");
    // So it is if more is typed after it.
    expect("bracket-within-text", type("[a]i$"), "「あ」い||");
    expect("bracket-within-text-two", type("[(a)i]$"), "「(あ)い」||");
    expect("bracket-within-text-both", type("[(a)i]u$"), "「(あ)い」う||");
    expect("bracket-within-text-inner", type("[(a)i$"), "「(あ)い|」|");
    expect("bracket-within-text-own", type("[a(i)u]e$"), "「あ(い)う」え||");
    expect("bracket-within-text-next", type("[a$i]u$[e$"), "「あい」う「え|」|");
    // Between them are some that were not completed: they were typed with other text.
    expect("bracket-within-text-other", type("(a[i$])u$"), "(あ「い」)う||");
    expect("bracket-within-text-others", type("([a[i$]])u$"), "(「あ「い」」)う||");
    expect("bracket-within-text-before-end", type("z[a($[i]u)z]$"), "『あ(「い」う)』||");
    // Of the same kind: the one that was put there is for the outer one, until that is closed.
    expect("bracket-within-text-same", type("[a[$i]u$"), "「あ「い」う|」|");
    expect("bracket-within-text-same-closed", type("[a[$i]u$e]o$"), "「あ「い」うえ」お||");
    expect("bracket-within-text-same-both", type("[a[$i]u]e$"), "「あ「い」う」え||");
    expect("bracket-within-text-same-outer", type("a[$[i]u$"), "あ「「い」う|」|");
    // One that is opened after it is closed by the one that is there.
    expect("bracket-within-text-opened", type("[a][i$"), "「あ」「い|」|");
    expect("bracket-within-text-opened-over", type("[a][i$]u$"), "「あ」「い」う||");
    expect("bracket-within-text-opened-other", type("[a](i$)u$"), "「あ」(い)う||");
    // A key went to the application: it may be another bracket by now.
    expect("bracket-within-text-elsewhere", type("[a$$i]u$"), "「あい」う|」|");
    expect("bracket-within-text-secret", type("[a]i$", true), "「あ」い||");
    expect("bracket-together-alone", type("a]$"), "あ」||");
    expect("bracket-together-secret", type("[a]$", true), "「あ」||");
    {
        // Arrow keys that move the caret take a while to get to the application.
        // What is typed until then waits: it would be on the other side.
        struct Slow : Host {
            void commitAround(const std::string &left, const std::string &right) override {
                Host::commitAround(left, right);
                underway = true;
            }
            void moveRight() override {
                Host::moveRight();
                underway = true;
            }
        } host;
        FakeBackend backend;
        aster::Session session(backend, host, config);
        std::string states;
        auto note = [&] {
            states += host.committed + "|" + host.after + "|" + host.view.preeditText() + " ";
        };
        auto arrive = [&] {
            host.underway = false;
            session.keyArrived();
            note();
        };
        typeKeys(session, "ka");
        session.processKey(Key::special(S::Space));
        session.processKey(Key::special(S::Return));
        typeKeys(session, "[a");
        auto result = resultFor(backend.submitted.back(), {"可"});
        session.onResult(result);
        note();
        arrive();
        expect("bracket-ahead", states, "可「|」| 可「|」|あ ");
        states.clear();
        session.processKey(Key::special(S::Return));
        typeKeys(session, "]i");
        note();
        arrive();
        expect("bracket-over-ahead", states, "可「あ」|| 可「あ」||い ");
        states.clear();
        typeKeys(session, "]"); // (more than one at once)
        session.processKey(Key::special(S::Return));
        typeKeys(session, "[u]");
        note();
        arrive();
        session.processKey(Key::special(S::Return));
        typeKeys(session, "e");
        note();
        arrive();
        expect("bracket-together-ahead", states,
               "可「あ」い」「|」| 可「あ」い」「|」|う」 可「あ」い」「う」|| 可「あ」い」「う」||え ");
        // A key that commits what goes over one, and types something itself.
        auto convert = [&](const std::string &keys, const std::string &text) {
            session.processKey(Key::special(S::Escape));
            host.committed = "「";
            host.after = "」";
            typeKeys(session, keys);
            session.processKey(Key::special(S::Space));
            auto answer = resultFor(backend.submitted.back(), {text});
            session.onResult(answer);
            states.clear();
        };
        convert("a]", "亜」");
        typeKeys(session, "i");
        note();
        arrive();
        expect("bracket-over-by-letter", states, "「亜」|| 「亜」||い ");
        convert("a]", "亜」");
        typeKeys(session, "[u");
        note();
        arrive();
        arrive();
        expect("bracket-over-by-bracket", states, "「亜」|| 「亜」「|」| 「亜」「|」|う ");
    }
    {
        // It may tell of them late: what is typed ahead does not need that. What is
        // typed later goes by what it tells.
        struct Late : Host {
            bool telling = false;
            bool moves = true;
            bool movesCaret() const override { return moves; }
            std::string textAfterCaret() override { return telling ? after : ""; }
        } host;
        FakeBackend backend;
        aster::Session session(backend, host, config);
        auto ahead = [&](const std::string &keys) {
            typeKeys(session, "ka");
            session.processKey(Key::special(S::Space));
            for (const char c : "$" + keys) {
                session.processKey(c == '$' ? Key::special(S::Return) : Key::character(c));
            }
            auto result = resultFor(backend.submitted.back(), {"可"});
            host.committed.clear();
            host.after.clear();
            session.onResult(result);
            const std::string all = host.committed + "|" + host.after + "|" + host.view.preeditText();
            session.reset();
            return all;
        };
        expect("bracket-ahead-untold", ahead("[a$]i"), "可「あ」||い");
        expect("bracket-ahead-untold-together", ahead("[(a)]$"), "可「(あ)」||");
        expect("bracket-ahead-untold-return", ahead("[a$$]"), "可「あ|」|」"); // (it moved)
        typeKeys(session, "[");
        session.processKey(Key::character('a'));
        session.processKey(Key::special(S::Return));
        host.committed.clear();
        typeKeys(session, "]");
        expect("bracket-untold", host.committed + "|" + host.view.preeditText(), "|」");
        session.reset();
        // Where the caret cannot be moved there is nothing to be put right of it.
        host.telling = true;
        host.moves = false;
        host.after = "」";
        host.committed.clear();
        typeKeys(session, "[a]");
        session.processKey(Key::special(S::Return));
        expect("bracket-no-caret", host.committed + "|" + host.after, "「あ」|」");
    }
    {
        // Taken back, and converted again, with another one around it.
        struct Around : Host {
            std::string selected;
            std::string textAfterCaret() override { return after; }
            std::string selectedText() override { return selected; }
            void deleteSelection() override { selected.clear(); }
        };
        FakeBackend backend;
        Around host;
        host.tells = true;
        host.committed = "「「";
        host.after = "」」";
        aster::Session session(backend, host, config);
        typeKeys(session, "a]");
        session.processKey(Key::special(S::Return));
        expect("bracket-around", host.committed + "|" + host.after, "「「あ」|」");
        Key back = Key::special(S::BackSpace);
        back.ctrl = true;
        for (int i = 0; i < 2; ++i) {
            session.processKey(back);
            expect("bracket-around-undo", host.committed + "|" + host.after, "「「|」");
            session.processKey(Key::special(S::Return));
            expect("bracket-around-again", host.committed + "|" + host.after, "「「あ」|」");
        }
        host.committed = "「「";
        host.selected = "亜」";
        session.processKey(Key::special(S::Henkan));
        auto reading = resultFor(backend.submitted.back(), {"あ」"});
        session.onResult(reading);
        auto converted = resultFor(backend.submitted.back(), {"亜」"});
        session.onResult(converted);
        session.processKey(Key::special(S::Return));
        expect("bracket-reconverted-alone", [&] {
            FakeBackend backend;
            FakeHost host;
            host.tells = true;
            host.selected = "「";
            aster::Session session(backend, host, config);
            session.processKey(Key::special(S::Henkan));
            for (int i = 0; i < 2; ++i) { // how it reads, and the conversion
                auto result = resultFor(backend.submitted.back(), {"「"});
                session.onResult(result);
            }
            session.processKey(Key::special(S::BackSpace));
            return host.committed + "[" + host.view.preeditText() + "]";
        }(), "[「]");
        expect("bracket-around-reconverted", host.committed + "|" + host.after, "「「亜」|」");
        // A part is committed before the rest, which the bracket is in.
        auto answer = [&](const std::string &text) {
            auto result = resultFor(backend.submitted.back(), {text});
            session.onResult(result);
        };
        auto inParts = [&] {
            answer("秋」");
            Key shorter = Key::special(S::Left);
            shorter.shift = true;
            session.processKey(shorter);
            answer("秋");
            session.processKey(Key::special(S::Return));
            answer("」");
            session.processKey(Key::special(S::Return));
            return host.committed + "|" + host.after;
        };
        host.committed = "「「";
        host.after = "」」";
        typeKeys(session, "aki]");
        session.processKey(Key::special(S::Return));
        session.processKey(back);
        session.processKey(Key::special(S::Space));
        expect("bracket-around-parts", inParts(), "「「秋」|」");
        host.committed = "「「";
        host.selected = "空き」";
        session.processKey(Key::special(S::Henkan));
        answer("あき」");
        expect("bracket-around-parts-reconverted", inParts(), "「「秋」|」");
        // More was typed after it.
        host.committed.clear();
        host.after.clear();
        typeKeys(session, "[[a]i");
        session.processKey(Key::special(S::Return));
        for (int i = 0; i < 2; ++i) {
            expect("bracket-around-text", host.committed + "|" + host.after, "「「あ」い|」");
            session.processKey(back);
            expect("bracket-around-text-undo", host.committed + "|" + host.after, "「「|」");
            session.processKey(Key::special(S::Return));
        }
        // What was there before is the user's.
        host.committed = "(";
        host.after = ")う";
        typeKeys(session, "a)i");
        session.processKey(Key::special(S::Return));
        expect("bracket-not-ours", host.committed + "|" + host.after, "(あ)い|)う");
    }
    expect("bracket-two-keys", type("z["), "『|』|");
    expect("bracket-two-keys-over", type("z[z]"), "『』||");
    expect("bracket-composing", type("a["), "||あ「");
    expect("bracket-secret", type("[", true), "||「");
    {
        // A formula that starts with one takes it back, once it is a formula.
        struct Around : Host {
            std::optional<std::string> surroundingText() override {
                return tells ? std::optional<std::string>(committed) : std::nullopt;
            }
            std::string textAfterCaret() override { return tells ? after : ""; }
            void deleteAround(const std::string &left, const std::string &right) override {
                expect("bracket-formula-hidden", view.preeditText(), "");
                deleteBeforeCaret(left);
                after.erase(0, right.size());
            }
        };
        auto calc = [&](const std::string &keys, bool tells, const std::string &before = "") {
            FakeBackend backend;
            Around host;
            host.tells = tells;
            host.committed = before;
            aster::Session session(backend, host, config);
            typeKeys(session, keys);
            const std::string typed =
                host.committed + "|" + host.after + "|" + host.view.preeditText();
            session.processKey(Key::special(S::Henkan));
            const auto &request = backend.submitted.back();
            auto result = resultFor(request, {aster::toU8(request.kana)});
            session.onResult(result);
            session.processKey(Key::special(S::Henkan));
            session.processKey(Key::special(S::Return));
            return typed + " " + host.committed + "|" + host.after;
        };
        expect("bracket-formula", calc("(1+2)/4=", true), "||(1+2)・4= 0.75|");
        expect("bracket-formula-after", calc("(1+2)*2=", true, "あ("), "あ(||(1+2)*2= あ(6|");
        expect("bracket-formula-two", calc("((1+2)*3)/2=", true), "||((1+2)*3)・2= 4.5|");
        expect("bracket-formula-within", calc("(1+2=", true), "(|)|1+2= (3|)");
        expect("bracket-formula-untold", calc("(1+2)/4=", false), "(|)|1+2)・4= (0.75|)");
        expect("bracket-no-formula", calc("(a)=", true).substr(0, 9), "(|)|あ)=");
    }
    // With thumb-shift keys: 「 is 4 with the left one, before or after it.
    for (const bool before : {true, false}) {
        config.thumbShift = true;
        FakeBackend backend;
        Host host;
        aster::Session session(backend, host, config);
        Key thumb = Key::special(S::Muhenkan), four = Key::character('4');
        thumb.code = 94;
        four.code = 5;
        thumb.time = before ? 1000 : 1030;
        four.time = before ? 1030 : 1000;
        session.processKey(before ? thumb : four);
        session.processKey(before ? four : thumb);
        // Another key nearer to the thumb key does not take it back.
        Key a = Key::character('s');
        a.code = 31;
        a.time = before ? 1200 : 1035;
        session.releaseKey(thumb);
        session.processKey(a);
        expect(before ? "bracket-thumb-before" : "bracket-thumb-after",
               host.committed + "|" + host.after + "|" + host.view.preeditText(), "「|」|し");
        config.thumbShift = false;
    }
    config.autoCloseBrackets = false;
    expect("bracket-off", type("["), "||「");
}

void alnumTests() {
    using aster::Key;
    using S = aster::Key::Sym;
    using W = aster::SessionConfig::AlnumWidth;
    Key ctrlBackSpace = Key::special(S::BackSpace);
    ctrlBackSpace.ctrl = true;
    // Converts the keys; what is shown, and what Enter commits.
    auto convert = [&](W width, bool space, const std::string &keys,
                      std::vector<std::string> candidates, const std::string &before = "",
                      bool secret = false) {
        aster::SessionConfig config;
        config.enablePrediction = false;
        config.alnumWidth = width;
        config.spaceAroundAlnum = space;
        FakeBackend backend;
        struct Host : FakeHost {
            std::optional<std::string> surroundingText() override { return committed; }
        } host;
        host.tells = true;
        host.committed = before;
        host.isSensitive = secret;
        aster::Session session(backend, host, config);
        typeKeys(session, keys);
        if (candidates.empty()) {
            const std::string typed = host.view.preeditText();
            session.processKey(Key::special(S::Return));
            return typed + "|" + host.committed;
        }
        session.processKey(Key::special(S::Henkan));
        const std::string learned = candidates[0];
        answerNoEnglish(session, backend);
        auto result = resultFor(backend.submitted.back(), std::move(candidates));
        session.onResult(result);
        const std::string converted = host.view.preeditText();
        session.processKey(Key::special(S::Return));
        std::string out = converted + "|" + host.committed;
        if (!secret && (backend.recorded.empty() || backend.recorded[0].second != learned)) {
            out += " learned otherwise";
        }
        session.processKey(ctrlBackSpace);
        if (!secret && host.committed != before) {
            out += " not taken back: " + host.committed;
        }
        return out;
    };
    // Choosing a segment does not change how it looks: 3個 stays, or ３個 where that
    // was chosen, though both are among its candidates.
    for (const bool wide : {false, true}) {
        for (const bool both : {true, false}) {
            const std::string name = std::string(wide ? "wide" : "half") + (both ? "" : " alone");
            const std::string look = wide ? "３個です" : "3個です";
            aster::SessionConfig config;
            config.enablePrediction = false;
            config.alnumWidth = W::Half;
            FakeBackend backend;
            FakeHost host;
            aster::Session session(backend, host, config);
            auto answer = [&](std::vector<std::string> texts, std::vector<std::string> readings = {}) {
                auto result = resultFor(backend.submitted.back(), std::move(texts), std::move(readings));
                session.onResult(result);
            };
            typeKeys(session, "sannkodesu");
            session.processKey(Key::special(S::Space));
            if (wide) {
                answer({"３個です", "3個です", "三個です"});
                session.processKey(Key::special(S::Down));
            } else {
                answer({"３個です", "三個です"});
            }
            expect("alnum-segment-whole " + name, host.view.preeditText(), look);
            session.processKey(Key::special(S::Right));
            answer({"３個", "です"}, {"さんこ", "です"});
            expect("alnum-segment-asked " + name, host.view.preeditText(), look);
            answer(both ? std::vector<std::string>{"３個", "3個", "三個"}
                        : std::vector<std::string>{"３個", "三個"});
            expect("alnum-segment-active " + name, host.view.preeditText(), look);
            session.processKey(Key::special(S::Right));
            answer({"です", "デス"});
            expect("alnum-segment-next " + name, host.view.preeditText(), look);
            session.processKey(Key::special(S::Return));
            expect("alnum-segment-commit " + name, host.committed, look);
            std::string learned;
            for (const auto &[reading, text] : backend.recorded) {
                learned += reading + ":" + text + " ";
            }
            expect("alnum-segment-learned " + name, learned,
                   std::string("さんこです:") + (both && !wide ? "3個です " : "３個です "));
        }
    }
    expect("alnum-keep", convert(W::Keep, false, "a", {"２０２６年のLinux"}),
           "２０２６年のLinux|２０２６年のLinux");
    expect("alnum-half", convert(W::Half, false, "a", {"２０２６年のＬｉｎｕｘ"}),
           "2026年のLinux|2026年のLinux");
    expect("alnum-full", convert(W::Full, false, "a", {"2026年のLinux"}),
           "２０２６年のＬｉｎｕｘ|２０２６年のＬｉｎｕｘ");
    expect("alnum-typed-word", convert(W::Full, false, "Mp3", {}), "Mp3|Mp3");
    expect("alnum-typed-digits", convert(W::Full, false, "12", {}), "１２|１２");
    {
        // Typed in English, with the input method left on; and a translation.
        struct Host : FakeHost {
            std::optional<size_t> englishRank(const std::string &word) override {
                return word == "hello" ? std::optional<size_t>(100) : std::nullopt;
            }
            std::vector<std::pair<std::string, int>>
            lookupTranslations(const std::string &word) override {
                if (word != "赤い") return {};
                return {{"red", 1}};
            }
        } host;
        FakeBackend backend;
        aster::SessionConfig config;
        config.enablePrediction = false;
        config.alnumWidth = W::Full;
        aster::Session session(backend, host, config);
        typeKeys(session, "hello");
        session.processKey(Key::special(S::Space));
        auto result = resultFor(backend.submitted.back(), {"へっぉ"});
        session.onResult(result);
        expect("alnum-english", host.view.preeditText(), "hello");
        session.processKey(Key::special(S::Escape));
        session.processKey(Key::special(S::Escape));
        typeKeys(session, "akai");
        session.processKey(Key::special(S::Space));
        result = resultFor(backend.submitted.back(), {"赤い"});
        session.onResult(result);
        std::string found = "-";
        for (const auto &candidate : host.view.candidates) {
            if (candidate.comment == "英訳") found = candidate.text;
        }
        expect("alnum-translation", found, "red");
    }
    expect("alnum-space", convert(W::Half, true, "a", {"第３回のLinux入門"}),
           "第 3 回の Linux 入門|第 3 回の Linux 入門");
    expect("alnum-space-before", convert(W::Keep, true, "a", {"日本"}, "Linux"),
           "日本|Linux 日本");
    expect("alnum-space-there", convert(W::Keep, true, "a", {"日本"}, "Linux "),
           "日本|Linux 日本");
    expect("alnum-secret", convert(W::Full, true, "a", {"第3回"}, "", true), "第3回|第3回");
}

void kanjiPartsTests() {
    using aster::Key;
    using S = aster::Key::Sym;
    static aster::KanjiParts parts;
    expect("kanji-parts-load",
           parts.load(std::string(ASTER_SOURCE_DIR) + "/data/kanji-parts.tsv") ? "yes" : "", "yes");
    auto first = [](const std::u32string &reading) {
        const auto found = parts.lookup(reading);
        return found.empty() ? std::string() : found[0].text;
    };
    expect("kanji-parts",
           first(U"さんずいあお") + first(U"にんべんてら") + first(U"くさかんむりか") +
               first(U"もんがまえみみ") + first(U"サンズイアオ１１かく"),
           "清侍花聞清");
    expect("kanji-parts-strokes", first(U"さんずいあお12かく"), "");
    expect("kanji-parts-none",
           first(U"さんずい") + first(U"あまだれ") + first(U"しんにゅうしゃ") + first(U"きょうはいい") +
               first(U"11かく") + first(U"あおてら"),
           "");
    struct Host : FakeHost {
        std::vector<aster::KanjiParts::Found> lookupKanjiParts(const std::u32string &r) override {
            return parts.lookup(r);
        }
    };
    for (const bool on : {true, false}) {
        aster::SessionConfig config;
        config.enablePrediction = false;
        config.enableKanjiParts = on;
        FakeBackend backend;
        Host host;
        aster::Session session(backend, host, config);
        typeKeys(session, "sanzuiao");
        session.processKey(Key::special(S::Henkan));
        auto result = resultFor(backend.submitted.back(), {"さんずい青"});
        session.onResult(result);
        expect(on ? "kanji-parts-offered" : "kanji-parts-off",
               candidateTexts(host.view).find("さんずい青,清,") == 0 ? "清" : "", on ? "清" : "");
        if (on) {
            session.processKey(Key::special(S::Down));
            session.processKey(Key::special(S::Return));
            expect("kanji-parts-commit", host.committed, "清");
            expect("kanji-parts-not-learned", std::to_string(backend.recorded.size()), "0");
        }
    }
}

void translationTests() {
    using aster::Key;
    using S = aster::Key::Sym;
    aster::SessionConfig config;
    config.enablePrediction = false;
    for (const bool on : {true, false}) {
        config.enableTranslations = on;
        FakeBackend backend;
        FakeHost host;
        host.translations["橋"] = {{"bridge", 500}};
        host.translations["はし"] = {{"chopsticks", 300}, {"bridge", 900}};
        aster::Session session(backend, host, config);
        typeKeys(session, "hashi");
        session.processKey(Key::special(S::Henkan));
        auto result = resultFor(backend.submitted.back(), {"橋", "箸"});
        session.onResult(result);
        const std::string shown = candidateTexts(host.view);
        expect(on ? "translation" : "translation-off",
               shown.substr(0, shown.find("はし")) +
                   (shown.find("chopsticks,bridge,") != std::string::npos ? "found" : "none"),
               on ? "橋,箸,found" : "橋,箸,none");
    }
    aster::Dictionary data;
    expect("translation-data",
           data.load(std::string(ASTER_SOURCE_DIR) + "/data/translations.tsv") &&
                   !data.lookup("リンゴ", 3).empty()
               ? data.lookup("リンゴ", 3)[0].word
               : "",
           "apple");
}

void romajiCandidateTests() {
    auto all = [](const char32_t *reading) {
        std::string out;
        for (const auto &text : aster::hepburn(reading)) out += (out.empty() ? "" : " ") + text;
        return out;
    };
    expect("hepburn", all(U"とうきょう"), "Tokyo TOKYO Tōkyō");
    expect("hepburn-n", all(U"しんばし"), "Shimbashi SHIMBASHI Shinbashi");
    expect("hepburn-n-vowel", all(U"しんや"), "Shinya SHINYA Shin'ya");
    expect("hepburn-double", all(U"はっちょう"), "Hatcho HATCHO Hacchō");
    expect("hepburn-double-k", all(U"ほっかいどう"), "Hokkaido HOKKAIDO Hokkaidō");
    expect("hepburn-oo", all(U"おおの"), "Ono ONO Ōno");
    expect("hepburn-oo-last", all(U"みそのお"), "Misonoo MISONOO Misonō");
    expect("hepburn-ii", all(U"にいがた"), "Niigata NIIGATA");
    expect("hepburn-ei", all(U"へいせい"), "Heisei HEISEI");
    expect("hepburn-ee", all(U"ねえさん"), "Neesan NEESAN Nēsan");
    expect("hepburn-bar", all(U"ラーメン"), "Ramen RAMEN Rāmen");
    expect("hepburn-bar-i", all(U"ビール"), "Biru BIRU Biiru");
    expect("hepburn-kya", all(U"きゃりあ"), "Kyaria KYARIA");
    expect("hepburn-foreign", all(U"ファイル"), "Fairu FAIRU");
    expect("hepburn-others", all(U"きょう。") + all(U"あっ") + all(U"abc") + all(U"ー") + all(U""), "");
    using aster::Key;
    using S = aster::Key::Sym;
    for (const bool on : {true, false}) {
        aster::SessionConfig config;
        config.enablePrediction = false;
        config.enableRomaji = on;
        config.alnumWidth = aster::SessionConfig::AlnumWidth::Full;
        FakeBackend backend;
        FakeHost host;
        aster::Session session(backend, host, config);
        typeKeys(session, "oono");
        session.processKey(Key::special(S::Henkan));
        auto result = resultFor(backend.submitted.back(), {"大野"});
        session.onResult(result);
        const std::string shown = candidateTexts(host.view);
        expect(on ? "romaji" : "romaji-off",
               shown.find("Ono,ONO,Ōno,") != std::string::npos ? "found" : "none",
               on ? "found" : "none");
    }
}

void furiganaTests() {
    auto split = [](const char32_t *text, const char32_t *reading) {
        std::string out;
        for (const auto &part : aster::splitFurigana(text, reading)) {
            out += aster::toU8(part.text);
            if (!part.reading.empty()) out += "[" + aster::toU8(part.reading) + "]";
        }
        return out;
    };
    expect("furigana-okurigana", split(U"食べる", U"たべる"), "食[た]べる");
    expect("furigana-between", split(U"聞き手", U"ききて"), "聞[き]き手[て]");
    expect("furigana-two", split(U"母の日", U"ははのひ"), "母[はは]の日[ひ]");
    expect("furigana-katakana", split(U"生ビール", U"なまびーる"), "生[なま]ビール");
    expect("furigana-digits", split(U"3月", U"さんがつ"), "3月[さんがつ]");
    expect("furigana-month", split(U"一ヶ月", U"いっかげつ"), "一ヶ月[いっかげつ]");
    expect("furigana-letters", split(U"Linuxの本", U"りなっくすのほん"), "Linuxの本[ほん]");
    expect("furigana-cannot", split(U"食べる", U"くう"), "食べる[くう]");
    expect("furigana-kana", split(U"かな", U"かな"), "かな");

    using aster::Key;
    using S = aster::Key::Sym;
    aster::SessionConfig config;
    config.enablePrediction = false;
    Key add = Key::character('F');
    add.ctrl = add.shift = true;
    FakeBackend backend;
    FakeHost host;
    aster::Session session(backend, host, config);
    auto convert = [&] {
        typeKeys(session, "gakkouniiku");
        session.processKey(Key::special(S::Henkan));
        auto result = resultFor(backend.submitted.back(), {"学校に行く", "学校に逝く"});
        session.onResult(result);
    };
    auto segments = [&] {
        auto result = resultFor(backend.submitted.back(), {"学校に", "行く"});
        result.learned = {"がっこうに", "いく"};
        session.onResult(result);
    };
    convert();
    session.processKey(add);
    expect("furigana-request",
           backend.submitted.back().kind == aster::RequestKind::Segments ? "segments" : "other",
           "segments");
    session.processKey(add); // (waits for the first)
    segments();
    expect("furigana-html", host.view.preeditText(),
           "<ruby>学校<rt>がっこう</rt></ruby>に<ruby>行<rt>い</rt></ruby>く");
    session.processKey(add);
    expect("furigana-aozora", host.view.preeditText(), "｜学校《がっこう》に｜行《い》く");
    session.processKey(add);
    expect("furigana-off", host.view.preeditText(), "学校に行く");
    session.processKey(add);
    segments();
    expect("furigana-paren", host.view.preeditText(), "学校（がっこう）に行（い）く");
    session.processKey(Key::special(S::Down));
    expect("furigana-other", host.view.preeditText(), "学校に逝く");
    session.processKey(Key::special(S::Up));
    session.processKey(Key::special(S::Escape));
    expect("furigana-escape", host.view.preeditText(), "学校に行く");
    session.processKey(add);
    segments();
    host.committed.clear();
    backend.recorded.clear();
    session.processKey(Key::special(S::Return));
    expect("furigana-commit", host.committed, "学校（がっこう）に行（い）く");
    expect("furigana-learned", backend.recorded.empty() ? "" : backend.recorded.back().second,
           "学校に行く");
    // An older server answers with a conversion: the whole has the reading.
    convert();
    session.processKey(add);
    auto old = resultFor(backend.submitted.back(), {"学校に行く"});
    old.kind = aster::RequestKind::Conversion;
    session.onResult(old);
    expect("furigana-old-server", host.view.preeditText(), "学校（がっこう）に行（い）く");
    // Escape while it is asked for.
    session.processKey(add);
    session.processKey(add);
    session.processKey(add);
    session.processKey(add);
    session.processKey(Key::special(S::Escape));
    expect("furigana-cancel",
           host.view.preeditText() + (session.busy() ? " busy" : ""), "学校に行く");
    // Segment by segment.
    session.processKey(Key::special(S::Right));
    segments();
    auto first = resultFor(backend.submitted.back(), {"学校に"});
    session.onResult(first);
    session.processKey(add);
    expect("furigana-segments", host.view.preeditText(), "学校（がっこう）に行（い）く");
    host.committed.clear();
    session.processKey(Key::special(S::Return));
    expect("furigana-segments-commit", host.committed, "学校（がっこう）に行（い）く");
    // Committed before the candidates of the segment are there.
    for (const auto then : {S::Return, S::Right}) {
        convert();
        session.processKey(add);
        segments();
        session.processKey(Key::special(S::Right));
        segments();
        if (then == S::Right) {
            session.processKey(Key::special(S::Right));
        }
        expect("furigana-segments-asking", host.view.preeditText(), "学校（がっこう）に行（い）く");
        host.committed.clear();
        session.processKey(Key::special(S::Return));
        expect("furigana-segments-early", host.committed, "学校（がっこう）に行（い）く");
    }
    // Those of one candidate do not come to the segments of another.
    convert();
    session.processKey(add);
    segments();
    session.processKey(Key::special(S::Down));
    session.processKey(Key::special(S::Right));
    auto other = resultFor(backend.submitted.back(), {"学校に", "逝く"}, {"がっこうに", "いく"});
    session.onResult(other);
    auto active = resultFor(backend.submitted.back(), {"学校に"});
    session.onResult(active);
    expect("furigana-segments-other", host.view.preeditText(), "学校に逝く");
    session.processKey(Key::special(S::Return));
    // A width that was chosen stays, in the segment and once another is selected.
    {
        aster::SessionConfig half = config;
        half.alnumWidth = aster::SessionConfig::AlnumWidth::Half;
        FakeBackend asked;
        FakeHost shown;
        aster::Session widths(asked, shown, half);
        auto answer = [&](std::vector<std::string> texts, std::vector<std::string> readings = {}) {
            auto result = resultFor(asked.submitted.back(), std::move(texts), std::move(readings));
            widths.onResult(result);
        };
        typeKeys(widths, "sannkomiru");
        widths.processKey(Key::special(S::Henkan));
        answer({"3個見る"});
        widths.processKey(Key::special(S::Right));
        answer({"3個", "見る"}, {"さんこ", "みる"});
        answer({"3個", "３個"});
        widths.processKey(add);
        expect("furigana-width", shown.view.preeditText(), "3個（さんこ）見（み）る");
        widths.processKey(Key::special(S::Down));
        expect("furigana-width-chosen", shown.view.preeditText(), "３個（さんこ）見（み）る");
        widths.processKey(Key::special(S::Right));
        answer({"見る"});
        expect("furigana-width-next", shown.view.preeditText(), "３個（さんこ）見（み）る");
        widths.processKey(Key::special(S::Return));
        expect("furigana-width-commit", shown.committed, "３個（さんこ）見（み）る");
    }
}

void userSpaceTests() {
    // A user's word with spaces around it is committed with them.
    using aster::Key;
    for (const bool spaced : {false, true}) {
        aster::SessionConfig config;
        config.enablePrediction = false;
        config.spaceAroundAlnum = spaced;
        FakeBackend backend;
        FakeHost host;
        aster::Session session(backend, host, config);
        for (const char ch : std::string("sama")) {
            session.processKey(Key::character(ch));
        }
        session.processKey(Key::special(Key::Sym::Space));
        auto result = resultFor(backend.submitted.back(), {" 様", "様"});
        session.onResult(result);
        session.processKey(Key::special(Key::Sym::Return));
        expect(std::string("user-space ") + (spaced ? "spaced" : "plain"), "[" + host.committed + "]",
               "[ 様]");
    }
}

void chordTests() {
    using aster::Key;
    using S = aster::Key::Sym;
    expect("chord-ko", aster::chordRomaji("ok"), "ko");
    expect("chord-kyo", aster::chordRomaji("oyk"), "kyo");
    expect("chord-sha", aster::chordRomaji("has"), "sha");
    expect("chord-tsu", aster::chordRomaji("ust"), "tsu");
    expect("chord-chi", aster::chordRomaji("ich"), "chi");
    expect("chord-vowel", aster::chordRomaji("a"), "a");
    expect("chord-n", aster::chordRomaji("n"), "nn");
    expect("chord-small-tsu", aster::chordRomaji("utx"), "xtu");
    expect("chord-consonant", aster::chordRomaji("k"), "k");
    expect("chord-two-vowels", aster::chordRomaji("aki"), "kai");
    // What letters make that went down at these times; / between chords.
    auto read = [](const std::string &letters, std::vector<uint32_t> times,
                   const aster::ChordTable *table = nullptr) {
        std::string out;
        for (const auto &chord : aster::readChord(letters, times, table)) {
            out += (out.empty() ? "" : "/") + chord.romaji;
        }
        return out;
    };
    for (const auto &[letters, times, want] : {
             std::tuple("kan", std::vector<uint32_t>{100, 110, 120}, "kann"),
             std::tuple("nka", std::vector<uint32_t>{100, 140, 150}, "nka"), // n was the first
             std::tuple("nka", std::vector<uint32_t>{100, 110, 120}, "kann"),  // or was it?
             std::tuple("kyou", std::vector<uint32_t>{100, 110, 120, 130}, "kyou"),
             std::tuple("kyuo", std::vector<uint32_t>{100, 110, 120, 130}, "kyou"),
             std::tuple("sie", std::vector<uint32_t>{100, 110, 120}, "sei"),
             std::tuple("sho", std::vector<uint32_t>{100, 110, 120}, "sho"),
             std::tuple("hosu", std::vector<uint32_t>{100, 110, 160, 170}, "ho/su"),
             std::tuple("hosu", std::vector<uint32_t>{100, 105, 110, 115}, "shou"),
             std::tuple("n", std::vector<uint32_t>{100}, "nn"),
             std::tuple("naka", std::vector<uint32_t>{}, "naka")}) {
        expect(std::string("chord-times-") + letters + std::to_string(times.empty() ? 0 : times.back()),
               read(letters, times), want);
    }
    // Letters that go up while others go down: which of them are of one chord.
    auto released = [](const std::string &letters, std::vector<uint32_t> times, char up, uint32_t at) {
        aster::Chord chord;
        for (size_t i = 0; i < letters.size(); ++i) chord.press(letters[i], times[i]);
        std::string out;
        for (const auto &one : chord.release(up, at, nullptr)) out += one.pressed + " ";
        return out + "+" + chord.takeKeys();
    };
    expect("chord-next", released("kata", {100, 110, 210, 215}, 'k', 220), "ka +t"); // (a is still down)
    expect("chord-next-letter", released("gi", {100, 200}, 'g', 220), "g +i");
    expect("chord-slow", released("ka", {100, 160}, 'k', 200), "ka +");
    expect("chord-long-ago", released("gi", {100, 200}, 'g', 300), "gi +");
    {
        // Chords for whole words.
        const auto table = aster::ChordTable::parse(
            "\xEF\xBB\xBF# mine\r\nds\tです\r\nmst  ました\nky\tきょ\nka\tか\nss\tさ\n"
            "kb\tかx\nx\nabcdefghi\tあ\nrsy\tよろしく\n");
        expect("chord-table", table ? std::to_string(table->size()) : "-", "3");
    {
        // The table while it is changed: the other lines stay.
        using Problem = aster::ChordProblem;
        aster::ChordEditor editor("ds\tです\nms\tます\n", "# 説明\r\nds です\r\nms\tまーす\r\nky\tきょ\r\n");
        auto rows = [&] {
            std::string all;
            for (const auto &row : editor.rows()) {
                all += row.keys + "=" + row.kana + std::to_string(static_cast<int>(row.state)) +
                       (row.problem == Problem::None ? " " : "! ");
            }
            return all;
        };
        expect("chord-editor", rows(), "ds=です0 ms=まーす1 ky=きょ2! ");
        std::string problems;
        for (const auto &[keys, kana] : std::vector<std::pair<std::string, std::string>>{
                 {"d", "で"}, {"dd", "で"}, {"d1", "で"}, {"kan", "かん"}, {"zx", "是非"}, {"sd", "そで"}}) {
            problems += std::to_string(static_cast<int>(editor.set(std::nullopt, keys, kana)));
        }
        expect("chord-editor-problems", problems, "111235");
        expect("chord-editor-same", editor.set(1, "sd", "でーす") == Problem::None ? "y" : "n", "y");
        expect("chord-editor-typed", editor.typed("ds") + editor.typed("ky") + editor.typed("zx"), "でーす");
        editor.remove(2);
        editor.set(std::nullopt, "zx", "ぜひ");
        expect("chord-editor-text", editor.text(), "# 説明\r\nsd\tでーす\r\nky\tきょ\r\nzx\tぜひ\r\n");
        {
            // Chords for what is typed often: free ones, of letters of the word.
            const aster::ChordEditor table("", "ds です\nyr よろ\n");
            std::string all;
            for (const auto &one : aster::suggestChords(
                     {{"です", 90}, {"よろしく", 6}, {"よろしく", 4}, {"か", 500}, {"たまに", 2},
                      {"しごと", 5}, {"おつかれさまです", 9}, {"あお", 3}, {"漢字", 50}}, table)) {
                all += one.keys + one.kana + std::to_string(one.saves) + " ";
                expect("chord-suggest " + one.kana,
                       aster::chordProblem(one.keys, one.kana) == aster::ChordProblem::None ? "y" : "n", "y");
            }
            expect("chord-suggest", all, "tkおつかれさまです63 rsよろしく30 sgしごと10 ");
            expect("chord-suggest-few",
                   std::to_string(aster::suggestChords({{"よろしく", 9}, {"しごと", 9}}, table, 1).size()), "1");
        }
        expect("chord-editor-empty", aster::ChordEditor("", "").text(), "");
        // A key in the place of kana.
        problems.clear();
        for (const char *meant : {"{Space}", "{enter}", "{Control+BackSpace}", "{F7}", "{;}", "{a}", "{foo}",
                                  "{}", "{Space", "Space"}) {
            problems += std::to_string(static_cast<int>(aster::chordProblem("fj", meant)));
        }
        expect("chord-key-problems", problems, "0000044443");
        std::string unknown;
        for (const char *name : aster::chordKeyNames()) {
            unknown += aster::chordKey(name) ? "" : name;
        }
        expect("chord-key-names", unknown, "");
        aster::ChordEditor keys("", "fj\t{Space}\n");
        expect("chord-key-editor", keys.typed("jf") + keys.rows()[0].kana, "{Space}{Space}");
    }
    {
        // A chord that stands for a key does what that does, also in the application.
        FakeBackend backend;
        FakeHost host;
        host.tells = true;
        aster::SessionConfig config;
        config.enablePrediction = false;
        config.chordInput = true;
        config.chordTable = aster::ChordTable::parse(
            "ds\tです\nfj\t{Space}\njk\t{Enter}\ndf\t{Control+BackSpace}\nfl\t{Shift+Return}\ndl\t{Left}\n");
        aster::Session session(backend, host, config);
        host.passed = [&](const Key &key) { session.keyPassed(key); };
        uint32_t now = 1000;
        auto chord = [&](const std::string &letters) {
            now += 200;
            for (const char c : letters) {
                Key key = Key::character(c);
                key.time = now += 5;
                session.processKey(key);
            }
            for (const char c : letters) {
                Key key = Key::character(c);
                key.time = now += 60;
                session.releaseKey(key);
            }
        };
        chord("ka");
        chord("fj");
        auto answer = resultFor(backend.submitted.back(), {"蚊", "課"});
        session.onResult(answer);
        expect("chord-key-convert", host.view.preeditText() + std::to_string(host.view.selected), "蚊0");
        chord("jf");
        expect("chord-key-next", host.view.preeditText(), "課");
        chord("kj");
        expect("chord-key-commit", host.committed + std::to_string(host.forwarded.size()), "課0");
        chord("jk");
        expect("chord-key-enter", host.forwarded.empty() ? "-"
                                      : std::to_string(host.forwarded.size()) +
                                            (host.forwarded[0].sym == S::Return ? "Return" : "?"), "1Return");
        // (That was another key: the commit is not taken back any more.)
        chord("df");
        expect("chord-key-no-undo", host.committed + std::to_string(host.forwarded.size()), "課1");
        chord("ka");
        chord("jk");
        chord("df");
        expect("chord-key-undo", host.committed + "|" + host.view.preeditText(), "課|か");
        // With a modifier key it is for Aster alone.
        chord("jk");
        chord("fl");
        expect("chord-key-modifier", std::to_string(host.forwarded.size()), "1");
        // The space of nothing composed, and a key ahead of an answer.
        host.committed.clear();
        chord("fj");
        expect("chord-key-space", host.committed, "　");
        host.committed.clear();
        chord("ka");
        chord("fj");
        chord("jk");
        chord("jk");
        answer = resultFor(backend.submitted.back(), {"蚊"});
        session.onResult(answer);
        expect("chord-key-ahead", host.committed + std::to_string(host.forwarded.size()), "蚊2");
        // The keys one after the other are letters.
        now += 200;
        for (const char c : std::string("fj")) {
            Key key = Key::character(c);
            key.time = now += 100;
            session.processKey(key);
            key.time = now += 20;
            session.releaseKey(key);
        }
        expect("chord-key-apart", host.view.preeditText(), "fj");
    }
        expect("chord-table-unusable", table ? aster::describeChords(*table) : "-",
               "3 組を使えます。使えない組: ky、ka、ss、kb、x、abcdefghi（ローマ字の音と重なるか、"
               "かなにもキーにもできないもの）");
        expect("chord-table-none", aster::ChordTable::parse("# ds です\nky\tきょ\n") ? "y" : "n", "n");
        expect("chord-table-any-order", read("sd", {100, 120}, table.get()) + " " +
                                            read("tsm", {}, table.get()),
               "desu masita");
        // Letters pressed one after the other are none of it.
        expect("chord-table-apart", read("ds", {100, 160}, table.get()), "ds");
        expect("chord-table-after", read("ads", {100, 200, 210}, table.get()), "a/desu");
        const auto standard = aster::ChordTable::load(ASTER_SOURCE_DIR "/data/chords-standard.tsv");
        expect("chord-table-standard", standard ? std::to_string(standard->unusable().size()) : "-",
               "0");
    }
    {
        // The keys as requests have them, and as they were pressed.
        aster::TypedKeys typed("githubnn");
        typed.chorded = true;
        typed.chords = {{4, "ub", "bu", 0}, {6, "nn", "n", 0}};
        typed.chords[0] = {4, "bu", "ub", 90};
        typed.keys = "githbunn";
        typed.complete = 6;
        const auto back = aster::TypedKeys::ofRequest(typed.request());
        expect("chord-request", back.keys + (back.chorded ? "y" : "n") +
                                    (back.chords == typed.chords ? "y" : "n") +
                                    (back.complete == typed.complete ? "y" : "n"),
               "githbunnyyy");
        aster::TypedKeys plain("kyou");
        expect("chord-request-none", aster::toU8(plain.request()), "kyou");
        const aster::PressedKeys pressed(typed.keys, typed.chords);
        expect("chord-pressed", pressed.keys() + " " + pressed.romaji(0, 7) + " " +
                                    pressed.romajiFrom(6) + " " + pressed.romaji(3, 5),
               "githubn githbunn nn hu");
        expect("chord-places", (pressed.romajiAt(5) ? "?" : "-") +
                                   std::to_string(pressed.romajiAt(6).value_or(99)) +
                                   std::to_string(pressed.pressedAt(8).value_or(99)),
               "-67");
    }
    {
        // Slips: a chord cut in two, and one that has a wrong key.
        auto fixes = [](std::vector<std::string> chords, const char32_t *meant) {
            aster::TypedKeys typed;
            typed.chorded = true;
            for (const auto &letters : chords) {
                for (const auto &chord : aster::readChord(letters)) {
                    if (!aster::joinsN(typed.keys, typed.chords, chord.pressed)) {
                        typed.chords.push_back(
                            {typed.keys.size(), chord.romaji, chord.pressed, chord.gap});
                        typed.keys += chord.romaji;
                    }
                }
            }
            for (const auto &fix : aster::typoFixes(typed)) {
                if (fix.reading == meant) return true;
            }
            return false;
        };
        expect("chord-slips", std::string(fixes({"yo", "k", "u", "ha"}, U"きょうは") ? "y" : "n") +
                                  (fixes({"kyo", "u", "hs"}, U"きょうは") ? "y" : "n") +
                                  (fixes({"kyo", "u", "h"}, U"きょうは") ? "y" : "n") +
                                  (fixes({"u", "kyo", "ha"}, U"きょうは") ? "y" : "n") +
                                  (fixes({"kyo", "u", "ha"}, U"きょうは") ? "y" : "n"),
               "yyyyn");
        // N twice: ん, and the N of the next syllable, whose vowel came later or not at all.
        for (const auto &[keys, meant] : {
                 std::pair("ko n n i ti ha", U"こんにちは"), {"kon n i ti ha", U"こんにちは"},
                 {"ko n n hi to", U"こんなひと"}, {"ka n n ji", U"かんにじ"},
                 {"go n n ha n", U"ごねんはん"}, {"i n n ge n", U"にんげん"},
                 // (no ん yet)
                 {"jn ni", U"じんに"}}) {
            std::vector<std::string> typed;
            std::istringstream in(keys);
            for (std::string chord; in >> chord;) typed.push_back(chord);
            expect(std::string("chord-slips-n ") + keys, fixes(typed, meant) ? "y" : "n", "y");
        }
    }

    aster::SessionConfig config;
    config.chordInput = true;
    auto press = [](aster::Session &session, char c) {
        return session.processKey(Key::character(c));
    };
    auto release = [](aster::Session &session, char c) {
        return session.releaseKey(Key::character(c));
    };
    {
        // K and O together, then released: こ.
        FakeBackend backend;
        FakeHost host;
        aster::Session session(backend, host, config);
        press(session, 'o');
        press(session, 'k');
        expect("chord-session-held", host.view.preeditText(), "");
        expect("chord-session-release", release(session, 'k') ? "y" : "n", "y");
        expect("chord-session-ko", host.view.preeditText(), "こ");
        // The other key goes up later: nothing more.
        expect("chord-session-second-release", release(session, 'o') ? "y" : "n", "y");
        expect("chord-session-once", host.view.preeditText(), "こ");
        // Not held: not ours.
        expect("chord-session-not-held", release(session, 'o') ? "y" : "n", "n");
    }
    {
        // Rolling over: K+Y+O goes out when Y comes up; U while K and O are
        // still down is the next chord.
        FakeBackend backend;
        FakeHost host;
        aster::Session session(backend, host, config);
        press(session, 'k');
        press(session, 'y');
        press(session, 'o');
        press(session, 'o'); // the key repeats
        release(session, 'y');
        press(session, 'u');
        release(session, 'k');
        release(session, 'o');
        release(session, 'u');
        expect("chord-session-rollover", host.view.preeditText(), "きょう");
        // Shift went down before the key came up: still the same key.
        press(session, 'h');
        press(session, 'a');
        release(session, 'A');
        release(session, 'H');
        expect("chord-session-shift-release", host.view.preeditText(), "きょうは");
        // Another key ends the chord first, then converts.
        press(session, 'n');
        session.processKey(Key::special(S::Space));
        expect("chord-session-other-key", backend.submitted.empty()
                                              ? std::string("none")
                                              : aster::toU8(backend.submitted.back().kana),
               "きょうはん");
        release(session, 'n');
        expect("chord-session-converting", host.view.preeditText(), "きょうはん");
    }
    {
        // Upper case starts an English word, typed key by key as before.
        FakeBackend backend;
        FakeHost host;
        aster::Session session(backend, host, config);
        session.processKey(Key::character('A', true));
        press(session, 'p');
        press(session, 'p');
        expect("chord-session-english", host.view.preeditText(), "App");
        expect("chord-session-english-release", release(session, 'p') ? "y" : "n", "n");
    }
    // Keys that go down 10 ms apart and up again, and the next ones some time later.
    uint32_t now = 1000;
    auto send = [](aster::Session &session, char c, uint32_t at, bool down) {
        Key key = Key::character(c);
        key.time = at;
        down ? session.processKey(key) : session.releaseKey(key);
    };
    auto chords = [&](aster::Session &session, const std::string &keys) { // "ka i"
        std::istringstream in(keys);
        for (std::string letters; in >> letters; now += 300) {
            for (size_t i = 0; i < letters.size(); ++i) {
                send(session, letters[i], now + static_cast<uint32_t>(i) * 10, true);
            }
            for (const char c : letters) send(session, c, now + 150, false);
        }
    };
    // The letters of an English word, each before the one before it is up.
    auto letters = [&](aster::Session &session, const std::string &word) {
        for (size_t i = 0; i < word.size(); ++i) {
            const auto at = now + static_cast<uint32_t>(i) * 100;
            const bool again = i > 0 && word[i] == word[i - 1]; // (the same key)
            if (again) send(session, word[i], at - 20, false);
            send(session, word[i], at, true);
            if (i > 0 && !again) send(session, word[i - 1], at + 20, false);
        }
        now += static_cast<uint32_t>(word.size()) * 100 + 50;
        send(session, word.back(), now, false);
        now += 200;
    };
    // What the backend is asked: the keys, and the chords among them as they
    // were pressed.
    auto asked = [](const FakeBackend &backend) {
        if (backend.submitted.empty()) return std::string("nothing");
        const auto &request = backend.submitted.back();
        const auto typed = aster::TypedKeys::ofRequest(request.kana);
        std::string out = request.kind == aster::RequestKind::English      ? "English "
                          : request.kind == aster::RequestKind::Correction ? "Correction "
                                                                           : "";
        out += typed.chorded ? typed.keys : aster::toU8(request.kana);
        for (const auto &chord : typed.chords) {
            if (chord.pressed != chord.romaji) {
                out += " " + std::to_string(chord.begin) + chord.romaji + ":" + chord.pressed;
            }
        }
        return out;
    };
    auto answer = [](aster::Session &session, FakeBackend &backend, const std::string &reading,
                     std::vector<std::string> words, std::vector<std::string> written = {}) {
        auto result = resultFor(backend.submitted.back(), words, written.empty() ? words : written);
        result.kana = aster::toU32(reading);
        result.length = result.kana.size();
        session.onResult(result);
    };
    config.enablePrediction = false;
    {
        // A word of English is looked for by the keys as they were pressed.
        FakeBackend backend;
        FakeHost host;
        aster::Session session(backend, host, config);
        chords(session, "kyo u ha");
        letters(session, "github");
        chords(session, "ni");
        session.processKey(Key::special(S::Space));
        expect("chord-english", asked(backend), "English kyouhagithubni");
        answer(session, backend, "きょうはgithubに", {"github"}, {"GitHub"});
        expect("chord-english-converted", asked(backend), "きょうはgithubに");
        session.reset();
        // (Two of its letters went down at once.)
        letters(session, "gith");
        chords(session, "ub ni");
        session.processKey(Key::special(S::Space));
        expect("chord-english-at-once", asked(backend), "English githbuni 4bu:ub");
        session.reset();
        // Nothing to look for in what is Japanese.
        backend.submitted.clear();
        chords(session, "kyo u ha n");
        session.processKey(Key::special(S::Space));
        expect("chord-no-english", asked(backend), "きょうはん");
        session.reset();
    }
    {
        // Slips are put right as they are key by key.
        FakeBackend backend;
        FakeHost host;
        aster::Session session(backend, host, config);
        chords(session, "yo k u ha i i");
        session.processKey(Key::special(S::Space));
        if (backend.submitted.back().kind == aster::RequestKind::English) {
            answer(session, backend, "", {});
        }
        auto result = resultFor(backend.submitted.back(), {"よく廃位"});
        session.onResult(result);
        expect("chord-slip", asked(backend), "Correction yokuhaii");
        result = resultFor(backend.submitted.back(), {"今日はいい"});
        result.kana = U"きょうはいい";
        session.onResult(result);
        expect("chord-slip-second", host.view.candidates.at(1).text, "今日はいい");
    }
    {
        // Within an address the letters go in as they are pressed, and
        // Japanese goes on after it.
        FakeBackend backend;
        FakeHost host;
        aster::Session session(backend, host, config);
        letters(session, "https");
        for (const char c : std::string("://")) session.processKey(Key::character(c));
        letters(session, "a");
        chords(session, "ub");
        expect("chord-address", host.view.preeditText() + " " + asked(backend),
               "https://aub English https://abu 9bu:ub");
        answer(session, backend, "https://aub", {"https://aub"});
        session.processKey(Key::special(S::BackSpace));
        expect("chord-address-less", host.view.preeditText(), "https://au");
        answer(session, backend, "https://au", {"https://au"});
        chords(session, "ow");
        session.processKey(Key::special(S::Space));
        expect("chord-address-asked", asked(backend), "English https://auwo 10wo:ow");
        answer(session, backend, "https://auを", {"https://au"});
        expect("chord-address-converted", asked(backend), "https://auを");
    }
    {
        // F10: the romaji, but the letters as they were pressed for what is no
        // Japanese. BackSpace takes a kana with its chord.
        FakeBackend backend;
        FakeHost host;
        aster::Session session(backend, host, config);
        chords(session, "ow ka");
        session.processKey(Key::special(S::F10));
        expect("chord-f10", host.view.preeditText(), "woka");
        session.processKey(Key::special(S::Escape));
        session.processKey(Key::special(S::BackSpace));
        expect("chord-backspace", host.view.preeditText(), "を");
        session.processKey(Key::special(S::F10));
        expect("chord-backspace-f10", host.view.preeditText(), "wo");
        session.reset();
        letters(session, "gith");
        chords(session, "ub");
        session.processKey(Key::special(S::F10));
        expect("chord-f10-english", host.view.preeditText(), "github");
    }
    {
        // A chord of the table types a word; F10 has its letters.
        aster::SessionConfig words = config;
        words.chordTable = aster::ChordTable::parse("ds\tです\nst\tした\n");
        FakeBackend backend;
        FakeHost host;
        aster::Session session(backend, host, words);
        chords(session, "so u sd");
        expect("chord-word", host.view.preeditText(), "そうです");
        session.processKey(Key::special(S::Return));
        expect("chord-word-committed", host.committed, "そうです");
        // Not where letters go in as they are.
        session.processKey(Key::character('A', true));
        chords(session, "ds");
        expect("chord-word-letters", host.view.preeditText(), "Ads");
        session.reset();
        // Taken back and gone on with.
        host.committed.clear();
        host.tells = true;
        chords(session, "ds");
        session.processKey(Key::special(S::Return));
        Key undo = Key::special(S::BackSpace);
        undo.ctrl = true;
        session.processKey(undo);
        chords(session, "ka");
        expect("chord-word-undone", host.committed + "/" + host.view.preeditText(), "/ですか");
    }
    {
        // N again after a ん that was typed with it is that ん, as nn is key by key: んん
        // takes four.
        struct Typed {
            FakeBackend backend;
            FakeHost host;
            aster::Session session;
            explicit Typed(const aster::SessionConfig &config) : session(backend, host, config) {}
        };
        auto typed = [&](const std::string &keys) { // (<: BackSpace, l: Left, r: Right)
            Typed t(config);
            std::istringstream in(keys);
            for (std::string part; in >> part;) {
                if (part == "<") {
                    t.session.processKey(Key::special(S::BackSpace));
                } else if (part == "l" || part == "r") {
                    t.session.processKey(Key::special(part == "l" ? S::Left : S::Right));
                } else {
                    chords(t.session, part);
                }
            }
            return t.host.view.preeditText();
        };
        for (const auto &[keys, want] : {
                 std::pair("n", "ん"), {"n n", "ん"}, {"n n n", "んん"}, {"n n n n", "んん"},
                 {"kan n", "かん"}, {"kan n n", "かんん"}, {"shan n", "しゃん"},
                 {"ko n n ni ti ha", "こんにちは"}, {"n na", "んな"}, {"n n na", "んな"},
                 {"a n n a", "あんあ"}, {"n a n", "んあん"}, {"kan i n n", "かんいん"},
                 {"ka n < n", "かん"}, {"ka n n <", "か"}, {"ka n n < n n", "かん"},
                 {"n l n", "んん"}, {"n l r n", "んん"},
                 // (within what is typed, too)
                 {"ka i l n n", "かんい"}}) {
            expect(std::string("chord-n-again ") + keys, typed(keys), want);
        }
        {
            // The keys as they were pressed: words of English have them so.
            Typed t(config);
            letters(t.session, "ru");
            chords(t.session, "n n");
            letters(t.session, "ing");
            t.session.processKey(Key::special(S::Space));
            expect("chord-n-english", asked(t.backend), "English runninng 5nn:n");
            answer(t.session, t.backend, "running", {"running"});
            t.session.processKey(Key::special(S::F10));
            expect("chord-n-f10", t.host.view.preeditText(), "running");
            // (A word may begin with the second.)
            Typed u(config);
            chords(u.session, "kan");
            letters(u.session, "news");
            u.session.processKey(Key::special(S::Space));
            expect("chord-n-word", asked(u.backend), "English kannews");
            answer(u.session, u.backend, "かんnews", {"news"});
            expect("chord-n-word-converted", asked(u.backend), "かんnews");
            // BackSpace takes the last key of a word: that is one of the two.
            Typed v(config);
            letters(v.session, "ww");
            chords(v.session, "w . c n n");
            answer(v.session, v.backend, "www.cnn", {"www.cnn"});
            expect("chord-n-token", v.host.view.preeditText() + " " + asked(v.backend),
                   "www.cnn English www.cnn");
            v.session.processKey(Key::special(S::BackSpace));
            expect("chord-n-token-less", asked(v.backend), "English www.cnn 5nn:n");
            auto less = resultFor(v.backend.submitted.back(), {"www.cn"}, {"www.cn"});
            less.kana = U"www.cn";
            less.length = 7; // (of the romaji)
            v.session.onResult(less);
            expect("chord-n-token-shown", v.host.view.preeditText(), "www.cn");
            chords(v.session, "n");
            expect("chord-n-token-again", asked(v.backend), "English www.cnnnn 5nn:n 7nn:n");
        }
        {
            // Not within an address, where they are letters.
            Typed t(config);
            letters(t.session, "https");
            for (const char c : std::string("://")) t.session.processKey(Key::character(c));
            chords(t.session, "c n n n");
            expect("chord-n-address", t.host.view.preeditText(), "https://cnnn");
        }
        {
            // Nor after a word of the table.
            aster::SessionConfig words = config;
            words.chordTable = aster::ChordTable::parse("jz\tじん\njfk\tかん\n");
            Typed t(words);
            chords(t.session, "jz n n");
            expect("chord-n-table", t.host.view.preeditText(), "じんん");
            chords(t.session, "jfk n n"); // (as many letters as kan)
            expect("chord-n-table-letters", t.host.view.preeditText(), "じんんかんん");
        }
        {
            // Taken back, it is another key.
            Typed t(config);
            t.host.tells = true;
            chords(t.session, "ho n");
            t.session.processKey(Key::special(S::Return));
            Key undo = Key::special(S::BackSpace);
            undo.ctrl = true;
            t.session.processKey(undo);
            chords(t.session, "n");
            expect("chord-n-undone", t.host.view.preeditText(), "ほんん");
            chords(t.session, "n");
            expect("chord-n-undone-again", t.host.view.preeditText(), "ほんん");
        }
        {
            // Converted while it is typed: nothing changes on the screen.
            aster::SessionConfig live = config;
            live.liveConversion = true;
            Typed t(live);
            chords(t.session, "ho n");
            auto result = resultFor(t.backend.submitted.back(), {"本"});
            t.session.onResult(result);
            const std::string before = t.host.view.preeditText();
            const size_t asked = t.backend.submitted.size();
            chords(t.session, "n");
            expect("chord-n-live", before + " " + t.host.view.preeditText() + " " +
                                       std::to_string(t.backend.submitted.size() - asked), "本 本 0");
        }
        {
            // Typed ahead of a conversion.
            Typed t(config);
            chords(t.session, "ka");
            t.session.processKey(Key::special(S::Space));
            chords(t.session, "ho n n");
            auto result = resultFor(t.backend.submitted.back(), {"可"});
            t.session.onResult(result);
            expect("chord-n-ahead", t.host.committed + "/" + t.host.view.preeditText(), "可/ほん");
        }
    }
    {
        // Off: keys go in as they are pressed; releases are not ours.
        aster::SessionConfig off;
        FakeBackend backend;
        FakeHost host;
        aster::Session session(backend, host, off);
        press(session, 'k');
        press(session, 'o');
        expect("chord-off", host.view.preeditText(), "こ");
        expect("chord-off-release", release(session, 'k') ? "y" : "n", "n");
    }
}

void liveConversionTests() {
    using aster::Key;
    using S = aster::Key::Sym;
    aster::SessionConfig config;
    config.liveConversion = true;
    auto kindOf = [](const aster::ConversionRequest &r) {
        return r.kind == aster::RequestKind::Prediction ? "prediction" : "conversion";
    };
    {
        FakeBackend backend;
        FakeHost host;
        aster::Session session(backend, host, config);
        typeKeys(session, "kyouha");
        expect("live-request", kindOf(backend.submitted.back()), "conversion");
        expect("live-request-kana", aster::toU8(backend.submitted.back().kana), "きょうは");
        expect("live-before-result", host.view.preeditText(), "きょうは");
        auto result = resultFor(backend.submitted.back(), {"今日は", "京は"});
        session.onResult(result);
        expect("live-shown", host.view.preeditText(), "今日は");
        // The predictions are asked for once the conversion is there.
        expect("live-then-prediction", kindOf(backend.submitted.back()), "prediction");
        // Typed since: kana after the conversion until the next one arrives.
        typeKeys(session, "t");
        expect("live-pending-romaji", host.view.preeditText(), "今日はt");
        typeKeys(session, "e");
        expect("live-typed-since", host.view.preeditText(), "今日はて");
        // Enter waits for the conversion of all that was typed.
        session.processKey(Key::special(S::Return));
        expect("live-enter-waits", host.committed, "");
        result = resultFor(backend.submitted.back(), {"今日は手"});
        session.onResult(result);
        expect("live-enter-commits", host.committed, "今日は手");
        expect("live-enter-learns", backend.recorded.empty() ? std::string("none")
                                                             : backend.recorded.back().first + "=" +
                                                                   backend.recorded.back().second,
               "きょうはて=今日は手");
        expect("live-enter-cleared", host.view.preeditText(), "");
    }
    {
        // Enter when the conversion is there: committed at once.
        FakeBackend backend;
        FakeHost host;
        aster::Session session(backend, host, config);
        typeKeys(session, "kyou");
        auto result = resultFor(backend.submitted.back(), {"今日"});
        session.onResult(result);
        session.processKey(Key::special(S::Return));
        expect("live-enter-ready", host.committed, "今日");
    }
    {
        // F6 makes it hiragana, which Enter then commits.
        FakeBackend backend;
        FakeHost host;
        aster::Session session(backend, host, config);
        typeKeys(session, "kyou");
        auto result = resultFor(backend.submitted.back(), {"今日"});
        session.onResult(result);
        session.processKey(Key::special(S::F6));
        session.processKey(Key::special(S::Return));
        expect("live-hiragana", host.committed, "きょう");
    }
    {
        // Editing inside the composition shows the kana.
        FakeBackend backend;
        FakeHost host;
        aster::Session session(backend, host, config);
        typeKeys(session, "kyou");
        auto result = resultFor(backend.submitted.back(), {"今日"});
        session.onResult(result);
        session.processKey(Key::special(S::Left));
        expect("live-editing-inside", host.view.preeditText(), "きょう");
        // One kana: not converted.
        session.processKey(Key::special(S::Escape));
        typeKeys(session, "ha");
        expect("live-one-kana", host.view.preeditText(), "は");
        expect("live-one-kana-no-request", aster::toU8(backend.submitted.back().kana), "きょう");
    }
    {
        // Space converts as before.
        FakeBackend backend;
        FakeHost host;
        aster::Session session(backend, host, config);
        typeKeys(session, "kyou");
        auto result = resultFor(backend.submitted.back(), {"今日"});
        session.onResult(result);
        session.processKey(Key::special(S::Space));
        result = resultFor(backend.submitted.back(), {"今日", "京"});
        session.onResult(result);
        expect("live-space", candidateTexts(host.view).substr(0, 11), "今日,京,");
    }
    {
        // Off: only predictions while typing.
        aster::SessionConfig off;
        FakeBackend backend;
        FakeHost host;
        aster::Session session(backend, host, off);
        typeKeys(session, "kyouha");
        bool conversion = false;
        for (const auto &r : backend.submitted) {
            conversion = conversion || r.kind == aster::RequestKind::Conversion;
        }
        expect("live-off", conversion ? "conversion" : "none", "none");
        session.processKey(Key::special(S::Return));
        expect("live-off-commit", host.committed, "きょうは");
    }
}

// Thumb-shift input: which thumb key a key goes with.
void thumbShiftTests() {
    using S = aster::Key::Sym;
    using aster::Key;
    FakeBackend backend;
    FakeHost host;
    aster::SessionConfig config;
    config.enablePrediction = false;
    config.thumbShift = true;
    aster::Session session(backend, host, config);
    const std::string letters = "1234567890----qwertyuiop@[--asdfghjkl;----zxcvbnm,./";
    // "aa^" presses a key and releases it; < and > are the thumb keys. A
    // number is the time to wait before the next one.
    auto type = [&, now = uint32_t{1000}](const std::string &keys) mutable {
        for (size_t i = 0; i < keys.size(); ++i) {
            const char c = keys[i];
            if (c == ' ') {
                now += static_cast<uint32_t>(std::stoi(keys.substr(i + 1)));
                i = keys.find_first_not_of("0123456789", i + 1) - 1;
                continue;
            }
            Key key = c == '<' ? Key::special(S::Muhenkan)
                      : c == '>' ? Key::special(config.thumbRight.sym)
                                 : Key::character(c);
            key.code = c == '<' ? 94 : c == '>' ? 92 : static_cast<unsigned>(letters.find(c) + 2);
            key.time = now;
            if (i + 1 < keys.size() && keys[i + 1] == '^') {
                ++i;
                if (session.wantsRelease(key)) session.releaseKey(key);
            } else if (session.wantsKey(key)) {
                session.processKey(key);
            }
        }
    };
    auto typed = [&](const std::string &keys) {
        type(keys + " 500;");
        std::string text = host.view.preeditText();
        session.abandon();
        return text.substr(0, text.size() - std::min<size_t>(text.size(), 3)); // without ん
    };
    expect("thumb-plain", typed("hh^ 50kk^ 50jj^"), "はきと");
    expect("thumb-before", typed("> 20h 50h^>^"), "み");
    expect("thumb-after", typed("h 30> 50h^>^"), "み");
    expect("thumb-cross", typed("h 30< 50h^<^"), "ば");
    expect("thumb-late", typed("h 150> 20h^ 20h 10h^>^"), "はみ");
    expect("thumb-released", typed("h 20h^ 20> 20j 10j^>^"), "はお");
    expect("thumb-nearer-first", typed("h 20> 60j 20h^>^j^"), "みと");
    expect("thumb-nearer-second", typed("h 60> 20j 20h^>^j^"), "はお");
    expect("thumb-held", typed("> 20hh^ 200jj^ 200kk^>^"), "みおの");
    expect("thumb-no-kana", typed("< 10; 10;^<^"), "ん");
    expect("thumb-voiced", typed("ww^ 200[[^ 200hh^ 200> 10[>^"), "がぱ");
    expect("thumb-voiced-again", typed("h 200h^[ 20> 50>^"), "ぱ");
    expect("thumb-digit", typed("11^3 20< 20<^3^"), "1～");

    // Alone, a thumb key does what it does otherwise, when it goes up.
    type("hh^ 200> 20");
    expect("thumb-alone-down", std::to_string(backend.submitted.size()), "0");
    type(">^ 10");
    expect("thumb-alone-up", std::to_string(backend.submitted.size()), "1");
    // Keys typed ahead wait for the conversion; the thumb still joins them.
    type("j 20> 20>^j^");
    auto result = resultFor(backend.submitted.back(), {"歯"});
    session.onResult(result);
    expect("thumb-ahead", host.committed + "," + host.view.preeditText(), "歯,お");
    session.abandon();
    // Return right after 変換 does not overtake it.
    host.committed.clear();
    type("hh^ 200> 20");
    session.processKey(Key::special(S::Return));
    type(">^ 10");
    result = resultFor(backend.submitted.back(), {"葉"});
    session.onResult(result);
    expect("thumb-return", host.committed, "葉");
    session.abandon();
    // A capital letter typed ahead begins an English word, whose letters are no
    // kana; and what follows a word that waits to be committed is.
    {
        Key capital = Key::character('A', true);
        capital.code = 30;
        host.committed.clear();
        type("hh^ 200> 20>^ 200");
        session.processKey(capital);
        type("ss^ 200");
        result = resultFor(backend.submitted.back(), {"葉"});
        session.onResult(result);
        expect("thumb-ahead-english", host.committed + "," + host.view.preeditText(), "葉,As");
        session.abandon();
        aster::SessionConfig live = config;
        live.liveConversion = true;
        FakeBackend other;
        FakeHost app;
        aster::Session waiting(other, app, live);
        auto press = [&](char c, unsigned code, bool shift = false) {
            Key key = Key::character(c, shift);
            key.code = code;
            key.time = 5000 + code * 1000;
            waiting.processKey(key);
            waiting.releaseKey(key);
        };
        press('h', 35);
        press('j', 36);
        press('A', 30, true);
        waiting.processKey(Key::special(S::Return));
        press('h', 35);
        auto converted = resultFor(other.submitted.back(), {"旗A"});
        waiting.onResult(converted);
        expect("thumb-ahead-kana", app.committed + "," + app.view.preeditText(), "旗A,は");
    }

    // Shift goes down before the thumb key goes up: it is up all the same.
    {
        type("> 20hh^ 200");
        Key up = Key::special(S::Henkan);
        up.shift = true;
        up.code = 92;
        expect("thumb-shifted-release", session.releaseKey(up) ? "y" : "n", "y");
        expect("thumb-not-stuck", typed("hh^"), "みは");
    }

    // The focus moved while one was down: its release is never seen.
    type("> 200");
    session.forgetCommit();
    expect("thumb-focus", typed("hh^"), "は");

    // Space as a thumb key, with nothing composed.
    config.thumbRight = {S::Space};
    config.fullWidthSpace = false;
    host.committed.clear();
    type("> 20>^ 10");
    expect("thumb-space", host.committed, " ");
    // Return before it goes up: the space still comes first.
    type("> 20");
    expect("thumb-space-order-wanted", session.wantsKey(Key::special(S::Return)) ? "y" : "n", "y");
    host.committed.clear();
    expect("thumb-space-order", (session.processKey(Key::special(S::Return)) ? "taken" : "passed") +
                                    host.committed, "passed ");
    type(">^ 10");
    expect("thumb-space-once", host.committed, " ");
    expect("thumb-space-key", typed("> 20h 20h^>^"), "み");
    // English words as in romaji input.
    Key upper = Key::character('A', true);
    upper.code = 30;
    session.processKey(upper);
    type("ss^ 200");
    expect("thumb-english", host.view.preeditText(), "As");
}

// Settings of one application's own.
void appSettingTests() {
    const std::string list = "WINWORD.EXE = Punctuation=，．, AlnumWidth=full ,spacearoundalnum = On;"
                             "foot, Visual Studio Code = LiveConversion=true, FullWidthSpace=no,;;"
                             "kitty,foot=EnablePrediction=0,LiveConversion=False;"
                             "x = PredictNext=yes, AutoCloseBrackets=1";
    auto of = [](const std::string &settings, const char *program,
                 aster::SessionConfig config = {}) {
        aster::applyAppSettings(settings, program, config);
        return aster::toU8(std::u32string{config.comma, config.period}) +
               std::to_string(static_cast<int>(config.alnumWidth)) +
               (config.spaceAroundAlnum ? "S" : "-") + (config.autoCloseBrackets ? "B" : "-") +
               (config.fullWidthSpace ? "F" : "-") + (config.liveConversion ? "L" : "-") +
               (config.enablePrediction ? "P" : "-") + (config.predictNext ? "N" : "-");
    };
    expect("app-settings", of(list, "C:\\Office\\winword.exe") + " " + of(list, "foot") + " " +
                               of(list, "Visual Studio Code.exe") + " " + of(list, "x") + " " +
                               of(list, "org.mozilla.firefox") + " " + of(list, ""),
           "，．2S-F-P- 、。0------ 、。0---LP- 、。0-BF-PN 、。0--F-P- 、。0--F-P-");
    // (Those that it does not name stay, also when the value is none.)
    aster::SessionConfig changed;
    changed.alnumWidth = aster::SessionConfig::AlnumWidth::Half;
    changed.comma = U'，';
    changed.predictNext = true;
    expect("app-settings-kept",
           of("a = AlnumWidth=wide, Punctuation=, PredictNext=, LiveConversion=2", "a", changed) +
               " " + of("a = AlnumWidth=keep, Punctuation=、。, PredictNext=off", "a", changed),
           "，。1--F-PN 、。0--F-P-");

    auto unknown = [](const char *settings) {
        std::string all;
        for (const auto &setting : aster::unknownAppSettings(settings)) {
            all += setting + "|";
        }
        return all;
    };
    expect("app-settings-unknown",
           unknown(list.c_str()) + "/" + unknown("") + "/" +
               unknown("a = LiveConvertion=false, PageSize=5 ,AlnumWidth=wide, Punctuation=,.") +
               "/" + unknown("foot LiveConversion; = LiveConversion=false;foot = ;LiveConversion=true"),
           "//LiveConvertion=false|PageSize=5|AlnumWidth=wide|Punctuation=|.|/"
           "foot LiveConversion|LiveConversion=false|true|");
    expect("app-settings-names", aster::appSettingNames(),
           "Punctuation, AlnumWidth, SpaceAroundAlnum, AutoCloseBrackets, FullWidthSpace, "
           "LiveConversion, EnablePrediction, PredictNext");
}

// A consonant typed again and again stays as it is.
void repeatTests() {
    const auto keeping = aster::RomajiTable::standardKeepingRepeats();
    auto read = [&](const char *keys) { return aster::toU8(aster::readingOf(keys, keeping)); };
    std::string all;
    for (const char *keys : {"w", "ww", "www", "wwwww", "sugoiwww", "gakkou", "zassshi", "wwa", "wwwwarota",
                             "wwkusa", "wwwkusa", "wwwnn", "mattya", "kannna", "hannnin", "www.", "aaa",
                             "nnn", "xxtu", "wwwzzz"}) {
        all += read(keys) + " ";
    }
    expect("repeats", all,
           "w ww www wwwww すごいwww がっこう ざssし っわ wwwわろた wwくさ wwwくさ wwwん まっちゃ "
           "かんな はんにん www。 あああ んん っっ wwwzzz ");
    // A table that says in rules what the standard one only follows (one with a
    // rule taken away is written so), and one with other rules for some.
    {
        const std::string path =
            (std::filesystem::temp_directory_path() / "aster-test-repeats.tsv").string();
        auto readWith = [&](const std::string &text) {
            std::ofstream(path, std::ios::binary) << text;
            const auto table = aster::RomajiTable::load(path, true);
            std::string out;
            for (const char *keys : {"wwwww", "sugoiwww", "ww", "gakkou", "zassshi", "kkk", "hannnin"}) {
                out += aster::toU8(aster::readingOf(keys, table)) + " ";
            }
            return out;
        };
        aster::RomajiEditor editor("");
        editor.remove("wi");
        expect("repeats-own-table", readWith(editor.text()),
               "wwwww すごいwww ww がっこう ざssし kkk はんにん ");
        editor.set("kk", {"kk", "きん", ""});
        expect("repeats-own-rule", readWith(editor.text()),
               "wwwww すごいwww ww がきんおう ざssし きんk はんにん ");
        std::filesystem::remove(path);
    }
    // As it is typed, and with the last taken back.
    aster::Composer composer;
    composer.setTable(keeping);
    std::string shown;
    for (const char c : std::string("iwwwa")) {
        composer.insert(c);
        shown += aster::toU8(composer.displayText()) + " ";
    }
    expect("repeats-shown", shown, "い いw いww いwww いwwわ ");
    composer.clear();
    for (const char c : std::string("kkk")) composer.insert(c);
    composer.backspace();
    composer.insert('a');
    expect("repeats-backspace", aster::toU8(composer.kana()), "っか");

    using S = aster::Key::Sym;
    for (const bool keep : {false, true}) {
        aster::SessionConfig config;
        config.keepRepeats = keep;
        FakeBackend backend;
        FakeHost host;
        aster::Session session(backend, host, config);
        auto type = [&](const char *keys) {
            for (const char c : std::string(keys)) {
                session.processKey(aster::Key::character(c));
            }
        };
        type("wwwww");
        session.processKey(aster::Key::special(S::Return));
        expect(keep ? "repeats-commit" : "repeats-off", host.committed, keep ? "wwwww" : "っっっっw");
        // Neither the next keys to the side (eeeee) nor a slip is meant.
        type("wwwww");
        backend.submitted.clear();
        session.processKey(aster::Key::special(S::Space));
        expect(keep ? "repeats-convert" : "repeats-convert-off",
               backend.submitted.empty() ? "" : aster::toU8(backend.submitted.back().kana),
               keep ? "wwwww" : "えええええ");
    }
}

// Emoji by reading (Mozc's, in mozc-extras.tsv) and by shortcodes.
void emojiTests() {
    struct DataHost : FakeHost {
        aster::Extras data;
        std::vector<std::string> platform; // what Fcitx5 would find
        std::vector<aster::Extra> lookupExtras(const std::string &key) override { return data.lookup(key); }
        std::vector<std::pair<std::string, std::string>>
        lookupEmojiStartingWith(const std::string &prefix, size_t limit) override {
            return data.emojiStartingWith(prefix, limit);
        }
        std::vector<std::string> lookupEmoji(const std::vector<std::string> &) override { return platform; }
    };
    using S = aster::Key::Sym;
    using Key = aster::Key;
    aster::Extras extras;
    expect("emoji-data", extras.load(ASTER_SOURCE_DIR "/data/mozc-extras.tsv") ? "y" : "n", "y");
    auto count = [&](const char *reading) {
        int n = 0;
        for (const auto &e : extras.lookup(reading)) n += e.kind == aster::Extra::Kind::Emoji;
        return std::to_string(n);
    };
    expect("emoji-counts", count("ねこ") + " " + count("はーと") + " " + count("ひのとり"), "13 39 1");
    std::string started;
    for (const auto &[reading, emoji] : extras.emojiStartingWith("ねこ", 3)) started += reading + "=" + emoji + ",";
    expect("emoji-starting", started, "ねこ=🐈️,ねこ=🐈‍⬛,ねこ=🐱,");
    expect("emoji-starting-none", std::to_string(extras.emojiStartingWith("ゑゑ", 3).size()), "0");

    for (const bool on : {true, false}) {
        aster::SessionConfig config;
        config.enablePrediction = false;
        config.enableEmoji = on;
        FakeBackend backend;
        DataHost host;
        host.data.load(ASTER_SOURCE_DIR "/data/mozc-extras.tsv");
        host.platform = {"🐾", "😺", "🫎"}; // (😺 is Mozc's too)
        aster::Session session(backend, host, config);
        typeKeys(session, "ha-to");
        session.processKey(Key::special(S::Space));
        auto result = resultFor(backend.submitted.back(), {"ハート", "はーと"});
        session.onResult(result);
        // Every page of them.
        std::vector<std::string> emoji;
        for (int page = 0; page < 20; ++page) {
            for (const auto &c : host.view.candidates) {
                if (c.comment == "絵文字" && std::find(emoji.begin(), emoji.end(), c.text) == emoji.end()) {
                    emoji.push_back(c.text);
                }
            }
            session.processKey(Key::special(S::PageDown));
        }
        const bool platform = std::find(emoji.begin(), emoji.end(), "🫎") != emoji.end();
        expect(on ? "emoji-hearts" : "emoji-off",
               std::to_string(emoji.size()) + (emoji.empty() ? "" : " " + emoji[0]) + (platform ? " +" : ""),
               on ? "40 ♥️" : "0");
        session.processKey(Key::special(S::Escape));
        session.processKey(Key::special(S::Escape));
    }
    {
        // Fewer than 40 of Mozc's: those of the platform after them.
        aster::SessionConfig config;
        config.enablePrediction = false;
        FakeBackend backend;
        DataHost host;
        host.data.load(ASTER_SOURCE_DIR "/data/mozc-extras.tsv");
        host.platform = {"🐾", "😺", "🫎"};
        aster::Session session(backend, host, config);
        typeKeys(session, "neko");
        session.processKey(Key::special(S::Space));
        auto result = resultFor(backend.submitted.back(), {"猫", "ねこ"});
        session.onResult(result);
        std::string emoji;
        for (int page = 0; page < 5; ++page) {
            for (const auto &c : host.view.candidates) {
                if (c.comment == "絵文字" && emoji.find(c.text) == std::string::npos) emoji += c.text + ",";
            }
            session.processKey(Key::special(S::PageDown));
        }
        expect("emoji-cats", emoji, "🐈️,🐈‍⬛,🐱,🐾,😸,😹,😺,😻,😼,😽,😾,😿,🙀,🫎,");
    }
    {
        // Old data without emoji: those of the platform, as before.
        aster::SessionConfig config;
        config.enablePrediction = false;
        FakeBackend backend;
        DataHost host;
        host.platform = {"🐱", "😺"};
        aster::Session session(backend, host, config);
        typeKeys(session, "neko");
        session.processKey(Key::special(S::Space));
        auto result = resultFor(backend.submitted.back(), {"猫"});
        session.onResult(result);
        std::string emoji;
        for (const auto &c : host.view.candidates) {
            if (c.comment == "絵文字") emoji += c.text + ",";
        }
        expect("emoji-old-data", emoji, "🐱,😺,");
    }
    for (const bool azik : {false, true}) {
        // Shortcodes: of Unicode 18.0, with a skin tone, and by a reading.
        aster::SessionConfig config;
        config.enablePrediction = false;
        if (azik) {
            config.romajiTable = aster::RomajiTable::load(ASTER_SOURCE_DIR "/data/romaji-azik.tsv");
        }
        FakeBackend backend;
        DataHost host;
        host.data.load(ASTER_SOURCE_DIR "/data/mozc-extras.tsv");
        host.shortcodes.load(ASTER_SOURCE_DIR "/data/emoji-shortcodes.tsv");
        aster::Session session(backend, host, config);
        auto typed = [&](const char *keys) {
            typeKeys(session, keys);
            const std::string shown = host.view.preeditText();
            session.processKey(Key::special(S::Escape));
            session.processKey(Key::special(S::Escape));
            return shown;
        };
        const std::string tag = azik ? "-azik" : "";
        expect("shortcode-unicode-18" + tag, typed(":pickle:"), "🫝");
        expect("shortcode-skin-tone" + tag,
               typed(":+1::skin-tone-2:") + typed(":v::skin-tone-3:") + typed(":technologist::skin-tone-6:") +
                   typed(":handshake::skin-tone-4:"),
               "👍🏻✌🏼🧑🏿‍💻🤝🏽");
        // Where there is none: the tone as it was (a modifier of its own).
        expect("shortcode-no-tone" + tag, typed(":pickle::skin-tone-2:") + "|" + typed(":skin-tone-2:"),
               "🫝🏻|🏻");
        // A reading (the letters as the romaji table makes them kana).
        expect("shortcode-reading" + tag, typed(":nekoze:"), ":nekoze:");
        expect("shortcode-reading-cat" + tag, typed(":neko:"), "🐈️");
        typeKeys(session, ":neko");
        std::string listed;
        for (const auto &c : host.view.candidates) listed += c.text + c.comment + ",";
        expect("shortcode-reading-list" + tag, listed.substr(0, listed.find(",", listed.find(",", listed.find(",") + 1) + 1) + 1),
               "🐈️:ねこ:,🐈‍⬛:ねこ:,🐱:ねこ:,");
        session.processKey(Key::special(S::Escape));
        session.processKey(Key::special(S::Escape));
        typeKeys(session, ":nekoz");
        expect("shortcode-reading-partial" + tag, host.view.candidates.empty() ? "" : host.view.candidates[0].comment,
               ":ねこ:");
        session.processKey(Key::special(S::Escape));
        session.processKey(Key::special(S::Escape));
        // In AZIK ":" after kana (or keys making one) is ー.
        expect("shortcode-colon-kana" + tag, typed("ra:") + "|" + typed("k:"), azik ? "らー|kー" : "ら:|k:");
        // English first: :sushi: is the code, not the reading すし.
        expect("shortcode-english-first" + tag, typed(":sushi:") + typed(":xyz:"), "🍣:xyz:");
    }
}

// A table while it is changed in a settings window.
void romajiEditorTests() {
    using aster::RomajiEditor;
    using R = RomajiEditor::Result;
    using S = RomajiEditor::State;
    std::ifstream in(ASTER_SOURCE_DIR "/data/romaji-azik.tsv", std::ios::binary);
    const std::string azik((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    auto result = [](R r) { return std::to_string(static_cast<int>(r)); };
    auto stateOf = [](const RomajiEditor &editor, const std::string &keys) {
        for (const auto &row : editor.rows()) {
            if (row.rule.keys == keys) {
                return std::string(row.state == S::Same      ? "same "
                                   : row.state == S::Changed ? "changed "
                                   : row.state == S::Added   ? "added "
                                                             : "removed ") +
                       row.rule.kana + "/" + row.rule.next;
            }
        }
        return std::string("none");
    };
    RomajiEditor editor(azik);
    expect("edit-same", editor.changed() ? "y" : "n", "n");
    expect("edit-typed", editor.typed("kyouhakannnipan"), "きょうはかんにぱん");
    expect("edit-implicit", stateOf(editor, "tt") + stateOf(editor, "n"), "same っ/tsame ん/");
    // Only what was changed is written.
    expect("edit-set", result(editor.set("", {"kq", "かい", ""})) +
                           result(editor.set("la", {"la", "ら", ""})) +
                           result(editor.set("", {"zv", "ヴ", ""})), "000");
    expect("edit-states", stateOf(editor, "kq") + stateOf(editor, "la"), "added かい/changed ら/");
    const std::string some = "# base: standard\nkq\tかい\nla\tら\nzv\tゔ\n";
    expect("edit-text", editor.text(), some);
    expect("edit-typed-changed", editor.typed("KQ la kka"), "かいらっか");
    // What cannot be.
    expect("edit-refused",
           result(editor.set("", {"ka", "か", ""})) + result(editor.set("kq", {"ka", "か", ""})) +
               result(editor.set("", {"Q", "か", ""})) + result(editor.set("", {"q q", "か", ""})) +
               result(editor.set("", {"q", "", ""})) + result(editor.set("", {"qq", "か", "qq"})) +
               result(editor.set("", {"", "か", ""})) + result(editor.set("", {"qz", "か\tx", ""})) +
               result(editor.remove("a")) + result(editor.set("a", {"qa1", "あ", ""})),
           "2211111133");
    expect("edit-refused-same", editor.text(), some);
    // Without a rule of the standard table all the others are written, and the
    // table still does the same.
    const std::string removed = result(editor.remove("lye")); // (then: the order is not given)
    expect("edit-remove", removed + stateOf(editor, "lye"), "0removed ぇ/");
    const std::string whole = editor.text();
    expect("edit-whole-table", aster::RomajiTable::parse(whole)->standsAlone() ? "y" : "n", "y");
    RomajiEditor again(azik);
    int skipped = -1;
    const std::string opened = again.open(whole, &skipped) ? "y" : "n";
    expect("edit-open", opened + std::to_string(skipped), "y0");
    expect("edit-open-states", stateOf(again, "lye") + stateOf(again, "kq") + stateOf(again, "ka"),
           "removed ぇ/added かい/same か/");
    expect("edit-open-same", again.text() == whole ? "y" : "n", "y");
    {
        RomajiEditor without;
        without.remove("lye"); // (there is no y below)
        const RomajiEditor standard;
        std::mt19937 random(7);
        int different = 0;
        for (int i = 0; i < 1000; ++i) {
            std::string keys;
            for (int n = 0; n < 8; ++n) {
                keys += "aiueonnnkkstthpmrwgzdb-.,'xl"[random() % 28];
            }
            different += without.typed(keys) != standard.typed(keys);
        }
        expect("edit-whole-typed", std::to_string(different), "0");
    }
    for (const char *keys : {"lye", "kq", "la", "zv"}) {
        again.restore(keys);
    }
    expect("edit-restored", again.changed() ? "y" : "n", "n");
    // Renamed.
    const std::string renamed = result(again.set("lye", {"lyq", "ぇ", ""}));
    expect("edit-rename", renamed + stateOf(again, "lye") +
                              stateOf(again, "lyq"), "0removed ぇ/added ぇ/");
    // All the vowels changed: still with the rest of the standard table.
    again.start(RomajiEditor::Base::Standard);
    for (const char *vowel : {"a", "i", "u", "e", "o"}) {
        again.set(vowel, {vowel, "ん", ""});
    }
    expect("edit-vowels", again.typed("akatta"), "んかった");
    expect("edit-vowels-open", again.open(again.text()) ? "y" : "n", "y");
    expect("edit-vowels-again", again.typed("akatta"), "んかった");
    // A consonant with a rule of its own: doubled only where the list says so.
    again.start(RomajiEditor::Base::Standard);
    again.set("", {"q", "ん", ""});
    const std::string both = again.text();
    expect("edit-single", both + again.typed("qqka"), "# base: standard\nq\tん\nqq\tっ\tq\nっんか");
    again.open("q\tん\n");
    const std::string listed = stateOf(again, "qq") + again.typed("qqka");
    again.set("", {"kq", "かい", ""});
    expect("edit-single-open", listed + again.text(),
           "removed っ/qんんか# base: standard\nkq\tかい\nq\tん\n");
    again.remove("lye");
    expect("edit-single-whole", again.typed("qqka"), "んんか");
    // With a symbol after it, as in a text field.
    again.start(RomajiEditor::Base::Standard);
    again.set("", {"tta", "った", ""});
    expect("edit-typed-symbol", again.typed("tt;ka"),
           aster::toU8(aster::readingOf("tt;ka", aster::RomajiTable::parse(again.text()))));
    expect("edit-typed-symbol-kana", again.typed("tt;ka"), "tt;か");
    // AZIK, and a table from elsewhere.
    expect("edit-azik", again.start(RomajiEditor::Base::Azik) ? "y" : "n", "y");
    again.set("kz", {"kz", "かず", ""});
    const std::string changedAzik = again.text();
    again.start(RomajiEditor::Base::Standard);
    again.open(changedAzik);
    expect("edit-azik-again", stateOf(again, "kz") + (again.base() == RomajiEditor::Base::Azik ? "y" : "n") +
                                  again.typed("kzkp"), "changed かず/yかずこう");
    const std::string elsewhere =
        again.open("a\tあ\r\ni\tい\r\nu\tう\r\ne\tえ\r\no\tお\r\nKA\tか\r\n", &skipped) ? "y" : "n";
    expect("edit-elsewhere",
           elsewhere + std::to_string(skipped) + std::to_string(again.rows().size()) + (again.changed() ? "y" : "n") +
               stateOf(again, "a") + again.text(),
           "y15ysame あ/a\tあ\ne\tえ\ni\tい\no\tお\nu\tう\n");
    const std::string notOne = again.open("きょう\t今日\n") ? "y" : "n";
    expect("edit-not-one", notOne + std::to_string(again.rows().size()),
           "n5");
    expect("edit-no-azik", RomajiEditor().start(RomajiEditor::Base::Azik) ? "y" : "n", "n");
}

// Other romaji tables: additions to the standard one, and whole ones.
void romajiTableTests() {
    auto type = [](const std::shared_ptr<const aster::RomajiTable> &table, const std::string &keys) {
        aster::Composer c;
        c.setTable(table);
        for (char ch : keys) c.insert(ch);
        return aster::toU8(c.kana());
    };
    const auto added = aster::RomajiTable::parse("\xEF\xBB\xBF# a comment\r\n"
                                                 "kq\tかい\r\nvu\tヴ\r\nwtt\tっ\twt\r\n");
    expect("table-added", type(added, "kqsha"), "かいしゃ");
    expect("table-added-implicit", type(added, "kakkonnkan"), "かっこんかん");
    expect("table-vu", type(added, "vu"), "ゔ");
    expect("table-next", type(added, "wtt"), "っwt");
    // Nothing to read, rules that cannot be, and rules that would not end.
    expect("table-empty", aster::RomajiTable::parse("# nothing\n") ? "y" : "n", "n");
    expect("table-endless", aster::RomajiTable::parse("a\tあ\ta\n") ? "y" : "n", "n");
    expect("table-not-utf8", aster::RomajiTable::parse("a\t\x82\xA0\n") ? "y" : "n", "n");
    expect("table-missing", aster::RomajiTable::load("/nonexistent") ? "y" : "n", "n");

    // A whole table (Mozc's format): only its own rules.
    const auto whole = aster::RomajiTable::parse(
        "a\tあ\ni\tい\nu\tう\ne\tえ\no\tお\nka\tか\nkk\tっ\tk\nn\tん\nna\tな\nsh\tすう\n");
    expect("table-whole", type(whole, "kakkasha"), "かっかすうあ");
    expect("table-whole-n", type(whole, "nkana"), "んかな");
    expect("table-whole-n-end", type(whole, "kan"), "かん");
    expect("table-whole-no-implicit", type(whole, "ssha"), "sすうあ");

    const auto azik =
        aster::RomajiTable::load(std::string(ASTER_SOURCE_DIR) + "/data/romaji-azik.tsv");
    expect("azik-load", azik ? "y" : "n", "y");
    if (!azik) {
        return;
    }
    expect("azik-sentence", type(azik, "nihlgonyhryoku"), "にほんごにゅうりょく");
    expect("azik-hatsuon", type(azik, "kzjiheqkz"), "かんじへんかん");
    expect("azik-vowels", type(azik, "kpkpsw"), "こうこうせい");
    expect("azik-special", type(azik, "srmsds"), "するますです");
    expect("azik-sokuon", type(azik, "ga;kp"), "がっこう");
    expect("azik-double", type(azik, "agga"), "あっが");
    expect("azik-colon", type(azik, "ra:men"), "らーめん");
    expect("azik-wait", type(azik, "lwa"), "ゎ");

    // Which one it is: both ends read the same keys by it.
    {
        const auto same = aster::RomajiTable::parse("wtt\tっ\twt\nvu\tヴ\nkq\tかい\n");
        const auto other = aster::RomajiTable::parse("wtt\tっ\twt\nvu\tヴ\nkq\tかう\n");
        auto id = [](const std::shared_ptr<const aster::RomajiTable> &table) { return table->id(); };
        expect("table-id", std::string(id(same) == id(added) ? "y" : "n") + (id(other) == id(added) ? "y" : "n") +
                               (id(whole) == id(azik) ? "y" : "n") + std::to_string(aster::RomajiTable::standard().id()),
               "ynn0");
        aster::TypedKeys keys = "kqma";
        keys.tableId = id(added);
        keys.complete = 2;
        keys.chorded = true;
        keys.chords = {{2, "ma", "am", 12}};
        const auto back = aster::TypedKeys::ofRequest(keys.request());
        expect("table-request", back.keys + std::to_string(back.complete.value_or(9)) +
                                    (back.tableId == keys.tableId ? "y" : "n") +
                                    (back.chords == keys.chords ? "y" : "n"), "kqma2yy");
        keys.tableId = 0;
        expect("table-request-standard", keys.request().front() == U'k' ? "y" : "n", "y");
    }
    {
        // What was meant, with the table and without it.
        const auto dir = std::filesystem::temp_directory_path() / "aster-test-table";
        std::filesystem::create_directories(dir);
        std::ofstream(dir / "dictionary.tsv", std::ios::binary)
            << "かいぎ\t会議\t3000\t1\t1\nかいぎしつ\t会議室\t3000\t1\t1\n";
        std::ofstream(dir / "mozc-connection.txt", std::ios::binary) << "2\n0\n0\n0\n500\n";
        std::ofstream(dir / "mozc-pos.txt", std::ios::binary)
            << "0 BOS/EOS,*,*,*,*,*,*\n1 名詞,一般,*,*,*,*,*\n1 記号,一般,*,*,*,*,*\n";
        std::mutex mutex;
        std::condition_variable arrived;
        std::optional<aster::ConversionResult> answer;
        std::optional<aster::LocalBackend> backend; // (it has the files open)
        backend.emplace(
            [&](aster::ConversionResult r) {
                std::lock_guard lock(mutex);
                answer = std::move(r);
                arrived.notify_all();
            },
            [](const std::string &) {});
        aster::ZenzOptions options;
        options.dictionaryPath = aster::toU8Path(dir / "dictionary.tsv");
        backend->setOptions(options);
        uint64_t number = 0;
        auto meant = [&](const std::shared_ptr<const aster::RomajiTable> &typed) {
            aster::TypedKeys keys = "kqgisiut"; // (kqgisitu)
            keys.tableId = typed ? typed->id() : 0;
            aster::ConversionRequest request;
            request.id = ++number;
            request.kind = aster::RequestKind::Correction;
            request.kana = keys.request();
            request.length = request.kana.size();
            std::unique_lock lock(mutex);
            answer.reset();
            lock.unlock();
            backend->submit(std::move(request));
            lock.lock();
            arrived.wait_for(lock, std::chrono::seconds(10), [&] { return answer.has_value(); });
            return !answer ? std::string("late") : answer->candidates.empty() ? "-" : answer->candidates[0];
        };
        expect("table-unknown", meant(added), "-");
        backend->setRomajiTable(added);
        expect("table-meant", meant(added), "会議室");
        expect("table-another", meant(whole) + meant(nullptr), "--");
        backend.reset();
        std::filesystem::remove_all(dir);
    }

    using aster::Key;
    using S = Key::Sym;
    {
        // English words with a table that goes on from the standard one.
        aster::SessionConfig config;
        config.romajiTable = added;
        config.enablePrediction = false;
        FakeBackend backend;
        FakeHost host;
        aster::Session session(backend, host, config);
        for (char ch : std::string("kqsyagithub")) session.processKey(Key::character(ch));
        session.processKey(Key::special(S::Space));
        const auto asked = backend.submitted.back();
        const auto keys = aster::TypedKeys::ofRequest(asked.kana);
        expect("table-english", std::to_string(static_cast<int>(asked.kind)) + keys.keys +
                                    (keys.tableId == added->id() ? "y" : "n"),
               std::to_string(static_cast<int>(aster::RequestKind::English)) + "kqsyagithuby");
        // A server before 0.31 read all of it by the standard table.
        auto old = resultFor(asked, {"github"}, {"GitHub"});
        old.kana = U"\u00EE\u0080\u0089kqsyagithub";
        session.onResult(old);
        expect("table-english-old-server",
               std::to_string(static_cast<int>(backend.submitted.back().kind)) +
                   aster::toU8(backend.submitted.back().kana), "0かいしゃぎてゅb");
        session.processKey(Key::special(S::Escape));
        session.processKey(Key::special(S::Escape));
        for (char ch : std::string("kqsyagithub")) session.processKey(Key::character(ch));
        session.processKey(Key::special(S::Space));
        auto found = resultFor(backend.submitted.back(), {"github"}, {"GitHub"});
        found.kana = U"かいしゃgithub";
        found.length = keys.keys.size();
        session.onResult(found);
        expect("table-english-found", aster::toU8(backend.submitted.back().kana), "かいしゃgithub");
        // AZIK reads most of them as kana: there only what is no word is told from it.
        config.romajiTable = azik;
        aster::Session other(backend, host, config);
        for (char ch : std::string("kqxagithub")) other.processKey(Key::character(ch));
        other.processKey(Key::special(S::Space));
        expect("table-azik-english", std::to_string(static_cast<int>(backend.submitted.back().kind)), "0");
        other.processKey(Key::special(S::Escape));
        other.processKey(Key::special(S::Escape));
        for (char ch : std::string("main.cppwohiraku")) other.processKey(Key::character(ch));
        other.processKey(Key::special(S::Space));
        expect("table-azik-token", std::to_string(static_cast<int>(backend.submitted.back().kind)) +
                                       aster::toU8(backend.submitted.back().kana).substr(12),
               std::to_string(static_cast<int>(aster::RequestKind::English)) + "main.cppwohiraku");
    }
    {
        // Chords make the syllables of the standard table.
        aster::SessionConfig config;
        config.enablePrediction = false;
        config.chordInput = true;
        for (const auto &[table, want] : {std::pair(added, "か"), std::pair(azik, "あk")}) {
            config.romajiTable = table;
            FakeBackend backend;
            FakeHost host;
            aster::Session session(backend, host, config);
            session.processKey(Key::character('a'));
            session.processKey(Key::character('k'));
            session.releaseKey(Key::character('a'));
            expect(std::string("table-chord-") + want, host.view.preeditText(), want);
        }
    }
    aster::SessionConfig config;
    config.romajiTable = azik;
    config.chordInput = true; // (AZIK has no chords)
    FakeBackend backend;
    FakeHost host;
    aster::Session session(backend, host, config);
    for (char ch : std::string("ra:mq")) session.processKey(Key::character(ch));
    expect("azik-session", host.view.preeditText(), "らーまい");
    // The correction of shifted hands is for tables like the standard one.
    session.processKey(Key::special(S::Escape));
    for (char ch : std::string("lupijs")) session.processKey(Key::character(ch));
    const std::string typed = host.view.preeditText();
    session.processKey(Key::special(S::Space));
    expect("azik-no-key-shift", backend.submitted.empty()
                                    ? "" : aster::toU8(backend.submitted.back().kana), typed);
}

void kanaInputTests() {
    using aster::Key;
    using S = Key::Sym;
    aster::SessionConfig config;
    config.kanaInput = true;
    FakeBackend backend;
    FakeHost host;
    aster::Session session(backend, host, config);
    auto press = [&](unsigned code, char ch, bool shift = false) {
        Key key = Key::character(ch, shift);
        key.code = code;
        if (ch == 0) {
            key.sym = S::Other;
        }
        return session.processKey(key);
    };
    auto escape = [&] { session.processKey(Key::special(S::Escape)); };

    // か゛っこう, with the marks joining the kana before.
    press(20, 't');
    press(26, '@');
    press(44, 'Z', true);
    press(48, 'b');
    press(5, '4');
    expect("kana-type", host.view.preeditText(), "がっこう");
    escape();
    // ろ and ー type the same character; Shift+0 types none.
    press(89, '\\');
    press(124, '\\');
    press(11, 0, true);
    expect("kana-keys", host.view.preeditText(), "ろーを");
    escape();
    expect("kana-first-no-character", press(11, 0, true) ? "y" : "n", "y");
    escape();
    press(33, 'f');
    press(27, '[');
    press(27, '[');
    expect("kana-half-voiced", host.view.preeditText(), "ぱ゜");
    escape();
    // Caps Lock changes the character, not the key; a US layout neither.
    press(30, 'A');
    press(26, '[');
    expect("kana-caps", host.view.preeditText(), "ぢ");
    escape();
    // Without key codes, by the characters of a JIS keyboard.
    for (char ch : std::string("3$\\|")) session.processKey(Key::character(ch));
    expect("kana-characters", host.view.preeditText(), "あぅろー");
    // The keypad types digits.
    press(0x100, '1');
    expect("kana-keypad", host.view.preeditText(), "あぅろー1");
    escape();
    // Not ours: shortcuts, and keys without a character or a kana.
    Key shortcut = Key::character('c');
    shortcut.ctrl = true;
    shortcut.code = 46;
    expect("kana-shortcut", session.wantsKey(shortcut) ? "y" : "n", "n");
    expect("kana-other", press(99, 0) ? "y" : "n", "n");

    // While converting, the digits of the main keys type; the keypad's choose.
    auto convert = [&] {
        press(4, '3');
        session.processKey(Key::special(S::Space));
        aster::ConversionResult result;
        result.id = backend.submitted.back().id;
        result.kana = backend.submitted.back().kana;
        result.length = result.kana.size();
        result.candidates = {"亜", "阿", "吾"};
        result.modelAvailable = true;
        session.onResult(result);
        host.committed.clear();
    };
    convert();
    press(3, '2');
    expect("kana-digit-types", host.committed + "/" + host.view.preeditText(), "亜/ふ");
    escape();
    convert();
    press(0x100, '2');
    expect("kana-keypad-chooses", host.committed + "/" + host.view.preeditText(), "阿/");

    // The layout: every key once, and each mark where it belongs.
    expect("kana-marks", aster::toU8(std::u32string{aster::addVoicedMark(U'う', U'゛'),
                                                    aster::addVoicedMark(U'は', U'゛'),
                                                    aster::addVoicedMark(U'ほ', U'゜')}),
           "ゔばぽ");
    expect("kana-no-mark", aster::addVoicedMark(U'あ', U'゛') || aster::addVoicedMark(U'か', U'゜')
                               ? "y" : "n", "n");
    std::u32string all;
    for (unsigned code = 0; code < 256; ++code) {
        if (const char32_t kana = aster::kanaOfKey(code, false)) {
            expect("kana-layout-once", all.find(kana) == std::u32string::npos ? "y" : "n", "y");
            all += kana;
        }
    }
    expect("kana-layout", std::to_string(all.size()), "48");
}

// What is typed, changed word by word, and one segment of a conversion.
void retypingTests() {
    using aster::Key;
    using aster::RequestKind;
    using S = Key::Sym;
    aster::SessionConfig config;
    config.enablePrediction = false;
    config.enableEmoji = false;
    config.useContext = false;
    config.correctTypos = false;
    FakeBackend backend;
    FakeHost host;
    host.tells = true;
    aster::Session session(backend, host, config);
    auto press = [&](S sym, bool ctrl = false) {
        Key key = Key::special(sym);
        key.ctrl = ctrl;
        session.processKey(key);
    };
    auto type = [&](const std::string &keys) {
        for (const char ch : keys) session.processKey(Key::character(ch));
    };
    auto answer = [&](std::vector<std::string> candidates, std::vector<std::string> learned = {}) {
        auto result = resultFor(backend.submitted.back(), std::move(candidates), std::move(learned));
        session.onResult(result);
    };
    auto preedit = [&] { // with the caret where it is
        std::string out;
        size_t at = 0;
        bool shown = false;
        for (const auto &s : host.view.preedit) {
            std::string text = s.text;
            if (!shown && host.view.cursor <= at + text.size()) {
                text.insert(host.view.cursor - at, "^");
                shown = true;
            }
            at += s.text.size();
            out += s.highlighted ? "[" + text + "]" : text + "|";
        }
        return out + " ";
    };
    auto last = [&] {
        const auto &r = backend.submitted.back();
        std::u32string kana = r.kana;
        std::replace(kana.begin(), kana.end(), aster::kSegmentsSeparator, U'=');
        return std::string(r.kind == RequestKind::Words ? "words " : "") + aster::toU8(kana) + "/" +
               r.condition.leftContext + "/" + r.condition.rightContext + " ";
    };
    auto recorded = [&] {
        std::string out;
        for (const auto &[reading, text] : backend.recorded) out += reading + "=" + text + ";";
        backend.recorded.clear();
        return out;
    };
    const std::vector<std::string> weather = {"きょうは", "いい", "てんき"};

    type("kyouhaiitenki");
    press(S::Left, true);
    expect("word-request", last(), "words きょうはいいてんき// ");
    answer(weather);
    std::string moved = preedit();
    for (const S sym : {S::Left, S::Left, S::Right, S::Right, S::Right}) {
        press(sym, true);
        answer(weather);
        moved += preedit();
    }
    expect("word-move", moved,
           "きょうはいい^てんき| きょうは^いいてんき| ^きょうはいいてんき| きょうは^いいてんき| "
           "きょうはいい^てんき| きょうはいいてんき^| ");
    // (There is nothing to ask at either end.)
    const size_t asked = backend.submitted.size();
    press(S::Right, true);
    press(S::Home);
    press(S::Left, true);
    press(S::BackSpace, true);
    expect("word-ends", std::to_string(backend.submitted.size() - asked) + preedit(),
           "0^きょうはいいてんき| ");
    press(S::Right, true);
    answer(weather);
    press(S::BackSpace, true);
    answer(weather);
    expect("word-delete-within", preedit(), "^いいてんき| ");
    press(S::Escape);

    // What is typed while the words are asked for comes after that.
    type("kyouhaiitenki");
    press(S::BackSpace, true);
    type("ame");
    expect("word-waits", preedit(), "きょうはいいてんき^| ");
    answer(weather);
    expect("word-delete", preedit(), "きょうはいいあめ^| ");
    type("k");
    press(S::BackSpace, true);
    expect("word-letter", last(), "words きょうはいいあめk// ");
    answer({"きょうは", "いい", "あめ", "k"});
    expect("word-letter-deleted", preedit(), "きょうはいいあめ^| ");
    // The keys that are left go on as they were typed.
    type("n");
    press(S::BackSpace, true);
    answer({"きょうは", "いい", "あめ", "ん"});
    type("nitote");
    expect("word-goes-on", preedit(), "きょうはいいあめにとて^| ");
    // A server that does not know them: all of it is one.
    press(S::BackSpace, true);
    auto old = resultFor(backend.submitted.back(), {"今日はいい雨にとて"});
    old.kind = RequestKind::Conversion;
    session.onResult(old);
    expect("word-old-server", preedit() + (session.composing() ? "y" : "n"), " n");
    // Escape waits as any key does, once.
    type("ame");
    press(S::BackSpace, true);
    press(S::Escape);
    expect("word-escape-waits", preedit(), "あめ^| ");
    answer({"あ", "め"});
    expect("word-escape", preedit() + (session.composing() ? "y" : "n"), " n");
    type("ame");
    press(S::BackSpace, true);
    press(S::Escape);
    press(S::Escape);
    expect("word-escape-twice", preedit() + (session.busy() ? "y" : "n"), "あめ^| n");
    press(S::Escape);

    // Those of what is shown, and a word that is shown as it was typed.
    config.liveConversion = true;
    type("kyouha");
    answer({"今日は"});
    type("n");
    press(S::BackSpace, true);
    expect("word-live", last(), "words きょうはん=今日はん// ");
    answer({"きょうは", "ん"});
    expect("word-live-deleted", preedit(), "今日は^| ");
    press(S::Escape);
    type("tesutogithub");
    while (backend.submitted.back().kind == RequestKind::English) {
        auto found = resultFor(backend.submitted.back(), {"github"}, {"GitHub"});
        found.kana = U"てすとgithub";
        found.length = std::string("tesutogithub").size(); // (keys)
        session.onResult(found);
    }
    answer({"テストgithub"});
    expect("word-english", preedit(), "テストgithub^| ");
    press(S::BackSpace, true);
    expect("word-english-deleted", preedit() + (last().starts_with("words") ? "asked" : ""), "てすと^| ");
    press(S::Escape);
    config.liveConversion = false;

    // One segment of a conversion becomes kana again.
    auto begin = [&](size_t at) { // はしをわたるひと
        type("hashiwowataruhito");
        press(S::Space);
        answer({"箸を渡る人"});
        press(S::Right);
        answer({"箸を", "渡る", "人"}, {"はしを", "わたる", "ひと"});
        const std::vector<std::vector<std::string>> each = {{"箸を", "橋を"}, {"渡る", "亘る"}, {"人"}};
        answer(each[0]);
        for (size_t i = 1; i <= at; ++i) {
            press(S::Right);
            answer(each[i]);
        }
    };
    auto leave = [&] {
        host.committed.clear();
        backend.recorded.clear();
        while (session.composing()) press(S::Escape);
    };
    begin(1);
    press(S::BackSpace);
    expect("retype-begin", preedit() + (host.view.aux.starts_with("文節 2/3") ? "y" : host.view.aux),
           "箸を|わたる^|人| y");
    press(S::BackSpace);
    type("su");
    expect("retype-typed", preedit() + std::to_string(host.view.candidates.size()), "箸を|わたす^|人| 0");
    press(S::Space);
    expect("retype-asked", last() + preedit(), "わたす/箸を/人 箸を|[わたす^]人| ");
    answer({"渡す", "渡\xE3\x82\xB9"});
    expect("retype-converted", preedit(), "箸を|[渡す^]人| ");
    press(S::Return);
    expect("retype-commit", host.committed + " " + recorded(),
           "箸を渡す人 わたす=渡す;はしをわたすひと=箸を渡す人;");
    leave();
    // Back to what it was, with the candidates it had.
    begin(1);
    press(S::Down);
    press(S::BackSpace);
    type("ka");
    press(S::Escape);
    expect("retype-escape", preedit() + candidateTexts(host.view), "箸を|[亘る^]人| 渡る,亘る,わたる,ワタル,ﾜﾀﾙ,");
    press(S::Escape);
    expect("retype-whole", preedit(), "[箸を渡る人^] ");
    leave();
    // Once it is another, the whole is converted anew.
    begin(1);
    press(S::BackSpace);
    type("no");
    press(S::Return);
    answer({"渡るの"});
    press(S::Escape);
    expect("retype-escape-after", last(), "はしをわたるのひと// ");
    answer({"箸を渡るの人"});
    leave();
    // Nothing left of it: something else can be typed there,
    begin(1);
    for (int i = 0; i < 4; ++i) press(S::BackSpace);
    expect("retype-empty", preedit() + (session.composing() ? "y" : "n"), "箸を^|人| y");
    type("motsu");
    expect("retype-other", preedit(), "箸を|もつ^|人| ");
    press(S::Space);
    answer({"持つ"});
    press(S::Return);
    expect("retype-other-commit", host.committed, "箸を持つ人");
    leave();
    // or it goes, and that before it is next.
    begin(1);
    for (int i = 0; i < 5; ++i) press(S::BackSpace);
    expect("retype-before", preedit(), "はしを^|人| ");
    for (int i = 0; i < 4; ++i) press(S::BackSpace);
    expect("retype-first", preedit() + last(), "[人^] ひと// ");
    answer({"人"});
    leave();
    begin(2);
    for (int i = 0; i < 3; ++i) press(S::BackSpace);
    press(S::Space);
    expect("retype-gone", preedit() + last(), "箸を|[渡る^] わたる/箸を/ ");
    answer({"渡る"});
    press(S::Return);
    expect("retype-gone-commit", host.committed, "箸を渡る");
    leave();
    // The field is left: what is seen goes in, and is not learned.
    begin(1);
    press(S::BackSpace);
    press(S::BackSpace);
    session.reset();
    expect("retype-reset", host.committed + " " + recorded() + (session.composing() ? "y" : "n"),
           "箸をわた人 n");
    press(S::BackSpace, true);
    expect("retype-undo", host.committed + last(), "はしをわたひと// ");
    answer({"箸をわた人"});
    leave();
    // Keys pressed before the candidates of the segment are there, and before those of what it
    // became.
    type("hashiwowataruhito");
    press(S::Space);
    answer({"箸を渡る人"});
    press(S::Right);
    answer({"箸を", "渡る", "人"}, {"はしを", "わたる", "ひと"});
    press(S::BackSpace);
    expect("retype-at-once", preedit(), "はしを^|渡る|人| ");
    press(S::Escape);
    expect("retype-at-once-back", preedit() + last(), "[箸を^]渡る|人| はしを//渡る人 ");
    answer({"箸を"});
    press(S::BackSpace);
    press(S::F7);
    expect("retype-katakana-waits", preedit() + last(), "[はしを^]渡る|人| はしを//渡る人 ");
    answer({"箸を"});
    expect("retype-katakana", preedit(), "[ハシヲ^]渡る|人| ");
    leave();
    // The list of changes is of what it is converted to, and the others stay.
    {
        Key list = Key::character(';');
        list.alt = true;
        begin(1);
        press(S::BackSpace);
        session.processKey(list);
        expect("retype-list-asked", preedit() + last(), "箸を|[わたる^]人| わたる/箸を/人 ");
        answer({"渡る"});
        expect("retype-list", preedit() + host.view.aux, "箸を|[渡る^]人| 変換中の「渡る」を");
        press(S::Escape);
        press(S::Return);
        expect("retype-list-commit", host.committed, "箸を渡る人");
        leave();
    }
    // What is typed there neither ends the sentence nor closes a bracket.
    config.commitOnPeriod = config.liveConversion = config.autoCloseBrackets = true;
    begin(1);
    press(S::BackSpace);
    for (int i = 0; i < 3; ++i) press(S::BackSpace);
    type("[");
    expect("retype-bracket", preedit() + host.committed, "箸を|「^|人| ");
    type("iu.");
    expect("retype-period", preedit() + host.committed, "箸を|「いう。^|人| ");
    leave();
    config = aster::SessionConfig();
    config.enablePrediction = config.enableEmoji = config.useContext = config.correctTypos = false;
    // A word of it at a time.
    begin(1);
    press(S::BackSpace);
    type("hito");
    press(S::BackSpace, true);
    expect("retype-words", last(), "words わたるひと// ");
    answer({"わたる", "ひと"});
    expect("retype-words-deleted", preedit(), "箸を|わたる^|人| ");
    press(S::Left, true);
    answer({"わたる"});
    expect("retype-words-left", preedit(), "箸を^|わたる|人| ");
    leave();
}

// Kana layouts of the user's, as Yamabuki and Benizara have them.
void kanaLayoutTests() {
    using aster::KanaLayout;
    using aster::Key;
    using S = Key::Sym;
    const std::string text = "\xEF\xBB\xBF;a comment\r\n"
                             "[配列]\r\n名称=試し\r\n\r\n"
                             "[英数シフト無し]\r\nｘ,ｙ\r\n\r\n"
                             "[ローマ字シフト無し]\r\n"
                             "１,２, 1,４,ー1,６,７,８,９,０,－,＾,￥,後\r\n"
                             "無,に,は,，,ち,ぐ,ば,こ,が,ひ,げ,［\r\n"
                             ";another\r\n"
                             "の,と,か,ｎｎ,っ,く,う,い,し,な,後,'，'\r\n"
                             "す,ま,き,る,つ,て,た,で,．,［］入左,濁\r\n\r\n"
                             "<k>\r\n"
                             "無,無,無\r\n"
                             "ふぁ,ご,ふ,s左\r\n"
                             "ほ,じ,れ,も,ゆ\r\n"
                             "づ,ぞ\r\n\r\n"
                             "{d}{f}<*> {d}<f><*>\r\n"
                             "無\r\n"
                             "無,無,無,無,無,きゃ\r\n\r\n"
                             "<a><b><c>\r\n"
                             "え\r\n\r\n"
                             "[ローマ字左親指シフト]\r\n"
                             "無\r\n"
                             "ぁ\r\n"
                             "[ローマ字スペースシフト]\r\n"
                             "無\r\n"
                             "ぃ\r\n"
                             "[ローマ字小指シフト]\r\n"
                             "無\r\n"
                             "ヴ\r\n"
                             "[ローマ字１プリフィックスシフト]\r\n"
                             "無\r\n"
                             "ぬ,ね\r\n";
    const auto layout = KanaLayout::parse(text);
    expect("layout-parse", layout ? aster::describeLayout(*layout) : "none",
           "試し: 63 個の打ち方を使えます。使えない定義: 2 個");
    expect("layout-none", std::string(KanaLayout::parse("") ? "y" : "n") + (KanaLayout::parse("[英数シフト無し]\nａ\n") ? "y" : "n") +
                              (KanaLayout::load("/nowhere") ? "y" : "n"), "nnn");
    if (!layout) return;

    struct Case {
        aster::SessionConfig config;
        FakeBackend backend;
        FakeHost host;
        std::unique_ptr<aster::Session> session;
        uint32_t now = 1000;
        explicit Case(std::shared_ptr<const KanaLayout> layout, const std::function<void(Case &)> &prepare = {}) {
            config.enablePrediction = config.enableEmoji = config.useContext = config.correctTypos = false;
            config.thumbShift = config.chordInput = true; // (they make way)
            aster::setKanaLayout(std::move(layout), config);
            host.tells = true;
            if (prepare) prepare(*this);
            session = std::make_unique<aster::Session>(backend, host, config);
        }
        static Key keyOf(char ch) {
            static const std::map<char, unsigned> codes = {
                {'1', 2}, {'3', 4}, {'4', 5}, {'5', 6}, {'q', 16}, {'w', 17}, {'e', 18}, {'r', 19}, {'y', 21}, {'a', 30}, {'s', 31}, {'d', 32},
                {'f', 33}, {'g', 34}, {'h', 35}, {'j', 36}, {'k', 37}, {'l', 38}, {'z', 44}, {'x', 45}, {'c', 46}, {'b', 48}, {'/', 53}, {'_', 89}, {':', 40}, {']', 43}};
            Key key = ch == ' ' ? Key::special(S::Space) : ch == '<' ? Key::special(S::Muhenkan) : Key::character(ch);
            key.code = ch == ' ' ? 57 : ch == '<' ? 94 : codes.at(ch);
            return key;
        }
        bool down(char ch, uint32_t after = 0, bool shift = false) {
            Key key = keyOf(ch);
            key.shift = shift;
            key.time = now += after;
            return session->processKey(key);
        }
        void up(char ch, uint32_t after = 0) {
            Key key = keyOf(ch);
            key.time = now += after;
            session->releaseKey(key);
        }
        void tap(const std::string &keys) { // one after the other
            for (const char ch : keys) {
                down(ch, 150);
                up(ch, 60);
            }
        }
        void together(const std::string &keys) {
            now += 150;
            for (const char ch : keys) down(ch, 8);
            for (const char ch : keys) up(ch, 20);
        }
        std::string shown() const { return host.committed + "|" + host.view.preeditText(); }
        void answer(std::vector<std::string> candidates) {
            auto result = resultFor(backend.submitted.back(), std::move(candidates));
            session->onResult(result);
        }
    };
    {
        Case c(layout);
        c.tap("asd");
        expect("layout-keys", c.shown(), "|のとか");
        c.tap("f1r");
        expect("layout-romaji", c.shown(), "|のとかん1、"); // (ｎｎ, and what the settings have for the marks)
        c.tap("]d_");
        expect("layout-quoted-mark", c.shown(), "|のとかん1、，が");
        c.tap(":");
        c.tap(":");
        expect("layout-backspace", c.shown(), "|のとかん1、");
        c.host.committed.clear();
        c.session->reset();
        c.host.committed.clear();
        c.together("ka");
        c.together("sk");
        c.together("fdy");
        c.together("yfd");
        expect("layout-chords", c.shown(), "|ほじきゃきゃ");
        // Held for more than one; and what goes with nothing else goes in at once.
        c.down('k', 200);
        c.down('a', 100);
        c.up('a', 40);
        c.down('d', 100);
        c.up('d', 40);
        c.up('k', 40);
        expect("layout-held", c.shown(), "|ほじきゃきゃほれ");
        c.down('l', 100);
        expect("layout-at-once", c.shown(), "|ほじきゃきゃほれし");
        c.up('l', 50);
        // One after the other, the second down before the first is up.
        c.down('a', 150);
        c.down('k', 90);
        c.up('a', 20);
        c.up('k', 70);
        expect("layout-rolling", c.shown(), "|ほじきゃきゃほれしのい");
        // Long enough together, they are a chord whatever goes up first.
        c.down('a', 150);
        c.down('k', 90);
        c.up('a', 90);
        c.up('k', 20);
        expect("layout-long", c.shown(), "|ほじきゃきゃほれしのいほ");
        // The keyboard repeats a key.
        c.down('a', 150);
        c.down('a', 400);
        c.down('a', 30);
        c.up('a', 10);
        expect("layout-repeat", c.shown(), "|ほじきゃきゃほれしのいほのの");
        c.session->processKey(Key::special(S::Escape));
        expect("layout-escape", c.shown(), "|");
    }
    {
        // After a key that leads there the next one is on another plane.
        Case c(layout);
        c.tap("3q");
        c.tap("w");
        expect("layout-plane", c.shown(), "|ぬに");
        c.tap("5w");
        expect("layout-plane-with-kana", c.shown(), "|ぬにーね");
        c.tap("3a"); // (nothing is there)
        c.tap("a");
        expect("layout-plane-nothing", c.shown(), "|ぬにーねの");
        c.tap("3");
        c.session->processKey(Key::special(S::Escape)); // (only that)
        c.tap("w");
        expect("layout-plane-left", c.shown(), "|ぬにーねのに");
    }
    {
        // The thumb keys and the space bar do what they do otherwise, if they are pressed alone.
        Case c(layout);
        c.together("<q");
        c.together(" q");
        expect("layout-thumb", c.shown(), "|ぁぃ");
        c.down(' ', 100);
        expect("layout-space-waits", c.shown(), "|ぁぃ");
        c.up(' ', 50);
        expect("layout-space", std::to_string(c.backend.submitted.size()), "1");
        c.answer({"候補"});
        expect("layout-converted", c.shown(), "|候補");
        c.tap("a"); // (goes on after it)
        expect("layout-goes-on", c.shown(), "候補|の");
        c.tap(" ");
        c.tap("s"); // (typed ahead)
        c.answer({"野"});
        expect("layout-ahead", c.shown(), "候補野|と");
        c.session->processKey(Key::special(S::Escape));
        c.tap("a ");
        c.answer({"野", "乃"});
        c.tap("1"); // a digit chooses
        expect("layout-digit", c.shown(), "候補野野|");
        c.tap(" "); // with nothing composed
        expect("layout-space-idle", c.shown(), "候補野野　|");
    }
    {
        // Shift: the layout's own, or a word of English.
        Case c(layout);
        c.down('q', 0, true);
        c.up('q', 40);
        expect("layout-shift", c.shown(), "|ヴ");
        c.session->processKey(Key::special(S::Escape));
        Key key = Case::keyOf('a');
        key.ch = 'A';
        key.shift = true;
        c.session->processKey(key);
        c.tap("bc");
        expect("layout-english", c.shown(), "|Abc");
        c.tap(" ");
        c.tap("a");
        expect("layout-after-english", c.shown(), "|Abcの");
        // The same while a conversion is waited for: that a word has begun is known later.
        c.session->processKey(Key::special(S::Escape));
        c.tap("a ");
        c.session->processKey(key);
        c.tap("bc");
        c.down('a', 100); // (still held when the answer comes)
        c.answer({"野"});
        c.up('a', 50);
        c.tap("q");
        expect("layout-english-ahead", c.shown(), "野|Abcaq");
    }
    {
        // 「」 with Enter and ←.
        Case c(layout);
        c.tap("/");
        expect("layout-brackets", c.shown() + std::to_string(c.host.forwarded.size()), "「」|1");
        expect("layout-brackets-left", c.host.forwarded.empty() ? "" : std::to_string(static_cast<int>(c.host.forwarded.back().sym)),
               std::to_string(static_cast<int>(S::Left)));
        Case d(layout, [](Case &made) { made.config.autoCloseBrackets = true; });
        d.tap("/");
        expect("layout-brackets-close", d.shown() + std::to_string(d.host.forwarded.size()), "「」|0");
    }
    {
        // What is for the application, and what a pending key is when the field is left.
        Case c(layout);
        expect("layout-wants", std::string(c.session->wantsKey(Case::keyOf('a')) ? "y" : "n") + (c.session->wantsKey(Case::keyOf(' ')) ? "y" : "n"), "yy");
        Key copy = Case::keyOf('c');
        copy.ctrl = true;
        expect("layout-control", c.session->wantsKey(copy) ? "y" : "n", "n");
        c.tap(":"); // BackSpace, with nothing composed
        expect("layout-backspace-idle", std::to_string(c.host.forwarded.size()), "1");
        c.down('a', 100);
        expect("layout-pending", c.session->composing() ? "y" : "n", "y");
        c.session->reset();
        expect("layout-reset", c.shown() + (c.session->composing() ? "y" : "n"), "|n");
        c.up('a', 50);
        expect("layout-reset-up", c.shown(), "|");
        // A key that is none of the layout's ends what is pressed.
        c.down('a', 100);
        c.session->processKey(Key::special(S::Return));
        expect("layout-return", c.shown(), "の|");
    }
    {
        // Kanji by how they are written: moved, and larger.
        aster::Handwriting handwriting;
        expect("handwriting-load", handwriting.load(ASTER_SOURCE_DIR "/data/strokes.tsv") ? "y" : "n", "y");
        using Stroke = aster::Handwriting::Stroke;
        auto place = [&handwriting](std::vector<Stroke> strokes, const std::string &kanji, float scale = 3) {
            for (auto &stroke : strokes) {
                for (auto &point : stroke) {
                    point = {point.x * scale + 50, point.y * scale + 20};
                }
            }
            const auto found = handwriting.find(strokes, 10);
            const auto at = std::find(found.begin(), found.end(), kanji);
            return at == found.end() ? std::string("no") : std::to_string(at - found.begin());
        };
        const Stroke across{{10, 30}, {90, 28}}, down{{50, 5}, {50, 95}}, left{{50, 30}, {35, 60}, {10, 85}},
            right{{50, 30}, {65, 60}, {90, 85}};
        expect("handwriting-tree", place({across, down, left, right}, "木"), "0");
        expect("handwriting-order", place({down, across, right, left}, "木", 0.5f), "0");
        Stroke joined = left;
        joined.insert(joined.end(), right.begin(), right.end());
        expect("handwriting-joined", place({across, down, joined}, "木") == "no" ? "no" : "y", "y");
        expect("handwriting-one", place({across}, "一"), "0");
        expect("handwriting-nothing", place({}, "一") + place({{}}, "一") + place(std::vector<Stroke>(80, across), "一"), "nonono");
        expect("handwriting-dot", handwriting.find({{{5, 5}}}, 3).size() == 3 ? "y" : "n", "y");
        expect("handwriting-no-file", aster::Handwriting().load("/no/such/file") ? "y" : "n", "n");
    }
    {
        // The times for one's own fingers.
        using aster::ChordTiming;
        ChordTiming slow;
        slow.apart = 80;
        expect("timing-text", ChordTiming().text() + "|" + slow.text(), "|25, 80, 90, 60, 50, 60");
        std::string parsed;
        for (const char *text : {"", "25,80,90,60,50,60", "25 80 90 60 50 60", "25,80", "25,80,90,60,50,x",
                                 "90,80,90,60,50,60", "0,80,90,60,50,60", "25,80,90,60,50,60,70"}) {
            const auto timing = ChordTiming::parse(text);
            parsed += !timing ? "-" : *timing == slow ? "s" : *timing == ChordTiming() ? "d" : "?";
        }
        expect("timing-parse", parsed, "dss-----");
        // D and S for です, 65 ms apart; and ん and か that are not together at 100.
        aster::ChordFit fit(nullptr, aster::ChordTable::parse("ds です\n"));
        const std::vector<aster::ChordFit::Event> keys = {
            {'k', 1000, true}, {'a', 1010, true}, {'k', 1080, false}, {'a', 1090, false},
            {'d', 1300, true}, {'s', 1365, true}, {'d', 1450, false}, {'s', 1460, false}};
        expect("timing-typed", aster::toU8(fit.typed(keys, {})) + "|" + aster::toU8(fit.typed(keys, slow)),
               "かds|かです");
        fit.add(U"かです", keys);
        const auto found = fit.fit({});
        expect("timing-fit", std::to_string(found.before) + std::to_string(found.after) +
                                 (found.timing.apart > 65 && found.timing.together == 25 ? "y" : "n"), "20y");
        // Times that were written by hand, longer than any that is tried.
        const auto slowest = ChordTiming::parse("250, 300, 350, 60, 50, 60");
        expect("timing-fit-slowest", slowest && fit.fit(*slowest).after <= 2 ? "y" : "n", "y");
        aster::FitRun run(nullptr, nullptr, {});
        expect("timing-run", run.next() ? "y" : "n", "n");
        run.key('a', 100, false);
        run.key('a', 100, true);
        run.key('a', 130, true);
        run.key('a', 180, false);
        expect("timing-run-typed", run.typed() + run.progress(), "あ1 / 8");
        const bool went = run.next();
        expect("timing-run-next", (went ? "y" : "n") + run.typed() + run.progress(), "y2 / 8");
    }
}

// The input modes: what is typed is katakana, in full or in half width, until it is converted.
void kanaModeTests() {
    using aster::KanaMode;
    using aster::Key;
    using aster::KeyAction;
    using S = Key::Sym;
    aster::SessionConfig config;
    config.liveConversion = config.useContext = true;
    config.keymap.set(KeyAction::KatakanaMode, aster::parseKeyBindings("Alt+k"));
    config.keymap.set(KeyAction::HalfKatakanaMode, aster::parseKeyBindings("Alt+h"));
    config.keymap.set(KeyAction::HiraganaMode, aster::parseKeyBindings("Alt+i"));
    Key undo = Key::special(S::BackSpace);
    undo.ctrl = true;
    const auto alt = [](char c) {
        Key key = Key::character(static_cast<char32_t>(c));
        key.alt = true;
        return key;
    };
    struct Host : FakeHost {
        std::string modes;
        void kanaModeChanged(KanaMode mode) override { modes += std::to_string(static_cast<int>(mode)); }
    };
    FakeBackend backend;
    Host host;
    host.tells = true;
    aster::Session session(backend, host, config);
    expect("mode-hiragana", session.wantsKey(alt('i')) ? "y" : "n", "n");
    expect("mode-wanted", session.wantsKey(alt('k')) ? "y" : "n", "y");
    session.processKey(alt('k'));
    expect("mode-told", host.notified + host.modes, "カタカナ入力1");
    const size_t before = backend.submitted.size();
    typeKeys(session, "terebi,");
    expect("mode-shown", host.view.preeditText() + std::to_string(host.view.cursor) + std::to_string(backend.submitted.size() - before), "テレビ、120");
    session.processKey(Key::special(S::BackSpace));
    typeKeys(session, "nn");
    session.processKey(Key::special(S::Left));
    expect("mode-caret", host.view.preeditText() + std::to_string(host.view.cursor), "テレビン9");
    session.processKey(Key::special(S::Return));
    expect("mode-committed", host.committed + "|" + std::to_string(backend.recorded.size()), "テレビン|0");
    // It is taken back, and can be converted as ever.
    session.processKey(undo);
    expect("mode-undone", host.committed + "|" + host.view.preeditText(), "|テレビン");
    session.processKey(Key::special(S::Escape));
    typeKeys(session, "kanji");
    session.processKey(Key::special(S::Space));
    expect("mode-asked", aster::toU8(backend.submitted.back().kana), "かんじ");
    auto result = resultFor(backend.submitted.back(), {"漢字"});
    session.onResult(result);
    expect("mode-converted", host.view.preeditText(), "漢字");
    session.processKey(Key::special(S::Return));
    // In half width the caret counts the marks.
    session.processKey(alt('h'));
    typeKeys(session, "gado.");
    session.processKey(Key::special(S::Left));
    expect("mode-half", host.view.preeditText() + "|" + host.view.preeditText().substr(0, host.view.cursor), "ｶﾞﾄﾞ｡|ｶﾞﾄﾞ");
    session.processKey(Key::special(S::Return));
    expect("mode-half-committed", host.committed, "漢字ｶﾞﾄﾞ｡");
    // (Space is that of the application, and of half width.)
    expect("mode-half-space", session.wantsKey(Key::special(S::Space)) ? "y" : "n", "n");
    // While it is typed, the same key turns it back.
    typeKeys(session, "kasa");
    session.processKey(alt('h'));
    expect("mode-back", host.view.preeditText() + host.modes, "かさ120");
    session.processKey(Key::special(S::Return));
    if (session.busy()) { // (live again: it waits for that)
        auto live = resultFor(backend.submitted.back(), {"傘"});
        session.onResult(live);
    }
    expect("mode-live-again", host.committed, "漢字ｶﾞﾄﾞ｡傘");
    // As an application wants it: nothing is told.
    host.notified.clear();
    session.setKanaMode(KanaMode::Katakana);
    typeKeys(session, "ka");
    expect("mode-set", host.view.preeditText() + host.notified, "カ");
    session.processKey(Key::special(S::Return));
    session.setKanaMode(KanaMode::Hiragana);
    expect("mode-set-back", session.kanaMode() == KanaMode::Hiragana ? "y" : "n", "y");
}
