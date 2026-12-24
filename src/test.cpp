// Minimal unit tests for the parts that do not need the model.
#include "assistant.h"
#include "assistanttext.h"
#include "gpustate.h"
#include "composer.h"
#include "conjugation.h"
#include "cpushare.h"
#include "dictionary.h"
#include "evaluation.h"
#include "discord.h"
#include "json.h"
#include "hepburn.h"
#include "history.h"
#include "holidays.h"
#include "http.h"
#include "inflection.h"
#include "extras.h"
#include "textwords.h"
#include "tokens.h"
#include "typo.h"
#include "kana.h"
#include "kanjireadings.h"
#include "keymap.h"
#include "kanalayout.h"
#include "chord.h"
#include "keyshift.h"
#include "latin.h"
#include "lattice.h"
#include "learnedwords.h"
#include "learntext.h"
#include "wordsuggest.h"
#include "worker.h"
#include "meanings.h"
#include "mixed.h"
#include "protocol.h"
#include "notation.h"
#include "backup.h"
#include "segments.h"
#include "romajiedit.h"
#include "session.h"
#include "shortcodes.h"
#include "testserver.h"
#include "tokens.h"
#include "wordlist.h"
#include "update.h"
#include "apps.h"
#include "computed.h"
#include "reading.h"
#include "rephrase.h"
#include "respell.h"
#include "restyle.h"
#include "localbackend.h"
#include "userdictionary.h"
#include "utf8.h"
#include "zenz.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#ifndef _WIN32
#include <poll.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/utsname.h>
#include <unistd.h>
#endif
#include <filesystem>
#include <map>
#include <random>
#include <set>
#include <tuple>
#include <fstream>
#include <iostream>
#include <iterator>
#include <limits>
#include <memory>
#include <numeric>
#include <sstream>
#include <thread>

static int failures = 0;

static void expect(const std::string &name, const std::string &got, const std::string &want) {
    if (got != want) {
        std::cerr << "FAIL " << name << ": got '" << got << "' want '" << want << "'\n";
        ++failures;
    }
}

static std::string romaji(const std::string &in) {
    aster::Composer c;
    for (char ch : in) c.insert(ch);
    return aster::toU8(c.kana());
}

namespace {

// Records what a Session asks of the backend and the platform.
struct FakeBackend : aster::Backend {
    std::vector<aster::ConversionRequest> submitted;
    std::vector<std::pair<std::string, std::string>> recorded;
    int cancels = 0;
    void submit(aster::ConversionRequest request) override { submitted.push_back(request); }
    void cancel() override { ++cancels; }
    void preload() override {}
    void record(const std::string &reading, const std::string &text) override {
        recorded.emplace_back(reading, text);
    }
    std::vector<std::pair<std::string, std::string>> forgotten;
    void forget(const std::string &reading, const std::string &text) override {
        forgotten.emplace_back(reading, text);
    }
    std::vector<std::pair<std::string, std::string>> added;
    void addWord(const std::string &reading, const std::string &text) override {
        added.emplace_back(reading, text);
    }
    size_t characters = 0, conversions = 0;
    void noteUsage(size_t c, size_t v) override {
        characters += c;
        conversions += v;
    }
};

struct FakeHost : aster::SessionHost {
    std::string committed;
    aster::SessionView view;
    std::vector<aster::Key> forwarded;
    bool isSensitive = false;
    std::string edited = "-"; // the word to change
    bool canEdit = true;
    bool editWord(const std::string &reading, const std::string &stored) override {
        edited = reading + "=" + stored;
        return canEdit;
    }
    void commit(const std::string &text) override { committed += text; }
    void update(const aster::SessionView &v) override {
        view = v;
        telling.clear();
    }
    std::function<void(const aster::Key &)> passed; // Session::keyPassed
    bool slow = false;          // what the host presses takes a while to get there
    bool forwardsLater = false; // and is a key as any other then, as on Windows
    bool underway = false;
    bool pressing() const override { return underway; }
    void forwardKey(const aster::Key &key) override {
        forwarded.push_back(key);
        if (!forwardsLater && passed) passed(key);
        underway = slow || forwardsLater;
    }
    bool escapes = false;
    bool escapeTurnsOff() const override { return escapes; }
    bool turnsOnWith = false; // 変換 turns the input method on
    bool turnsOn(const aster::Key &key) const override {
        return turnsOnWith && key.sym == aster::Key::Sym::Henkan;
    }
    std::string app;
    std::string program() const override { return app; }
    bool sensitive() const override { return isSensitive; }
    // The application tells what is in it: `committed`, the caret at its end,
    // and `selected`.
    bool tells = false;
    std::string selected;
    int deletedSelections = 0;
    bool tellsSigns = false; // ⏎ for line breaks, as RichEdit does
    size_t tellsUpTo = 1000; // characters
    bool late = false; // what is committed gets there later (an old field on Windows)
    std::string arrived;
    bool arriving() const override { return late && arrived != committed; }
    std::optional<std::string> textBeforeCaret(size_t length) override {
        if (!tells || !selected.empty()) return std::nullopt;
        length = std::min(length, tellsUpTo);
        auto text = aster::toU32(late ? arrived : committed);
        if (tellsSigns) std::replace(text.begin(), text.end(), U'\n', U'⏎');
        return aster::toU8(text.substr(text.size() - std::min(text.size(), length)));
    }
    bool replaces = true;
    bool canReplace() override { return replaces; }
    bool settlesAtOnce = true;
    std::function<void(bool)> settling;
    int unsettled = 0;
    void settle(const std::string &, std::function<void(bool)> then) override {
        if (settlesAtOnce) {
            then(true);
        } else {
            settling = std::move(then);
        }
    }
    void unsettle() override { ++unsettled; }
    bool settlesAtKeys() override { return atKeys; }
    bool atKeys = false;
    void deleteBeforeCaret(const std::string &text) override {
        committed.resize(committed.size() - text.size());
    }
    bool isTerminal = false; // each BackSpace takes a character out of `committed`
    size_t backspaces = 0;
    bool terminal() const override { return isTerminal; }
    bool refusesKeys = false;
    bool backspace(size_t count) override {
        if (refusesKeys) {
            return false;
        }
        auto text = aster::toU32(committed);
        text.resize(text.size() - std::min(text.size(), count));
        committed = aster::toU8(text);
        backspaces += count;
        underway = slow;
        return true;
    }
    std::string selectedText() override { return tells ? selected : ""; }
    void deleteSelection() override {
        selected.clear();
        ++deletedSelections;
    }
    std::string notified;
    std::string telling; // the same, until something else is drawn
    void notify(const std::string &text) override { notified = telling = text; }
    std::optional<std::string> appProfile;
    std::optional<std::string> profile() const override { return appProfile; }
    bool noLearning = false;
    bool learningDisabled() const override { return noLearning; }
    bool paused = false;
    bool learningPaused() const override { return paused; }
    void setLearningPaused(bool p) override { paused = p; }
    std::map<std::string, std::string> meanings;
    std::string describe(const std::string &text) override {
        auto it = meanings.find(text);
        return it == meanings.end() ? "" : it->second;
    }
    std::map<std::string, std::vector<aster::Extra>> extras;
    std::vector<aster::Extra> lookupExtras(const std::string &key) override {
        auto it = extras.find(key);
        return it == extras.end() ? std::vector<aster::Extra>{} : it->second;
    }
    bool isSymbol(const std::string &text) override {
        using K = aster::Extra::Kind;
        for (const auto &[key, list] : extras) {
            for (const auto &extra : list) {
                if (extra.text == text && (extra.kind == K::Symbol || extra.kind == K::Emoticon)) return true;
            }
        }
        return false;
    }
    std::map<std::string, std::vector<std::string>> postalCodes;
    std::vector<std::string> lookupPostalCode(const std::string &code) override {
        auto it = postalCodes.find(code);
        return it == postalCodes.end() ? std::vector<std::string>{} : it->second;
    }
    std::map<std::string, std::vector<std::pair<std::string, int>>> translations;
    std::vector<std::pair<std::string, int>> lookupTranslations(const std::string &word) override {
        auto it = translations.find(word);
        return it == translations.end() ? std::vector<std::pair<std::string, int>>{} : it->second;
    }
    std::map<std::string, std::vector<std::string>> synonyms; // (用いる, or 用いる w1)
    std::vector<aster::Synonym> lookupSynonyms(const std::string &word) override {
        return synonymsIn(synonyms, word);
    }
    static std::vector<aster::Synonym>
    synonymsIn(const std::map<std::string, std::vector<std::string>> &synonyms, const std::string &word) {
        std::vector<aster::Synonym> found;
        if (auto it = synonyms.find(word); it != synonyms.end()) {
            for (const std::string &other : it->second) {
                const size_t space = other.find(' ');
                found.push_back({other.substr(0, space),
                                 space == std::string::npos ? "" : other.substr(space + 1)});
            }
        }
        return found;
    }
    std::tm now() override { // Wednesday
        std::tm t{};
        t.tm_year = 126, t.tm_mon = 11, t.tm_mday = 16, t.tm_hour = 14, t.tm_min = 5;
        return t;
    }
    aster::Shortcodes shortcodes;
    std::vector<std::pair<std::string, std::string>> lookupShortcodes(const std::string &prefix,
                                                                      size_t limit) override {
        return shortcodes.complete(prefix, limit);
    }
    aster::WordList words;
    std::vector<std::string> completeEnglish(const std::string &prefix, size_t limit) override {
        return words.complete(prefix, limit);
    }
    std::optional<size_t> englishRank(const std::string &word) override { return words.rank(word); }
    std::string after; // the text right of the caret
    std::string textAfterCaret() override { return after; }
    aster::BlockList blocked;
    aster::BlockList *blockList() override {
        blocked.refresh();
        return &blocked;
    }
    aster::Forms written;
    aster::Forms *forms() override {
        written.refresh();
        return &written;
    }
    aster::RecentCommits recent;
    bool keepsRecent = true;
    aster::RecentCommits *recentCommits() override { return keepsRecent ? &recent : nullptr; }
};

void typeKeys(aster::Session &session, const std::string &text) {
    for (char ch : text) {
        session.processKey(aster::Key::character(ch));
    }
}

aster::ConversionResult resultFor(const aster::ConversionRequest &request,
                                  std::vector<std::string> candidates,
                                  std::vector<std::string> learned = {}) {
    aster::ConversionResult result;
    result.id = request.id;
    result.kind = request.kind;
    result.kana = request.kana;
    result.length = request.length;
    result.modelAvailable = true;
    result.candidates = std::move(candidates);
    result.learned = std::move(learned);
    return result;
}

std::string candidateTexts(const aster::SessionView &view) {
    std::string out;
    for (const auto &c : view.candidates) out += c.text + ",";
    return out;
}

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
    // Typed together with what is within, it is there only once too.
    expect("bracket-over-together", type("[a]$"), "「あ」||");
    expect("bracket-over-next", type("[a]$i"), "「あ」||い");
    expect("bracket-together-own", type("[a[i]$"), "「あ「い」|」|");
    expect("bracket-over-two", type("[(a)]$"), "「(あ)」||");
    expect("bracket-over-one-of-two", type("[(a)i]$"), "「(あ)い」|)」|");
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

void selectionTests() {
    using aster::Key;
    using aster::RequestKind;
    using S = aster::Key::Sym;
    aster::SessionConfig config;
    config.enablePrediction = false;
    Key edit = Key::character(';'); // EditSelection
    edit.alt = true;
    Key undo = Key::special(S::BackSpace);
    undo.ctrl = true;
    struct Case {
        FakeBackend backend;
        FakeHost host;
        aster::Session session;
        Case(const aster::SessionConfig &config, const std::string &selected)
            : session(backend, host, config) {
            host.tells = true;
            host.committed = "前。";
            host.selected = selected;
        }
        std::string asked() const {
            if (backend.submitted.empty()) {
                return "none";
            }
            const auto &r = backend.submitted.back();
            return std::string(r.kind == RequestKind::Reading ? "reading " : "other ") +
                   aster::toU8(r.kana);
        }
        void answer(std::vector<std::string> words, std::vector<std::string> readings = {}) {
            auto result = resultFor(backend.submitted.back(), std::move(words), std::move(readings));
            session.onResult(result);
        }
        std::string state() const { return host.committed + "|" + host.selected; }
        std::string menu() const {
            std::string names;
            for (const auto &candidate : host.view.candidates) {
                names += (names.empty() ? "" : " ") + candidate.text;
            }
            return names;
        }
        // Chooses it in the list (false: it is not there).
        bool choose(const std::string &name, const Key &edit) {
            if (!session.wantsKey(edit) || !session.processKey(edit)) {
                return false;
            }
            for (size_t i = 0; i < host.view.candidates.size(); ++i) {
                if (host.view.candidates[i].text.rfind(name, 0) == 0) {
                    session.processKey(Key::character(static_cast<char>('1' + i)));
                    return true;
                }
            }
            return false;
        }
    };
    // Without kanji: at once.
    for (const auto &[name, text, after] :
         std::vector<std::tuple<std::string, std::string, std::string>>{
             {"ひらがな", "カタカナとｶﾀｶﾅﾞ", "かたかなとかたかなﾞ"},
             {"ひらがな", "ｶﾞｯｺｳ", "がっこう"},
             {"カタカナ", "ひらがなです。", "ヒラガナデス。"},
             {"半角カナ", "カナとＡＢＣ", "ｶﾅﾄABC"},
             {"全角英数", "ABC 123", "ＡＢＣ　１２３"},
             {"半角英数", "ＡＢＣ　かな", "ABC かな"}}) {
        Case c(config, text);
        expect("selection-wants " + text, c.choose(name, edit) ? "y" : "n", "y");
        expect("selection-changed " + text, c.state(), "前。" + after + "|");
        expect("selection-undo-wants " + text, c.session.wantsKey(undo) ? "y" : "n", "y");
        c.session.processKey(undo);
        expect("selection-undone " + text, c.state(), "前。" + text + "|");
    }
    // The same with other ways of typing.
    for (int i = 0; i < 6; ++i) {
        aster::SessionConfig other = config;
        other.thumbShift = i == 0;
        other.chordInput = i == 1;
        other.kanaInput = i == 2;
        other.liveConversion = i == 3;
        other.autoCloseBrackets = i == 4;
        other.checkHomophones = other.predictNext = i == 5;
        Case c(other, "ひらがな");
        c.session.processKey(edit);
        c.session.releaseKey(edit);
        c.session.processKey(Key::character('2')); // (カタカナ: ひらがな would not change it)
        c.session.releaseKey(Key::character('2'));
        expect("selection-config " + std::to_string(i), c.state(), "前。ヒラガナ|");
        c.session.processKey(undo);
        expect("selection-config-undo " + std::to_string(i), c.state(), "前。ひらがな|");
    }
    // Only what would change it is offered, and nothing if nothing would.
    for (const auto &[text, offered] : std::vector<std::pair<std::string, std::string>>{
             {"ひらがな", "再変換 カタカナ 半角カナ 文体をそろえる（です・ます / だ・である）"},
             {"ABC", "全角英数"},
             {"kyouha", "再変換 全角英数"},
             {"東京だ。", "再変換 ひらがな カタカナ 半角カナ ふりがな 文体をそろえる（です・ます / だ・である）"},
             {"", ""},
             {"二\n行", ""}}) {
        Case c(config, text);
        c.session.processKey(edit);
        expect("selection-menu " + text, c.menu(), offered);
    }
    {
        Case c(config, "かな");
        c.host.isSensitive = true;
        expect("selection-sensitive", c.session.wantsKey(edit) ? "y" : "n", "n");
        // F6-F10 are left to the application when nothing is composed.
        Case d(config, "かな");
        expect("selection-f7", d.session.wantsKey(Key::special(S::F7)) ? "y" : "n", "n");
    }
    {
        // Moving in the list, and leaving it.
        Case c(config, "ひらがな");
        c.session.processKey(edit);
        expect("selection-menu-aux", c.host.view.aux + " " + c.host.view.candidates[1].comment,
               "選択した文字列を: ひらがな ヒラガナ");
        c.session.processKey(Key::special(S::Down));
        c.session.processKey(Key::special(S::Down));
        c.session.processKey(Key::special(S::Return));
        expect("selection-menu-moved", c.state(), "前。ﾋﾗｶﾞﾅ|");
        Case d(config, "ひらがな");
        d.session.processKey(edit);
        expect("selection-menu-typed", d.session.processKey(Key::character('a')) ? "y" : "n", "y");
        d.session.processKey(Key::special(S::Escape));
        expect("selection-menu-left", d.state() + " " + d.menu(), "前。|ひらがな ");
        Case e(config, "ひらがな");
        e.session.processKey(edit);
        expect("selection-menu-other-key", e.session.wantsKey(Key::special(S::Left)) ? "y" : "n", "n");
        e.session.processKey(Key::special(S::Left));
        expect("selection-menu-gone", e.menu(), "");
        Case f(config, "ひらがな");
        f.session.processKey(edit);
        expect("selection-menu-again", f.session.wantsKey(edit) ? "y" : "n", "y");
        f.session.processKey(edit);
        expect("selection-menu-closed", f.state() + " " + f.menu(), "前。|ひらがな ");
        // Alt may be held still when the digit is typed. No other character is
        // one of them.
        Case g(config, "ひらがな");
        g.session.processKey(edit);
        g.session.processKey(Key::character(':'));
        g.session.processKey(Key::character('0'));
        expect("selection-menu-no-digit", g.state(), "前。|ひらがな");
        Key two = Key::character('2');
        two.alt = true;
        expect("selection-menu-alt-wants", g.session.wantsKey(two) ? "y" : "n", "y");
        g.session.processKey(two);
        expect("selection-menu-alt", g.state(), "前。ヒラガナ|");
        // The first of them: converting it again.
        Case h(config, "汽車");
        h.session.processKey(edit);
        h.session.processKey(Key::special(S::Return));
        expect("selection-again-asked", h.asked(), "reading 汽車");
        h.answer({"きしゃ"});
        h.answer({"記者", "汽車"});
        h.session.processKey(Key::special(S::Return));
        expect("selection-again", h.state(), "前。記者|");
        Case i(config, "kyouha");
        i.session.processKey(edit);
        expect("selection-again-letters", i.host.view.candidates[0].comment, "きょうは");
        // Super+; is another key.
        Case j(config, "ひらがな");
        Key super = Key::character(';');
        super.super = true;
        expect("selection-super", j.session.wantsKey(super) ? "y" : "n", "n");
    }
    {
        // With kanji: its reading first.
        Case c(config, "東京タワー");
        c.choose("カタカナ", edit);
        expect("selection-reading", c.asked(), "reading 東京タワー");
        expect("selection-waits", c.state(), "前。|東京タワー");
        c.answer({"とうきょうたわー"});
        expect("selection-kanji", c.state(), "前。トウキョウタワー|");
        // (Not a word to register.)
        Key add = Key::character('D');
        add.ctrl = add.shift = true;
        c.session.processKey(add);
        expect("selection-no-word", c.host.notified.substr(0, 9), "置き換");
    }
    {
        Case c(config, "東京");
        c.choose("ひらがな", edit);
        c.host.selected = "別";
        c.answer({"とうきょう"});
        expect("selection-moved", c.state(), "前。|別");
        Case d(config, "東京");
        d.choose("ひらがな", edit);
        d.answer({});
        expect("selection-unknown", d.state() + " " + d.host.notified, "前。|東京 読みが分かりません");
    }
    {
        Case c(config, "学校に行く");
        expect("selection-furigana-wants", c.choose("ふりがな", edit) ? "y" : "n", "y");
        c.answer({"がっこうにいく"});
        expect("selection-segments", c.asked(), "other がっこうにいく\uEE01学校に行く");
        c.answer({"学校に", "行く"}, {"がっこうに", "いく"});
        expect("selection-furigana", c.state(), "前。学校（がっこう）に行（い）く|");
        c.session.processKey(undo);
        expect("selection-furigana-undone", c.state(), "前。学校に行く|");
        // An old server: the whole has the reading.
        c.host.selected = "学校";
        c.choose("ふりがな", edit);
        c.answer({"がっこう"});
        auto old = resultFor(c.backend.submitted.back(), {"がっこう"});
        old.kind = RequestKind::Conversion;
        c.session.onResult(old);
        expect("selection-furigana-old", c.state(), "前。学校に行く学校（がっこう）|");
    }
    // The style of the sentences (Restyle has no key by default).
    {
        Case c(config, "本だ。\n本だ。");
        expect("restyle-wants", c.choose("文体", edit) ? "y" : "n", "y");
        expect("restyle-asked", c.backend.submitted.back().kind == RequestKind::Restyle ? "y" : "n", "y");
        expect("restyle-text", aster::toU8(c.backend.submitted.back().kana), "本だ。\n本だ。");
        c.answer({"本です。\n本です。"}, {"polite", "2", "1"});
        expect("restyle-done", c.state(), "前。本です。\n本です。|");
        expect("restyle-told", c.host.notified,
               "2 文を です・ます に書き換えました（Ctrl+BackSpace で戻せます）。1 文は書き換えられませんでした");
        c.session.processKey(undo);
        expect("restyle-undone", c.state(), "前。本だ。\n本だ。|");
    }
    {
        // The sign ⏎ in a text is not a line break. A selection that is too
        // long (a host may cut it) is left alone.
        Case c(config, "⏎を押す。");
        c.choose("文体", edit);
        expect("restyle-sign", aster::toU8(c.backend.submitted.back().kana), "⏎を押す。");
        for (const size_t length : {aster::kMaxSelection, aster::kMaxSelection + 1}) {
            Case d(config, aster::toU8(std::u32string(length, U'の')));
            expect("restyle-length " + std::to_string(length), d.session.wantsKey(edit) ? "y" : "n",
                   length > aster::kMaxSelection ? "n" : "y");
        }
    }
    for (const char *how : {"none", "nothing", "old", "no data", "moved"}) {
        const std::string what = how;
        Case c(config, "本だ。");
        c.choose("文体", edit);
        auto result = resultFor(c.backend.submitted.back(),
                                what == "none" ? std::vector<std::string>{} : std::vector<std::string>{"本です。"},
                                what == "nothing" ? std::vector<std::string>{"polite", "0", "1"}
                                                  : std::vector<std::string>{"polite", "1", "0"});
        result.kind = what == "old" ? RequestKind::Conversion : RequestKind::Restyle;
        result.modelAvailable = what != "no data";
        if (what == "moved") {
            c.host.selected = "別";
        }
        c.session.onResult(result);
        expect("restyle-stays " + what, c.state() + " " + c.host.notified.substr(0, 9),
               std::string(what == "moved" ? "前。|別 " : "前。|本だ。 ") +
                   (what == "none" ? "です・" : what == "nothing" ? "書き換" : what == "old" ? "文体を"
                                                                 : what == "no data" ? "辞書の" : ""));
    }
    {
        aster::SessionConfig own = config;
        own.keymap.set(aster::KeyAction::Restyle, {*aster::parseKeyBinding("Control+Shift+t")});
        Key restyle = Key::character('T');
        restyle.ctrl = restyle.shift = true;
        for (const char *text : {"", "abc", "ＡＢＣ"}) {
            Case c(own, text);
            expect(std::string("restyle-not-wanted ") + text, c.session.wantsKey(restyle) ? "y" : "n", "n");
        }
        Case c(own, "本だ。");
        expect("restyle-own-key", c.session.wantsKey(restyle) ? "y" : "n", "y");
        c.host.isSensitive = true;
        expect("restyle-sensitive", c.session.wantsKey(restyle) ? "y" : "n", "n");
    }
    // As the settings have it: the marks at once.
    {
        Case c(config, "これは，１つ目．\nこれは，２つ目．\n");
        c.session.processKey(edit);
        // (windows/tiptest.cpp chooses the second.)
        expect("respell-list", c.menu(),
               "文体をそろえる（です・ます / だ・である） 表記をそろえる（設定のとおりに）");
        const auto &last = c.host.view.candidates.back();
        expect("respell-listed", last.text + " " + last.comment,
               "表記をそろえる（設定のとおりに） 4 か所");
        c.session.processKey(edit);
        c.choose("表記", edit);
        expect("respell-done", c.state(), "前。これは、１つ目。\nこれは、２つ目。\n|");
        expect("respell-told", c.host.notified,
               "4 か所を設定のとおりに書き換えました（Ctrl+BackSpace で戻せます）");
        c.session.processKey(undo);
        expect("respell-undone", c.state(), "前。これは，１つ目．\nこれは，２つ目．\n|");
        Case d(config, "これは、１つ目。");
        expect("respell-not-listed", d.choose("表記", edit) ? "y" : "n", "n");
        for (const size_t length : {aster::kMaxSelection, aster::kMaxSelection + 1}) {
            Case e(config, aster::toU8(std::u32string(length, U'，')));
            expect("respell-length " + std::to_string(length), e.session.wantsKey(edit) ? "y" : "n",
                   length > aster::kMaxSelection ? "n" : "y");
        }
    }
    // The words: by the backend, before the marks.
    for (const char *how : {"words", "none", "old", "no data", "moved"}) {
        const std::string what = how;
        aster::SessionConfig own = config;
        own.notation = true;
        Case c(own, what == "none" ? "来て。" : "来て下さい，今．");
        expect("respell-wants " + what, c.choose("表記", edit) ? "y" : "n", "y");
        expect("respell-asked " + what,
               std::string(c.backend.submitted.back().kind == RequestKind::Respell ? "y " : "n ") +
                   c.asked(), what == "none" ? "y other 来て。" : "y other 来て下さい，今．");
        auto result = resultFor(c.backend.submitted.back(),
                                {what == "none" ? "来て。" : what == "old" ? "来て下さい、今。" : "来てください，今．"},
                                {what == "none" ? "0" : "1"});
        result.kind = what == "old" ? RequestKind::Conversion : RequestKind::Respell;
        if (what == "no data") {
            result.modelAvailable = false;
            result.candidates.clear();
            result.learned.clear();
        }
        if (what == "moved") {
            c.host.selected = "別";
        }
        c.session.onResult(result);
        expect("respell-words " + what,
               c.state() + " " + aster::toU8(aster::toU32(c.host.notified).substr(0, 4)),
               what == "words"   ? "前。来てください、今。| 3 か所"
               : what == "none"  ? "前。|来て。 設定と違"
               : what == "moved" ? "前。|別 "
                                 : "前。来て下さい、今。| 2 か所");
    }
    {
        aster::SessionConfig own = config;
        own.keymap.set(aster::KeyAction::Respell, {*aster::parseKeyBinding("Control+Shift+t")});
        Key respell = Key::character('T');
        respell.ctrl = respell.shift = true;
        Case c(own, "これは．");
        expect("respell-own-key", c.session.wantsKey(respell) ? "y" : "n", "y");
        c.session.processKey(respell);
        expect("respell-own-key-done", c.state(), "前。これは。|");
        c.host.selected = "これは。";
        expect("respell-own-key-nothing", c.session.wantsKey(respell) ? "y" : "n", "n");
        c.host.selected = "これは．";
        c.host.isSensitive = true;
        expect("respell-sensitive", c.session.wantsKey(respell) ? "y" : "n", "n");
    }
}

// Text in an application is replaced only once the host says that it is what
// the application told, which may take a moment.
void settlingTests() {
    using aster::Key;
    using aster::RequestKind;
    using S = aster::Key::Sym;
    aster::SessionConfig config;
    config.enablePrediction = false;
    Key edit = Key::character(';');
    edit.alt = true;
    Key undo = Key::special(S::BackSpace);
    undo.ctrl = true;
    const Key henkan = Key::special(S::Henkan), enter = Key::special(S::Return),
              escape = Key::special(S::Escape);
    const std::string refused = "選択されている文字を正しく受け取れないので、変えませんでした";
    struct Case {
        FakeBackend backend;
        FakeHost host;
        aster::Session session;
        Case(const aster::SessionConfig &config, const std::string &text,
             const std::string &selected)
            : session(backend, host, config) {
            host.tells = true;
            host.settlesAtOnce = false;
            host.committed = text;
            host.selected = selected;
        }
        void settle(bool safe) {
            if (const auto then = std::exchange(host.settling, nullptr)) {
                then(safe);
            }
        }
        std::string waits() const {
            return std::string(host.settling ? "waits" : "-") + (session.busy() ? " busy" : "");
        }
        void answer(std::vector<std::string> words, std::vector<std::string> readings = {}) {
            auto result = resultFor(backend.submitted.back(), std::move(words), std::move(readings));
            session.onResult(result);
        }
        std::string state() const {
            return host.committed + "|" + host.selected + "|" + host.view.preeditText();
        }
        std::string passed() const { // to the application
            return std::to_string(host.forwarded.size());
        }
    };
    {
        // A selection that is changed; what is typed meanwhile comes after it.
        Case c(config, "前。", "ひらがな");
        c.session.processKey(edit);
        c.session.processKey(Key::character('2')); // カタカナ
        expect("settle-waits", c.waits() + c.state(), "waits busy前。|ひらがな|");
        expect("settle-wants", c.session.wantsKey(Key::character('a')) ? "y" : "n", "y");
        typeKeys(c.session, "ame");
        expect("settle-untouched", c.state(), "前。|ひらがな|");
        c.settle(true);
        expect("settle-changed", c.waits() + c.state(), "-前。ヒラガナ||あめ");
        // Refused: it stays, and what was typed ahead goes nowhere.
        Case d(config, "前。", "ひらがな");
        d.session.processKey(edit);
        d.session.processKey(Key::character('2'));
        typeKeys(d.session, "ame");
        d.session.processKey(enter);
        d.settle(false);
        expect("settle-refused", d.waits() + d.state() + d.host.notified + d.passed(),
               "-前。|ひらがな|" + refused + "0");
        expect("settle-refused-undo", d.session.wantsKey(undo) ? "y" : "n", "n");
        typeKeys(d.session, "a");
        expect("settle-refused-then", d.host.view.preeditText(), "あ");
    }
    for (const int how : {0, 1, 2}) {
        // Given up before that: an answer that comes later changes nothing.
        Case c(config, "前。", "ひらがな");
        c.session.processKey(edit);
        c.session.processKey(Key::character('2'));
        if (how == 0) {
            c.session.processKey(escape);
            expect("settle-escape-tells", std::to_string(c.host.unsettled), "1");
        } else if (how == 1) {
            c.session.reset();
        } else {
            c.session.abandon();
        }
        expect("settle-given-up " + std::to_string(how), c.session.busy() ? "y" : "n", "n");
        c.settle(how != 1);
        expect("settle-too-late " + std::to_string(how), c.state() + c.host.notified,
               "前。|ひらがな|");
    }
    {
        // Converted again: the selection goes once its reading is known.
        Case c(config, "前の", "記者");
        c.session.processKey(henkan);
        c.session.processKey(Key::special(S::Space));
        expect("settle-reading", c.waits(), "- busy");
        c.answer({"きしゃ"});
        expect("settle-again-waits", c.waits() + c.state(), "waits busy前の|記者|");
        c.settle(true);
        expect("settle-again", c.state(), "前の||きしゃ");
        c.answer({"記者", "汽車"});
        expect("settle-again-ahead", c.state(), "前の||汽車");
        Case d(config, "前の", "記者");
        d.session.processKey(henkan);
        d.session.processKey(enter); // (it would replace the selection)
        d.answer({"きしゃ"});
        d.settle(false);
        expect("settle-again-refused", d.waits() + d.state() + d.host.notified + d.passed(),
               "-前の|記者|" + refused + "0");
        Case e(config, "前の", "記者");
        e.session.processKey(henkan);
        e.session.processKey(enter);
        e.answer({});
        expect("settle-no-reading", e.waits() + e.state() + e.host.notified + e.passed(),
               "-前の|記者|読みが分かりません0");
    }
    for (const char number : {'1', '2', '9'}) {
        // Where that is known at a key only (this one goes up soon), it comes before
        // anything is asked: converted again, in hiragana, or refused.
        Case c(config, "前の", "記者");
        c.host.atKeys = true;
        c.session.processKey(edit);
        c.session.processKey(Key::character(number == '9' ? '2' : number));
        const std::string name = std::string("settle-at-keys ") + number;
        expect(name, c.waits() + c.state() + std::to_string(c.backend.submitted.size()),
               "waits busy前の|記者|0");
        c.settle(number != '9');
        if (number == '9') {
            expect(name + " refused",
                   c.waits() + c.state() + c.host.notified +
                       std::to_string(c.backend.submitted.size()),
                   "-前の|記者|" + refused + "0");
            continue;
        }
        expect(name + " asks", c.waits() + std::to_string(c.backend.submitted.size()), "- busy1");
        c.answer({"きしゃ"});
        expect(name + " again", c.waits() + c.state(), "waits busy前の|記者|");
        c.settle(true);
        expect(name + " done", c.state(), number == '1' ? "前の||きしゃ" : "前のきしゃ||");
    }
    {
        // The same with another style; the caret goes back if there is none.
        auto styles = config;
        styles.keymap.set(aster::KeyAction::Restyle, {*aster::parseKeyBinding("F8")});
        for (const bool finds : {true, false}) {
            Case c(styles, "", "行く。");
            c.host.atKeys = true;
            c.session.processKey(Key::special(S::F8));
            expect("settle-at-keys restyle", c.waits() + std::to_string(c.backend.submitted.size()),
                   "waits busy0");
            c.settle(true);
            expect("settle-at-keys restyle asks", std::to_string(c.backend.submitted.size()), "1");
            const int before = c.host.unsettled;
            if (finds) {
                c.answer({"行きます。"}, {"polite", "1", "0"});
                c.settle(true);
            } else {
                c.answer({});
            }
            expect("settle-at-keys restyle done",
                   c.state() + std::to_string(c.host.unsettled - before),
                   finds ? "行きます。||0" : "|行く。|1");
        }
    }
    {
        // Left of the caret: that is made sure of before anything is asked.
        Case c(config, "東京", "");
        c.session.processKey(edit);
        expect("settle-left-first", c.waits() + std::to_string(c.backend.submitted.size()),
               "waits busy0");
        c.settle(true);
        expect("settle-left-asks", c.waits() + std::to_string(c.backend.submitted.size()),
               "- busy1");
        c.answer({"とうきょう"});
        c.answer({});
        expect("settle-left", c.waits() + c.state(), "- busy||とうきょう");
        c.session.processKey(escape);
        expect("settle-left-escape", c.state(), "東京||");
        Case d(config, "東京", "");
        d.session.processKey(edit);
        d.settle(false);
        expect("settle-left-refused",
               d.waits() + d.state() + d.host.notified + std::to_string(d.backend.submitted.size()),
               "-東京||" + refused + "0");
        // It cannot be read, or is given up: the host is told that it stays.
        for (const bool gives : {false, true}) {
            Case e(config, "東京", "");
            e.session.processKey(edit);
            e.settle(true);
            if (gives) {
                e.session.processKey(escape);
            } else {
                e.answer({});
            }
            expect(std::string("settle-left-stays") + (gives ? "-escape" : ""),
                   e.waits() + e.state() + std::to_string(e.host.unsettled), "-東京||1");
        }
        // Letters, for which nothing is asked.
        Case f(config, "I am kyouha", "");
        f.session.processKey(edit);
        expect("settle-letters-waits", f.waits() + f.state(), "waits busyI am kyouha||");
        f.settle(true);
        expect("settle-letters", f.state(), "I am ||きょうは");
    }
    {
        // Proofread text.
        Key fix = Key::character('H');
        fix.ctrl = fix.shift = true;
        for (const bool safe : {true, false}) {
            Case c(config, "前。", "以外と簡単だ。");
            c.session.processKey(fix);
            c.answer({"意外"}, {"0 2"});
            c.session.processKey(enter);
            expect("settle-proof-waits", c.waits() + c.host.committed + c.host.selected,
                   "waits busy前。以外と簡単だ。");
            c.settle(safe);
            expect("settle-proof", c.waits() + c.state() + c.host.notified,
                   safe ? "-前。意外と簡単だ。||1 か所を直しました（Ctrl+BackSpace で戻せます）"
                        : "-前。|以外と簡単だ。|" + refused);
        }
    }
    {
        // The application tells no more than the end of a long text: it cannot
        // be taken back, and the key deletes nothing. The next one is as ever.
        Case c(config, "前。", "ひらがなとかな");
        c.session.processKey(edit);
        c.session.processKey(Key::character('2'));
        c.settle(true);
        c.host.tellsUpTo = 3;
        expect("undo-end-wants", c.session.wantsKey(undo) ? "y" : "n", "y");
        expect("undo-end-takes", c.session.processKey(undo) ? "y" : "n", "y");
        expect("undo-end", c.state() + c.host.notified,
               "前。ヒラガナトカナ||ここでは戻せません。アプリの「元に戻す」（Ctrl+Z など）を使ってください");
        expect("undo-end-again", c.session.wantsKey(undo) ? "y" : "n", "n");
        // Something else is there: the key is the application's.
        Case d(config, "前。", "ひらがなとかな");
        d.session.processKey(edit);
        d.session.processKey(Key::character('2'));
        d.settle(true);
        d.host.committed = "前。ヒラガナ";
        expect("undo-other", d.session.wantsKey(undo) ? "y" : "n", "n");
        d.host.committed.clear();
        expect("undo-empty", d.session.wantsKey(undo) ? "y" : "n", "n");
    }
}

// Other words for a selected one (言い換え).
void rephraseTests() {
    using aster::Key;
    using S = aster::Key::Sym;
    const std::map<std::string, std::vector<std::string>> words = {
        {"重要", {"大切", "必要"}},
        {"重要な", {"大切な", "必要な", "意義深い"}},
        {"危険", {"危機", "深刻"}},
        {"危険な", {"危ない", "深刻な"}},
        {"難しい", {"苦しい", "困難な"}},
        {"美しい", {"愛らしい", "きれいな", "格好いい"}},
        {"検討", {"考慮", "検査"}},
        {"検討する", {"検査する", "調べる"}},
        {"使う", {"用いる", "使用する"}},
        {"考え", {"意見", "思い"}},
        {"上", {"頂上"}},
        {"楽", {"簡単"}},
        {"楽しい", {"面白い"}},
        {"問題", {"課題"}},
        {"ま", {"間"}},
        {"とても", {"非常に"}},
        {"手伝", {"支援"}},
        {"優しい", {"優しい", "親しい"}},
        {"荒い", {"荒い"}},
    };
    auto said = [&](const char *text, const char *after = "") {
        std::string out;
        for (const auto &found : aster::rephrase(aster::toU32(text), aster::toU32(after),
                                                 [&](const std::string &word) {
                                                     return FakeHost::synonymsIn(words, word);
                                                 })) {
            out += (out.empty() ? "" : " ") + found.text +
                   (found.word == found.text ? "" : "=" + found.word);
        }
        return out;
    };
    // What stands behind the word stays, and decides which words there are.
    expect("rephrase-noun", said("危険", "が迫る"), "危機 深刻");
    expect("rephrase-na", said("危険", "な場所"), "深刻");
    expect("rephrase-na-all", said("危険な", "場所"), "危ない 深刻な=深刻");
    expect("rephrase-not-na", said("問題", "ない") + "|" + said("問題", "なら") + "|" + said("問題なら"),
           "課題|課題|課題なら=課題");
    expect("rephrase-behind", said("重要なのは"), "大切なのは=大切 必要なのは=必要 意義深いのは=意義深い");
    expect("rephrase-suru", said("検討", "する") + "|" + said("検討した") + "|" + said("検討", "が要る"),
           "検査|検査した=検査|考慮 検査");
    expect("rephrase-suru-verb", said("検討する"), "検査する 調べる");
    expect("rephrase-verb", said("使うのは"), "用いるのは=用いる 使用するのは=使用する");
    // An adjective, and what is one with な.
    expect("rephrase-adjective", said("難しい", "問題") + "|" + said("難しい", "。") + "|" +
                                     said("難しい", "です") + "|" + said("難しい", "ところ") + "|" +
                                     said("難しい", "と思う") + "|" + said("難しい"),
           "苦しい 困難な=困難|苦しい 困難だ=困難|苦しい 困難|苦しい 困難な=困難|"
           "苦しい 困難だ=困難|苦しい 困難だ=困難");
    expect("rephrase-adjective-forms", said("美しく", "咲く") + "|" + said("美しかった"),
           "愛らしく=愛らしい|愛らしかった=愛らしい");
    // (A word is none for itself.)
    expect("rephrase-itself", said("優しく", "笑う") + "|" + said("優しい") + "|" + said("荒く"),
           "親しく=親しい|親しい|");
    // 上がる is not 上 and がる, 考えた not 考え and た.
    expect("rephrase-other-word",
           said("上がる") + said("上がって") + said("考えた") + said("まだ") + said("手伝って") + "|" +
               said("楽しかった") + "|" + said("考えが"),
           "|面白かった=面白い|意見が=意見 思いが=思い");
    expect("rephrase-more", said("重要な問題") + said("abc") + said("、") + said(""), "");
    expect("rephrase-long",
           said(aster::toU8(U"検討" + std::u32string(aster::kMaxRephrased - 2, U'し')).c_str()) + "|" +
               said(aster::toU8(U"検討" + std::u32string(aster::kMaxRephrased - 1, U'し')).c_str()),
           "|");

    aster::SessionConfig config;
    config.enablePrediction = false;
    Key edit = Key::character(';'); // EditSelection
    edit.alt = true;
    Key undo = Key::special(S::BackSpace);
    undo.ctrl = true;
    struct Case {
        FakeBackend backend;
        FakeHost host;
        aster::Session session;
        Case(const aster::SessionConfig &config, const std::string &selected,
             const std::map<std::string, std::vector<std::string>> &words)
            : session(backend, host, config) {
            host.tells = true;
            host.committed = "前。";
            host.selected = selected;
            host.synonyms = words;
            host.meanings = {{"大切", "たいせつなこと"}, {"使用", "つかうこと"}};
        }
        std::string state() const { return host.committed + "|" + host.selected; }
        std::string menu() const {
            std::string names;
            for (const auto &candidate : host.view.candidates) {
                names += (names.empty() ? "" : " ") + candidate.text;
            }
            return names;
        }
        void digit(size_t number) {
            session.processKey(Key::character(static_cast<char>('0' + number)));
        }
    };
    {
        Case c(config, "重要な", words);
        c.host.after = "点";
        expect("rephrase-wants", c.session.wantsKey(edit) ? "y" : "n", "y");
        c.session.processKey(edit);
        const std::string first = c.menu();
        const size_t count = c.host.view.candidates.size();
        expect("rephrase-listed", c.host.view.candidates.back().text + " " +
                                      c.host.view.candidates.back().comment,
               "言い換え 大切な、必要な、意義深い");
        c.digit(count);
        expect("rephrase-words", c.menu(), "大切な 必要な 意義深い");
        expect("rephrase-aux", c.host.view.aux + " " + c.host.view.description,
               "「重要な」の言い換え たいせつなこと");
        expect("rephrase-nothing-yet", c.state(), "前。|重要な");
        // Back to what may be done, and then out of it.
        c.session.processKey(Key::special(S::Escape));
        expect("rephrase-back", c.menu() + " " + std::to_string(c.host.view.selected),
               first + " " + std::to_string(count - 1));
        c.session.processKey(Key::special(S::Return));
        expect("rephrase-again", c.menu(), "大切な 必要な 意義深い");
        c.session.processKey(Key::special(S::BackSpace));
        c.session.processKey(Key::special(S::Escape));
        expect("rephrase-closed", c.menu() + c.state(), "前。|重要な");
        // Alt+; closes both.
        c.session.processKey(edit);
        c.digit(count);
        c.session.processKey(edit);
        expect("rephrase-closed-both", c.menu() + c.state(), "前。|重要な");
        c.session.processKey(edit);
        c.digit(count);
        expect("rephrase-letter", c.session.processKey(Key::character('a')) ? c.state() : "passed",
               "前。|重要な");
        c.digit(4); // (there are three)
        c.session.processKey(Key::special(S::Down));
        expect("rephrase-next", std::to_string(c.host.view.selected) + c.host.view.description, "1");
        c.session.processKey(Key::special(S::Return));
        expect("rephrase-done", c.state() + c.menu(), "前。必要な|");
        expect("rephrase-undo-wants", c.session.wantsKey(undo) ? "y" : "n", "y");
        c.session.processKey(undo);
        expect("rephrase-undone", c.state(), "前。重要な|");
        expect("rephrase-learned", std::to_string(c.backend.recorded.size()), "0");
    }
    {
        // By the mouse, and with another text selected by then.
        Case c(config, "使う", words);
        c.host.synonyms["使う"] = {"用いる", "使用する", "役立てたりする"};
        c.session.processKey(edit);
        expect("rephrase-listed-some", c.host.view.candidates.back().comment, "用いる、使用する…");
        c.session.processKey(edit);
        c.host.synonyms = words;
        c.session.processKey(edit);
        c.session.selectCandidate(static_cast<int>(c.host.view.candidates.size()) - 1);
        expect("rephrase-clicked", c.menu(), "用いる 使用する");
        c.session.processKey(Key::special(S::Down));
        expect("rephrase-suru-meaning", c.host.view.description, "つかうこと");
        c.session.selectCandidate(2);
        expect("rephrase-no-third", c.menu(), "用いる 使用する");
        c.host.selected = "別";
        c.session.selectCandidate(1);
        expect("rephrase-moved", c.state() + c.menu(), "前。|別");
    }
    {
        // More words than a page has: the digits are those of the page shown.
        Case c(config, "使う", words);
        c.host.synonyms["使う"] = {"一", "二", "三", "四", "五", "六", "七", "八", "九", "十", "壱", "弐"};
        c.session.processKey(edit);
        c.session.selectCandidate(static_cast<int>(c.host.view.candidates.size()) - 1);
        auto shown = [&] {
            return std::to_string(c.host.view.candidates.size()) + " " +
                   std::to_string(c.host.view.pageSize) + " " + std::to_string(c.host.view.selected) +
                   " " + c.host.view.aux;
        };
        expect("rephrase-pages", shown(), "12 10 0 「使う」の言い換え  [1/2]");
        c.session.processKey(Key::special(S::PageDown));
        expect("rephrase-second-page", shown(), "12 10 10 「使う」の言い換え  [2/2]");
        c.digit(3); // (there are two)
        expect("rephrase-second-page-third", c.state(), "前。|使う");
        c.digit(2);
        expect("rephrase-second-page-digit", c.state() + c.menu(), "前。弐|");
    }
    {
        // Not listed: no other word is known, or it is a password.
        for (const char *text : {"未知", "重要な問題", ""}) {
            Case c(config, text, words);
            if (c.session.wantsKey(edit)) {
                c.session.processKey(edit);
            }
            expect(std::string("rephrase-not-listed ") + text,
                   c.menu().find("言い換え") == std::string::npos ? "y" : "n", "y");
        }
        aster::SessionConfig own = config;
        own.keymap.set(aster::KeyAction::Rephrase, {*aster::parseKeyBinding("Control+Shift+t")});
        Key rephrase = Key::character('T');
        rephrase.ctrl = rephrase.shift = true;
        Case c(own, "使う", words);
        expect("rephrase-own-key", c.session.wantsKey(rephrase) ? "y" : "n", "y");
        c.session.processKey(rephrase);
        expect("rephrase-own-key-words", c.menu(), "用いる 使用する");
        c.session.processKey(Key::special(S::Escape)); // (there is no list behind)
        expect("rephrase-own-key-closed", c.menu() + c.state(), "前。|使う");
        c.session.processKey(rephrase);
        c.digit(2);
        expect("rephrase-own-key-done", c.state(), "前。使用する|");
        c.host.selected = "未知";
        expect("rephrase-own-key-nothing", c.session.wantsKey(rephrase) ? "y" : "n", "n");
        c.host.selected = "使う";
        c.host.isSensitive = true;
        expect("rephrase-sensitive", c.session.wantsKey(rephrase) ? "y" : "n", "n");
    }
    {
        // A verb in the form it is in, whatever stands behind the selection.
        Case c(config, "使っ", words);
        c.host.synonyms = {{"使う", {"用いる w1", "使用する wS", "働かせる w1"}}};
        c.host.after = "ている";
        c.session.processKey(edit);
        c.digit(c.host.view.candidates.size());
        expect("rephrase-verb-form", c.menu(), "用い 使用し 働かせ");
        c.session.processKey(Key::special(S::Down));
        expect("rephrase-verb-meaning", c.host.view.description, "つかうこと");
        c.session.processKey(Key::special(S::Return));
        expect("rephrase-verb-done", c.state(), "前。使用し|");
        c.session.processKey(undo);
        expect("rephrase-verb-undone", c.state(), "前。使っ|");
    }
    aster::Dictionary data;
    expect("rephrase-data", data.load(std::string(ASTER_SOURCE_DIR) + "/data/synonyms.tsv") ? "y" : "n",
           "y");
    auto has = [&](const char *word, const char *other) {
        const auto found = data.lookup(word, 20);
        return std::any_of(found.begin(), found.end(),
                           [&](const auto &entry) { return entry.word == other; });
    };
    for (const auto &[word, other] : std::vector<std::pair<const char *, const char *>>{
             {"重要", "大切"}, {"重要な", "大切な"}, {"難しい", "困難な"}, {"使う", "使用する"},
             {"検討", "考慮"}, {"調べる", "調査する"}, {"とても", "非常に"}}) {
        expect(std::string("rephrase-data ") + word, has(word, other) ? "y" : "n", "y");
    }
    size_t many = 0;
    std::string last;
    size_t of = 0;
    data.forEach([&](std::string_view word, std::string_view, std::string_view) {
        of = word == last ? of + 1 : 1;
        last = word;
        many = std::max(many, of);
    });
    expect("rephrase-data-many", std::to_string(many), "10"); // (as many as there are digits)
    // The letters of verbs are those that src/conjugation.h has, and of how they end.
    auto fits = [](std::string_view verb, char type) {
        const auto ending = aster::verbEnding(type, aster::VerbForm::Base);
        return type == '-' || (ending && aster::toU32(verb).ends_with(*ending));
    };
    size_t verbs = 0;
    std::string wrong;
    data.forEach([&](std::string_view word, std::string_view other, std::string_view rest) {
        const size_t tab = rest.find('\t');
        if (tab == std::string_view::npos) {
            return;
        }
        ++verbs;
        const std::string_view letters = rest.substr(tab + 1);
        if (letters.size() != 2 || !fits(word, letters[0]) || !fits(other, letters[1])) {
            wrong += std::string(word) + " " + std::string(other) + " " + std::string(letters) + "\n";
        }
    });
    expect("rephrase-data-verbs", std::string(verbs > 60000 ? "many" : "few") + wrong, "many");
    const aster::SynonymsOf inData = [&](const std::string &word) {
        std::vector<aster::Synonym> found;
        for (const auto &entry : data.lookup(word, 20)) {
            found.push_back({entry.word, entry.extra});
        }
        return found;
    };
    for (const auto &[text, after, want] :
         std::vector<std::tuple<const char *, const char *, const char *>>{
             {"考えた", "", "考慮した"},
             {"使って", "", "用いて"},
             {"使えない", "", "利用できない"},
             {"行われた", "", "実施された"},
             {"買い", "に行く", "購入し"},
             {"読んだ", "", "読み上げた"},
             {"見せ", "た", "示し"},
             {"調べている", "", "調査している"}}) {
        const auto found = aster::rephrase(aster::toU32(text), aster::toU32(after), inData);
        expect("rephrase-data-form " + std::string(text),
               std::any_of(found.begin(), found.end(),
                           [&](const auto &other) { return other.text == want; })
                   ? "y"
                   : found.empty() ? "nothing" : found.front().text + " ...",
               "y");
    }
}

// How verbs are conjugated.
void conjugationTests() {
    using aster::VerbForm;
    // In the order of VerbForm; what is also written behind a "/".
    auto forms = [](const char *stem, char type) {
        std::string out;
        for (size_t i = 0; i < aster::kVerbForms; ++i) {
            const auto form = static_cast<VerbForm>(i);
            const auto ending = aster::verbEnding(type, form);
            out += (i ? " " : "") + (ending ? stem + aster::toU8(*ending) : std::string("-"));
            for (const auto other : aster::otherVerbEndings(type, form)) {
                out += "/" + std::string(stem) + aster::toU8(other);
            }
        }
        return out + (aster::isVoiced(type) ? " (だ)" : "");
    };
    const std::vector<std::tuple<const char *, char, const char *>> verbs = {
        {"見", '1', "見る 見 見 見 見 見られ 見させ 見られ 見れ 見よう 見る"},
        {"書", 'k', "書く 書き 書い 書か 書か 書かれ 書かせ 書け 書け 書こう 書く"},
        {"行", 'q', "行く 行き 行っ 行か 行か 行かれ 行かせ 行け 行け 行こう 行く"},
        {"泳", 'g', "泳ぐ 泳ぎ 泳い 泳が 泳が 泳がれ 泳がせ 泳げ 泳げ 泳ごう 泳ぐ (だ)"},
        {"話", 's', "話す 話し 話し 話さ 話さ 話され 話させ 話せ 話せ 話そう 話す"},
        {"打", 't', "打つ 打ち 打っ 打た 打た 打たれ 打たせ 打て 打て 打とう 打つ"},
        {"死", 'n', "死ぬ 死に 死ん 死な 死な 死なれ 死なせ 死ね 死ね 死のう 死ぬ (だ)"},
        {"飛", 'b', "飛ぶ 飛び 飛ん 飛ば 飛ば 飛ばれ 飛ばせ 飛べ 飛べ 飛ぼう 飛ぶ (だ)"},
        {"読", 'm', "読む 読み 読ん 読ま 読ま 読まれ 読ませ 読め 読め 読もう 読む (だ)"},
        {"取", 'r', "取る 取り 取っ 取ら 取ら 取られ 取らせ 取れ 取れ 取ろう 取る"},
        {"いらっしゃ", 'l',
         "いらっしゃる いらっしゃい/いらっしゃり いらっしゃっ いらっしゃら いらっしゃら - - - いらっしゃれ "
         "- いらっしゃる"},
        {"買", 'w', "買う 買い 買っ 買わ 買わ 買われ 買わせ 買え 買え 買おう 買う"},
        {"問", 'u', "問う 問い 問う 問わ 問わ 問われ 問わせ 問え 問え 問おう 問う"},
        {"", 'C', "くる き き こ こ こられ こさせ こられ くれ こよう くる"},
        {"検討", 'S',
         "検討する 検討し 検討し 検討し 検討せ 検討され 検討させ 検討でき/検討出来 検討すれ 検討しよう "
         "検討す/検討する"},
        {"愛", 'a',
         "愛する 愛し 愛し 愛さ/愛し 愛さ/愛せ 愛され/愛せられ 愛させ 愛せ 愛すれ/愛せ 愛そう 愛す/愛する"},
        {"達", 'd',
         "達する 達し 達し 達し/達さ 達せ/達さ 達せられ/達され 達させ - 達すれ 達しよう 達す/達する"},
        {"反", 'e',
         "反する 反し 反し 反し/反さ 反せ/反さ 反され/反せられ 反させ - 反すれ 反しよう 反す/反する"},
        {"信", 'Z',
         "信ずる 信じ 信じ 信じ 信じ/信ぜ 信じられ/信ぜられ 信じさせ 信じられ 信じれ/信ずれ 信じよう "
         "信ず/信ずる"},
        // 叶える is another verb.
        {"叶", 'W', "叶う 叶い 叶っ 叶わ 叶わ 叶われ 叶わせ - 叶え 叶おう 叶う"},
        {"進", 'M', "進む 進み 進ん 進ま 進ま 進まれ 進ませ - 進め 進もう 進む (だ)"},
        {"?", '?', "- - - - - - - - - - -"},
    };
    for (const auto &[stem, type, want] : verbs) {
        expect(std::string("conjugate ") + type, forms(stem, type), want);
    }
    for (const char type : aster::kVerbTypes) {
        expect(std::string("conjugate-known ") + type,
               aster::verbEnding(type, VerbForm::Base) ? "y" : "n", "y");
    }
}

// Verbs in the form that is there, said in other words.
void rephraseVerbTests() {
    const std::map<std::string, std::vector<std::string>> words = {
        {"考える", {"思う 1w", "考慮する 1S", "見る 11"}},
        {"考え", {"意見", "案"}},
        {"使う", {"用いる w1", "使用する wS"}},
        {"読む", {"目を通す ms", "学ぶ mb"}},
        {"飛ぶ", {"舞う bw", "泳ぐ bg"}},
        {"行く", {"向かう qw", "赴く qk"}},
        {"行う", {"実施する wS", "やる wr"}},
        {"検討する", {"考える S1", "吟味する SS", "練る Sr"}},
        {"検討", {"考慮", "吟味"}},
        {"買う", {"購入する wS", "求める w1"}},
        {"言う", {"おっしゃる wl", "述べる w1", "話す ws"}},
        {"ある", {"存在する rS", "いる r1", "御座る rl"}},
        {"いる", {"ある 1r"}},
        {"到達する", {"届く SK", "着く Sk", "達する Sd"}},
        {"叶う", {"実現する WS"}},
        {"生む", {"産む mm"}},
        {"生まれる", {"誕生する 1S"}},
        {"愛する", {"好む am", "慕う aw"}},
        {"応じる", {"応ずる 1Z", "答える 11"}},
        {"改める", {"変える 11", "直す 1s"}},
        {"改めて", {"新たに", "また"}},
        {"よく", {"十分に"}},
        {"いたる", {"着く rk"}},
        {"いたって", {"とても"}},
        {"見る", {"眺める 11", "目にする 1S"}},
        {"見直し", {"再検討", "再考"}},
        {"好く", {"愛する ka"}},
        {"好き", {"好み"}},
        {"好きな", {"お気に入りな"}},
        {"引越する", {"移る Sr"}},
        {"引越し", {"転居"}},
        {"よむ", {"読書する -S"}},
        {"なる", {"変わる rr"}},
        {"立てる", {"打ち立てる 11"}},
        {"わかる", {"理解する rS"}},
        {"理解する", {"わかる Sr"}},
        {"掛け合う", {"交渉する wS"}},
        {"求める", {"欲する 1d"}},
    };
    auto said = [&](const std::string &text, const std::string &after) {
        std::string out;
        for (const auto &found : aster::rephrase(aster::toU32(text), aster::toU32(after),
                                                 [&](const std::string &word) {
                                                     return FakeHost::synonymsIn(words, word);
                                                 })) {
            out += (out.empty() ? "" : " ") + found.text;
        }
        return out;
    };
    const std::vector<std::tuple<const char *, const char *, const char *>> cases = {
        // With all that goes with it, with some, and with none of it.
        {"考えた", "。", "思った 考慮した 見た"},
        {"考え", "た。", "思っ 考慮し 見"},
        {"考えていました", "。", "思っていました 考慮していました 見ていました"},
        {"考えて", "いました。", "思って 考慮して 見て"},
        {"考えたので", "", "思ったので 考慮したので 見たので"},
        {"考えて下さい", "", "思って下さい 考慮して下さい 見て下さい"},
        {"考えちゃった", "", "思っちゃった 考慮しちゃった 見ちゃった"},
        {"考えとく", "", "思っとく 考慮しとく 見とく"},
        // Every form.
        {"考えます", "", "思います 考慮します 見ます"},
        {"考えたい", "", "思いたい 考慮したい 見たい"},
        {"考えながら", "", "思いながら 考慮しながら 見ながら"},
        {"考え直す", "", "思い直す 考慮し直す 見直す"},
        {"考えやすい", "", "思いやすい 考慮しやすい 見やすい"},
        {"考えない", "", "思わない 考慮しない 見ない"},
        {"考えずに", "", "思わずに 考慮せずに 見ずに"},
        {"考えぬまま", "", "思わぬまま 考慮せぬまま 見ぬまま"},
        {"考えられた", "", "思われた 考慮された 見られた"},
        {"考えられない", "", "思えない 考慮できない 見られない"},
        {"考えさせられた", "", "思わせられた 考慮させられた 見させられた"},
        {"考えさせる", "", "思わせる 考慮させる 見させる"},
        {"考えれば", "", "思えば 考慮すれば 見れば"},
        {"考えよう", "", "思おう 考慮しよう 見よう"},
        {"考えるべき", "", "思うべき 考慮すべき 見るべき"},
        {"使って", "", "用いて 使用して"},
        {"使われて", "", "用いられて 使用されて"},
        {"使えない", "", "用いられない 使用できない"},
        {"使えば", "", "用いれば 使用すれば"},
        {"使おうと", "する", "用いようと 使用しようと"},
        {"使わ", "ない", "用い 使用し"},
        {"検討した", "", "考えた 吟味した 練った"},
        {"検討したほうが", "いい", "考えたほうが 吟味したほうが 練ったほうが"},
        {"検討できる", "", "考えられる 吟味できる 練れる"},
        {"検討出来る", "", "考えられる 吟味できる 練れる"},
        {"検討すべき", "", "考えるべき 吟味すべき 練るべき"},
        {"検討するべき", "", "考えるべき 吟味すべき 練るべき"},
        {"検討せず", "", "考えず 吟味せず 練らず"},
        // Of what is not selected nothing changes.
        {"検討し", "た", "考え 吟味し 練っ"},
        {"検討", "した", "吟味"},
        {"読んだ", "", "目を通した 学んだ"},
        {"読ん", "だ", "学ん"},
        {"飛んで", "いく", "舞って 泳いで"},
        // Two verbs that are written so.
        {"行った", "", "向かった 実施した 赴いた やった"},
        {"行かない", "", "向かわない 赴かない"},
        {"行わない", "", "実施しない やらない"},
        // As other verbs are not: いらっしゃいます, 有さない, 応ぜず.
        {"言います", "", "おっしゃいます 述べます 話します"},
        {"言いたい", "", "おっしゃりたい 述べたい 話したい"},
        {"言われた", "", "述べられた 話された"},
        {"愛さない", "", "好まない 慕わない"},
        {"愛しない", "", "好まない 慕わない"},
        {"応じず", "", "答えず"}, // (応じず itself)
        {"応じた", "", "答えた"},
        // 届けない, 着けない: only what is said.
        {"到達した", "", "届いた 着いた 達した"},
        {"到達できない", "", "着けない"},
        {"叶った", "", "実現した"},
        {"叶えた", "", ""},
        {"掛け合わせた", "", ""},
        {"あった", "", "存在した いた"},
        {"あります", "", "存在します います 御座います"},
        {"あって", "", "存在して いて"},
        {"あり", "、", "存在し"},
        {"いた", "", "あった"},
        {"いない", "", ""},
        {"いている", "", ""},
        {"理解できない", "", ""},
        {"わからない", "", "理解しない"},
        // The longest verb, and one of its own.
        {"生まれた", "", "誕生した"},
        {"生んだ", "", "産んだ"},
        // Before a comma it may be a noun, too, and then only that.
        {"考え", "、", "思い 考慮し 見 意見 案"},
        {"考え", "が", "意見 案"},
        {"考え", "に行く", "思い 考慮し 見 意見 案"},
        {"検討し", "、", "考え 吟味し 練り"},
        {"検討し", "決める", "考え 吟味し 練り"},
        {"使わせ", "、", "用いさせ 使用させ"},
        {"使われ", "、", "用いられ 使用され"},
        {"使え", "、", ""},
        // (考え and よう, みたい of a noun)
        {"考えよう", "がない", ""},
        {"考えたそうだ", "", ""},
        {"使ったそうだ", "", "用いたそうだ 使用したそうだ"},
        // Words of their own.
        {"改めて", "考える", "新たに また 変えて 直して"},
        {"改めた", "", "変えた 直した"},
        {"いたって", "元気", "とても"},
        {"見直し", "が要る", "再検討 再考"},
        {"見直した", "", "眺め直した 目にし直した"},
        {"好き", "、", "好み 愛し"},
        {"好いた", "", "愛した"},
        {"引越し", "。", "転居 移り"},
        {"立て続けに", "", ""},
        {"なるほど", "、", ""},
        {"なるべく", "早く", ""},
        {"なる", "ほど", "変わる"},
        // In kana it may be another verb: only as it is in a dictionary.
        {"よむ", "", "読書する"},
        {"よんだ", "", ""},
        // No verb: other words behind it.
        {"考えたつ", "", ""},
        {"使い道", "", ""},
        {"買いた", "たく", ""},
        {"求め", "", ""},
        {"求めた", "", "欲した"},
    };
    for (const auto &[text, after, want] : cases) {
        expect("rephrase-form " + std::string(text) + "|" + after, said(text, after), want);
    }
}

// Having a language model on this computer write a text in another way: what is
// sent and what is made of the answer, with a server that only stands in for one.
// What sends something over the network does so with curl (on Windows, with WinHTTP).
bool haveCurl() {
#ifdef _WIN32
    return true;
#else
    std::string_view path = std::getenv("PATH") ? std::getenv("PATH") : "";
    while (!path.empty()) {
        const size_t end = path.find(':');
        if (const std::string directory(path.substr(0, end));
            !directory.empty() && access((directory + "/curl").c_str(), X_OK) == 0) {
            return true;
        }
        path.remove_prefix(end == std::string_view::npos ? path.size() : end + 1);
    }
    return false;
#endif
}

void assistantTests() {
    using aster::Assistant;
    using aster::TestServer;
    namespace json = aster::json;
    {
        const auto value = json::parse(
            R"( {"a": [1, -2.5e3, true, null, "x\n\"\\\/\u3042\ud83d\ude00\ud83d"], "b": {"c": "d"}, "": {}} )");
        expect("json-parse", value ? "y" : "n", "y");
        if (value) {
            const auto &list = (*value)["a"];
            expect("json-values", std::to_string(list.items.size()) + list.at(0).text + list.at(1).text +
                                      list.at(2).text + list.at(3).text + list.at(4).string(),
                   "51-2.5e3truenullx\n\"\\/あ😀\uFFFD");
            expect("json-members", (*value)["b"]["c"].string() + (*value)["b"]["c"]["d"].string() +
                                       (*value)["z"].at(3)["y"].string() + list.at(0).string() +
                                       (list.at(9) ? "y" : "n"),
                   "dn");
        }
        for (const char *bad : {"", "{", "[1,", "[1 2]", "{\"a\"}", "{\"a\":}", "\"a", "\"\\x\"", "\"\\u12\"",
                                "tru", "1 2", "{\"a\":1,}", "nothing"}) {
            expect(std::string("json-bad ") + bad, json::parse(bad) ? "y" : "n", "n");
        }
        expect("json-deep", std::string(json::parse(std::string(60, '[') + std::string(60, ']')) ? "y" : "n") +
                                (json::parse(std::string(100000, '[')) ? "y" : "n"),
               "yn");
        const std::string text = "「\"\\」\n\t\x01終";
        expect("json-quote", json::quote(text), "\"「\\\"\\\\」\\n\\u0009\\u0001終\"");
        expect("json-quote-back", json::parse(json::quote(text))->string(), text);
    }
    {
        // Only this computer is written to.
        const std::pair<const char *, const char *> addresses[] = {
            {"http://localhost:11434", "http://localhost:11434/v1"},
            {" localhost:8080/ ", "http://localhost:8080/v1"},
            {"HTTP://LocalHost", "http://localhost/v1"},
            {"http://127.0.0.1:1234/v1", "http://127.0.0.1:1234/v1"},
            {"http://127.8.9.1/v1/", "http://127.8.9.1/v1"},
            {"http://[::1]:8080", "http://[::1]:8080/v1"},
            {"http://[::1]", "http://[::1]/v1"},
            {"http://localhost:8080/v1/chat/completions", "http://localhost:8080/v1"},
            {"http://localhost:8080/Llm/", "http://localhost:8080/Llm/v1"},
            {"", ""},
            {"https://localhost:8080", ""},
            {"http://example.com", ""},
            {"http://localhost.example.com:80", ""},
            {"http://localhost@example.com", ""},
            {"http://example.com/localhost", ""},
            {"http://192.168.0.2:8080", ""},
            {"http://127.0.0.1.example.com", ""},
            {"http://127.0.0", ""},
            {"http://1127.0.0.1", ""},
            {"http://127.0.0.256", ""},
            {"http://0.0.0.0:8080", ""},
            {"http://localhost:99999", ""},
            {"http://localhost:", ""},
            {"http://localhost:80 --output x", ""},
            {"http://localhost/v1?x=\"y\"", ""},
            {"file://localhost/etc/passwd", ""},
        };
        for (const auto &[url, want] : addresses) {
            expect(std::string("assistant-address ") + url, aster::assistantAddress(url).value_or(""), want);
        }
        // ollama has models that do not run on this computer.
        std::string elsewhere;
        for (const char *model : {"gpt-oss:120b-cloud", "glm-4.6:cloud", " Kimi:1T-Cloud ", "qwen3.6",
                                  "qwen3.6:latest", "cloud", "my-cloud", "cloud:7b", "my-cloud:latest", ""}) {
            elsewhere += aster::runsElsewhere(model) ? "y" : "n";
        }
        expect("assistant-elsewhere", elsewhere, "yyynnnnnnn");
        auto names = [](const char *own) {
            std::string out;
            const auto commands = aster::assistantCommands(own);
            for (size_t i = 0; i < commands.size(); ++i) {
                out += (i > 0 ? "|" : "") + commands[i].name +
                       (i < 4 ? "" : "=" + commands[i].instruction);
            }
            return out;
        };
        const std::string always = "誤字を直す|丁寧にする|短くする|英語にする";
        expect("assistant-commands", names(""), always);
        expect("assistant-commands-own", names(" 敬語 = 取引先への敬語にする。;; 関西弁にする ;=x; y= ; z＝a=b；w"),
               always + "|敬語=取引先への敬語にする。|関西弁にする=関西弁にする|z=a=b|w=w");
        expect("assistant-commands-many",
               std::to_string(aster::assistantCommands("a;b;c;d;e;f;g;h").size()), "10");
    }
    {
        // What a model may put around what it was asked for.
        const std::pair<std::pair<const char *, const char *>, const char *> answers[] = {
            {{"直した。", "治した。"}, "直した。"},
            {{"\n 直した。\n\n", "治した。"}, "直した。"},
            {{"直した。", "　治した。\n"}, "　直した。\n"},
            {{"<think>\nえっと\n</think>\n\n直した。", "治した。"}, "直した。"},
            {{"えっと</think>直した。", "治した。"}, "直した。"},
            {{"<think>えっと", "治した。"}, ""},
            {{"```\n直した。\n```", "治した。"}, "直した。"},
            {{"```text\n直\nした。\n```\n", "治\nした。"}, "直\nした。"},
            {{"<文章>\n直した。\n</文章>", "治した。"}, "直した。"},
            {{"「直した。」", "治した。"}, "直した。"},
            {{"「直した。」", "「治した。」"}, "「直した。」"},
            {{"「直」と「した」", "治とした"}, "「直」と「した」"},
            {{"\"Fixed.\"", "治した。"}, "Fixed."},
            {{"直\nした。", "治\r\nした。"}, "直\r\nした。"},
            {{"直\r\nした。", "治\rした。"}, "直\rした。"},
            {{"直\x1b[31mし\x07た\u202e。\ufeff", "治した。"}, "直[31mした。"},
            {{"", "治した。"}, ""},
            {{" \n", "治した。"}, ""},
            {{"👨\u200d👩\u200d👧です", "家族"}, "👨\u200d👩\u200d👧です"},
        };
        for (const auto &[texts, want] : answers) {
            expect(std::string("assistant-tidy ") + texts.first + " " + texts.second,
                   aster::tidyAnswer(texts.first, texts.second), want);
        }
        auto changes = [](const char32_t *before, const char32_t *after) {
            return aster::changesBetween(before, after);
        };
        expect("assistant-changes",
               changes(U"検当した結果を、月用日に本読む。", U"検討した結果を、月曜日に本を読む。"),
               "検当 → 検討、月用日 → 月曜日、本読 → 本を読");
        expect("assistant-changes-one", changes(U"この機能わ便利", U"この機能は便利") + "|" +
                                            changes(U"同じ", U"同じ") + "|" + changes(U"が", U"は") + "|" +
                                            changes(U"これはこれは", U"これは") + "|" + changes(U"", U"あ") +
                                            changes(U"あ", U""),
               "機能わ → 機能は||||"); // (one that is written anew is not listed)
        expect("assistant-changes-ends", changes(U"一緒に行くく", U"一緒に行く") + "|" +
                                             changes(U"緒に行きましょう", U"一緒に行きましょう") + "|" +
                                             changes(U"明日は一緒\nに東京へ行こ", U"明日は一緒に東京へ行こう"),
               "行くく → 行く|緒 → 一緒|緒 に → 緒に、行こ → 行こう");
        expect("assistant-changes-many",
               changes(U"あの山え登る。その川え行く。この町え帰る。どの店え入る。",
                       U"あの山へ登る。その川へ行く。この町へ帰る。どの店へ入る。"),
               "山え → 山へ、川え → 川へ、町え → 町へ、店え → 店へ");
        expect("assistant-changes-more",
               changes(U"大きな検当会議の後で、確忍作業を行い、東京国祭空港へ迎かう。",
                       U"大きな検討会議の後で、確認作業を行い、東京国際空港へ向かう。"),
               "検当会議 → 検討会議、確忍作業 → 確認作業、ほか 2 か所");
        expect("assistant-changes-anew", changes(U"遅れるから先に始めといて。", U"遅れますので、先に始めてください。"), "");
    }
    if (!haveCurl()) {
        std::cout << "no curl: what is sent to a language model is not tested\n";
        return;
    }
    {
        // Sending it.
        std::string content = "直した。", finish = "stop";
        int status = 200, refusals = 0;
        std::string failure;
        std::string models =
            R"({"object":"list","data":[{"id":"nomic-embed-text"},{"id":"big:1t-cloud"},{"id":"small:1b"},{"id":"b"}]})";
        std::mutex mutex; // (the server answers on a thread of its own)
        auto set = [&](auto &what, const auto &to) {
            std::lock_guard lock(mutex);
            what = to;
        };
        TestServer server([&](const TestServer::Request &request) -> TestServer::Reply {
            std::lock_guard lock(mutex);
            if (request.line.starts_with("GET /v1/models ")) {
                return {200, models, ""};
            }
            if (refusals > 0) {
                --refusals;
                return {400, R"({"error":{"message":"unknown field"}})", ""};
            }
            if (status != 200) {
                return {status, failure, "Location: http://127.0.0.1:1/v1/x\r\n"};
            }
            return {200, "{\"choices\":[{\"index\":0,\"message\":{\"role\":\"assistant\",\"content\":" +
                             json::quote(content) + "},\"finish_reason\":" + json::quote(finish) + "}]}", ""};
        });
        aster::Http http;
        aster::AssistantOptions options{server.address(), ""};
        auto ask = [&](const char *text = "治\nした。") {
            const auto answer = Assistant::rewrite(options, "誤りを直す", text, http);
            return answer.text + "|" + answer.error;
        };
        expect("assistant-answer", ask(), "直した。|");
        auto requests = server.requests();
        expect("assistant-asked", requests.size() == 2 ? requests[0].line + "|" + requests[1].line : "",
               "GET /v1/models HTTP/1.1|POST /v1/chat/completions HTTP/1.1");
        if (requests.size() != 2) {
            return; // (nothing below would work)
        }
        const auto sent = json::parse(requests.back().body);
        expect("assistant-sent", sent ? "y" : "n", "y");
        if (sent) {
            const auto &messages = (*sent)["messages"];
            expect("assistant-sent-fields",
                   (*sent)["model"].string() + " " + (*sent)["stream"].text + " " +
                       (*sent)["reasoning_effort"].string() + " " +
                       (*sent)["chat_template_kwargs"]["enable_thinking"].text + " " +
                       messages.at(0)["role"].string() + " " + messages.at(1)["role"].string(),
                   "small:1b false none false system user");
            expect("assistant-sent-text", messages.at(1)["content"].string(),
                   "指示: 誤りを直す\n\n<文章>\n治\nした。\n</文章>");
        }
        expect("assistant-sent-type",
               requests.back().headers.find("content-type: application/json") != std::string::npos ? "y" : "n", "y");
        // None but those that do not run here: nothing is sent.
        const size_t before = server.requests().size();
        set(models, R"({"data":[{"id":"big:1t-cloud"},{"id":"glm:cloud"}]})");
        expect("assistant-no-model", ask(), "|LLM のサーバーに、このパソコンで動くモデルがありません");
        options.model = "big:1t-cloud";
        expect("assistant-cloud", ask(),
               "|「big:1t-cloud」は使えません（ollama が、文章をこのパソコンの外に送るモデルです）");
        expect("assistant-cloud-asked", std::to_string(server.requests().size() - before), "1"); // (the list)
        options.model.clear();
        set(models, "404 page not found");
        expect("assistant-no-list", ask(), "直した。|");
        options.model = "mine";
        const size_t asked = server.requests().size();
        expect("assistant-model", ask(), "直した。|");
        expect("assistant-model-once", std::to_string(server.requests().size() - asked), "1");
        expect("assistant-model-sent", (*json::parse(server.requests().back().body))["model"].string(), "mine");
        // A server that does not know how to be told not to think.
        set(refusals, 1);
        expect("assistant-again", ask(), "直した。|");
        const auto again = json::parse(server.requests().back().body);
        expect("assistant-again-plain", (*again)["reasoning_effort"] || (*again)["chat_template_kwargs"] ? "y" : "n",
               "n");
        set(refusals, 2);
        expect("assistant-refused", ask(), "|LLM のサーバーがエラーを返しました（400）: unknown field");
        set(finish, "length");
        expect("assistant-cut", ask(), "|LLM の答えが長すぎて、途中で切れました");
        set(finish, "stop");
        set(content, "<think>");
        expect("assistant-empty", ask(), "|LLM の答えが空でした");
        set(content, "直した。");
        set(status, 404);
        set(failure, R"({"error":"model 'mine' not\nfound"})");
        expect("assistant-error", ask(), "|LLM のサーバーがエラーを返しました（404）: model 'mine' not found");
        set(failure, "<html>");
        expect("assistant-error-other", ask(), "|LLM のサーバーがエラーを返しました（404）");
        // Not to where the answer may send one.
        set(status, 302);
        expect("assistant-redirect", ask(), "|LLM のサーバーがエラーを返しました（302）");
        set(status, 200);
#ifndef _WIN32
        // Nor through a proxy.
        for (const char *name : {"http_proxy", "HTTP_PROXY", "ALL_PROXY"}) {
            setenv(name, "http://127.0.0.1:1", 1);
        }
        expect("assistant-proxy", ask(), "直した。|");
        for (const char *name : {"http_proxy", "HTTP_PROXY", "ALL_PROXY"}) {
            unsetenv(name);
        }
#endif
        options.url = "http://127.0.0.1:1";
        expect("assistant-unreachable", ask(), "|LLM のサーバーにつながりません（http://127.0.0.1:1/v1）");
        options.url = "http://example.com";
        expect("assistant-elsewhere", ask(),
               "|LLM のサーバーの設定（AssistantUrl）が、このパソコンの中のものではありません");
        // (A long one: as much as may be selected, in quotes to be escaped.)
        std::string longest;
        for (size_t i = 0; i < 500; ++i) {
            longest += "\"文";
        }
        set(content, longest);
        options.url = server.address();
        expect("assistant-long", ask("短い") == longest + "|" ? "y" : "n", "y");
        const auto lengthy = Assistant::rewrite(options, "x", longest, http);
        expect("assistant-long-sent",
               (*json::parse(server.requests().back().body))["messages"].at(1)["content"].string() ==
                       "指示: x\n\n<文章>\n" + longest + "\n</文章>" ? "y" : "n",
               "y");
        http.cancel();
        expect("assistant-cancelled", ask(), "|LLM のサーバーにつながりません（" + server.address() + "/v1）");
    }
    {
        // On a thread of its own: the last thing asked for is answered, and what is
        // not waited for any more is not worked at.
        std::mutex mutex;
        std::condition_variable changed;
        std::vector<std::string> events;
        auto note = [&](const std::string &event) {
            std::lock_guard lock(mutex);
            events.push_back(event);
            changed.notify_all();
        };
        auto wait = [&](size_t count) {
            std::unique_lock lock(mutex);
            changed.wait_for(lock, std::chrono::seconds(10), [&] { return events.size() >= count; });
            std::string out;
            for (const auto &event : events) out += event + ";";
            return out;
        };
        TestServer server([&](const TestServer::Request &request) -> TestServer::Reply {
            if (request.body.find("slow") != std::string::npos) {
                note("asked");
                note(request.gone(8000) ? "gone" : "still there");
            }
            return {200, R"({"choices":[{"message":{"content":"ok"}}]})", ""};
        });
        aster::LocalBackend backend(
            [&](aster::ConversionResult r) {
                std::string told;
                for (const auto *list : {&r.candidates, &r.learned}) {
                    for (const auto &text : *list) told += text + ",";
                }
                note(std::to_string(r.id) + (r.kind == aster::RequestKind::Assist ? "" : " other") + "=" +
                     told);
            },
            [](const std::string &) {});
        backend.setAssistant({server.address(), "m"});
        auto ask = [&](uint64_t id, const std::u32string &kana) {
            aster::ConversionRequest request;
            request.id = id;
            request.kind = aster::RequestKind::Assist;
            request.kana = kana;
            request.length = kana.size();
            backend.submit(request);
        };
        const std::u32string mark(1, aster::kSegmentsSeparator);
        ask(1, U"する" + mark + U"文");
        expect("assistant-backend", wait(1), "1=ok,;");
        if (aster::underWine()) {
            return;
        }
        ask(2, U"slow" + mark + U"文");
        expect("assistant-backend-asked", wait(2), "1=ok,;asked;");
        // (A conversion meanwhile is as quick as ever.)
        aster::ConversionRequest conversion;
        conversion.id = 3;
        conversion.kana = U"あ";
        conversion.length = 1;
        backend.submit(conversion);
        expect("assistant-backend-beside", wait(3), "1=ok,;asked;3 other=;");
        ask(4, {}); // (not waited for)
        expect("assistant-backend-stopped", wait(4), "1=ok,;asked;3 other=;gone;");
        ask(5, U"slow" + mark + U"文");
        wait(5);
        ask(6, U"する" + mark + U"文");
        expect("assistant-backend-last", wait(7), "1=ok,;asked;3 other=;gone;asked;gone;6=ok,;");
        ask(7, U"slow" + mark + U"文"); // (still running at the end)
        wait(8);
    }
}

// The same from the keys: a text is selected, what is to be done is chosen from the
// list, the answer is shown, and put in the place of the text.
void assistTests() {
    using aster::Key;
    using aster::RequestKind;
    using S = aster::Key::Sym;
    aster::SessionConfig config;
    config.enablePrediction = false;
    config.assistantCommands = {{"直す", "誤りを直す。"}, {"英語にする", "英語に翻訳する。"}};
    Key edit = Key::character(';'); // EditSelection
    edit.alt = true;
    Key undo = Key::special(S::BackSpace);
    undo.ctrl = true;
    Key copy = Key::character('c');
    copy.ctrl = true;
    struct Case {
        FakeBackend backend;
        FakeHost host;
        aster::Session session;
        Case(const aster::SessionConfig &config, const std::string &selected)
            : session(backend, host, config) {
            host.tells = true;
            host.committed = "前。";
            host.selected = selected;
        }
        std::string state() const { return host.committed + "|" + host.selected; }
        std::string lines() const {
            std::string all;
            for (const auto &candidate : host.view.candidates) {
                all += (all.empty() ? "" : "/") + candidate.text;
            }
            return all;
        }
        void key(const Key &key) {
            if (session.wantsKey(key)) {
                session.processKey(key);
            } else {
                session.keyPassed(key);
            }
        }
        // From the list to what is asked.
        void choose(const Key &edit, char number) {
            key(edit);
            key(Key::special(S::Up)); // (the last one)
            key(Key::special(S::Return));
            key(Key::character(number));
        }
        // "id is waited for: instruction|text"
        std::string asked() const {
            if (backend.submitted.empty() || backend.submitted.back().kind != RequestKind::Assist) {
                return "no";
            }
            std::u32string kana = backend.submitted.back().kana;
            std::replace(kana.begin(), kana.end(), aster::kSegmentsSeparator, U'|');
            return aster::toU8(kana);
        }
        void answer(std::vector<std::string> texts, std::vector<std::string> told = {}) {
            auto result = resultFor(backend.submitted.back(), std::move(texts), std::move(told));
            session.onResult(result);
        }
    };
    {
        Case c(config, "検当した。");
        c.key(edit);
        expect("assist-listed", c.host.view.candidates.back().text, "LLM で書き換える");
        const size_t count = c.host.view.candidates.size();
        const std::string first = c.lines();
        c.key(Key::special(S::Up));
        c.key(Key::special(S::Return));
        expect("assist-commands", c.lines() + " " + c.host.view.aux,
               "直す/英語にする LLM で書き換える: 検当した。");
        c.key(Key::special(S::Escape));
        expect("assist-back", c.lines() + std::to_string(c.host.view.selected),
               first + std::to_string(count - 1));
        c.key(Key::special(S::Return));
        c.key(Key::special(S::Space));
        expect("assist-second", std::to_string(c.host.view.selected), "1");
        c.key(Key::character('1'));
        expect("assist-asked", c.asked(), "誤りを直す。|検当した。");
        expect("assist-waiting", c.lines() + c.host.view.aux + (c.session.offering() ? "" : "?"),
               "LLM が書き換えています（直す）…  Esc でやめる");
        // Nothing takes the place of the selected text meanwhile.
        for (const Key &key : {Key::character('a'), Key::special(S::Space), Key::special(S::Return),
                               Key::special(S::Down)}) {
            expect("assist-waiting-key", c.session.processKey(key) ? c.state() : "passed", "前。|検当した。");
        }
        c.answer({"検討した。"});
        expect("assist-shown", c.lines() + " " + c.host.view.aux + " " + c.host.view.description + " " +
                                   std::to_string(c.host.view.selected) +
                                   (c.host.view.conversion ? " numbers" : ""),
               "検討した。 直す: Enter で置き換え  Esc でやめる 変わるところ: 検当 → 検討 -1");
        expect("assist-nothing-yet", c.state(), "前。|検当した。");
        c.key(Key::character('1')); // (there are no numbers)
        c.key(Key::special(S::Down));
        expect("assist-one-page", c.lines() + c.state(), "検討した。前。|検当した。");
        c.key(Key::special(S::Return));
        expect("assist-done", c.state() + c.lines() + c.host.view.aux, "前。検討した。|");
        expect("assist-told", c.host.telling, "書き換えました（Ctrl+BackSpace で戻せます）");
        expect("assist-undo-wants", c.session.wantsKey(undo) ? "y" : "n", "y");
        c.key(undo);
        expect("assist-undone", c.state(), "前。検当した。|");
        expect("assist-learned", std::to_string(c.backend.recorded.size()), "0");
        expect("assist-asked-once", std::to_string(c.backend.submitted.size()), "1");
    }
    {
        // Given up, before and after the answer.
        for (const Key &key : {Key::special(S::Escape), Key::special(S::BackSpace), edit}) {
            Case c(config, "検当した。");
            c.choose(edit, '1');
            const auto id = c.backend.submitted.back().id;
            c.key(key);
            expect("assist-stopped", c.host.view.aux + c.state(), "前。|検当した。");
            expect("assist-stopped-told", std::to_string(c.backend.submitted.size()) + c.asked(), "2");
            auto late = resultFor(c.backend.submitted.front(), {"検討した。"});
            expect("assist-late", std::to_string(late.id == id), "1");
            c.session.onResult(late);
            expect("assist-late-shown", c.lines() + c.host.view.aux + c.state(), "前。|検当した。");
            c.choose(edit, '1');
            c.answer({"検討した。"});
            c.key(key);
            expect("assist-refused", c.lines() + c.host.view.aux + c.state(), "前。|検当した。");
            // (It has answered: there is nothing to be stopped.)
            expect("assist-refused-told", std::to_string(c.backend.submitted.size()), "3");
        }
        // A key for the application ends it as well, and does its work there.
        Case c(config, "検当した。");
        c.choose(edit, '1');
        expect("assist-copy", c.session.wantsKey(copy) ? "y" : "n", "n");
        c.key(copy);
        expect("assist-copy-stopped", c.host.view.aux + std::to_string(c.backend.submitted.size()) + c.asked(),
               "2");
        c.choose(edit, '2');
        expect("assist-english", c.asked(), "英語に翻訳する。|検当した。");
        c.answer({"I examined it."});
        expect("assist-anew", c.lines() + c.host.view.description, "I examined it.");
        c.session.selectCandidate(0); // by the mouse
        expect("assist-clicked", c.state(), "前。I examined it.|");
        // The caret goes elsewhere.
        c.host.selected = "検当した。";
        c.choose(edit, '1');
        c.session.dismissOffer();
        expect("assist-dismissed", c.host.view.aux + c.asked(), "");
    }
    {
        // What it cannot do is told.
        const std::tuple<std::vector<std::string>, std::vector<std::string>, const char *> answers[] = {
            {{"検当した。"}, {}, "「直す」で変わるところはありません"},
            {{}, {"LLM のサーバーにつながりません"}, "LLM のサーバーにつながりません"},
            {{}, {}, "LLM の答えが届きませんでした"},
        };
        for (const auto &[texts, told, want] : answers) {
            Case c(config, "検当した。");
            c.choose(edit, '1');
            c.answer(texts, told);
            expect("assist-failed", c.host.telling + c.lines() + c.host.view.aux + c.state(),
                   std::string(want) + "前。|検当した。");
            expect("assist-failed-passes", c.session.wantsKey(Key::special(S::Escape)) ? "y" : "n", "n");
        }
        // A server from before there was this takes it for a conversion.
        Case c(config, "検当した。");
        c.choose(edit, '1');
        auto other = resultFor(c.backend.submitted.back(), {"誤りを直す"});
        other.kind = RequestKind::Conversion;
        c.session.onResult(other);
        expect("assist-old-server", c.host.telling + c.lines() + c.state(),
               "LLM で書き換えられません（変換サーバーが古い版です）前。|検当した。");
        // Another text is selected by now: it is left alone.
        c.choose(edit, '1');
        c.host.selected = "別の文";
        c.answer({"検討した。"});
        expect("assist-elsewhere", c.lines() + c.host.view.aux + c.state(), "前。|別の文");
        c.host.selected = "検当した。";
        c.choose(edit, '1');
        c.answer({"検討した。"});
        c.host.selected = "別の文";
        c.key(Key::special(S::Return));
        expect("assist-elsewhere-taken", c.lines() + c.host.view.aux + c.state(), "前。|別の文");
    }
    {
        // With all that may be done there are more than ten: the eleventh is on
        // another page.
        Case c(config, "Ａb書く");
        c.host.synonyms["Ａb書く"] = {"記す"};
        c.host.committed = "";
        auto notation = config;
        notation.spaceAroundAlnum = true; // (something to respell)
        aster::Session session(c.backend, c.host, notation);
        session.processKey(edit);
        auto shown = [&] {
            const auto &view = c.host.view;
            return std::to_string(view.candidates.size()) + "/" + std::to_string(view.pageSize) + " " +
                   view.candidates[static_cast<size_t>(std::max(view.selected, 0))].text;
        };
        expect("menu-eleven", shown(), "11/10 再変換");
        const Key down = Key::special(S::PageDown), up = Key::special(S::PageUp);
        expect("menu-page-wants", session.wantsKey(down) && session.wantsKey(up) ? "y" : "n", "y");
        session.processKey(down);
        expect("menu-page", shown(), "11/10 LLM で書き換える");
        session.processKey(down);
        expect("menu-page-last", shown(), "11/10 LLM で書き換える");
        session.processKey(Key::character('2')); // (there is no twelfth)
        expect("menu-page-none", shown(), "11/10 LLM で書き換える");
        session.processKey(up);
        expect("menu-page-first", shown(), "11/10 再変換");
        session.processKey(up);
        expect("menu-page-stays", shown(), "11/10 再変換");
        session.processKey(down);
        session.processKey(Key::character('1'));
        expect("menu-page-digit", c.lines() + c.host.view.aux, "直す/英語にするLLM で書き換える: Ａb書く");
    }
    {
        // A long one is shown in lines and pages.
        std::string text, want;
        for (size_t i = 0; i < 12; ++i) {
            text += "一二三四五六七八九十一二三四五六七八九十一二三四五六七八九十一二三四五六七八九。";
        }
        Case c(config, "短い");
        c.choose(edit, '1');
        c.answer({"初め\n\n  " + text + "\r\nThis is a long line of words that goes on and on until it is as long "
                  "as can be shown."});
        const auto &shown = c.host.view.candidates;
        expect("assist-lines", std::to_string(shown.size()) + shown[0].text + "|" + shown[1].text + "|" +
                                   shown[2].text + "|" + shown[3].text.substr(0, 12),
               "10初め|　|  一二三四五六七八九十一二三四五六七八九十一二三四五六七八九十一二三四五|六七八九");
        expect("assist-pages", c.host.view.aux,
               "直す: Enter で置き換え  Esc でやめる  [1/2] PageDown で次へ");
        const std::string first = c.lines();
        c.key(Key::special(S::Space));
        expect("assist-next-page", c.host.view.aux.substr(c.host.view.aux.find('['), 5) + " " +
                                       shown[shown.size() - 2].text + "|" + shown.back().text,
               "[2/2] This is a long line of words that goes on and on until it is as long as|can be shown.");
        c.key(Key::special(S::Space));
        expect("assist-first-page", c.lines() == first ? "y" : "n", "y");
        c.key(Key::special(S::Up));
        expect("assist-last-page", c.lines() == first ? "y" : "n", "n");
        c.key(Key::special(S::Return));
        expect("assist-long-done", c.host.committed.size() > 1500 && c.host.selected.empty() ? "y" : "n", "y");
    }
    {
        // Where it cannot be asked, it is not in the list.
        aster::SessionConfig without = config;
        without.assistantCommands.clear();
        const std::pair<const aster::SessionConfig *, std::string> cases[] = {
            {&without, "検当した。"},
            {&config, " 　\n"},
            {&config, [] {
                 std::string s;
                 for (int i = 0; i < 1001; ++i) s += "あ";
                 return s;
             }()},
        };
        for (const auto &[used, text] : cases) {
            Case c(*used, text);
            if (c.session.wantsKey(edit)) {
                c.session.processKey(edit);
            }
            expect("assist-not-listed", c.lines().find("LLM") == std::string::npos ? "y" : "n", "y");
        }
        aster::SessionConfig own = config;
        own.keymap.set(aster::KeyAction::Assist, {*aster::parseKeyBinding("Control+Shift+g")});
        Key key = Key::character('G');
        key.ctrl = key.shift = true;
        Case c(own, "検当した。");
        expect("assist-own-key", c.session.wantsKey(key) ? "y" : "n", "y");
        c.key(key);
        expect("assist-own-key-commands", c.lines(), "直す/英語にする");
        c.key(Key::special(S::Escape)); // (there is no list behind)
        expect("assist-own-key-closed", c.lines() + c.state(), "前。|検当した。");
        c.key(key);
        c.key(Key::character('1'));
        c.key(key);
        expect("assist-own-key-stops", c.host.view.aux + std::to_string(c.backend.submitted.size()), "2");
        c.host.isSensitive = true;
        expect("assist-sensitive", c.session.wantsKey(key) ? "y" : "n", "n");
        c.host.isSensitive = false;
        c.host.selected.clear();
        expect("assist-nothing-selected", c.session.wantsKey(key) ? "y" : "n", "n");
    }
    {
        // While the application is asked what is selected, and when that goes away.
        Case c(config, "検当した。");
        c.host.settlesAtOnce = false;
        c.choose(edit, '1');
        c.answer({"検討した。"});
        c.key(Key::special(S::Return));
        expect("assist-settling", c.state(), "前。|検当した。");
        c.host.settling(true);
        expect("assist-settled", c.state(), "前。検討した。|");
        FakeBackend backend;
        {
            FakeHost host;
            host.tells = true;
            host.selected = "検当した。";
            aster::Session session(backend, host, config);
            session.processKey(edit);
            session.processKey(Key::special(S::Up));
            session.processKey(Key::special(S::Return));
            session.processKey(Key::character('1'));
        }
        expect("assist-closed", std::to_string(backend.submitted.size()) +
                                    aster::toU8(backend.submitted.back().kana), "2");
    }
}

void proofreadTests() {
    using aster::Key;
    using aster::RequestKind;
    using S = aster::Key::Sym;
    aster::SessionConfig config;
    config.enablePrediction = false;
    Key fix = Key::character('H');
    fix.ctrl = fix.shift = true;
    struct Case {
        FakeBackend backend;
        FakeHost host;
        aster::Session session;
        Case(const aster::SessionConfig &config, const std::string &selected)
            : session(backend, host, config) {
            host.tells = true;
            host.committed = "前の文。";
            host.selected = selected;
        }
        std::string asked() const {
            return backend.submitted.empty() ||
                           backend.submitted.back().kind != RequestKind::Proofread
                       ? "no" : backend.submitted.back().condition.leftContext + "|" +
                                    aster::toU8(backend.submitted.back().kana);
        }
        void answer(std::vector<std::string> words, std::vector<std::string> places) {
            auto result = resultFor(backend.submitted.back(), std::move(words), std::move(places));
            result.modelAvailable = true;
            session.onResult(result);
        }
        std::string state() const {
            return host.committed + "|" + host.selected + "|" + candidateTexts(host.view);
        }
    };
    const std::string text = "以外と簡単だ。　そうだ。確立は五分だ！";
    {
        Case c(config, text);
        expect("proof-wants", c.session.wantsKey(fix) ? "y" : "n", "y");
        c.session.processKey(fix);
        expect("proof-first", c.asked(), "|以外と簡単だ。");
        expect("proof-progress", c.host.view.aux, "見直しています… 1/2 文");
        c.answer({"意外"}, {"0 2"});
        expect("proof-second", c.asked(), "以外と簡単だ。　そうだ。|確立は五分だ！");
        expect("proof-shown", c.host.view.aux + " " + candidateTexts(c.host.view),
               "見直し 1: 【以外】と簡単だ。　そう… 意外,以外,");
        c.answer({"確率"}, {"0 2"});
        expect("proof-number", c.host.view.aux.substr(0, 13), "見直し 1/2");
        c.session.processKey(Key::special(S::Return));
        expect("proof-next", c.host.view.aux, "見直し 2/2: …単だ。　そうだ。【確立】は五分だ！");
        expect("proof-nothing-yet", c.state(), "前の文。|" + text + "|確率,確立,");
        c.session.processKey(Key::special(S::Space));
        expect("proof-other", std::to_string(c.host.view.selected), "1");
        c.session.processKey(Key::special(S::Space));
        c.session.processKey(Key::special(S::Return));
        expect("proof-done", c.state(), "前の文。意外と簡単だ。　そうだ。確率は五分だ！||");
        expect("proof-over", c.session.offering() ? "y" : "n", "n");
        expect("proof-told", c.host.telling, "2 か所を直しました（Ctrl+BackSpace で戻せます）");
        Key undo = Key::special(S::BackSpace);
        undo.ctrl = true;
        expect("proof-undo-wants", c.session.wantsKey(undo) ? "y" : "n", "y");
        c.session.processKey(undo);
        expect("proof-undo", c.state(), "前の文。" + text + "||");
    }
    {
        // Only some of them, by number; before the rest was looked at.
        Case c(config, text);
        c.session.processKey(fix);
        c.answer({"意外"}, {"0 2"});
        c.session.processKey(Key::character('2'));
        expect("proof-waits", c.host.view.aux, "見直しています… 2/2 文");
        c.answer({"確率"}, {"0 2"});
        c.session.selectCandidate(0);
        expect("proof-some", c.state(), "前の文。以外と簡単だ。　そうだ。確率は五分だ！||");
        expect("proof-some-told", c.host.telling.substr(0, 2), "1 ");
    }
    for (const char *end : {"escape", "keep", "letter", "moved", "none", "old", "no model"}) {
        // The text stays as it is.
        Case c(config, "以外と簡単だ");
        c.session.processKey(fix);
        const std::string how = end;
        if (how == "none") {
            c.answer({}, {});
            expect("proof-none-told", c.host.notified, "誤変換らしい所は見つかりませんでした");
        } else if (how == "old" || how == "no model") {
            auto result = resultFor(c.backend.submitted.back(), {"意外"}, {"0 2"});
            result.modelAvailable = how == "old";
            result.kind = how == "old" ? RequestKind::Conversion : RequestKind::Proofread;
            c.session.onResult(result);
            expect("proof-told " + how, c.host.notified.substr(0, 6) + (c.host.notified.empty() ? "n" : "y"),
                   how == "old" ? "見直y" : "モデy");
        } else {
            c.answer({"意外"}, {"0 2"});
            if (how == "escape") {
                c.session.processKey(Key::special(S::Escape));
            } else if (how == "keep") {
                c.session.processKey(Key::special(S::Down));
                c.session.processKey(Key::special(S::Return));
            } else if (how == "letter") {
                // (It would take the place of the text.)
                typeKeys(c.session, "a");
                expect("proof-letter", c.state(), "前の文。|以外と簡単だ|意外,以外,");
                Key copy = Key::character('c');
                copy.ctrl = true;
                expect("proof-copy", c.session.wantsKey(copy) ? "y" : "n", "n");
                c.session.keyPassed(copy);
            } else {
                c.host.selected = "別の文";
                c.session.checkOffer();
            }
        }
        expect("proof-stays " + how, c.host.committed + (c.session.offering() ? " offering" : ""),
               "前の文。");
    }
    {
        Case c(config, "以外と\n簡単");
        c.session.processKey(fix);
        expect("proof-lines", c.asked() + (c.host.notified.empty() ? "" : " told"), "no told");
        for (const char *other : {"", "かな", "abc"}) {
            c.host.selected = other;
            expect("proof-not-wanted", c.session.wantsKey(fix) ? "y" : "n", "n");
        }
        c.host.selected = "以外と";
        c.host.isSensitive = true;
        expect("proof-sensitive", c.session.wantsKey(fix) ? "y" : "n", "n");
    }
    {
        // Places that are none do no harm.
        Case c(config, "以外と簡単だ");
        c.session.processKey(fix);
        c.answer({"意", "外", "x", "y"}, {"9 1", "0 99", "", "a b"});
        expect("proof-bad-places", c.state(), "前の文。|以外と簡単だ|");
    }
}

void suggestWordTests() {
    using aster::Key;
    using aster::RequestKind;
    using S = aster::Key::Sym;
    aster::SessionConfig config;
    config.enablePrediction = config.enableRomaji = false;
    config.suggestWords = true;
    Key add = Key::character('D');
    add.ctrl = add.shift = true;
    struct Case {
        FakeBackend backend;
        FakeHost host;
        aster::Session session;
        explicit Case(const aster::SessionConfig &config) : session(backend, host, config) {
            host.tells = true;
        }
        void commit(const std::string &keys, const std::string &text) {
            typeKeys(session, keys);
            session.processKey(Key::special(S::Henkan));
            auto result = resultFor(backend.submitted.back(), {text});
            session.onResult(result);
            session.processKey(Key::special(S::Return));
        }
        std::string asked() const {
            return backend.submitted.empty() ||
                           backend.submitted.back().kind != RequestKind::Suggest
                       ? "no" : aster::toU8(backend.submitted.back().kana);
        }
        void offer() {
            commit("yamada", "山田");
            commit("hanakoha", "花子は");
            auto result = resultFor(backend.submitted.back(), {"山田花子"}, {"やまだはなこ"});
            session.onResult(result);
        }
    };
    {
        Case c(config);
        c.commit("yamada", "山田");
        expect("suggest-one", c.asked(), "no");
        c.commit("hanakoha", "花子は");
        const std::string at = aster::toU8(std::u32string(1, aster::kSegmentsSeparator));
        expect("suggest-asked", c.asked(),
               "やまだ" + at + "山田" + at + "はなこは" + at + "花子は");
        auto none = resultFor(c.backend.submitted.back(), {});
        c.session.onResult(none);
        expect("suggest-none", c.host.view.aux, "");
    }
    {
        Case c(config);
        c.offer();
        expect("suggest-shown", c.host.view.aux, "登録しますか: 山田花子（Ctrl+Shift+D）");
        expect("suggest-wants", std::string(c.session.wantsKey(add) ? "y" : "n") +
                                    (c.session.wantsKey(Key::special(S::Return)) ? "y" : "n"), "yn");
        c.session.processKey(add);
        expect("suggest-added", c.backend.added.empty() ? "" : c.backend.added.back().first + "=" +
                                                                  c.backend.added.back().second,
               "やまだはなこ=山田花子");
        expect("suggest-told", c.host.telling.substr(0, std::string("ユーザー辞書に登録しました").size()),
               "ユーザー辞書に登録しました");
        expect("suggest-gone", c.host.view.aux, "");
        c.session.processKey(add);
        expect("suggest-edit", c.host.edited, "やまだはなこ=山田花子");
        expect("suggest-text", c.host.committed, "山田花子は");
    }
    {
        // Another key takes it away, and then the key is for the last commit.
        Case c(config);
        c.offer();
        typeKeys(c.session, "a");
        expect("suggest-typed", c.host.view.aux.find("登録") == std::string::npos ? "y" : "n", "y");
    }
    {
        // It came after more was typed, or from an older server.
        Case c(config);
        c.commit("yamada", "山田");
        c.commit("hanakoha", "花子は");
        auto late = resultFor(c.backend.submitted.back(), {"山田花子"}, {"やまだはなこ"});
        auto old = late;
        old.kind = RequestKind::Conversion;
        c.session.onResult(old);
        expect("suggest-old-server", c.host.view.aux, "");
        Case d(config);
        d.commit("yamada", "山田");
        d.commit("hanakoha", "花子は");
        late = resultFor(d.backend.submitted.back(), {"山田花子"}, {"やまだはなこ"});
        typeKeys(d.session, "a");
        d.session.onResult(late);
        expect("suggest-late", d.host.view.aux.find("登録") == std::string::npos ? "y" : "n", "y");
    }
    {
        auto off = config;
        off.suggestWords = false;
        Case c(off);
        c.commit("yamada", "山田");
        c.commit("hanakoha", "花子は");
        expect("suggest-off", c.asked(), "no");
        auto unlearned = config;
        unlearned.enableLearning = false;
        Case d(unlearned);
        d.commit("yamada", "山田");
        d.commit("hanakoha", "花子は");
        expect("suggest-no-learning", d.asked(), "no");
    }
    // The counts.
    namespace fs = std::filesystem;
    const fs::path dir = fs::temp_directory_path() / "aster-test-counts";
    fs::remove_all(dir);
    const std::string path = aster::toU8Path(dir / "word-counts.tsv");
    auto count = [](aster::WordCounts &counts, int64_t time) {
        return counts.count("やまだはなこ", "山田花子", time) ? "y" : "n";
    };
    {
        aster::WordCounts counts;
        counts.setPath(path);
        expect("counts", std::string(count(counts, 1)) + count(counts, 2), "nn");
    }
    aster::WordCounts counts;
    counts.setPath(path);
    expect("counts-kept", std::string(count(counts, 3)) + count(counts, 4), "yy");
    counts.offered("やまだはなこ", "山田花子", 5);
    counts.setPath(path);
    expect("counts-offered", count(counts, 6), "n");
    counts.clear();
    expect("counts-cleared", fs::exists(dir / "word-counts.tsv") ? "there" : "", "");
    std::string again;
    for (const int64_t time : {7, 8, 9}) {
        again += count(counts, time);
    }
    expect("counts-from-none", again, "nny");
    for (int i = 0; i < 2100; ++i) {
        counts.count("よみ" + std::to_string(i), "語", 10 + i);
    }
    expect("counts-oldest-gone", count(counts, 5000), "n");
    fs::remove_all(dir);
}

void sentencePhraseTests() {
    using aster::Key;
    using aster::RequestKind;
    using S = aster::Key::Sym;
    aster::SessionConfig config;
    config.enablePrediction = false;
    config.predictPhrases = true;
    const std::string at = aster::toU8(std::u32string(1, aster::kSegmentsSeparator));
    struct Host : FakeHost {
        std::optional<std::string> surroundingText() override {
            return tells ? std::optional<std::string>(committed) : std::nullopt;
        }
    };
    struct Case {
        FakeBackend backend;
        Host host;
        aster::Session session;
        explicit Case(const aster::SessionConfig &config, const std::string &before = "")
            : session(backend, host, config) {
            host.tells = true;
            host.committed = before;
        }
        void commit(const std::string &keys, const std::string &text) {
            typeKeys(session, keys);
            session.processKey(Key::special(S::Henkan));
            auto result = resultFor(backend.submitted.back(), {text});
            session.onResult(result);
            session.processKey(Key::special(S::Return));
        }
        std::string asked() const {
            std::string out;
            for (const auto &request : backend.submitted) {
                if (request.kind == RequestKind::Phrase) {
                    out += request.condition.leftContext + "|" + aster::toU8(request.kana) + ";";
                }
            }
            return out.empty() ? "no" : out;
        }
    };
    {
        Case c(config, "前の文。");
        c.commit("yorosiku", "よろしく");
        expect("phrase-not-yet", c.asked(), "no");
        c.commit("onegaisimasu.", "お願いします。");
        expect("phrase-asked", c.asked(),
               "前の文。|よろしくおねがいします。" + at + "よろしくお願いします。;");
        // The next sentence begins anew.
        c.commit("mata", "また");
        c.commit("asita.", "明日。");
        expect("phrase-next", c.asked().substr(c.asked().rfind('|') + 1),
               "またあした。" + at + "また明日。;");
    }
    {
        // Sent by Enter, as in a chat.
        Case c(config);
        c.commit("yorosiku", "よろしく");
        c.commit("onegaisimasu", "お願いします");
        expect("phrase-before-enter", c.asked(), "no");
        expect("phrase-enter-passed", c.session.processKey(Key::special(S::Return)) ? "y" : "n", "n");
        expect("phrase-enter", c.asked(),
               "|よろしくおねがいします" + at + "よろしくお願いします;");
    }
    {
        // Enter that chooses from a list is not the end of a sentence.
        Case c(config);
        c.commit("yorosiku", "よろしく");
        c.commit("onegaisimasu", "お願いします");
        c.host.selected = "お願いします";
        Key edit = Key::character(';');
        edit.alt = true;
        c.session.processKey(edit);
        expect("phrase-enter-chooses", c.session.processKey(Key::special(S::Return)) ? "y" : "n", "y");
        expect("phrase-enter-chose", c.asked(), "no");
    }
    for (int i = 0; i < 5; ++i) {
        // The same with other settings.
        auto other = config;
        other.liveConversion = i == 0;
        other.autoCloseBrackets = i == 1;
        other.checkHomophones = other.suggestWords = i == 2;
        other.predictNext = i == 3;
        other.useContext = i != 4;
        Case c(other, "前。");
        c.commit("yorosiku", "よろしく");
        c.commit("onegaisimasu.", "お願いします。");
        expect("phrase-config " + std::to_string(i), c.asked(),
               std::string(i == 4 ? "" : "前。") + "|よろしくおねがいします。" + at + "よろしくお願いします。;");
    }
    for (const char *how : {"one", "middle", "short", "off", "no learning", "moved"}) {
        const std::string what = how;
        auto other = config;
        other.predictPhrases = what != "off";
        other.enableLearning = what != "no learning";
        Case c(other, what == "middle" ? "前の" : "");
        if (what == "one") {
            c.commit("yorosikuonegaisimasu.", "よろしくお願いします。");
        } else if (what == "short") {
            c.commit("a", "あ");
            c.commit("i.", "い。");
        } else if (what == "moved") {
            c.commit("yorosiku", "よろしく");
            c.host.committed += "ほか";
            c.commit("onegaisimasu.", "お願いします。");
        } else {
            c.commit("yorosiku", "よろしく");
            c.commit("onegaisimasu.", "お願いします。");
        }
        expect("phrase-none " + what, c.asked(), "no");
    }
    // It is learned the second time.
    namespace fs = std::filesystem;
    const fs::path dir = fs::temp_directory_path() / "aster-test-phrases";
    fs::remove_all(dir);
    fs::create_directories(dir);
    auto read = [](const fs::path &path) {
        std::ifstream in(path, std::ios::binary);
        return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    };
    {
        aster::LocalBackend backend([](aster::ConversionResult) {}, [](const std::string &) {});
        backend.setHistoryPath(aster::toU8Path(dir / "history.tsv"));
        auto phrase = [&](const std::string &reading, const std::string &text) {
            aster::ConversionRequest request;
            request.id = 1;
            request.kind = RequestKind::Phrase;
            request.kana = aster::toU32(reading + at + text);
            request.length = request.kana.size();
            request.condition.leftContext = "彼は「";
            backend.submit(request);
        };
        auto learned = [&] {
            const std::string all = read(dir / "history.tsv");
            return all.find("よろしくおねがいします\tよろしくお願いします\t") != std::string::npos ? "y" : "n";
        };
        phrase("よろしくおねがいします", "よろしくお願いします");
        std::string seen = learned();
        phrase("よろしくおねがいします", "よろしくお願いします");
        seen += learned();
        expect("phrase-learned", seen, "ny");
        expect("phrase-context", read(dir / "history.tsv").find("\t彼は「") != std::string::npos ? "y" : "n", "y");
        // Not wanted: never again.
        backend.forget("よろ", "よろしくお願いします");
        phrase("よろしくおねがいします", "よろしくお願いします");
        expect("phrase-forgotten", learned(), "n");
        phrase("bad", "");
        phrase("", "x");
    }
    {
        aster::LocalBackend backend([](aster::ConversionResult) {}, [](const std::string &) {});
        backend.setHistoryPath(aster::toU8Path(dir / "history.tsv"));
        aster::ConversionRequest request;
        request.kind = RequestKind::Phrase;
        request.kana = aster::toU32("よろしくおねがいします" + at + "よろしくお願いします");
        backend.submit(request);
        expect("phrase-forgotten-kept", read(dir / "history.tsv").find("よろしくお願いします") == std::string::npos ? "y" : "n", "y");
    }
    fs::remove_all(dir);
}

void restyleTests() {
    namespace fs = std::filesystem;
    const fs::path dir = fs::temp_directory_path() / "aster-test-restyle";
    fs::create_directories(dir);
    const std::string path = aster::toU8Path(dir / "dictionary.tsv");
    const char *pos[] = {
        "BOS/EOS,*,*,*,*,*,*",                          // 0
        "名詞,一般,*,*,*,*,*",                          // 1
        "助詞,格助詞,一般,*,*,*,を",                    // 2
        "動詞,自立,*,*,五段・カ行イ音便,基本形,*",      // 3
        "動詞,自立,*,*,五段・カ行イ音便,連用形,*",      // 4
        "動詞,自立,*,*,五段・カ行イ音便,連用タ接続,*",  // 5
        "動詞,自立,*,*,五段・カ行イ音便,未然形,*",      // 6
        "助動詞,*,*,*,特殊・マス,基本形,ます",          // 7
        "助動詞,*,*,*,特殊・マス,連用形,ます",          // 8
        "助動詞,*,*,*,特殊・タ,基本形,た",              // 9
        "助動詞,*,*,*,特殊・ダ,基本形,だ",              // 10
        "助動詞,*,*,*,特殊・デス,基本形,です",          // 11
        "記号,句点,*,*,*,*,。",                         // 12
        "助動詞,*,*,*,特殊・ナイ,基本形,ない",          // 13
        "助動詞,*,*,*,特殊・マス,未然形,ます",          // 14
        "助動詞,*,*,*,不変化型,基本形,ん",              // 15
        "形容詞,自立,*,*,形容詞・アウオ段,基本形,*",    // 16
        "動詞,自立,*,*,一段,基本形,*",                  // 17
        "動詞,自立,*,*,一段,連用形,*",                  // 18
        "助詞,係助詞,*,*,*,*,は",                       // 19
        "形容詞,自立,*,*,形容詞・アウオ段,基本形,ない", // 20
        "副詞,助詞類接続,*,*,*,*,*",                    // 21
        "動詞,自立,*,*,五段・カ行イ音便,未然ウ接続,*",  // 22
        "助動詞,*,*,*,不変化型,基本形,う",              // 23
        "名詞,サ変接続,*,*,*,*,*",                      // 24
        "動詞,自立,*,*,サ変・スル,基本形,*",            // 25
        "動詞,自立,*,*,サ変・スル,連用形,*",            // 26
        "動詞,接尾,*,*,五段・サ行,基本形,す",           // 27
        "動詞,接尾,*,*,五段・サ行,連用形,す",           // 28
        "動詞,非自立,*,*,五段・カ行促音便,基本形,でく", // 29
        "動詞,非自立,*,*,五段・カ行促音便,連用形,でく", // 30
        "動詞,自立,*,*,サ変,基本形,*",                  // 31
        "動詞,自立,*,*,サ変,未然形,*",                  // 32
        "動詞,自立,*,*,五段動詞,基本形,*",              // 33
        "動詞,自立,*,*,五段動詞,連用形,*",              // 34
        "動詞,自立,*,*,五段動詞,未然形,*",              // 35
        "動詞,自立,*,*,五段・ワ行促音便,基本形,いう",   // 36
        "動詞,自立,*,*,五段・ワ行促音便,連用形,いう",   // 37
        "助動詞,*,*,*,特殊・ダ,連用タ接続,だ",          // 38
        "動詞,自立,*,*,一段,未然形,*",                  // 39
        "動詞,自立,*,*,五段動詞,連用タ接続,*",          // 40
        "助動詞,*,*,*,特殊・タ,基本形,だ",              // 41
        "感動詞,*,*,*,*,*,*",                           // 42
        "助動詞,*,*,*,特殊・デス,連用形,です",          // 43
        "動詞,自立,*,*,五段動詞,未然ウ接続,*",          // 44
        "動詞,自立,*,*,五段・ワ行促音便,基本形,*",      // 45
        "動詞,自立,*,*,五段・カ行促音便,連用タ接続,*",  // 46
        "助詞,格助詞,一般,*,*,*,に",                    // 47
        "助詞,接続助詞,*,*,*,*,て",                     // 48
        "名詞,接尾,助数詞,*,*,*,年",                    // 49
    };
    std::string posText, connectionText = std::to_string(std::size(pos)) + "\n";
    for (size_t i = 0; i < std::size(pos); ++i) {
        posText += std::to_string(i) + " " + pos[i] + "\n";
    }
    for (size_t i = 0; i < std::size(pos); ++i) {
        for (size_t j = 0; j < std::size(pos); ++j) {
            // (読ん and つい are not before 本だ's だ.)
            connectionText += (i == 5 || i == 40) && j == 10 ? "5000\n" : "0\n";
        }
    }
    {
        std::vector<std::string> lines = {
            "かく\t書く\t1000\t3\t3", "かき\t書き\t1000\t4\t4", "かい\t書い\t1000\t5\t5",
            "かか\t書か\t1000\t6\t6", "ます\tます\t1000\t7\t7", "まし\tまし\t1000\t8\t8",
            "た\tた\t1000\t9\t9", "だ\tだ\t1000\t10\t10", "です\tです\t1000\t11\t11",
            "。\t。\t1000\t12\t12", "ない\tない\t1000\t13\t13", "ませ\tませ\t1000\t14\t14",
            "ん\tん\t1000\t15\t15", "たかい\t高い\t1000\t16\t16", "てがみ\t手紙\t1000\t1\t1",
            "ほん\t本\t1000\t1\t1", "を\tを\t1000\t2\t2", "みる\t見る\t1000\t17\t17",
            "み\t見\t1000\t18\t18", "おく\tおく\t1000\t3\t3", "おき\tおき\t1000\t4\t4",
            "おき\tおき\t1001\t18\t18", "おきる\tおきる\t1000\t17\t17", "は\tは\t1000\t19\t19",
            "ない\tない\t1001\t20\t20", "で\tで\t1000\t2\t2",
            // Several words as one.
            "へん\t変\t1000\t1\t1", "へんだ\t変だ\t1000\t1\t10",
            "へんだっ\t変だっ\t1000\t1\t38", "だっ\tだっ\t1000\t38\t38", "とても\tとても\t1000\t21\t21",
            "とてもたかい\tとても高い\t1000\t21\t16", "ほんをかく\t本を書く\t1000\t1\t3",
            // ましょう is a word of its own.
            "ましょう\tましょう\t1000\t7\t7", "かこ\t書こ\t1000\t22\t22", "う\tう\t1000\t23\t23",
            // し, でき: also of what is never written so (書かす, 〜でく).
            "しよう\t使用\t1000\t24\t24", "する\tする\t1000\t25\t25", "し\tし\t1000\t26\t26",
            "す\tす\t1000\t27\t27", "し\tし\t1000\t28\t28", "できる\tできる\t1000\t17\t17",
            "でき\tでき\t1000\t18\t18", "でく\tでく\t1000\t29\t29", "でき\tでき\t1000\t30\t30",
            "でき\tでき\t1001\t39\t39",
            // 達し is of 達する, and of 達す.
            "たっする\t達する\t1000\t31\t31", "たっし\t達し\t1000\t32\t32",
            "たっす\t達す\t3000\t33\t33", "たっし\t達し\t900\t34\t34", "たっさ\t達さ\t3000\t35\t35",
            "ゆうする\t有する\t1000\t31\t31", "ゆうし\t有し\t1000\t32\t32",
            "やくする\t訳する\t3000\t31\t31", "やくし\t訳し\t1000\t32\t32",
            "やくす\t訳す\t1000\t33\t33", "やくし\t訳し\t900\t34\t34", "やくさ\t訳さ\t1000\t35\t35",
            "こする\tこする\t1000\t31\t31", "こし\tこし\t1000\t32\t32",
            // いい, taken for that of いいます.
            "いう\tいう\t1000\t36\t36", "いい\tいい\t1000\t37\t37",
            // わかっ is of わかる, and of わかつ; よん of よむ, and of よぶ.
            "わかっ\tわかっ\t1000\t40\t40", "わかる\tわかる\t2000\t33\t33",
            "わかり\tわかり\t2000\t34\t34", "わかつ\tわかつ\t5000\t33\t33",
            "わかち\tわかち\t5000\t34\t34", "よん\tよん\t1000\t40\t40",
            "よむ\tよむ\t4000\t33\t33", "よみ\tよみ\t4000\t34\t34", "よぶ\tよぶ\t4100\t33\t33",
            "よび\tよび\t4100\t34\t34", "だ\tだ\t1001\t41\t41", "つい\tつい\t1000\t5\t5",
            "つく\tつく\t1000\t3\t3", "つき\tつき\t1000\t4\t4",
            // ひろう is a verb, and ひろ|う of another.
            "ひろ\tひろ\t100\t44\t44", "ひる\tひる\t5000\t33\t33", "ひり\tひり\t5000\t34\t34",
            "ひろう\tひろう\t4000\t45\t45",
            "すみません\tすみません\t100\t42\t42", "でし\tでし\t1000\t43\t43",
            // 噴出し: ふきだし, or ふんしゅつ and し. 目指 is hardly a noun.
            "ふきだす\t噴出す\t1000\t33\t33", "ふきだし\t噴出し\t1000\t34\t34",
            "ふんしゅつ\t噴出\t1500\t24\t24", "めざす\t目指す\t1000\t33\t33",
            "めざし\t目指し\t1000\t34\t34", "もくし\t目指\t6000\t24\t24",
            // 行った: いった, or おこなった.
            "いっ\t行っ\t1000\t46\t46", "に\tに\t1000\t47\t47", "て\tて\t1000\t48\t48",
            "ねん\t年\t1000\t49\t49", "いえ\t家\t1000\t1\t1"};
        std::sort(lines.begin(), lines.end());
        std::ofstream out(path, std::ios::binary);
        for (const auto &line : lines) {
            out << line << "\n";
        }
    }
    {
        aster::Dictionary dictionary;
        dictionary.load(path);
        aster::Connection connection;
        expect("restyle-data", connection.assign(connectionText, posText) ? "y" : "n", "y");
        const aster::ReadingData data{&dictionary, &connection, nullptr, nullptr};
        auto restyle = [&](const std::u32string &text) {
            const auto out = aster::restyle(text, data);
            if (!out) {
                return std::string("-");
            }
            return aster::toU8(out->text) + " " +
                   (out->style == aster::TextStyle::Polite ? "polite" : "plain") + " " +
                   std::to_string(out->changed) + " " + std::to_string(out->left);
        };
        for (const auto &[text, want] : std::vector<std::pair<std::u32string, std::string>>{
                 {U"手紙を書く。", "手紙を書きます。 polite 1 0"},
                 {U"本だ。手紙を書いた。", "本です。手紙を書きました。 polite 2 0"},
                 {U"手紙を書かない。", "手紙を書きません。 polite 1 0"},
                 {U"本は高い。", "本は高いです。 polite 1 0"},
                 {U"本を見る。本を見た。", "本を見ます。本を見ました。 polite 2 0"},
                 {U"本ではない。", "本ではありません。 polite 1 0"},
                 {U"本です。手紙を書きます。", "本だ。手紙を書く。 plain 2 0"},
                 {U"手紙を書きました。手紙を書きません。", "手紙を書いた。手紙を書かない。 plain 2 0"},
                 {U"本は高いです。本を見ました。", "本は高い。本を見た。 plain 2 0"},
                 // Mixed: as most are; as many: です・ます.
                 {U"本だ。手紙を書く。本です。", "本だ。手紙を書く。本だ。 plain 1 0"},
                 {U"本だ。本です。", "本です。本です。 polite 1 0"},
                 // At the end of the text, and of a line.
                 {U"本だ\n本だ", "本です\n本です polite 2 0"},
                 // Windows' line breaks, and spaces after the end.
                 {U"本だ\r\n本だ\r\n", "本です\r\n本です\r\n polite 2 0"},
                 {U"本だ　\n本だ ", "本です　\n本です  polite 2 0"},
                 // What is quoted stays, and an ending without a style.
                 {U"「本だ。」を見た。", "「本だ。」を見ました。 polite 1 0"},
                 {U"「本だ。」", "-"},
                 {U"手紙。", "-"},
                 // おき may be of おく or of おきる.
                 {U"おきました。", "おきました。 plain 0 1"},
                 {U"おく。", "おきます。 polite 1 0"},
                 // Words that are several.
                 {U"変だ。", "変です。 polite 1 0"},
                 {U"変だった。", "変でした。 polite 1 0"},
                 {U"変です。", "変だ。 plain 1 0"},
                 {U"本はとても高い。", "本はとても高いです。 polite 1 0"},
                 {U"本はとても高いです。", "本はとても高い。 plain 1 0"},
                 {U"本を書く。", "本を書きます。 polite 1 0"},
                 {U"とてもいいです。", "とてもいい。 plain 1 0"},
                 {U"手紙を書きましょう。", "手紙を書こう。 plain 1 0"},
                 {U"手紙を書こう。", "手紙を書きましょう。 polite 1 0"},
                 {U"使用します。", "使用する。 plain 1 0"},
                 {U"できます。できません。", "できる。できない。 plain 2 0"},
                 // 達する: as it is written more.
                 {U"達する。有する。有しない。", "達します。有します。有しません。 polite 3 0"},
                 {U"有します。有しません。", "有する。有しない。 plain 2 0"},
                 {U"達します。達しました。", "達する。達した。 plain 2 0"},
                 {U"達しません。訳しません。", "達しない。訳さない。 plain 2 0"},
                 {U"訳します。", "訳す。 plain 1 0"},
                 {U"こする。", "こする。 polite 0 1"}, // (may be 擦る)
                 // Of two verbs, the one that is written much more, or none.
                 {U"わかった。", "わかりました。 polite 1 0"},
                 {U"本をよんだ。", "本をよんだ。 polite 0 1"},
                 {U"手紙をついだ。", "手紙をついだ。 polite 0 1"},
                 {U"本をひろう。", "本をひろう。 polite 0 1"},
                 {U"噴出します。目指します。", "噴出します。目指す。 plain 1 1"},
                 {U"すみませんでした。", "すみませんでした。 plain 0 1"},
                 {U"本を行った。", "本を行いました。 polite 1 0"},
                 {U"家に行った。", "家に行きました。 polite 1 0"},
                 {U"書いて行った。", "書いて行きました。 polite 1 0"},
                 {U"年に行った。", "年に行った。 polite 0 1"},
                 {U"家で行った。", "家で行った。 polite 0 1"},
                 {U"", "-"}}) {
            expect("restyle " + aster::toU8(text), restyle(text), want);
        }
        expect("restyle-no-data", aster::restyle(U"本だ。", {&dictionary, nullptr, nullptr, nullptr}) ? "y" : "n", "n");
    }
    fs::remove_all(dir);
}

void afterCommitTests() {
    using aster::Key;
    using aster::RequestKind;
    using S = aster::Key::Sym;
    Key fix = Key::character('H');
    fix.ctrl = fix.shift = true;
    const Key tab = Key::special(S::Tab), enter = Key::special(S::Return);
    struct Case {
        aster::SessionConfig config;
        FakeBackend backend;
        FakeHost host;
        std::unique_ptr<aster::Session> session;
        Case(bool next, bool homophones) {
            config.enablePrediction = false;
            config.enableRomaji = false;
            config.predictNext = next;
            config.checkHomophones = homophones;
            host.tells = true;
            session = std::make_unique<aster::Session>(backend, host, config);
        }
        // Types, converts, and takes the candidate `down` steps from the first.
        void commit(const std::string &keys, std::vector<std::string> candidates, int down = 0,
                    std::vector<std::string> learned = {}) {
            typeKeys(*session, keys);
            session->processKey(Key::special(S::Henkan));
            answer(std::move(candidates), std::move(learned));
            for (int i = 0; i < down; ++i) session->processKey(Key::special(S::Down));
            session->processKey(Key::special(S::Return));
        }
        void answer(std::vector<std::string> candidates, std::vector<std::string> learned = {}) {
            auto result = resultFor(backend.submitted.back(), std::move(candidates),
                                    std::move(learned));
            session->onResult(result);
        }
        bool asked(RequestKind kind) const {
            return !backend.submitted.empty() && backend.submitted.back().kind == kind;
        }
        std::string state() const {
            return host.committed + "|" + host.view.preeditText() + "|" +
                   candidateTexts(host.view);
        }
    };
    auto offered = [&](Case &c) {
        c.commit("osewaninatte", {"お世話になって"});
        expect("next-asked", c.asked(RequestKind::Next)
                                 ? c.backend.submitted.back().condition.leftContext : "other",
               "お世話になって");
        c.answer({"おります", "いる"}, {"おります", "いる"});
    };
    {
        Case c(true, false);
        offered(c);
        expect("next-shown", c.state(), "お世話になって||おります,いる,");
        expect("next-wants-tab", c.session->wantsKey(tab) ? "y" : "n", "y");
        expect("next-wants-others",
               std::string(c.session->wantsKey(enter) ? "y" : "n") +
                   (c.session->wantsKey(Key::special(S::Right)) ? "y" : "n") +
                   (c.session->wantsKey(Key::special(S::Escape)) ? "y" : "n"), "nnn");
        c.session->processKey(tab);
        expect("next-chosen", c.state(), "お世話になって|おります|おります,いる,");
        c.session->processKey(tab);
        expect("next-second", c.state(), "お世話になって|いる|おります,いる,");
        c.session->processKey(Key::special(S::Escape));
        expect("next-escape", c.state(), "お世話になって||");
        expect("next-tab-gone", c.session->wantsKey(tab) ? "y" : "n", "n");
    }
    {
        Case c(true, false);
        offered(c);
        c.backend.recorded.clear();
        c.session->processKey(tab);
        c.session->processKey(enter);
        expect("next-commit", c.host.committed, "お世話になっております");
        expect("next-learned", c.backend.recorded.size() == 1
                                   ? c.backend.recorded[0].second : "other", "おります");
        expect("next-again", c.asked(RequestKind::Next) ? "y" : "n", "y");
        Key back = Key::special(S::BackSpace);
        back.ctrl = true;
        c.session->processKey(back);
        expect("next-undo", c.host.committed, "お世話になって");
    }
    {
        // Any other key after Tab takes the word, and does what it does.
        Case c(true, false);
        offered(c);
        c.session->processKey(tab);
        const bool taken = c.session->processKey(Key::special(S::Left));
        expect("next-then-left", (taken ? "taken " : "") + std::to_string(c.host.forwarded.size()),
               "taken 1");
    }
    {
        Case c(true, false);
        offered(c);
        c.session->processKey(tab);
        typeKeys(*c.session, "a");
        expect("next-then-letter", c.state(), "お世話になっております|あ|");
    }
    {
        Case c(true, false);
        offered(c);
        c.session->selectCandidate(1);
        expect("next-click", c.host.committed, "お世話になっている");
    }
    for (const auto &key : {enter, Key::special(S::Right), Key::special(S::BackSpace)}) {
        // Every other key is the application's, and takes the offer away.
        Case c(true, false);
        offered(c);
        const bool taken = c.session->processKey(key);
        expect("next-other-key", (taken ? "taken " : "") + c.state(), "お世話になって||");
        expect("next-other-key-tab", c.session->wantsKey(tab) ? "y" : "n", "n");
    }
    {
        Case c(true, false);
        offered(c);
        expect("next-shift-alone", c.session->keyPassed(Key::special(S::Other)) ? "y" : "n", "n");
        expect("next-key-passed", c.session->keyPassed(enter) ? c.state() : "kept",
               "お世話になって||");
    }
    {
        Case c(true, false);
        offered(c);
        typeKeys(*c.session, "a");
        expect("next-letter", c.state(), "お世話になって|あ|");
    }
    {
        // Late: a key was pressed meanwhile.
        Case c(true, false);
        c.commit("osewaninatte", {"お世話になって"});
        c.session->keyPassed(enter);
        c.answer({"おります"}, {"おります"});
        expect("next-late", c.state(), "お世話になって||");
    }
    {
        // The caret moved.
        Case c(true, false);
        offered(c);
        expect("next-caret-here", c.session->checkOffer() ? "gone" : "kept", "kept");
        c.host.committed = "別の";
        expect("next-caret-tab", c.session->wantsKey(tab) ? "y" : "n", "n");
        expect("next-caret-moved", c.session->checkOffer() ? c.state() : "kept", "別の||");
    }
    {
        // An old server takes it for a conversion.
        Case c(true, false);
        c.commit("osewaninatte", {"お世話になって"});
        auto old = resultFor(c.backend.submitted.back(), {"お"}, {"お"});
        old.kind = RequestKind::Conversion;
        c.session->onResult(old);
        expect("next-old-server", c.state(), "お世話になって||");
    }
    for (const int what : {0, 1, 2, 3}) {
        Case c(what != 3, false);
        c.host.isSensitive = what == 0;
        c.host.noLearning = what == 1;
        c.host.paused = what == 2;
        c.commit("osewaninatte", {"お世話になって"});
        expect("next-not-asked", c.asked(RequestKind::Next) ? "asked" : "no", "no");
    }

    auto wrong = [&](Case &c, int down = 0, std::vector<std::string> learned = {}) {
        c.host.committed.clear();
        c.commit("igai", {"以外", "意外"}, down, std::move(learned));
        c.commit("tokanntann", {"と簡単"});
    };
    {
        Case c(false, true);
        wrong(c);
        expect("review-asked", c.asked(RequestKind::Review)
                                   ? aster::toU8(c.backend.submitted.back().kana) : "other",
               "いがいとかんたん\uEE01以外と簡単\uEE010000000" "0");
        c.backend.forgotten.clear();
        c.backend.recorded.clear();
        c.answer({"意外と簡単"});
        expect("review-told", c.host.view.aux, "もしかして: 意外と簡単（Ctrl+Shift+H で直す）");
        {
            // Where it cannot be put right, the key is not told.
            Case other(false, true);
            other.host.replaces = false;
            wrong(other);
            other.answer({"意外と簡単"});
            expect("review-told-only", other.host.view.aux, "もしかして: 意外と簡単");
        }
        expect("review-wants", c.session->wantsKey(fix) ? "y" : "n", "y");
        c.session->processKey(fix);
        expect("review-fixed", c.host.committed + "|" + c.host.view.aux, "意外と簡単|");
        expect("review-forgotten", c.backend.forgotten.size() == 1
                                       ? c.backend.forgotten[0].second : "other", "以外");
        expect("review-learned", c.backend.recorded.size() == 1
                                     ? c.backend.recorded[0].first + c.backend.recorded[0].second
                                     : "other", "いがい意外");
        expect("review-once", c.session->wantsKey(fix) ? "y" : "n", "n");
    }
    {
        // The text is another by now.
        Case c(false, true);
        wrong(c);
        c.answer({"意外と簡単"});
        c.host.committed = "別の文";
        c.session->processKey(fix);
        expect("review-moved", c.host.committed, "別の文");
    }
    {
        // Another key: it is as it was.
        Case c(false, true);
        wrong(c);
        c.answer({"意外と簡単"});
        c.session->processKey(enter);
        expect("review-dismissed", c.host.committed + "|" + c.host.view.aux +
                                       (c.session->wantsKey(fix) ? "y" : "n"), "以外と簡単|n");
    }
    for (const bool learned : {false, true}) {
        // What the user chose, or chose before, is to stay.
        Case c(false, true);
        wrong(c, learned ? 0 : 1, learned ? std::vector<std::string>{"以外"}
                                          : std::vector<std::string>());
        const std::string kana = aster::toU8(c.backend.submitted.back().kana);
        expect("review-chosen", kana.substr(kana.size() - 8), "11100000");
    }
    {
        // So is what was learned, in a live conversion.
        Case c(false, true);
        c.config.liveConversion = true;
        for (const bool first : {true, false}) {
            typeKeys(*c.session, first ? "igai" : "tokanntann");
            first ? c.answer({"以外"}, {"以外"}) : c.answer({"と簡単"});
            c.session->processKey(enter);
        }
        expect("review-live-learned", c.asked(RequestKind::Review)
                                          ? aster::toU8(c.backend.submitted.back().kana) : "other",
               "いがいとかんたん\uEE01以外と簡単\uEE01111000" "00");
    }
    {
        // Taken back and committed again, it is looked at again.
        Case c(false, true);
        wrong(c);
        Key back = Key::special(S::BackSpace);
        back.ctrl = true;
        c.session->processKey(back);
        expect("review-undo", c.host.committed, "以外");
        c.session->processKey(enter);
        expect("review-undo-again", c.asked(RequestKind::Review) &&
                                            c.backend.submitted.back().kana.substr(0, 8) ==
                                                U"いがいとかんたん" ? "asked" : "no", "asked");
        // The caret moved before the answer: it is not for that place.
        c.host.committed = "別の";
        c.answer({"意外と簡単"});
        expect("review-late", c.host.view.aux, "");
    }
    {
        // 」 was there by chance: what came before it is elsewhere.
        Case c(false, true);
        c.commit("igai", {"以外"});
        typeKeys(*c.session, "]");
        c.session->processKey(enter);
        c.host.committed = "別の」";
        c.commit("tokanntann", {"と簡単"});
        if (c.asked(RequestKind::Review)) {
            c.answer({"★"});
        }
        expect("review-elsewhere", c.host.view.aux, "");
    }
    {
        // The words that come next, by kana keys: the digits type kana.
        Case c(true, false);
        c.config.kanaInput = true;
        Key a = Key::character('3'), one = Key::character('1'), wo = Key::special(S::Other);
        a.code = 4;
        one.code = 2;
        wo.code = 11;
        wo.shift = true;
        for (const Key &key : {one, wo}) {
            c.host.committed.clear();
            c.session->processKey(a);
            c.session->processKey(enter);
            c.answer({"おります", "いる"}, {"おります", "いる"});
            c.session->processKey(tab);
            c.session->processKey(key);
            expect("next-kana", c.state(), std::string("あおります|") +
                                               (key.code == 2 ? "ぬ" : "を") + "|");
            c.session->processKey(Key::special(S::Escape));
        }
    }
    {
        // The caret moved before they are known.
        Case c(true, false);
        c.commit("osewaninatte", {"お世話になって"});
        c.host.committed = "別の";
        c.answer({"おります"}, {"おります"});
        expect("next-late-moved", c.state(), "別の||");
    }
    {
        // Another sentence.
        Case c(false, true);
        c.commit("igai.", {"以外。"});
        c.commit("tokanntann", {"と簡単"});
        expect("review-sentence", c.asked(RequestKind::Review) ? "asked" : "no", "no");
    }
    {
        // Nothing of a password is kept.
        Case c(false, true);
        c.host.isSensitive = true;
        c.commit("igai", {"以外"});
        c.host.isSensitive = false;
        c.commit("tokanntann", {"と簡単"});
        expect("review-password", c.asked(RequestKind::Review) ? "asked" : "no", "no");
    }
    {
        // Both: the words first.
        Case c(true, true);
        wrong(c);
        expect("both-next", c.asked(RequestKind::Next) ? "y" : "n", "y");
        c.answer({"だった"}, {"だった"});
        expect("both-review", c.asked(RequestKind::Review) ? "y" : "n", "y");
        c.answer({"意外と簡単"});
        expect("both-shown", c.state(), "以外と簡単||だった,");
        c.session->processKey(fix);
        expect("both-fixed", c.state(), "意外と簡単||");
    }
    {
        aster::UserHistory history;
        history.record("おります", "おります", "お世話になって", 1);
        history.record("いる", "居る", "って", 2);
        const auto next = history.next("いつもお世話になって", 3);
        expect("next-history", next.size() == 1 ? next[0].text : "other", "おります");
        expect("next-history-other", history.next("取って", 3).empty() ? "none" : "some", "none");
    }
}

void sessionTests() {
    using aster::Key;
    using S = aster::Key::Sym;
    aster::SessionConfig config;
    config.enableRomaji = false;
    config.enablePrediction = false;

    {
        const auto path = std::filesystem::temp_directory_path() / "aster-test-meanings.tsv";
        const auto japanese =
            std::filesystem::temp_directory_path() / "aster-test-meanings-japanese.tsv";
        {
            std::ofstream out(path, std::ios::binary);
            out << "beautiful\t《形》美しい\t0\nbeautiful\t《形》みごとな\t1\n"
                   "記者\t新聞や雑誌の記者\t0\n長い\tあいうえおかきくけこさしすせそ\t0\n";
        }
        {
            aster::Meanings meanings; // unmapped before the file is removed
            expect("meanings-load", meanings.load(path.string()) ? "y" : "n", "y");
            expect("meanings-english", meanings.describe("Beautiful"),
                   "《形》美しい / 《形》みごとな");
            expect("meanings-japanese", meanings.describe("記者"), "新聞や雑誌の記者");
            expect("meanings-unknown", meanings.describe("汽車"), "");
            expect("meanings-truncate", meanings.describe("長い", 10), "あいうえおかきくけ…");
            // Wiktionary's meanings come first for Japanese words, never for
            // English ones.
            {
                std::ofstream out(japanese, std::ios::binary);
                out << "beautiful\t美しい\t1\n記者\t記事を書く人\t1\n";
            }
            expect("meanings-japanese-load", meanings.loadJapanese(japanese.string()) ? "y" : "n",
                   "y");
            expect("meanings-japanese-preferred", meanings.describe("記者"), "記事を書く人");
            expect("meanings-japanese-fallback", meanings.describe("長い", 10),
                   "あいうえおかきくけ…");
            expect("meanings-english-kept", meanings.describe("beautiful"),
                   "《形》美しい / 《形》みごとな");
        }
        std::error_code ec;
        std::filesystem::remove(path, ec);
        std::filesystem::remove(japanese, ec);
    }

    {
        // Mozc-style lattice conversion, with a tiny dictionary and costs.
        const char *pos = "0 BOS/EOS,*,*,*,*,*,*\n1 名詞,一般,*,*,*,*,*\n2 助詞,格助詞,一般,*,*,*,*\n"
                          "3 記号,一般,*,*,*,*,*\n4 名詞,数,*,*,*,*,*\n";
        // 5x5, row = right id of the word before, column = left id of the next.
        const int costs[5][5] = {{1000, 0, 1000, 1000, 0},
                                 {0, 3000, 0, 1000, 3000},
                                 {0, 0, 2000, 1000, 0},
                                 {0, 0, 0, 0, 0},
                                 {0, 1000, 0, 1000, 1000}};
        std::string connectionText = "5\n";
        for (const auto &row : costs) {
            for (int c : row) {
                connectionText += std::to_string(c) + "\n";
            }
        }
        aster::Connection connection;
        expect("connection-load", connection.assign(connectionText, pos) ? "y" : "n", "y");
        expect("connection-order", std::to_string(connection.cost(1, 4)) + " " +
                                       std::to_string(connection.cost(4, 1)),
               "3000 1000");
        expect("connection-pos", std::to_string(connection.posId("名詞,数,*,*,*,*,*")), "4");
        expect("connection-pos-missing", std::to_string(connection.posId("動詞")), "-1");

        struct Row {
            std::string reading, word;
            int cost, lid, rid;
        };
        std::vector<Row> rows = {{"くるま", "車", 3000, 1, 1}, {"くる", "来る", 3500, 1, 1},
                                 {"で", "で", 100, 2, 2},      {"まで", "まで", 200, 2, 2},
                                 {"まつ", "待つ", 3000, 1, 1}, {"まつ", "松", 3200, 1, 1},
                                 {"えん", "円", 2000, 1, 1}};
        std::sort(rows.begin(), rows.end(), [](const Row &a, const Row &b) {
            return std::tie(a.reading, a.cost) < std::tie(b.reading, b.cost);
        });
        const auto dir = std::filesystem::temp_directory_path();
        const auto withPos = dir / "aster-test-lattice.tsv";
        const auto withoutPos = dir / "aster-test-lattice-old.tsv";
        {
            std::ofstream out(withPos, std::ios::binary), old(withoutPos, std::ios::binary);
            for (const auto &r : rows) {
                out << r.reading << '\t' << r.word << '\t' << r.cost << '\t' << r.lid << '\t'
                    << r.rid << '\n';
                old << r.reading << '\t' << r.word << '\t' << r.cost << '\n';
            }
        }
        {
            aster::Dictionary dictionary, oldDictionary;
            dictionary.load(withPos.string());
            oldDictionary.load(withoutPos.string());
            const aster::LatticeConverter lattice(dictionary, connection);
            expect("lattice-available", lattice.available() ? "y" : "n", "y");
            {
                const auto typo = aster::correctTypo("kurmade", dictionary, lattice);
                expect("typo-lattice", typo ? aster::toU8(*typo) : "-", "くるまで");
                expect("typo-lattice-right",
                       aster::correctTypo("kurumade", dictionary, lattice) ? "y" : "n", "n");
            }
            {
                aster::UserDictionary user;
                user.assign("きしゃ\t喜社\t組織\nめあど\tMAIL\t短縮よみ\n");
                const auto paths = lattice.convert(U"きしゃ", 3, 0, &user);
                expect("lattice-user-word", paths.empty() ? "" : paths[0].text(), "喜社");
                expect("lattice-user-flag",
                       !paths.empty() && paths[0].hasUserWord() ? "y" : "n", "y");
                std::vector<aster::ZenzCandidate> ranked{{"記者", -1.0f}, {"喜社", -20.0f}};
                aster::ConversionWorker::preferUserWord(ranked, paths, "喜社");
                expect("prefer-user-word", ranked[1].logProb > ranked[0].logProb ? "y" : "n", "y");
                ranked = {{"記者", -1.0f}};
                aster::ConversionWorker::preferUserWord(ranked, paths, "喜社");
                expect("prefer-user-word-missing",
                       ranked.size() == 2 && ranked[1].logProb > ranked[0].logProb ? "y" : "n",
                       "y");
                ranked = {{"記者", -1.0f}, {"汽車", -2.0f}};
                aster::ConversionWorker::preferUserWord(ranked, lattice.convert(U"きしゃ", 3),
                                                        "汽車");
                expect("prefer-user-word-none", ranked[1].logProb < ranked[0].logProb ? "y" : "n",
                       "y");
                const auto mail = lattice.convert(U"めあど", 1, 0, &user);
                expect("lattice-user-alone", mail.empty() ? "" : mail[0].text(), "めあど");
            }
            expect("lattice-old-dictionary",
                   aster::LatticeConverter(oldDictionary, connection).available() ? "y" : "n", "n");
            auto show = [](const std::vector<aster::LatticePath> &paths) {
                std::string out;
                for (const auto &p : paths) {
                    out += out.empty() ? "" : " / ";
                    for (size_t i = 0; i < p.words.size(); ++i) {
                        out += (i ? "|" : "") + p.words[i].text;
                    }
                    out += " " + std::to_string(p.cost);
                }
                return out;
            };
            // 車|で|待つ: 3000 + 100 + 3000, connections 0.
            expect("lattice-nbest", show(lattice.convert(U"くるまでまつ", 3)),
                   "車|で|待つ 6100 / 車|で|松 6300 / 来る|まで|待つ 6700");
            // No word spans the boundary after くる.
            expect("lattice-boundary", show(lattice.convert(U"くるまでまつ", 1, 2)),
                   "来る|まで|待つ 6700");
            // Kana no word covers pass through; a number (1000) is 名詞,数, which 円
            // follows at 1000.
            const auto unknown = lattice.convert(U"くるまぬ", 1);
            expect("lattice-unknown", unknown.empty() ? "" : unknown[0].text(), "車ぬ");
            const auto number = lattice.convert(U"2000えん", 1);
            expect("lattice-number",
                   number.empty() ? "" : show(number), "2000|円 4000");
            expect("lattice-katakana", show(lattice.convert(U"クルマ", 1)), "車 3000");
            // Without the model the worker converts with the lattice alone,
            // a segment cut at its boundary.
            aster::ConversionRequest request;
            request.kana = U"くるまでまつ";
            request.length = request.kana.size();
            const aster::ConversionData data{&dictionary, nullptr, &lattice};
            auto join = [](const std::vector<std::string> &v) {
                std::string out;
                for (const auto &s : v) {
                    out += (out.empty() ? "" : " ") + s;
                }
                return out;
            };
            expect("worker-lattice-only",
                   join(aster::ConversionWorker::convert(nullptr, data, request)),
                   "車で待つ 車で松 来るまで待つ 来るまで松");
            request.length = 2;
            expect("worker-lattice-only-segment",
                   join(aster::ConversionWorker::convert(nullptr, data, request)), "来る");
        }
        std::error_code ec;
        std::filesystem::remove(withPos, ec);
        std::filesystem::remove(withoutPos, ec);
    }

    {
        aster::WordList words;
        words.assign("the\nhelp\nheld\nhello\nhelicopter\nhe\nTokyo\r\n");
        auto joined = [](const std::vector<std::string> &v) {
            std::string out;
            for (const auto &w : v) out += w + ",";
            return out;
        };
        expect("words-complete", joined(words.complete("hel", 3)), "help,held,hello,");
        expect("words-case", joined(words.complete("TOK", 3)), "tokyo,");
        expect("words-longer-only", joined(words.complete("help", 3)), "");
        expect("words-none", joined(words.complete("x", 3)), "");
    }

    {
        // Symbols and emoticons follow the model's candidates; single kanji
        // come last.
        using K = aster::Extra::Kind;
        FakeBackend backend;
        FakeHost host;
        host.extras["ひだり"] = {{K::Symbol, "←", "矢印 左"},
                                 {K::Symbol, "◁", "左向三角"},
                                 {K::Emoticon, "(^^)", "顔文字"},
                                 {K::Kanji, "左", "単漢字"},
                                 {K::Kanji, "佐", "単漢字"}};
        host.meanings["左"] = "北を向いたとき西の方";
        aster::Session session(backend, host, config);
        typeKeys(session, "hidari");
        session.processKey(Key::special(S::Space));
        auto result = resultFor(backend.submitted[0], {"左"});
        session.onResult(result);
        expect("extras-candidates", candidateTexts(host.view),
               "左,←,◁,(^^),ひだり,ヒダリ,ﾋﾀﾞﾘ,佐,");
        expect("extras-comment", host.view.candidates[1].comment, "矢印 左");
        expect("extras-kanji-comment", host.view.candidates[7].comment, "単漢字");
        expect("extras-model-no-comment", host.view.candidates[0].comment, "");
        session.processKey(Key::special(S::Space));
        expect("extras-no-meaning", host.view.description, "");
        session.processKey(Key::special(S::Return));
        expect("extras-commit", host.committed, "←");
    }

    {
        // A misread reading offers the right word after the first candidate;
        // the old form of the first candidate is offered.
        using K = aster::Extra::Kind;
        FakeBackend backend;
        FakeHost host;
        host.extras["ふいんき"] = {{K::Correction, "雰囲気", "ふんいき"}};
        host.extras["学"] = {{K::Variant, "斈", "俗字"}, {K::Variant, "學", "旧字体"}};
        aster::Session session(backend, host, config);
        typeKeys(session, "fuinki");
        session.processKey(Key::special(S::Space));
        auto result = resultFor(backend.submitted[0], {"不陰気", "府院気"});
        session.onResult(result);
        expect("correction-position", candidateTexts(host.view),
               "不陰気,雰囲気,府院気,ふいんき,フインキ,ﾌｲﾝｷ,");
        expect("correction-comment", host.view.candidates[1].comment, "もしかして: ふんいき");
        session.processKey(Key::special(S::Escape));
        session.processKey(Key::special(S::Escape));
        typeKeys(session, "gakkou");
        session.processKey(Key::special(S::Space));
        result = resultFor(backend.submitted.back(), {"学校"});
        session.onResult(result);
        expect("old-form", candidateTexts(host.view), "学校,がっこう,ガッコウ,ｶﾞｯｺｳ,學校,");
        expect("old-form-comment", host.view.candidates[4].comment, "旧字体");
    }

    {
        // Typing one key off to the side.
        auto opt = [](const std::optional<std::string> &s) { return s ? *s : "(none)"; };
        auto opt32 = [](const std::optional<std::u32string> &s) {
            return s ? aster::toU8(*s) : "(none)";
        };
        expect("keyshift-left", opt(aster::shiftKeys("lupijs", -1)), "kyouha");
        expect("keyshift-right", opt(aster::shiftKeys("jurrw", 1)), "kitte");
        expect("keyshift-edge", opt(aster::shiftKeys("ask", -1)), "(none)"); // left of A
        expect("keyshift-jis", opt(aster::shiftKeys("@;,-1", -1)), "plm-1");
        expect("keyshift-clean", aster::isCleanReading(U"きょうは") ? "y" : "n", "y");
        expect("keyshift-letters", aster::isCleanReading(U"ぅぴjs") ? "y" : "n", "n");
        expect("keyshift-small-first", aster::isCleanReading(U"ぅぴ") ? "y" : "n", "n");
        expect("keyshift-correct-right-hand",
               opt32(aster::correctKeyShift("lupijsooyrmlofrdimr")), "きょうはいいてんきですね");
        expect("keyshift-correct-left-hand", opt32(aster::correctKeyShift("jurrw")), "きって");
        expect("keyshift-typed-right", opt32(aster::correctKeyShift("kyouha")), "(none)");
        expect("keyshift-hopeless", opt32(aster::correctKeyShift("xqzqx")), "(none)");

        // The session corrects the reading before converting.
        FakeBackend backend;
        FakeHost host;
        aster::Session session(backend, host, config);
        typeKeys(session, "lupijs");
        session.processKey(Key::special(S::Space));
        expect("keyshift-request", aster::toU8(backend.submitted.back().kana), "きょうは");
        auto result = resultFor(backend.submitted.back(), {"今日は", "強は"});
        session.onResult(result);
        expect("keyshift-candidates", candidateTexts(host.view),
               "今日は,強は,きょうは,キョウハ,ｷｮｳﾊ,lupijs,");
        expect("keyshift-typed-comment", host.view.candidates.back().comment, "入力どおり");
        expect("keyshift-aux", host.view.aux, "きょうは  [1/6]  キーのずれを補正（入力: lupijs）");
        session.processKey(Key::special(S::Return));
        expect("keyshift-commit", host.committed, "今日は");

        // Not after editing (they may be an English word all the same), and not
        // when turned off.
        typeKeys(session, "lupijsx");
        session.processKey(Key::special(S::BackSpace));
        session.processKey(Key::special(S::Space));
        expect("keyshift-edited", aster::toU8(backend.submitted.back().kana), "lupijs");
        result = resultFor(backend.submitted.back(), {});
        session.onResult(result);
        expect("keyshift-edited-kana", aster::toU8(backend.submitted.back().kana), "ぅぴjs");
        session.processKey(Key::special(S::Escape));
        session.processKey(Key::special(S::Escape));
        aster::SessionConfig off = config;
        off.correctKeyShift = false;
        off.correctEnglish = false;
        FakeBackend backend2;
        aster::Session plain(backend2, host, off);
        typeKeys(plain, "lupijs");
        plain.processKey(Key::special(S::Space));
        expect("keyshift-off", aster::toU8(backend2.submitted.back().kana), "ぅぴjs");
    }

    {
        // Key names and the keymap.
        auto name = [](std::string_view text) {
            auto b = aster::parseKeyBinding(text);
            if (!b) return std::string("(none)");
            std::string out;
            if (b->ctrl) out += "C-";
            if (b->alt) out += "A-";
            if (b->super) out += "W-";
            if (b->shift) out += "S-";
            out += b->sym == S::Char ? std::string(1, b->ch) : std::to_string(static_cast<int>(b->sym));
            return out;
        };
        expect("keyname-ctrl", name("Control+j"), "C-j");
        expect("keyname-ctrl-upper", name("Ctrl+J"), "C-S-j");
        expect("keyname-shift-tab", name("Shift+Tab"), name("ISO_Left_Tab"));
        expect("keyname-case", name("SPACE"), name("space"));
        expect("keyname-symbol", name("Control+comma"), "C-,");
        expect("keyname-plus", name("Control++"), "C-+");
        expect("keyname-alt", name("Alt+semicolon"), "A-;");
        expect("keyname-super", name("Super+semicolon"), "W-;");
        expect("keyname-unknown", name("Hyperspace"), "(none)");
        expect("keyname-bad-modifier", name("Foo+a"), "(none)");
        std::vector<std::string> unknown;
        auto list = aster::parseKeyBindings("Control+j, Control+, nope Return", &unknown);
        expect("keylist-size", std::to_string(list.size()), "3");
        expect("keylist-unknown", unknown.size() == 1 ? unknown[0] : "?", "nope");

        using A = aster::KeyAction;
        using KS = aster::KeyState;
        const aster::Keymap defaults;
        auto action = [&](const aster::Keymap &map, const Key &key, KS state) {
            auto a = map.lookup(key, state);
            return a ? std::string(aster::keyActions()[static_cast<size_t>(*a)].name) : "(none)";
        };
        Key ctrlH = Key::character('h');
        ctrlH.ctrl = true;
        expect("keymap-default-convert", action(defaults, Key::special(S::Space), KS::Input),
               "Convert");
        expect("keymap-default-next", action(defaults, Key::special(S::Space), KS::Conversion),
               "NextCandidate");
        expect("keymap-default-prev", action(defaults, Key::special(S::Space, true), KS::Conversion),
               "PrevCandidate");
        expect("keymap-shift-ignored", action(defaults, Key::special(S::Return, true), KS::Input),
               "Commit");
        expect("keymap-shrink", action(defaults, Key::special(S::Left, true), KS::Conversion),
               "Shrink");
        expect("keymap-ctrl-h", action(defaults, ctrlH, KS::Input), "Backspace");
        expect("keymap-char", action(defaults, Key::character('a'), KS::Input), "(none)");

        // A session with other keys: Ctrl+J converts and moves to the next
        // candidate, Ctrl+K back, Ctrl+L commits; Space only converts.
        aster::SessionConfig custom = config;
        auto keys = [](const char *text) { return aster::parseKeyBindings(text); };
        custom.keymap.set(A::Convert, keys("space Control+j"));
        custom.keymap.set(A::NextCandidate, keys("Control+j"));
        custom.keymap.set(A::PrevCandidate, keys("Control+k"));
        custom.keymap.set(A::Commit, keys("Control+l"));
        FakeBackend backend;
        FakeHost host;
        aster::Session session(backend, host, custom);
        auto ctrl = [](char c) {
            Key key = Key::character(c);
            key.ctrl = true;
            return key;
        };
        typeKeys(session, "kami");
        session.processKey(ctrl('j'));
        expect("custom-convert", std::to_string(backend.submitted.size()), "1");
        auto result = resultFor(backend.submitted.back(), {"紙", "神", "髪"});
        session.onResult(result);
        session.processKey(ctrl('j'));
        session.processKey(ctrl('j'));
        session.processKey(ctrl('k'));
        expect("custom-selected", std::to_string(host.view.selected), "1");
        session.processKey(Key::special(S::Space)); // no longer moves
        expect("custom-space-unbound", std::to_string(host.view.selected), "1");
        session.processKey(Key::special(S::Return)); // no longer commits
        expect("custom-return-unbound", host.committed, "");
        session.processKey(ctrl('l'));
        expect("custom-commit", host.committed, "神");
        // A letter bound to an action does it instead of typing.
        custom.keymap.set(A::Cancel, keys("Escape q"));
        typeKeys(session, "kaq");
        expect("custom-letter", host.view.preeditText(), "");
    }

    {
        // A fourth column of a dictionary file.
        const auto path = std::filesystem::temp_directory_path() / "aster-test-symbols.tsv";
        {
            std::ofstream out(path, std::ios::binary);
            out << "ひだり\t←\t3\tsymbol\t矢印 左\nひだり\t◁\t10002\n";
        }
        {
            aster::Dictionary dictionary;
            dictionary.load(path.string());
            const auto entries = dictionary.lookup("ひだり", 5);
            expect("dictionary-extra", entries.size() == 2 ? entries[0].word + entries[0].extra +
                                                                 "|" + entries[1].word +
                                                                 entries[1].extra
                                                           : "", "←symbol\t矢印 左|◁");
            aster::Extra extra;
            expect("extras-parse", aster::Extras::parse(entries[0], extra) &&
                                           extra.kind == aster::Extra::Kind::Symbol
                                       ? extra.text + "/" + extra.comment : "", "←/矢印 左");
            expect("extras-parse-unknown", aster::Extras::parse(entries[1], extra) ? "y" : "n",
                   "n");
        }
        {
            // CRLF line ends (a checkout on Windows) end each line at LF too.
            std::ofstream out(path, std::ios::binary | std::ios::trunc);
            out << "ひだり\t←\t3\tsymbol\t矢印 左\r\nみぎ\t→\t3\r\n";
        }
        {
            aster::Dictionary dictionary;
            dictionary.load(path.string());
            const auto left = dictionary.lookup("ひだり", 5);
            const auto right = dictionary.lookup("みぎ", 5);
            expect("dictionary-crlf",
                   left.size() == 1 && right.size() == 1
                       ? left[0].extra + "|" + std::to_string(right[0].cost)
                       : "",
                   "symbol\t矢印 左|3");
        }
        std::error_code ec;
        std::filesystem::remove(path, ec);
    }

    {
        // Per-kanji readings (mozc-extras.tsv's "kanji" entries).
        aster::KanjiReadings kr;
        kr.assign("へん\t返\t1\tkanji\t単漢字\nかん\t還\t1\tkanji\t単漢字\n"
                  "か\t可\t1\tkanji\t単漢字\nにん\t認\t1\tkanji\t単漢字\n"
                  "にち\t日\t1\tkanji\t単漢字\nき\t記\t1\tkanji\t単漢字\n"
                  "ひと\t人\t1\tkanji\t単漢字\nかい\t会\t1\tkanji\t単漢字\n"
                  "しゃ\t社\t1\tkanji\t単漢字\nいま\t今\t1\tkanji\t単漢字\n"
                  "ひ\t日\t2\tkanji\t単漢字\nたい\t体\t1\tkanji\t単漢字\n"
                  "わた\t渡\t1\tkanji\t単漢字\nはし\t橋\t1\tsymbol\tx\n");
        auto explains = [&kr](std::u32string_view text, std::u32string_view reading,
                              const aster::Dictionary *dictionary = nullptr) {
            return kr.explains(text, reading, dictionary) ? "yes" : "no";
        };
        expect("kanji-explains", explains(U"返還", U"へんかん"), "yes");
        expect("kanji-extra-kanji", explains(U"返還可", U"へんかん"), "no");
        expect("kanji-extra-kanji-2", explains(U"返還認可", U"へんかん"), "no");
        expect("kanji-okurigana", explains(U"渡る", U"わたる"), "yes");
        expect("kanji-sokuon", explains(U"日記", U"にっき"), "yes");
        expect("kanji-rendaku", explains(U"人々", U"ひとびと"), "yes");
        expect("kanji-rendaku-2", explains(U"会社", U"かいしゃ"), "yes");
        expect("kanji-unknown-kanji", explains(U"橋を", U"はしを"), "yes"); // 橋: no kanji entry
        expect("kanji-digits", explains(U"2000円", U"にせんえん"), "yes");
        expect("kanji-katakana", explains(U"アイス", U"あいす"), "yes");
        expect("kanji-jukujikun-no-dictionary", explains(U"今日", U"きょう"), "no");
        const auto path = std::filesystem::temp_directory_path() / "aster-test-jukujikun.tsv";
        {
            std::ofstream out(path, std::ios::binary);
            out << "きょう\t今日\t3000\n";
        }
        {
            aster::Dictionary dictionary;
            dictionary.load(path.string());
            expect("kanji-jukujikun", explains(U"今日は", U"きょうは", &dictionary), "yes");
            expect("kanji-jukujikun-wrong", explains(U"今日は", U"きのうは", &dictionary), "no");
        }
        std::error_code ec;
        std::filesystem::remove(path, ec);
    }

    {
        namespace up = aster::update;
        const char *json = R"({"url":"x","html_url":"https://github.com/katabame/aster/releases/tag/v0.2.0",
            "author":{"html_url":"https://github.com/someone"},"tag_name" : "v0.2.0","name":"Aster 0.2.0"})";
        const auto release = up::parseLatestRelease(json);
        expect("update-parse", release ? release->version + " " + release->url : "",
               "0.2.0 https://github.com/katabame/aster/releases/tag/v0.2.0");
        expect("update-parse-bad-tag",
               up::parseLatestRelease(R"({"tag_name":"v1/../x"})") ? "y" : "n", "n");
        expect("update-parse-none", up::parseLatestRelease(R"({"message":"Not Found"})") ? "y" : "n",
               "n");
        expect("update-compare", std::to_string(up::compareVersions("0.10.0", "0.9.1")), "1");
        expect("update-compare-equal", std::to_string(up::compareVersions("1.0", "1.0.0")), "0");
        expect("update-compare-less", std::to_string(up::compareVersions("0.1.0", "0.2.0")), "-1");
        expect("update-compare-huge",
               std::to_string(up::compareVersions("99999999999999999999999.0", "1.0")), "1");
        up::Release r{"0.2.0", "u"};
        expect("update-notify", up::shouldNotify(r, "0.1.0", "") ? "y" : "n", "y");
        expect("update-notify-same", up::shouldNotify(r, "0.2.0", "") ? "y" : "n", "n");
        expect("update-notify-told", up::shouldNotify(r, "0.1.0", "0.2.0") ? "y" : "n", "n");
        expect("update-notify-newer", up::shouldNotify({"0.3.0", "u"}, "0.1.0", "0.2.0") ? "y" : "n",
               "y");
        const auto path = std::filesystem::temp_directory_path() / "aster-test-update" / "notified";
        up::writeNotified(path.string(), "0.2.0");
        expect("update-notified-file", up::readNotified(path.string()), "0.2.0");
        expect("update-notified-none",
               up::readNotified((path.parent_path() / "missing").string()), "");
        std::error_code ec;
        std::filesystem::remove_all(path.parent_path(), ec);
    }

    {
        aster::Shortcodes codes;
        codes.assign("smile\t😄\n+1\t👍\nthumbsup\t👍\nthumbsdown\t👎\nthu\t⚡\r\n");
        std::string got;
        for (const auto &[code, emoji] : codes.complete("thu", 5)) got += code + "=" + emoji + ",";
        expect("shortcodes-complete", got, "thu=⚡,thumbsup=👍,thumbsdown=👎,");
        got.clear();
        for (const auto &[code, emoji] : codes.complete("+", 5)) got += code + "=" + emoji + ",";
        expect("shortcodes-one-per-emoji", got, "+1=👍,");
        expect("shortcodes-find", codes.find("THUMBSUP"), "👍");
        expect("shortcodes-find-none", codes.find("thumb"), "");
    }

    {
        // The data: Slack's codes, Discord's (JoyPixels), CLDR's names, and
        // gray for grey; emoji in a skin tone do not push others out.
        aster::Shortcodes codes;
        codes.load(std::string(ASTER_SOURCE_DIR) + "/data/emoji-shortcodes.tsv");
        std::string got;
        for (const char *code : {"grey_question", "gray_question", "white_question_mark", "slight_smile",
                                 "thumbsup_tone2", "flag_jp"}) {
            got += codes.find(code) + ",";
        }
        expect("shortcodes-data", got, "❔,❔,❔,🙂,👍🏼,🇯🇵,");
        got.clear();
        for (const auto &[code, emoji] : codes.complete("thu", 3)) got += code + "=" + emoji + ",";
        expect("shortcodes-data-complete", got, "thumbsup=👍,thumbsdown=👎,thunder_cloud_and_rain=⛈️,");
    }

    {
        // :code: becomes the emoji; ":" and a prefix offer completions.
        FakeBackend backend;
        FakeHost host;
        host.shortcodes.assign("smile\t😄\n+1\t👍\nthumbsup\t👍\nthumbsdown\t👎\n");
        host.words.assign("thumbs\n");
        aster::Session session(backend, host, config);
        typeKeys(session, "ryoukaidesu:+1:");
        expect("shortcode-exact", host.view.preeditText(), "りょうかいです👍");
        typeKeys(session, "ne");
        expect("shortcode-romaji-after", host.view.preeditText(), "りょうかいです👍ね");
        session.processKey(Key::special(S::Return));
        expect("shortcode-commit", host.committed, "りょうかいです👍ね");

        host.committed.clear();
        typeKeys(session, ":t");
        expect("shortcode-one-char", candidateTexts(host.view), "");
        typeKeys(session, "hu");
        expect("shortcode-completions", candidateTexts(host.view), "👍,👎,");
        expect("shortcode-comment", host.view.candidates.size() == 2
                                        ? host.view.candidates[0].comment : "", ":thumbsup:");
        expect("shortcode-aux", host.view.aux, "絵文字  Tab で選択");
        session.processKey(Key::special(S::Tab));
        session.processKey(Key::special(S::Tab));
        expect("shortcode-select", host.view.preeditText(), "👎");
        session.processKey(Key::special(S::Return));
        expect("shortcode-accepted", host.view.preeditText(), "👎");
        typeKeys(session, "a");
        expect("shortcode-mode-ended", host.view.preeditText(), "👎あ");
        session.processKey(Key::special(S::Escape));

        typeKeys(session, "12:30");
        expect("shortcode-not-after-digit", host.view.preeditText(), "12:30");
        session.processKey(Key::special(S::Escape));
        typeKeys(session, ":foo:a");
        expect("shortcode-unknown", host.view.preeditText(), ":foo:あ");
        session.processKey(Key::special(S::Escape));
        typeKeys(session, ":s");
        session.processKey(Key::special(S::BackSpace));
        session.processKey(Key::special(S::BackSpace));
        typeKeys(session, "a");
        expect("shortcode-deleted", host.view.preeditText(), "あ");
        session.processKey(Key::special(S::Escape));
        typeKeys(session, ":");
        session.processKey(Key::special(S::Return));
        expect("shortcode-lone-colon", host.committed, ":");
        // English word mode: "Note:" is not a shortcode, and stays English.
        typeKeys(session, "Note:thu");
        expect("shortcode-after-letter", host.view.preeditText(), "Note:thu");
        expect("shortcode-english-after", candidateTexts(host.view), "thumbs,");
        session.processKey(Key::special(S::Escape));
        // After a space in English word mode, ":" starts one; English mode
        // is back after it.
        typeKeys(session, "Hi");
        session.processKey(Key::special(S::Space, true));
        typeKeys(session, ":smile:x");
        expect("shortcode-in-english", host.view.preeditText(), "Hi 😄x");
    }

    {
        // English word mode completes the word left of the caret.
        FakeBackend backend;
        FakeHost host;
        host.words.assign("help\nheld\nhello\nworld\n");
        host.meanings["Held"] = "holdの過去形";
        aster::Session session(backend, host, config);
        typeKeys(session, "kore");
        typeKeys(session, "H");
        expect("english-one-letter", candidateTexts(host.view), "");
        typeKeys(session, "el");
        expect("english-completions", candidateTexts(host.view), "Help,Held,Hello,");
        expect("english-unselected", host.view.conversion ? "y" : "n", "n");
        session.processKey(Key::special(S::Tab));
        expect("english-select", host.view.preeditText(), "これHelp");
        expect("english-select-highlight",
               host.view.preedit.size() == 2 && host.view.preedit[1].highlighted ? "y" : "n", "y");
        session.processKey(Key::special(S::Tab));
        expect("english-meaning", host.view.description, "holdの過去形");
        session.processKey(Key::special(S::Tab));
        expect("english-select-next", host.view.preeditText(), "これHello");
        session.processKey(Key::special(S::Return));
        expect("english-accepted", host.view.preeditText(), "これHello");
        expect("english-not-committed", host.committed, "");
        // A complete word: no longer completions.
        expect("english-after", candidateTexts(host.view), "");
        session.processKey(Key::special(S::Return));
        expect("english-commit", host.committed, "これHello");
    }

    {
        // Escape goes back to the word as typed; typing takes the choice.
        FakeBackend backend;
        FakeHost host;
        host.words.assign("world\nwork\n");
        aster::Session session(backend, host, config);
        typeKeys(session, "WO");
        expect("english-upper", candidateTexts(host.view), "WORLD,WORK,");
        session.processKey(Key::special(S::Down));
        session.processKey(Key::special(S::Escape));
        expect("english-escape", host.view.preeditText(), "WO");
        expect("english-escape-list", candidateTexts(host.view), "WORLD,WORK,");
        session.processKey(Key::special(S::Tab));
        session.processKey(Key::character('!'));
        expect("english-type-through", host.view.preeditText(), "WORLD!");
        session.processKey(Key::special(S::Escape));
        typeKeys(session, "Wo");
        session.processKey(Key::character('2'));
        expect("english-digit-types", host.view.preeditText(), "Wo2");
        session.processKey(Key::special(S::Escape));
        typeKeys(session, "Wo");
        session.processKey(Key::special(S::Tab));
        session.processKey(Key::character('2'));
        expect("english-digit-picks", host.view.preeditText(), "Work");
        session.selectCandidate(0);
        expect("english-click-none", host.view.preeditText(), "Work");
        session.processKey(Key::special(S::Escape));
        typeKeys(session, "Wo");
        session.selectCandidate(0);
        expect("english-click", host.view.preeditText(), "World");
        // Without English word mode, letters are romaji: no completions.
        session.processKey(Key::special(S::Escape));
        typeKeys(session, "wo");
        expect("english-romaji", candidateTexts(host.view), "");
    }

    {
        FakeBackend backend;
        FakeHost host;
        aster::Session session(backend, host, config);
        typeKeys(session, "nihongo");
        expect("session-preedit", host.view.preeditText(), "にほんご");
        session.processKey(Key::special(S::Space));
        expect("session-request", std::to_string(backend.submitted.size()), "1");
        expect("session-request-kana", aster::toU8(backend.submitted[0].kana), "にほんご");
        expect("session-pending", host.view.aux, "変換中…");
        // Return typed before the result arrives is queued.
        expect("session-queued", session.processKey(Key::special(S::Return)) ? "y" : "n", "y");
        expect("session-not-committed-yet", host.committed, "");
        auto result = resultFor(backend.submitted[0], {"日本語", "二本語"});
        expect("session-result-taken", session.onResult(result) ? "y" : "n", "y");
        expect("session-commit", host.committed, "日本語");
        expect("session-learned", backend.recorded.size() == 1 ? backend.recorded[0].first + "=" +
                                                                     backend.recorded[0].second
                                                               : "",
               "にほんご=日本語");
        expect("session-empty", host.view.preeditText(), "");
    }

    {
        // Candidates: model results, then kana variants; learned texts first.
        FakeBackend backend;
        FakeHost host;
        host.meanings["記者"] = "新聞や雑誌の記者";
        host.meanings["汽車"] = "機関車で引かれる列車";
        aster::Session session(backend, host, config);
        typeKeys(session, "kisha");
        session.processKey(Key::special(S::Space));
        auto result = resultFor(backend.submitted[0], {"記者", "汽車"}, {"汽車"});
        session.onResult(result);
        expect("session-candidates", candidateTexts(host.view),
               "汽車,記者,きしゃ,キシャ,ｷｼｬ,");
        expect("session-meaning", host.view.description, "機関車で引かれる列車");
        expect("session-highlight", host.view.preedit.size() == 1 && host.view.preedit[0].highlighted
                                        ? "y" : "n", "y");
        session.processKey(Key::special(S::Space)); // next candidate
        expect("session-next", host.view.preeditText(), "記者");
        expect("session-meaning-next", host.view.description, "新聞や雑誌の記者");
        session.processKey(Key::special(S::Space));
        expect("session-meaning-none", host.view.description, "");
        session.processKey(Key::special(S::Up));
        session.processKey(Key::character('3'));
        expect("session-digit", host.committed, "きしゃ");
        // A result for another session is not taken.
        auto stale = resultFor(backend.submitted[0], {"x"});
        expect("session-stale", session.onResult(stale) ? "y" : "n", "n");
    }

    {
        // 0 is the tenth candidate of a page of ten, and else what it types.
        for (const int pageSize : {10, 9}) {
            aster::SessionConfig ten = config;
            ten.pageSize = pageSize;
            FakeBackend backend;
            FakeHost host;
            aster::Session session(backend, host, ten);
            typeKeys(session, "a");
            session.processKey(Key::special(S::Space));
            auto result = resultFor(backend.submitted.back(), {"一", "二", "三", "四", "五", "六",
                                                               "七", "八", "九", "十"});
            session.onResult(result);
            session.processKey(Key::character('0'));
            expect("session-digit-0", host.committed + "|" + host.view.preeditText(),
                   pageSize == 10 ? "十|" : "一|0");
        }
    }

    {
        // Password fields: no history used or recorded.
        FakeBackend backend;
        FakeHost host;
        host.isSensitive = true;
        aster::Session session(backend, host, config);
        typeKeys(session, "a");
        session.processKey(Key::special(S::Space));
        expect("session-sensitive-request", backend.submitted[0].useHistory ? "y" : "n", "n");
        auto result = resultFor(backend.submitted[0], {"亜"});
        session.onResult(result);
        session.processKey(Key::special(S::Return));
        expect("session-sensitive-commit", host.committed, "亜");
        expect("session-sensitive-record", std::to_string(backend.recorded.size()), "0");
    }

    {
        // wantsKey agrees with processKey when nothing is being composed.
        FakeBackend backend;
        FakeHost host;
        aster::Session session(backend, host, config);
        std::vector<Key> keys = {Key::character('a'), Key::special(S::Space),
                                 Key::special(S::Space, true), Key::special(S::Return),
                                 Key::special(S::BackSpace), Key::special(S::Left),
                                 Key::special(S::Other)};
        Key ctrlC = Key::character('c');
        ctrlC.ctrl = true;
        keys.push_back(ctrlC);
        for (const auto &key : keys) {
            const bool wants = session.wantsKey(key);
            const bool handled = session.processKey(key);
            if (wants != handled) {
                expect("session-wants-" + std::to_string(static_cast<int>(key.sym)),
                       wants ? "wants" : "ignores", handled ? "wants" : "ignores");
            }
            session.reset();
            host.committed.clear();
        }
        typeKeys(session, "a");
        expect("session-wants-composing", session.wantsKey(ctrlC) ? "y" : "n", "y");
    }

    {
        // Predictions: learned ones first, then the model's.
        aster::SessionConfig predicting;
        FakeBackend backend;
        FakeHost host;
        aster::Session session(backend, host, predicting);
        typeKeys(session, "arigato");
        const auto &request = backend.submitted.back();
        expect("prediction-kind", request.kind == aster::RequestKind::Prediction ? "y" : "n", "y");
        expect("prediction-kana", aster::toU8(request.kana), "ありがと");
        auto result = resultFor(request, {"ありがとう", "ありがとうございます"}, {"有難う"});
        session.onResult(result);
        expect("prediction-list", candidateTexts(host.view), "有難う,ありがとう,ありがとうございます,");
        expect("prediction-unlabelled", host.view.conversion ? "y" : "n", "n");
        session.processKey(Key::special(S::Tab));
        expect("prediction-select", host.view.preeditText(), "有難う");
        session.processKey(Key::special(S::Return));
        expect("prediction-commit", host.committed, "有難う");
    }

    {
        // A queued key that turns out not to be for the IME goes back to the app.
        FakeBackend backend;
        FakeHost host;
        aster::Session session(backend, host, config);
        typeKeys(session, "a");
        session.processKey(Key::special(S::Space));
        session.processKey(Key::special(S::Return));
        session.processKey(Key::special(S::Return));
        auto result = resultFor(backend.submitted[0], {"亜"});
        session.onResult(result);
        expect("forward-commit", host.committed, "亜");
        expect("forward-key", host.forwarded.size() == 1 &&
                                      host.forwarded[0].sym == S::Return ? "y" : "n", "y");
    }
}

} // namespace

// A wrong consonant that is deleted: the one before it takes the keys that
// follow again.
void deletedLetterTests() {
    using aster::Key;
    using S = aster::Key::Sym;
    auto type = [](const std::string &keys, const aster::SessionConfig &config) {
        FakeBackend backend;
        FakeHost host;
        aster::Session session(backend, host, config);
        for (const char c : keys) { // (<: BackSpace, ^: to the left)
            session.processKey(c == '<'   ? Key::special(S::BackSpace)
                               : c == '^' ? Key::special(S::Left)
                                          : Key::character(static_cast<unsigned char>(c)));
        }
        return host.view.preeditText();
    };
    aster::SessionConfig config;
    config.enablePrediction = false;
    for (const auto &[keys, want] :
         {std::pair("kz<a", "か"), std::pair("gt<akkou", "がっこう"), std::pair("kyb<ou", "きょう"),
          std::pair("shs<a", "しゃ"), std::pair("kanb<", "かん"), std::pair("kanb<a", "かんあ"),
          std::pair("tt<a", "っあ"), std::pair("kitt<<e", "きえ"), std::pair("akz<^i", "あいk"),
          std::pair("gitb<hub", "ぎてゅb"),
          // English words stay as they are.
          std::pair("HTML<l", "HTMl"), std::pair("Gitx<hub", "Github")}) {
        expect(std::string("deleted-") + keys, type(keys, config), want);
    }
    config.romajiTable = aster::RomajiTable::parse("kq\tかい\n");
    expect("deleted-table", type("kz<q", config), "かい");
}

void evaluationTests() {
    std::istringstream in("# comment\n"
                          "expect\t前。\tさんびゃくえん\t３００円\t三百円\n"
                          "expect:2\t\tはし\t橋\r\n"
                          "match\t\tでびあん\tデビアン.*\n"
                          "not-match\t\tなか\t.*田中.*\n");
    std::vector<aster::EvalItem> items;
    expect("eval-read", aster::readEvalItems(in, items) ? std::to_string(items.size()) : "ng", "4");
    if (items.size() != 4) {
        return;
    }
    expect("eval-context", items[0].leftContext, "前。");
    auto show = [](const aster::EvalOutcome &o) {
        return std::string(o.correct ? "exact " : "") + (o.correctFolded ? "folded " : "") +
               (o.found ? "found " : "") + std::to_string(o.errors) + "/" + std::to_string(o.length);
    };
    expect("eval-exact", show(aster::evaluate(items[0], {"三百円"})), "exact folded found 0/3");
    expect("eval-width", show(aster::evaluate(items[0], {"300円"})), "folded found 0/4");
    expect("eval-low", show(aster::evaluate(items[0], {"三百園", "三百円"})), "found 1/3");
    expect("eval-none", show(aster::evaluate(items[0], {})), "3/3");
    expect("eval-within", show(aster::evaluate(items[1], {"箸", "橋"})), "exact folded found 1/1");
    expect("eval-not-within", show(aster::evaluate(items[1], {"箸", "端", "橋"})), "found 1/1");
    expect("eval-match", show(aster::evaluate(items[2], {"デビアンを"})), "exact folded 0/0");
    expect("eval-match-no", show(aster::evaluate(items[2], {"でびあん"})), "0/0");
    expect("eval-not-match", show(aster::evaluate(items[3], {"中"})), "exact folded 0/0");
    expect("eval-not-match-no", show(aster::evaluate(items[3], {"田中"})), "0/0");
    size_t line = 0;
    std::istringstream bad("expect\t\tはし\t橋\nexpect:x\t\tはし\t橋\n");
    expect("eval-bad-line", aster::readEvalItems(bad, items, &line) ? "ok" : std::to_string(line), "2");
}

// With the model of $ASTER_MODEL (as in CI), if there is one.
void gpuStateTests() {
    using aster::GpuState;
    const std::string path =
        (std::filesystem::temp_directory_path() / "aster-gpu-state-test.txt").string();
    std::filesystem::remove(path);
    auto show = [&] {
        const GpuState s = aster::readGpuState(path);
        return std::to_string(static_cast<int>(s.kind)) + s.detail + (s.unsafe() ? "!" : "");
    };
    expect("gpu-state-none", show(), "0");
    for (const auto &[state, want] : std::vector<std::pair<GpuState, std::string>>{
             {{GpuState::Kind::Trying, {}}, "1!"},
             {{GpuState::Kind::Gpu, "AMD Radeon (TM) 8060S"}, "2AMD Radeon (TM) 8060S"},
             {{GpuState::Kind::Cpu, aster::kGpuCrashed}, "3crashed!"},
             {{GpuState::Kind::Cpu, aster::kGpuNotFound}, "3no-device"},
             {{}, "0"}}) {
        expect("gpu-state-write", aster::writeGpuState(path, state) ? "y" : "n", "y");
        expect("gpu-state", show(), want);
    }
    std::ofstream(path, std::ios::binary) << "something else\n";
    expect("gpu-state-other", show(), "0");
    std::filesystem::remove(path);
    expect("gpu-state-unwritable",
           aster::writeGpuState(path + ".none/x", {GpuState::Kind::Trying, {}}) ? "y" : "n", "n");
}

void modelTests() {
    const char *path = std::getenv("ASTER_MODEL");
    if (!path || !*path) {
        std::cout << "no ASTER_MODEL: the model is not tested\n";
        return;
    }
    aster::ZenzOptions options;
    options.modelPath = path;
    aster::Zenz zenz;
    std::string error;
    expect("model-load", zenz.load(options, &error) ? "ok" : error, "ok");
    // A BOS token on the prompt, which zenz was not trained with, makes this
    // 宿代を忘れた or worse.
    const auto found = zenz.convert("しゅくだいをわすれた", {}, 3);
    expect("model-convert", found.empty() ? "" : found.front().text, "宿題を忘れた");
    const auto scores = zenz.score("しゅくだいをわすれた", {}, {"宿題を忘れた", "宿代を忘れた"});
    {
        // On the GPU, if there is one. If it went down there before, not.
        const std::string state =
            (std::filesystem::temp_directory_path() / "aster-model-gpu.txt").string();
        std::filesystem::remove(state);
        options.gpu = true;
        options.gpuState = state;
        aster::Zenz gpu;
        expect("model-gpu-load", gpu.load(options, &error) ? "ok" : error, "ok");
        const auto became = aster::readGpuState(state);
        expect("model-gpu-state", became.kind == aster::GpuState::Kind::Gpu ? became.detail : "",
               gpu.gpuName());
        const auto there = gpu.convert("しゅくだいをわすれた", {}, 3);
        expect("model-gpu-convert", there.empty() ? "" : there.front().text, "宿題を忘れた");
        aster::writeGpuState(state, {aster::GpuState::Kind::Trying, {}});
        expect("model-gpu-unsafe-load", gpu.load(options, &error) ? "ok" : error, "ok");
        expect("model-gpu-unsafe", gpu.gpuName() + "/" + aster::readGpuState(state).detail,
               "/crashed");
        std::filesystem::remove(state);
    }
    aster::ConversionRequest next;
    next.condition.leftContext = "いつもお世話になって";
    next.numCandidates = 3;
    const auto words = aster::ConversionWorker::next(zenz, next, {}, {});
    expect("model-next", words.empty() ? "" : words[0].first + "/" + words[0].second,
           "おります/おります");
    next.condition.leftContext = "三角形の";
    expect("model-next-unsure",
           std::to_string(aster::ConversionWorker::next(zenz, next, {}, {}).size()), "0");
    expect("model-score", scores[0] > -0.5f && scores[0] > scores[1] + 2.0f ? "ok" : "ng", "ok");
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
        expect("chord-table-unusable", table ? aster::describeChords(*table) : "-",
               "3 組を使えます。使えない組: ky、ka、ss、kb、x、abcdefghi（ローマ字の音と重なるか、"
               "かなにできないもの）");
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
                    typed.chords.push_back({typed.keys.size(), chord.romaji, chord.pressed, chord.gap});
                    typed.keys += chord.romaji;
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

// How much is written on each day.
void usageTests() {
    using namespace std::chrono_literals;
    using aster::UsageDay;
    using aster::UsageLog;
    namespace fs = std::filesystem;
    using std::chrono::sys_days;
    const sys_days christmas = 2026y / 12 / 24;
    auto told = [](const std::vector<UsageDay> &days) {
        std::string out;
        for (const auto &day : days) {
            out += aster::shortDate(day.day) + "=" + std::to_string(day.characters) + "/" +
                   std::to_string(day.conversions) + " ";
        }
        return out;
    };
    {
        const std::string text = "2026-02-28\t12\t3\n2026-12-24\t1234\t56\n";
        const auto days = aster::parseUsage(text);
        expect("usage-parse", told(days), "2/28=12/3 12/24=1234/56 ");
        expect("usage-text", aster::usageText(days), text);
        expect("usage-parse-order", told(aster::parseUsage("2026-12-24\t1\t1\n2025-01-02\t2\t2\n"
                                                           "2026-12-24\t10\t5\n2026-01-01\t3\t0")),
               "1/2=2/2 1/1=3/0 12/24=11/6 ");
        std::string bad;
        for (const char *line :
             {"", "x", "2026-12-24", "2026-12-24\t5", "2026-12-24\t5\t", "2026-12-24\t-5\t1", "2026-12-24\t5 \t1",
              "2026-12-24\t5\t1x", "2026-13-24\t5\t1", "2026-02-30\t5\t1", "2026/12/24\t5\t1", "26-12-24\t5\t1",
              "+026-12-24\t5\t1", "2026-12-24\t99999999999999999999\t1", "2026-12-24\t5\t2000000000"}) {
            bad += told(aster::parseUsage(line));
        }
        expect("usage-parse-bad", bad, "");
        // (Written by hand on Windows, or by a later version.)
        expect("usage-parse-lenient", told(aster::parseUsage("2026-12-24\t5\t1\r\n2026-12-25\t6\t2\t7\r\n")),
               "12/24=5/1 12/25=6/2 ");
        const auto last = aster::lastDays(aster::parseUsage("2026-11-24\t9\t9\n2026-11-25\t5\t1\n2026-12-24\t7\t2\n"
                                                            "2026-12-25\t8\t8\n"),
                                          christmas, 30);
        expect("usage-last-days", std::to_string(last.size()) + " " + told({last[0], last[1], last[28], last[29]}),
               "30 11/25=5/1 11/26=0/0 12/23=0/0 12/24=7/2 ");
    }
    {
        std::string steps;
        for (const uint64_t most : {0u, 1u, 3u, 4u, 5u, 8u, 9u, 40u, 41u, 1234u, 2000u, 2001u, 20000u, 99999u}) {
            steps += std::to_string(aster::gridStep(most, 4)) + " ";
        }
        expect("usage-grid", steps, "1 1 1 1 2 2 5 10 20 500 500 1000 5000 50000 ");
        expect("usage-grid-most", std::to_string(aster::gridStep(UINT64_MAX, 4) > 0), "1");
        expect("usage-dates", aster::shortDate(2026y / 1 / 2) + " " + aster::longDate(christmas) + " " +
                                  aster::longDate(2028y / 2 / 29),
               "1/2 2026年12月24日（木） 2028年2月29日（火）");
        const auto now = std::time(nullptr);
        const std::chrono::sys_days utc = std::chrono::floor<std::chrono::days>(std::chrono::system_clock::from_time_t(now));
        expect("usage-today", std::chrono::abs(aster::localToday() - utc) <= std::chrono::days(1) ? "y" : "n", "y");
    }

    const fs::path dir = fs::temp_directory_path() / ("aster-usage-" + std::to_string(std::random_device{}()));
    fs::remove_all(dir);
    const std::string path = aster::toU8Path(dir / "sub" / "usage.tsv");
    auto file = [&] {
        std::ifstream in(aster::pathFromUtf8(path), std::ios::binary);
        return in ? std::string(std::istreambuf_iterator<char>(in), {}) : std::string("<none>");
    };
    auto put = [&](const std::string &text) {
        std::ofstream(aster::pathFromUtf8(path), std::ios::binary | std::ios::trunc) << text;
    };
    // (The writer has a thread of its own.)
    auto becomes = [&](const std::string &want) {
        for (int i = 0; i < 1000 && file() != want; ++i) {
            std::this_thread::sleep_for(5ms);
        }
        return file();
    };
    std::atomic<sys_days> clock{christmas}; // (the writer never looks at it, but others may)
    const auto now = [&clock] { return clock.load(); };
    auto today = [](UsageLog &log) {
        const UsageDay day = log.today();
        return aster::shortDate(day.day) + "=" + std::to_string(day.characters) + "/" +
               std::to_string(day.conversions);
    };
    {
        // Without a file: today's numbers, as long as the program runs.
        UsageLog log(now, 1ms);
        expect("usage-memory-none", today(log), "12/24=0/0");
        log.note(10, 2);
        log.note(5, 0);
        expect("usage-memory", today(log), "12/24=15/2");
        clock = christmas + std::chrono::days(1);
        expect("usage-memory-tomorrow", today(log), "12/25=0/0");
        log.note(1, 1);
        expect("usage-memory-day", today(log), "12/25=1/1");
        clock = christmas;
    }
    expect("usage-memory-file", file(), "<none>");
    {
        // Kept: what was counted before never gets into the file.
        UsageLog log(now, 1ms);
        log.note(100, 10);
        log.setPath(path);
        expect("usage-kept-before", today(log) + " " + file(), "12/24=100/10 <none>");
        log.note(10, 2);
        expect("usage-kept", becomes("2026-12-24\t10\t2\n"), "2026-12-24\t10\t2\n");
        expect("usage-kept-today", today(log), "12/24=110/12");
        log.note(5, 1);
        expect("usage-kept-more", becomes("2026-12-24\t15\t3\n"), "2026-12-24\t15\t3\n");
        clock = christmas + std::chrono::days(1);
        log.note(7, 0);
        expect("usage-kept-tomorrow", becomes("2026-12-24\t15\t3\n2026-12-25\t7\t0\n"),
               "2026-12-24\t15\t3\n2026-12-25\t7\t0\n");
        expect("usage-kept-day", today(log), "12/25=7/0");
        // Another program has written meanwhile, or deleted it.
        put("2026-12-20\t1\t1\n2026-12-25\t1000\t100\n");
        expect("usage-kept-other", today(log), "12/25=1000/100");
        log.note(1, 1);
        expect("usage-kept-together", becomes("2026-12-20\t1\t1\n2026-12-25\t1001\t101\n"),
               "2026-12-20\t1\t1\n2026-12-25\t1001\t101\n");
        fs::remove(aster::pathFromUtf8(path));
        expect("usage-kept-deleted", today(log), "12/25=0/0");
        log.note(2, 1);
        expect("usage-kept-anew", becomes("2026-12-25\t2\t1\n"), "2026-12-25\t2\t1\n");
        // No longer kept: the numbers of today go on, the file stays as it is.
        log.setPath("");
        log.note(3, 1);
        expect("usage-kept-off", today(log), "12/25=5/2");
        log.setPath(path);
        expect("usage-kept-on-again", today(log), "12/25=5/2");
        log.note(1, 0);
        expect("usage-kept-on-file", becomes("2026-12-25\t3\t1\n"), "2026-12-25\t3\t1\n");
        expect("usage-kept-on-today", today(log), "12/25=6/2");
        clock = christmas;
    }
    {
        // Written at the end, and when it is turned off, without waiting. The next program goes on.
        put("2026-12-24\t40\t4\n");
        {
            UsageLog log(now, 1h);
            log.setPath(path);
            log.note(2, 1);
            expect("usage-end-waits", today(log) + " " + file(), "12/24=42/5 2026-12-24\t40\t4\n");
        }
        expect("usage-end", file(), "2026-12-24\t42\t5\n");
        UsageLog log(now, 1h);
        log.setPath(path);
        expect("usage-restarted", today(log), "12/24=42/5");
        log.note(1, 1);
        log.setPath("");
        expect("usage-off-writes", file() + today(log), "2026-12-24\t43\t6\n12/24=43/6");
        // Two at the same time add up.
        {
            UsageLog one(now, 1h), two(now, 1h);
            one.setPath(path);
            two.setPath(path);
            one.note(10, 1);
            two.note(100, 1);
            one.setPath("");
            two.setPath("");
            expect("usage-two", file(), "2026-12-24\t153\t8\n");
        }
        // Nothing was written: no line for the day.
        put("");
        UsageLog nothing(now, 1ms);
        nothing.setPath(path);
        nothing.note(0, 0);
        nothing.setPath("");
        expect("usage-nothing", file(), "");
    }
    {
        // The file cannot be read or written (a directory has its name): nothing is lost, and it
        // is there once that is over.
        fs::remove(aster::pathFromUtf8(path));
        fs::create_directories(aster::pathFromUtf8(path) / "x");
        UsageLog log(now, 1ms);
        log.setPath(path);
        log.note(8, 2);
        std::this_thread::sleep_for(40ms);
        expect("usage-cannot", today(log), "12/24=8/2");
        fs::remove_all(aster::pathFromUtf8(path));
        expect("usage-can-again", becomes("2026-12-24\t8\t2\n"), "2026-12-24\t8\t2\n");
    }
    // It is a link to a file that can be read, but not written: with its name, that of the
    // temporary file is too long. (Windows does not allow all of that.)
    fs::remove(aster::pathFromUtf8(path));
    std::ofstream(dir / std::string(250, 'u'), std::ios::binary) << "2026-12-24\t1\t1\n";
    std::error_code noLink;
    fs::create_symlink(dir / std::string(250, 'u'), aster::pathFromUtf8(path), noLink);
    if (file() != "<none>") {
        UsageLog log(now, 1ms);
        log.setPath(path);
        log.note(9, 3);
        std::this_thread::sleep_for(40ms);
        expect("usage-cannot-write", file() + today(log), "2026-12-24\t1\t1\n12/24=10/4");
        fs::remove(aster::pathFromUtf8(path));
        expect("usage-can-write", becomes("2026-12-24\t9\t3\n"), "2026-12-24\t9\t3\n");
    }
    {
        // From several threads at once.
        fs::remove(aster::pathFromUtf8(path));
        {
            UsageLog log(now, 0ms);
            log.setPath(path);
            std::vector<std::thread> threads;
            for (int i = 0; i < 4; ++i) {
                threads.emplace_back([&log, i] {
                    for (int j = 0; j < 200; ++j) {
                        log.note(3, 1);
                        if (j % 50 == i) {
                            log.today();
                        }
                    }
                });
            }
            for (auto &thread : threads) {
                thread.join();
            }
            expect("usage-threads-today", today(log), "12/24=2400/800");
        }
        expect("usage-threads", file(), "2026-12-24\t2400\t800\n");
    }
    fs::remove_all(dir);
}

void discordTests() {
    using aster::Key;
    using S = aster::Key::Sym;
    expect("discord-digits", aster::groupDigits(1234567), "1,234,567");
    expect("discord-digits-small", aster::groupDigits(12) + " " + aster::groupDigits(999) + " " +
                                       aster::groupDigits(1000) + " " + aster::groupDigits(123456),
           "12 999 1,000 123,456");
    expect("discord-digits-zero", aster::groupDigits(0), "0");
    aster::discord::Activity activity{"0.7.0", 1234, 56, 1700000000};
    aster::discord::Activity idle = activity;
    idle.typing = false;
    expect("discord-command-idle",
           aster::discord::setActivityCommand(idle, 42, 7).find("\"details\":\"待機中\"") !=
                   std::string::npos
               ? "y"
               : "n",
           "y");
    expect("discord-command", aster::discord::setActivityCommand(activity, 42, 7),
           "{\"cmd\":\"SET_ACTIVITY\",\"args\":{\"pid\":42,\"activity\":{\"details\":"
           "\"日本語を入力中\",\"state\":\"今日 1,234 文字・56 回変換\",\"timestamps\":{"
           "\"start\":1700000000},\"assets\":{\"large_image\":\"aster\",\"large_text\":"
           "\"Aster 0.7.0\"},\"buttons\":[{\"label\":\"GitHub\",\"url\":"
           "\"https://github.com/katabame/aster\"}]}},\"nonce\":\"7\"}");
    activity.system = {"fedora", "Fedora"};
    expect("discord-command-system",
           aster::discord::setActivityCommand(activity, 42, 7)
                       .find("\"large_text\":\"Aster 0.7.0\",\"small_image\":\"fedora\","
                             "\"small_text\":\"Fedora\"},\"buttons\"") != std::string::npos
               ? "y"
               : "n",
           "y");
    auto system = [](const char *text) {
        const auto s = aster::discord::systemFromOsRelease(text);
        return s.image + "/" + s.name;
    };
    expect("discord-system-fedora", system("NAME=\"Fedora Linux\"\nVERSION_ID=45\nID=fedora\n"),
           "fedora/Fedora");
    expect("discord-system-arch", system("ID=arch"), "arch/Arch");
    expect("discord-system-quoted", system("ID=\"ubuntu\"\nID_LIKE=debian\n"), "ubuntu/Ubuntu");
    expect("discord-system-derived", system("ID=linuxmint\nID_LIKE=\"ubuntu debian\"\n"), "/");
    expect("discord-system-none", system(""), "/");

    {
        // What the session counts: characters committed, and conversions.
        aster::SessionConfig config;
        config.enablePrediction = false;
        FakeBackend backend;
        FakeHost host;
        aster::Session session(backend, host, config);
        typeKeys(session, "kana");
        session.processKey(Key::special(S::Return)); // かな: not a conversion
        typeKeys(session, "kanji");
        session.processKey(Key::special(S::Space));
        auto result = resultFor(backend.submitted.back(), {"漢字"});
        session.onResult(result);
        session.processKey(Key::special(S::Return));
        expect("usage-counts", std::to_string(backend.characters) + "/" +
                                   std::to_string(backend.conversions),
               "4/1");
        // Nothing from a password field.
        host.isSensitive = true;
        typeKeys(session, "himitsu");
        session.processKey(Key::special(S::Return));
        expect("usage-sensitive", std::to_string(backend.characters), "4");
    }

#ifndef _WIN32
    {
        // A stand-in for the Discord app: the presence connects to its
        // socket, shakes hands and sets the activity; idle, it goes away.
        namespace fs = std::filesystem;
        const fs::path dir = fs::temp_directory_path() / ("aster-discord-" + std::to_string(getpid()));
        fs::remove_all(dir);
        fs::create_directories(dir);
        const std::string path = (dir / "discord-ipc-0").string();
        const int server = socket(AF_UNIX, SOCK_STREAM, 0);
        sockaddr_un addr{};
        addr.sun_family = AF_UNIX;
        std::memcpy(addr.sun_path, path.c_str(), path.size() + 1);
        bind(server, reinterpret_cast<sockaddr *>(&addr), sizeof addr);
        listen(server, 1);
        const char *oldRuntime = std::getenv("XDG_RUNTIME_DIR");
        const std::string savedRuntime = oldRuntime ? oldRuntime : "";
        setenv("XDG_RUNTIME_DIR", dir.c_str(), 1);

        auto readFrame = [](int fd, uint32_t &op) {
            unsigned char header[8];
            size_t got = 0;
            while (got < 8) {
                pollfd p{fd, POLLIN, 0};
                if (poll(&p, 1, 5000) <= 0) return std::string("<timeout>");
                const ssize_t n = recv(fd, header + got, 8 - got, 0);
                if (n <= 0) return std::string("<closed>");
                got += static_cast<size_t>(n);
            }
            op = header[0] | header[1] << 8 | header[2] << 16 | static_cast<uint32_t>(header[3]) << 24;
            const uint32_t length = header[4] | header[5] << 8 | header[6] << 16 |
                                    static_cast<uint32_t>(header[7]) << 24;
            std::string body(length, '\0');
            got = 0;
            while (got < length) {
                const ssize_t n = recv(fd, body.data() + got, length - got, 0);
                if (n <= 0) return std::string("<closed>");
                got += static_cast<size_t>(n);
            }
            return body;
        };
        auto writeFrame = [](int fd, uint32_t op, const std::string &body) {
            std::string frame(8, '\0');
            for (int i = 0; i < 4; ++i) {
                frame[i] = static_cast<char>(op >> (8 * i));
                frame[4 + i] = static_cast<char>(body.size() >> (8 * i));
            }
            frame += body;
            send(fd, frame.data(), frame.size(), MSG_NOSIGNAL);
        };

        aster::UsageLog usage;
        aster::discord::Presence presence("9.9.9", usage);
        presence.configure(true, "123456");
        usage.note(10, 2);
        presence.note(); // typing starts: shown right away
        pollfd p{server, POLLIN, 0};
        const bool connected = poll(&p, 1, 5000) > 0;
        expect("discord-connects", connected ? "y" : "n", "y");
        if (connected) {
            const int client = accept(server, nullptr, nullptr);
            uint32_t op = 99;
            const std::string hello = readFrame(client, op);
            expect("discord-handshake", std::to_string(op) + " " + hello,
                   "0 {\"v\":1,\"client_id\":\"123456\"}");
            writeFrame(client, 1, "{\"cmd\":\"DISPATCH\",\"evt\":\"READY\"}");
            const std::string set = readFrame(client, op);
            expect("discord-activity", set.find("今日 10 文字・2 回変換") != std::string::npos &&
                                           set.find("\"Aster 9.9.9\"") != std::string::npos
                                       ? "y"
                                       : set,
                   "y");
            writeFrame(client, 1, "{\"cmd\":\"SET_ACTIVITY\",\"evt\":null}");
            // Turned off: the connection closes, which takes the presence away.
            presence.configure(false, "");
            expect("discord-off-closes", readFrame(client, op), "<closed>");
            close(client);
        }
        {
            // Shown always: up without typing, waiting.
            aster::discord::Presence always("9.9.9", usage);
            always.configure(true, "123456", true);
            pollfd q{server, POLLIN, 0};
            const bool up = poll(&q, 1, 5000) > 0;
            expect("discord-always-connects", up ? "y" : "n", "y");
            if (up) {
                const int client = accept(server, nullptr, nullptr);
                uint32_t op = 99;
                readFrame(client, op);
                writeFrame(client, 1, "{\"cmd\":\"DISPATCH\",\"evt\":\"READY\"}");
                const std::string set = readFrame(client, op);
                expect("discord-always-idle",
                       set.find("\"details\":\"待機中\"") != std::string::npos ? "y" : set, "y");
                writeFrame(client, 1, "{\"cmd\":\"SET_ACTIVITY\",\"evt\":null}");
                // Discord restarts: the presence comes back by itself.
                close(client);
                std::this_thread::sleep_for(std::chrono::milliseconds(200));
                always.configure(true, "123456", true); // looks again now
                const bool again = poll(&q, 1, 3000) > 0;
                expect("discord-always-reconnects", again ? "y" : "n", "y");
            }
            if (const int client = poll(&q, 1, 0) > 0 ? accept(server, nullptr, nullptr) : -1;
                client >= 0) {
                uint32_t op = 99;
                readFrame(client, op);
                writeFrame(client, 1, "{\"cmd\":\"DISPATCH\",\"evt\":\"READY\"}");
                expect("discord-always-again",
                       readFrame(client, op).find("待機中") != std::string::npos ? "y" : "n", "y");
                writeFrame(client, 1, "{\"cmd\":\"SET_ACTIVITY\",\"evt\":null}");
                always.configure(true, "123456", false); // back to while typing: goes away
                expect("discord-always-off", readFrame(client, op), "<closed>");
                close(client);
            }
        }
        close(server);
        if (savedRuntime.empty()) {
            unsetenv("XDG_RUNTIME_DIR");
        } else {
            setenv("XDG_RUNTIME_DIR", savedRuntime.c_str(), 1);
        }
        fs::remove_all(dir);
    }
#endif
}

void userDictionaryTests() {
    namespace fs = std::filesystem;
    auto join = [](const std::vector<std::string> &list) {
        std::string out;
        for (const auto &s : list) out += s + ",";
        return out;
    };
    const std::string text = "# comment\r\n!Microsoft IME Dictionary Tool\r\n"
                             "アスタ\tAster\t固有名詞\tこのIME\r\nあすたー\tAster\r\n"
                             "あすた\tasta\t名詞\n\nこわれた行\n"
                             "きんし\t禁止語\t抑制単語\nめあど\tme@example.com\t短縮よみ\n"
                             "よそく\t予測だけ\tサジェストのみ\n";
    {
        aster::UserDictionary user;
        expect("userdict-utf8", user.assign("\xEF\xBB\xBF" + text) ? "y" : "n", "y");
        expect("userdict-count", std::to_string(user.size()), "5");
        expect("userdict-lookup", join(user.lookup("あすた")), "Aster,asta,");
        expect("userdict-predict", join(user.predict("あす", 9)), "Aster,asta,");
        expect("userdict-predict-limit", join(user.predict("あす", 1)), "Aster,");
        expect("userdict-suppressed", join(user.lookup("きんし")), "");
        expect("userdict-suggest-only", join(user.lookup("よそく")) + join(user.predict("よそ", 9)),
               "予測だけ,");
        expect("userdict-alone", std::to_string(user.inSentence("めあど").size()) +
                                     std::to_string(user.inSentence("あすた").size()),
               "02");
        expect("userdict-comment", user.words()[0].comment, "このIME");
        expect("userdict-longest", std::to_string(user.longestReading()), "4");
    }
    {
        // UTF-16, both byte orders, with a surrogate pair (𠮷).
        std::u32string wide = U"よしだ\t𠮷田\t姓\r\n";
        std::string little = "\xFF\xFE", big = "\xFE\xFF";
        auto unit = [&](unsigned u) {
            little += static_cast<char>(u & 0xff);
            little += static_cast<char>(u >> 8);
            big += static_cast<char>(u >> 8);
            big += static_cast<char>(u & 0xff);
        };
        for (const char32_t c : wide) {
            if (c >= 0x10000) {
                unit(static_cast<unsigned>(0xD800 + ((c - 0x10000) >> 10)));
                unit(static_cast<unsigned>(0xDC00 + ((c - 0x10000) & 0x3ff)));
            } else {
                unit(static_cast<unsigned>(c));
            }
        }
        for (const auto &bytes : {little, big}) {
            aster::UserDictionary user;
            expect("userdict-utf16", user.assign(bytes) ? join(user.lookup("よしだ")) : "-",
                   "𠮷田,");
        }
        aster::UserDictionary sjis;
        expect("userdict-sjis", sjis.assign("\x82\xa0\t\x88\xbf\n") ? "y" : "n", "n");
    }
    const fs::path dir = fs::temp_directory_path() / "aster-test-userdict";
    fs::remove_all(dir);
    const std::string path = (dir / "user-dictionary.tsv").string();
    {
        // A prediction is learned for the kana typed so far: not how it reads.
        aster::UserHistory history;
        history.record("きょう", "今日");
        history.record("きょ", "今日");
        history.record("めあど", "メールアドレス");
        expect("reading-learned", history.readingOf("今日"), "きょう");
        history.forget("きょう", "今日");
        expect("reading-learned-part", history.readingOf("今日", "きょう"), "");
        expect("reading-learned-short", history.readingOf("メールアドレス", "めーるあどれす"),
               "めあど");
    }
#ifndef _WIN32
    {
        // Files that are symbolic links stay so.
        fs::create_directories(dir / "dotfiles");
        std::ofstream(dir / "dotfiles" / "words") << "いぬ\t犬\n";
        std::ofstream(dir / "dotfiles" / "history") << "いぬ\t犬\n";
        const std::string words = (dir / "words").string(), learned = (dir / "learned").string();
        fs::create_symlink("dotfiles/words", words);
        fs::create_symlink("dotfiles/history", learned);
        aster::addUserWords(words, {{"ねこ", "猫", "", ""}});
        aster::UserHistory history;
        history.load(learned);
        history.record("ねこ", "猫");
        history.save(learned);
        aster::UserDictionary dictionary;
        dictionary.load((dir / "dotfiles" / "words").string());
        aster::UserHistory linked;
        linked.load((dir / "dotfiles" / "history").string());
        expect("keeps-links",
               std::to_string(fs::is_symlink(words)) + std::to_string(fs::is_symlink(learned)) +
                   std::to_string(dictionary.contains("ねこ", "猫")) + linked.readingOf("猫"),
               "111ねこ");
    }
#endif
    {
        expect("userdict-add", std::to_string(aster::addUserWords(
                                   path, {{"アスタ", "Aster", "", ""},
                                          {"あすた", "Aster", "", ""},
                                          {"", "x", "", ""},
                                          {"たぶ", "a\tb", "名詞", "c\nd"}})),
               "2");
        expect("userdict-add-again",
               std::to_string(aster::addUserWords(path, {{"あすた", "Aster", "", ""}})), "0");
        aster::UserDictionary user;
        user.load(path);
        expect("userdict-add-read", join(user.lookup("あすた")) + join(user.lookup("たぶ")),
               "Aster,a b,");
        // Spaces around a word are a part of it; a word of spaces is none.
        expect("userdict-add-spaces",
               std::to_string(aster::addUserWords(path, {{" さま", " 様", "", ""},
                                                         {"えーい", "A ", "", ""},
                                                         {"かっこ", "　（）", "", ""},
                                                         {"から", " 　", "", ""}})),
               "3");
        expect("userdict-add-spaces-again",
               std::to_string(aster::addUserWords(path, {{"さま", " 様", "", ""}, {"さま", "様", "", ""}})), "1");
        user.load(path);
        expect("userdict-spaces", join(user.lookup("さま")) + join(user.lookup("えーい")) +
                                      join(user.lookup("かっこ")) + join(user.lookup("から")),
               " 様,様,A ,　（）,");
        aster::UserDictionary crlf;
        crlf.assign("す\t 素 \r\nす2\t素\t名詞 \r\n");
        expect("userdict-spaces-crlf", join(crlf.lookup("す")) + join(crlf.lookup("す2")), " 素 ,素,");
        expect("userdict-spaces-remove",
               std::to_string(aster::removeUserWords(path, {{"さま", "様", "", ""}})) +
                   std::to_string(aster::removeUserWords(path, {{"さま", " 様", "", ""}})),
               "11");
    }
    {
        // Editing: the other lines stay as they are.
        const std::string file = path + ".edit";
        auto write = [&file](const std::string &text) {
            std::ofstream(file, std::ios::binary) << text;
        };
        auto readEdited = [&file] {
            std::ifstream in(file, std::ios::binary);
            return std::string((std::istreambuf_iterator<char>(in)),
                               std::istreambuf_iterator<char>());
        };
        write("# 私の辞書\nアスタ\tAster\t人名\tx\ty\nいぬ\t犬\r\nあすた\tAster\n"
              "いぬ\t戌\nねこ\t猫\t抑制単語\n");
        expect("userdict-replace",
               aster::replaceUserWord(file, {"あすた", "Aster", "", ""},
                                      {"あすたー", "ASTER", "組織", ""}) ? "y" : "n", "y");
        expect("userdict-replaced", readEdited(),
               "# 私の辞書\nあすたー\tASTER\t組織\nいぬ\t犬\r\nいぬ\t戌\nねこ\t猫\t抑制単語\n");
        expect("userdict-replace-duplicate",
               aster::replaceUserWord(file, {"いぬ", "戌", "", ""}, {"いぬ", "犬", "", ""}) ? "y" : "n",
               "n");
        expect("userdict-replace-empty",
               aster::replaceUserWord(file, {"いぬ", "戌", "", ""}, {"いぬ", " ", "", ""}) ? "y" : "n",
               "n");
        expect("userdict-remove",
               std::to_string(aster::removeUserWords(
                   file, {{"いぬ", "犬", "", ""}, {"ねこ", "猫", "", ""}, {"とり", "鳥", "", ""}})),
               "1");
        expect("userdict-removed", readEdited(),
               "# 私の辞書\nあすたー\tASTER\t組織\nいぬ\t戌\nねこ\t猫\t抑制単語\n");
        // A file that cannot be read is left alone.
        write("\x82\xA0\t\x82\xA0\n");
        expect("userdict-not-utf8",
               std::to_string(aster::removeUserWords(file, {{"あ", "あ", "", ""}})) + "/" +
                   std::to_string(aster::addUserWords(file, {{"あ", "亜", "", ""}})) + "/" +
                   (readEdited() == "\x82\xA0\t\x82\xA0\n" ? "same" : "changed"),
               "-1/-1/same");
    }
    {
        // Without a model: the words of the reading, and a changed file.
        std::mutex mutex;
        std::condition_variable arrived;
        std::vector<aster::ConversionResult> results;
        aster::LocalBackend backend(
            [&](aster::ConversionResult r) {
                std::lock_guard lock(mutex);
                results.push_back(std::move(r));
                arrived.notify_all();
            },
            [](const std::string &) {});
        backend.setUserDictionaryPath(path);
        auto convert = [&](uint64_t id, const std::u32string &kana, aster::RequestKind kind,
                           bool history) {
            aster::ConversionRequest request;
            request.id = id;
            request.kind = kind;
            request.kana = kana;
            request.length = kana.size();
            request.useHistory = history;
            backend.submit(request);
            std::unique_lock lock(mutex);
            if (!arrived.wait_for(lock, std::chrono::seconds(10), [&] {
                    return !results.empty() && results.back().id == id;
                })) {
                return std::string("<timeout>");
            }
            return join(results.back().learned) + "/" + join(results.back().candidates);
        };
        using K = aster::RequestKind;
        expect("userdict-backend", convert(1, U"あすた", K::Conversion, true), "/Aster,");
        expect("userdict-backend-prediction", convert(2, U"あす", K::Prediction, true), "/Aster,");
        expect("userdict-backend-private", convert(3, U"あすた", K::Conversion, false), "/Aster,");
        // Of no other kind: it would be taken for the answer (a text in another
        // style, say) and put in the place of what is selected.
        for (const K kind : {K::Correction, K::Segments, K::Next, K::Review, K::Proofread,
                             K::Restyle, K::English, K::Respell}) {
            const auto id = 100 + static_cast<uint64_t>(kind);
            expect("userdict-backend-kind-" + std::to_string(id - 100),
                   convert(id, U"あすた", kind, false), "/");
        }
        backend.record("あすた", "明日他");
        aster::addUserWords(path, {{"あすた", "ASTER", "", ""}});
        expect("userdict-backend-reload", convert(4, U"あすた", K::Conversion, true),
               "明日他,/Aster,ASTER,");
        backend.forget("あすた", "明日他");
        backend.record("あすた", "明日太");
        backend.clearHistory();
        expect("history-clear", convert(7, U"あすた", K::Conversion, true), "/Aster,ASTER,");
        expect("history-forget", convert(5, U"あすた", K::Conversion, true), "/Aster,ASTER,");
        {
            // Those for a purpose, next to the user's.
            const auto folder = aster::pathFromUtf8(path).parent_path() / "dictionaries";
            std::filesystem::remove_all(folder);
            std::filesystem::create_directories(folder);
            auto write = [&](const char *name, const char *text) {
                std::ofstream(folder / name, std::ios::binary) << text;
            };
            write("Programming.txt", "ぶんき\t分岐\t名詞\nあすた\tAster\t名詞\n");
            write("medicine.tsv", "ぶんき\t分機\t名詞\n");
            write("always.tsv", "ぶんき\t文樹\t名詞\n");
            write("always.tsv.bak", "ぶんき\t古\t名詞\n");
            write("broken.tsv", "\x82\xa0\t\x82\xa0\n");
            auto in = [&](uint64_t id, const char *program) {
                aster::ConversionRequest request;
                request.id = id;
                request.kana = U"ぶんき";
                request.length = 3;
                request.program = program;
                backend.submit(request);
                std::unique_lock lock(mutex);
                arrived.wait_for(lock, std::chrono::seconds(10),
                                 [&] { return results.back().id == id; });
                return join(results.back().candidates);
            };
            expect("dictionaries-all", in(20, "code"), "分岐,文樹,分機,");
            backend.setAppDictionaries("Code.exe, foot = programming; gimp=medicine , missing;x");
            expect("dictionaries-program", in(21, "/usr/bin/code"), "分岐,文樹,");
            expect("dictionaries-other", in(22, "gimp"), "文樹,分機,");
            expect("dictionaries-unlisted", in(23, "") + in(24, "firefox"), "文樹,文樹,");
            write("medicine.tsv", "ぶんき\t分期\t名詞\tchanged\n");
            std::filesystem::remove(folder / "always.tsv");
            expect("dictionaries-changed", in(25, "gimp"), "分期,");
            expect("dictionaries-user", convert(26, U"あすた", K::Conversion, false),
                   "/Aster,ASTER,");
            std::filesystem::remove_all(folder);
            expect("dictionaries-gone", in(27, "gimp"), "");
        }
        // Learned after the context of the request it was chosen from.
        aster::ConversionRequest after;
        after.id = 8;
        after.kana = U"はしを";
        after.length = 2;
        after.condition.leftContext = "ご飯を";
        backend.submit(after);
        backend.record("はし", "箸");
        expect("context-backend", convert(9, U"はし", K::Conversion, true), "箸,/");
        after.id = 10;
        after.condition.leftContext = "川の";
        after.kana = U"はし";
        backend.submit(after);
        {
            std::unique_lock lock(mutex);
            arrived.wait_for(lock, std::chrono::seconds(10),
                             [&] { return results.back().id == 10; });
            expect("context-backend-other",
                   join(results.back().learned) + "/" + join(results.back().candidates),
                   "箸,/箸,箸,");
        }
        fs::remove(path);
        expect("userdict-backend-removed", convert(6, U"あすた", K::Conversion, true), "/");
    }
    fs::remove_all(dir);
    {
        aster::UserHistory history;
        history.record("きしゃ", "記者");
        history.record("きしゃかい", "記者会");
        history.record("きかい", "記者");
        expect("history-forget-prefix", history.forget("きし", "記者") ? "y" : "n", "y");
        expect("history-forget-rest", std::to_string(history.size()), "2");
        expect("history-forget-unknown", history.forget("き", "汽車") ? "y" : "n", "n");
    }
}

// Adding words to the user's dictionary while converting and after it, and
// profiles by application.
static void backupTests() {
    namespace fs = std::filesystem;
    namespace backup = aster::backup;
    const auto dir = fs::temp_directory_path() / "aster-test-backup";
    fs::remove_all(dir);
    auto pathsOf = [&](const char *name, const char *system) {
        const auto at = dir / name;
        fs::create_directories(at / "dictionaries");
        return backup::Paths{system, aster::toU8Path(at / "settings.ini"),
                             aster::toU8Path(at / "user-dictionary.tsv"),
                             aster::toU8Path(at / "history.tsv"), aster::toU8Path(at / "blocked.tsv"),
                             aster::toU8Path(at / "romaji.tsv"), aster::toU8Path(at / "chords.txt")};
    };
    auto write = [](const fs::path &path, const std::string &text) {
        std::ofstream(path, std::ios::binary) << text;
    };
    auto read = [](const fs::path &path) {
        std::ifstream in(path, std::ios::binary);
        return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    };
    const auto file = aster::toU8Path(dir / "backup.txt");
    const auto a = pathsOf("a", "linux"), b = pathsOf("b", "linux"), w = pathsOf("w", "windows");
    write(dir / "a/settings.ini", "# ModelPath=\nModelPath=/a/m.gguf\nPageSize=5\nSyncFolder=/a/s\n"
                                  "RomajiTable=/a/t.tsv\n\n[Keys/Convert]\n0=space\n");
    write(dir / "a/user-dictionary.tsv", "# mine\nあすた\tAster\t名詞\tIME\nくも\t雲\t名詞\n");
    write(dir / "a/dictionaries/programming.txt", "ぶんき\t分岐\t名詞\n");
    write(dir / "a/dictionaries" / u8"医療.tsv", "# x\nぶんき\t分機\t名詞\n");
    write(dir / "a/history.tsv", "きょう\t今日\t100\t3\t、\nはし\t橋\t50\t1\n");
    write(dir / "a/blocked.tsv", "\t💩\nはし\t端\n");
    aster::HistoryChanges pending; // not yet taken by the input method
    pending.forgotten = {{"はし", "橋", 60}};
    pending.leave(a.history);
    expect("backup-save", std::to_string(static_cast<int>(backup::save(a, file))), "0");
    {
        auto unreadable = a;
        unreadable.history = aster::toU8Path(dir / "a/dictionaries"); // (not a file)
        expect("backup-unreadable-history",
               std::to_string(static_cast<int>(
                   backup::save(unreadable, aster::toU8Path(dir / "none.txt")))) +
                   (fs::exists(dir / "none.txt") ? "y" : "n"),
               "1n");
    }

    write(dir / "b/settings.ini", "\xEF\xBB\xBFPageSize=9\nSyncFolder=/b/s\nUseGpu=True\n"
                                  "RomajiTable=/b/t.tsv\n[Keys/Commit]\n0=Return\n");
    write(dir / "b/user-dictionary.tsv", "くも\t蜘蛛\t名詞\nくも\t雲\t名詞\tb\n");
    write(dir / "b/dictionaries/programming.txt", "へんすう\t変数\t名詞\n");
    write(dir / "b/history.tsv", "きょう\t京\t200\t1\n");
    auto snapshot = [&](const char *name) {
        std::map<std::string, std::string> all;
        for (const auto &entry : fs::recursive_directory_iterator(dir / name)) {
            if (entry.is_regular_file()) {
                all[aster::toU8Path(entry.path())] = read(entry.path());
            }
        }
        return all;
    };

    // Whatever is wrong with it, nothing changes.
    const auto before = snapshot("b");
    const std::string good = read(dir / "backup.txt");
    const auto broken = dir / "broken.txt";
    auto restoreText = [&](const std::string &text) {
        write(broken, text);
        return static_cast<int>(backup::restore(b, aster::toU8Path(broken)));
    };
    size_t accepted = 0;
    for (size_t length = 0; length < good.size(); length += length < 200 ? 1 : 7) {
        accepted += restoreText(good.substr(0, length)) == 0;
        std::string changed = good;
        changed[length] = static_cast<char>(changed[length] ^ 1);
        accepted += restoreText(changed) == 0;
    }
    expect("backup-broken", std::to_string(accepted), "0");
    expect("backup-longer", std::to_string(restoreText(good + "\n")), "2");
    expect("backup-not-one", std::to_string(restoreText("きょう\t今日\n")), "2");
    expect("backup-newer", std::to_string(restoreText("Aster backup 2\nx\n")), "3");
    expect("backup-missing",
           std::to_string(static_cast<int>(backup::restore(b, aster::toU8Path(dir / "none")))), "1");
    // (A checksum that fits, of a file made by hand.)
    auto made = [](const std::string &kind, const std::string &name, const std::string &contents) {
        std::string text = "Aster backup 1\nfile\t" + kind + "\t" + name + "\t" +
                           std::to_string(contents.size()) + "\n" + contents + "\n";
        uint64_t hash = 0xcbf29ce484222325;
        for (const char c : text) {
            hash = (hash ^ static_cast<unsigned char>(c)) * 0x100000001b3;
        }
        std::ostringstream hex;
        hex << std::hex << hash;
        return text + "end\t" + hex.str() + "\n";
    };
    std::string names;
    for (const char *name : {"../user-dictionary.tsv", "a/b.tsv", "c:\\x.tsv", "..", "", ".x", "NUL.txt",
                             "com1", "x.", "a:b"}) {
        names += std::to_string(restoreText(made("dictionary", name, "あ\t亜\n")));
    }
    expect("backup-names", names, "2222222222");
    expect("backup-encoding", std::to_string(restoreText(made("history", "", "\x82\xa0\t\x82\n"))), "2");
    expect("backup-unknown-kind", std::to_string(restoreText(made("later", "x", "y"))), "0");
    expect("backup-untouched", snapshot("b") == before ? "y" : "n", "y");
    // What is there cannot be read: not overwritten.
    write(dir / "b/user-dictionary.tsv", "\x82\xa0\t\x82\xa0\n");
    expect("backup-unreadable", std::to_string(static_cast<int>(backup::restore(b, file))), "1");
    expect("backup-unreadable-settings", read(dir / "b/settings.ini"),
           before.at(aster::toU8Path(dir / "b" / "settings.ini")));
    write(dir / "b/user-dictionary.tsv", "くも\t蜘蛛\t名詞\nくも\t雲\t名詞\tb\n");

    backup::Restored done;
    expect("backup-restore", std::to_string(static_cast<int>(backup::restore(b, file, &done))), "0");
    expect("backup-counts",
           std::to_string(done.words) + std::to_string(done.dictionaries) +
               std::to_string(done.learned) + std::to_string(done.blocked) +
               (done.settings ? "y" : "n") + (done.otherSettings ? "y" : "n"),
           "1212yn");
    expect("backup-settings", read(dir / "b/settings.ini"),
           "SyncFolder=/b/s\nUseGpu=True\nRomajiTable=/b/t.tsv\n# ModelPath=\nPageSize=5\n\n"
           "[Keys/Convert]\n0=space\n");
    expect("backup-settings-kept", read(dir / "b/settings.ini.bak"),
           before.at(aster::toU8Path(dir / "b" / "settings.ini")));
    expect("backup-words", read(dir / "b/user-dictionary.tsv"),
           "くも\t蜘蛛\t名詞\nくも\t雲\t名詞\tb\nあすた\tAster\t名詞\tIME\n");
    expect("backup-dictionaries",
           read(dir / "b/dictionaries/programming.txt") + read(dir / "b/dictionaries" / u8"医療.tsv"),
           "へんすう\t変数\t名詞\nぶんき\t分岐\t名詞\n# x\nぶんき\t分機\t名詞\n");
    {
        aster::LocalBackend backend([](aster::ConversionResult) {}, [](const std::string &) {});
        backend.setHistoryPath(b.history);
        backend.preload();
    }
    expect("backup-history", read(dir / "b/history.tsv"),
           "きょう\t京\t200\t1\nきょう\t今日\t100\t3\t、\n");
    // Again: nothing more.
    backup::restore(b, file, &done);
    expect("backup-again",
           std::to_string(done.words) + std::to_string(done.dictionaries) +
               std::to_string(done.blocked), "000");

    // Another system: not its settings.
    write(dir / "w/settings.ini", "[Aster]\r\nPageSize=3\r\n");
    expect("backup-other-system", std::to_string(static_cast<int>(backup::restore(w, file, &done))), "0");
    expect("backup-other-settings", read(dir / "w/settings.ini") + (done.otherSettings ? "y" : "n"),
           "[Aster]\r\nPageSize=3\r\ny");
    expect("backup-other-words", read(dir / "w/user-dictionary.tsv"),
           "あすた\tAster\t名詞\tIME\nくも\t雲\t名詞\n");
    expect("backup-settings-azik", backup::settingsFor("RomajiTable=azik\n", "RomajiTable=C:\\t.tsv\n"),
           "RomajiTable=azik\n");
    // (The language model is of the computer; what it is asked to do is not.)
    expect("backup-settings-assistant",
           backup::settingsFor("AssistantUrl=http://localhost:1\nAssistantModel=a\n"
                               "AssistantCommands=敬語 = 敬語にする\n",
                               "AssistantUrl=http://localhost:2\nAssistantCommands=要約 = 要約する\n"),
           "AssistantUrl=http://localhost:2\nAssistantCommands=敬語 = 敬語にする\n");
    // The user's own romaji table goes with the settings that name it.
    expect("backup-settings-own-table",
           backup::settingsFor("RomajiTable=romaji.tsv\n", "RomajiTable=/b/t.tsv\n"),
           "RomajiTable=romaji.tsv\n");
    expect("backup-romaji-damaged", std::to_string(restoreText(made("romaji", "", "nothing\n"))), "2");
    write(dir / "a/settings.ini", "RomajiTable=romaji.tsv\n");
    write(dir / "a/romaji.tsv", "kq\tかい\n");
    write(dir / "b/romaji.tsv", "kq\tかう\n");
    write(dir / "b/settings.ini", "RomajiTable=azik\n");
    backup::save(a, file);
    backup::restore(b, file, &done);
    expect("backup-romaji",
           read(dir / "b/romaji.tsv") + read(dir / "b/romaji.tsv.bak") + read(dir / "b/settings.ini") +
               (done.romaji ? "y" : "n"),
           "kq\tかい\nkq\tかう\nRomajiTable=romaji.tsv\ny");
    backup::restore(w, file, &done);
    expect("backup-romaji-other-new", read(dir / "w/romaji.tsv"), "kq\tかい\n");
    write(dir / "w/romaji.tsv", "kq\tかう\n");
    backup::restore(w, file, &done);
    expect("backup-romaji-other-kept", read(dir / "w/romaji.tsv") + (done.romaji ? "y" : "n"),
           "kq\tかう\nn");
    // The same for the table of chords.
    expect("backup-settings-own-chords",
           backup::settingsFor("ChordTable=chords.txt\n", "ChordTable=/b/c.tsv\n") +
               backup::settingsFor("ChordTable=/a/c.tsv\n", "ChordTable=standard\n"),
           "ChordTable=chords.txt\n");
    expect("backup-chords-damaged", std::to_string(restoreText(made("chords", "", "ky\tきょ\n"))), "2");
    write(dir / "a/settings.ini", "ChordTable=chords.txt\n");
    write(dir / "a/chords.txt", "# mine\nds\tです\n");
    write(dir / "b/chords.txt", "ds\tでした\n");
    backup::save(a, file);
    backup::restore(b, file, &done);
    expect("backup-chords",
           read(dir / "b/chords.txt") + read(dir / "b/chords.txt.bak") + read(dir / "b/settings.ini") +
               (done.chords ? "y" : "n") + (done.romaji ? "y" : "n"),
           "# mine\nds\tです\nds\tでした\nChordTable=chords.txt\nyn");
    fs::remove(dir / "w/romaji.tsv");
    backup::restore(w, file, &done);
    expect("backup-chords-other-new",
           read(dir / "w/chords.txt") + (done.chords ? "y" : "n") + (done.romaji ? "y" : "n"),
           "# mine\nds\tです\nyy");
    fs::remove_all(dir);
}

// Texts that are there already, as the settings have them.
static void respellTests() {
    using Width = aster::SessionConfig::AlnumWidth;
    aster::SessionConfig plain, jis, half, full, space, symbols, brackets, wave, narrow, all;
    aster::parsePunctuation("，．", jis);
    half.alnumWidth = Width::Half;
    full.alnumWidth = Width::Full;
    space.spaceAroundAlnum = true;
    aster::setSymbols("（）：!?", false, false, symbols);
    aster::setSymbols("（）［］！？", false, false, brackets);
    aster::setSymbols("", false, true, wave);
    aster::setSymbols("", true, false, narrow);
    aster::setSymbols("（）", false, true, all);
    all.alnumWidth = Width::Half;
    all.spaceAroundAlnum = true;
    struct Item {
        const aster::SessionConfig &config;
        const char *text;
        const char *want; // (and how many places)
    };
    for (const auto &[config, text, want] : std::vector<Item>{
             {plain, "これは，テストです．", "これは、テストです。 2"},
             {plain, "これは、テストです。", "これは、テストです。 0"},
             {plain, "１つ目，\n\n２つ目．\n", "１つ目、\n\n２つ目。\n 2"},
             // Not punctuation: in a number, of a heading, of a figure, …
             {plain, "１，０００円と３．１４", "１，０００円と３．１４ 0"},
             {plain, "１．はじめに", "１．はじめに 0"},
             {plain, "　Ａ．概要", "　Ａ．概要 0"},
             {plain, "図２．構成", "図２．構成 0"},
             {plain, "そして．．．", "そして．．． 0"},
             {plain, "約３０００．", "約３０００。 1"},
             {plain, "（約３０００．）と", "（約３０００。）と 1"},
             {plain, "ＯＳはＬｉｎｕｘ．次に", "ＯＳはＬｉｎｕｘ。次に 1"},
             {plain, "a, b. c", "a, b. c 0"},
             {jis, "前、後。", "前，後． 2"},
             {jis, "前，後．", "前，後． 0"},
             {plain, "Ａ４！（1）～", "Ａ４！（1）～ 0"},
             {half, "Ａ４を１０枚", "A4を10枚 2"},
             {half, "１２：３０に１，０００円", "12:30に1,000円 2"},
             {half, "２０２６／１２／２２（火）", "2026/12/22（火） 1"},
             {half, "３、４。", "3、4。 2"},
             {full, "A4を10枚、100%", "Ａ４を１０枚、１００% 3"},
             {full, "12:30にC++とa@b.jpとfoo_barへ", "12:30にC++とa@b.jpとfoo_barへ 0"},
             {full, "Hello World", "Hello World 0"},
             {full, "New Yorkの (IBM 701) とCPU", "New Yorkの (IBM 701) とＣＰＵ 1"},
             {full, "第 3 回と 10 個", "第 ３ 回と １０ 個 2"},
             {full, "(Linux)の", "(Ｌｉｎｕｘ)の 1"},
             {space, "第3回Linux入門", "第 3 回 Linux 入門 4"},
             {space, "第 3 回、Linux。", "第 3 回、Linux。 0"},
             {space, "https://example.com/を見る", "https://example.com/を見る 0"},
             {symbols, "例(れい):これ！", "例（れい）：これ! 3"},
             {symbols, "Linux(リナックス)と関数(f)", "Linux（リナックス）と関数（f） 4"},
             {symbols, "(f)です", "（f）です 2"},
             {symbols, "例、(a (1))", "例、（a （1）） 3"},
             {symbols, "f(x)とif (a) { b(c); }", "f(x)とif (a) { b(c); } 0"},
             {symbols, "時刻:12:30から", "時刻：12:30から 1"},
             {symbols, "すごい！？", "すごい!? 1"},
             {symbols, "1)はじめ", "1）はじめ 1"},
             {symbols, "詳細(https://example.com/a_(b))を", "詳細（https://example.com/a_(b)）を 2"},
             {symbols, "見て:https://example.com:80/", "見て：https://example.com:80/ 1"},
             {symbols, "絵文字は:smile:です", "絵文字は:smile:です 0"},
             {brackets, "[例](https://example.com)と[例]", "[例](https://example.com)と［例］ 2"},
             {brackets, "すごい!? Hello! です", "すごい！？ Hello! です 1"},
             {wave, "あ～い〜う~え", "あ〜い〜う〜え 2"},
             {narrow, "あ～い！", "あ~い! 2"},
             {all, "Ａ４(紙)を１～３枚．", "A4（紙）を 1〜3 枚。 6"}}) {
        const auto out = aster::respellMarks(aster::toU32(text), config);
        expect(std::string("respell ") + text, aster::toU8(out.text) + " " + std::to_string(out.changed), want);
        const auto again = aster::respellMarks(out.text, config);
        expect(std::string("respell-again ") + text,
               aster::toU8(again.text) + " " + std::to_string(again.changed),
               aster::toU8(out.text) + " 0");
    }
    // The words.
    namespace fs = std::filesystem;
    const fs::path dir = fs::temp_directory_path() / "aster-test-respell";
    fs::remove_all(dir);
    fs::create_directories(dir);
    const std::string pos = "0 BOS/EOS,*,*,*,*,*,*\n1 名詞,一般,*,*,*,*,*\n"
                            "2 名詞,非自立,一般,*,*,*,*\n3 助詞,格助詞,一般,*,*,*,を\n"
                            "4 動詞,自立,*,*,一段,基本形,*\n5 動詞,非自立,*,*,五段・ラ行特殊,命令ｉ,くださる\n"
                            "6 動詞,自立,*,*,五段動詞,未然形,*\n7 形容詞,自立,*,*,形容詞・アウオ段,ガル接続,*\n"
                            "8 副詞,助詞類接続,*,*,*,*,*\n9 名詞,接尾,一般,*,*,*,*\n";
    std::string costs = "10\n";
    for (int i = 0; i < 100; ++i) {
        costs += "0\n";
    }
    std::ofstream(dir / "mozc-connection.txt", std::ios::binary) << costs;
    std::ofstream(dir / "mozc-pos.txt", std::ios::binary) << pos;
    std::ofstream(dir / "dictionary.tsv", std::ios::binary)
        << "いい\tいい\t1000\t7\t7\nいい\t良い\t1200\t7\t7\nいいかげん\tいい加減\t1000\t7\t1\n"
           "いいかげん\t良い加減\t1000\t7\t1\nいいほん\t良い本\t1100\t7\t1\nおなじ\t同じ\t1000\t3\t3\n"
           "おなじこと\t同じ事\t1000\t3\t2\nおまち\tお待ち\t1000\t1\t1\nおまちください\tお待ちください\t1000\t1\t5\n"
           "おまちください\tお待ち下さい\t1000\t1\t5\nかげん\t加減\t1000\t1\t1\nきて\t来て\t1000\t4\t4\n"
           "くださ\tくださ\t2800\t6\t6\nくださ\t下さ\t3500\t6\t6\nください\tください\t1000\t5\t5\n"
           "ください\t下さい\t1200\t5\t5\nこと\tこと\t1000\t2\t2\nこと\t事\t1500\t2\t2\n"
           "こども\t子ども\t1000\t1\t1\nこども\t子供\t1000\t1\t1\nこどもたち\t子供達\t1000\t1\t9\n"
           "こどものほん\tこどもの本\t1000\t1\t1\nこどものほん\t子供の本\t1000\t1\t1\n"
           "それほど\tそれほど\t1000\t8\t8\nそれほど\tそれ程\t1000\t8\t8\nそれほどたかく\tそれ程高く\t1000\t8\t7\n"
           "たかく\t高く\t1000\t7\t7\nたち\tたち\t1000\t9\t9\nたち\t達\t1000\t9\t9\n"
           "できごと\t出来事\t2000\t1\t1\nできる\tできる\t1000\t4\t4\nできる\t出来る\t1500\t4\t4\n"
           "ない\tない\t1000\t7\t7\nない\t無い\t1000\t7\t7\nなさけない\t情けない\t1000\t7\t7\n"
           "なさけない\t情け無い\t1000\t7\t7\nなんでも\t何でも\t1000\t1\t1\nなんでもない\t何でもない\t1000\t1\t7\n"
           "の\tの\t100\t3\t3\nほん\t本\t1000\t1\t1\nまだ\tまだ\t1000\t8\t8\nまだない\tまだない\t1000\t8\t7\n"
           "みる\t見る\t1000\t4\t4\nよ\tよ\t1000\t7\t7\nよ\t良\t1000\t7\t7\nよい\t良い\t1000\t7\t7\n"
           "よいほん\t良い本\t1000\t7\t1\nわすれもの\t忘れもの\t1000\t1\t1\nわすれもの\t忘れ物\t1000\t1\t1\n"
           "わたしたち\t私たち\t1000\t1\t1\nわたしたち\t私達\t1000\t1\t1\nを\tを\t100\t3\t3\n";
    {
        aster::Dictionary dictionary;
        aster::Connection connection;
        aster::Notation notation;
        aster::UserDictionary user;
        dictionary.load(aster::toU8Path(dir / "dictionary.tsv"));
        connection.assign(costs, pos);
        notation.load(ASTER_SOURCE_DIR "/data/notation.tsv");
        auto respell = [&](const char *setting, const char *text, bool data = true) {
            notation.prefer(setting);
            const auto out = aster::respellWords(
                aster::toU32(text), notation,
                data ? aster::ReadingData{&dictionary, &connection, nullptr, &user}
                     : aster::ReadingData{});
            return aster::toU8(out.text) + " " + std::to_string(out.changed);
        };
        const char *text = "来て下さい，\n出来事を見る事を出来る。";
        expect("respell-words", respell("ください, こと, できる", text),
               "来てください，\n出来事を見ることをできる。 3");
        expect("respell-words-kanji", respell("下さい", "来てください"), "来て下さい 1");
        // Of another word, part of one, or the end of one.
        expect("respell-words-other", respell("ください, よい", "評価が下され、良化した良さ。"),
               "評価が下され、良化したよさ。 1");
        expect("respell-words-ending", respell("無い", "本ではない。高くない。本はない。"),
               "本ではない。高くない。本は無い。 1");
        // In the words of the dictionary that are several, not in those that are one.
        expect("respell-words-in", respell("ください, こと, ほど, もの, たち, 子ども",
                                           "お待ち下さい。同じ事。それ程高く。子供達。忘れ物。"),
               "お待ちください。同じこと。それほど高く。子どもたち。忘れ物。 4");
        expect("respell-words-in-kanji",
               respell("下さい, 無い", "お待ちください。まだない。情けない。何でもない。"),
               "お待ち下さい。まだ無い。情けない。何でもない。 2");
        expect("respell-words-names", respell("子ども", "こどもの本。子供の本。"),
               "こどもの本。子どもの本。 1");
        // (良い reads いい and よい.)
        expect("respell-words-good", respell("いい", "良い本。良い。"), "いい本。いい。 2");
        expect("respell-words-phrase", respell("良い", "いい。いい加減。"), "良い。いい加減。 1");
        // One word, but of those that change at their end, too.
        expect("respell-words-at-end", respell("たち", "私達"), "私たち 1");
        // A kanji that nothing reads: the others are still found.
        expect("respell-words-unread", respell("ください", "說を下さい。"), "說をください。 1");
        expect("respell-words-off", respell("", text), std::string(text) + " 0");
        expect("respell-words-no-data", respell("ください", text, false), std::string(text) + " 0");
        user.assign("ください\t下さい\t名詞\n");
        expect("respell-words-user", respell("ください, こと", text),
               "来て下さい，\n出来事を見ることを出来る。 1");
    }
    {
        std::mutex mutex;
        std::condition_variable arrived;
        std::optional<aster::ConversionResult> answer;
        aster::LocalBackend backend(
            [&](aster::ConversionResult r) {
                std::lock_guard lock(mutex);
                answer = std::move(r);
                arrived.notify_all();
            },
            [](const std::string &) {});
        aster::ZenzOptions options;
        options.dictionaryPath = aster::toU8Path(dir / "dictionary.tsv");
        backend.setOptions(options);
        backend.setNotation(ASTER_SOURCE_DIR "/data/notation.tsv", "ください");
        aster::ConversionRequest request;
        request.id = 1;
        request.kind = aster::RequestKind::Respell;
        request.kana = U"来て下さい。";
        request.length = request.kana.size();
        backend.submit(std::move(request));
        std::unique_lock lock(mutex);
        arrived.wait_for(lock, std::chrono::seconds(10), [&] { return answer.has_value(); });
        expect("respell-backend",
               answer && answer->candidates.size() == 1 && answer->learned.size() == 1
                   ? answer->candidates[0] + " " + answer->learned[0]
                   : "none",
               "来てください。 1");
    }
    fs::remove_all(dir);
}

static void notationDataTests() {
    aster::Notation notation;
    expect("notation-data", notation.load(ASTER_SOURCE_DIR "/data/notation.tsv") ? "y" : "n", "y");
    auto preferred = [&](const char *setting) {
        notation.prefer(setting);
        std::string out;
        for (const auto &group : notation.groups()) {
            if (group.preferred) {
                out += group.reading + "=" + group.forms[*group.preferred].stem + ";";
            }
        }
        return out;
    };
    expect("notation-prefer", preferred("子ども、出来る"), "でき=出来;こども=子ども;");
    expect("notation-shared", preferred("いい, 良い") + preferred("良い"), "いい=いい;よ=良;いい=良い;よ=良;");
    const std::string none = preferred(" ");
    expect("notation-off", none + (notation.active() ? "y" : "n"), "n");
}

static void segmentTests() {
    using aster::Key;
    using S = aster::Key::Sym;
    namespace fs = std::filesystem;
    {
        // Taking a conversion apart.
        const fs::path dir = fs::temp_directory_path() / "aster-test-segments";
        fs::remove_all(dir);
        fs::create_directories(dir);
        // 0 BOS, 1 noun, 2 symbol, 3 particle, 4 verb, 5 auxiliary, 6 sahen, 7 する, 8 prefix,
        // 9 verb that depends
        std::string costs = "10\n";
        for (int i = 0; i < 100; ++i) costs += "100\n";
        const std::string pos =
            "0 BOS/EOS,*,*,*,*,*,*\n1 名詞,一般,*,*,*,*,*\n2 記号,一般,*,*,*,*,*\n"
            "3 助詞,格助詞,一般,*,*,*,に\n4 動詞,自立,*,*,五段・カ行イ音便,基本形,*\n"
            "5 助動詞,*,*,*,特殊・マス,基本形,ます\n6 名詞,サ変接続,*,*,*,*,*\n"
            "7 動詞,自立,*,*,サ変・スル,連用形,する\n8 接頭詞,名詞接続,*,*,*,*,*\n"
            "9 動詞,非自立,*,*,五段・カ行促音便,基本形,いく\n";
        {
            std::ofstream out(dir / "dictionary.tsv", std::ios::binary);
            out << "いく\t行く\t1000\t9\t9\nお\t御\t1000\t8\t8\nがっこう\t学校\t1000\t1\t1\n"
                   "し\tし\t500\t7\t7\nちゃ\t茶\t1000\t1\t1\nに\tに\t100\t3\t3\n"
                   "べんきょう\t勉強\t1000\t6\t6\nます\tます\t100\t5\t5\n"
                   "よむ\t読む\t1000\t4\t4\nを\tを\t100\t3\t3\n";
        }
        {
            // Counted by the backend, beside the other requests.
            std::ofstream(dir / "mozc-connection.txt", std::ios::binary) << costs;
            std::ofstream(dir / "mozc-pos.txt", std::ios::binary) << pos;
            std::mutex mutex;
            std::condition_variable arrived;
            std::map<uint64_t, aster::ConversionResult> results;
            aster::LocalBackend backend(
                [&](aster::ConversionResult r) {
                    std::lock_guard lock(mutex);
                    const uint64_t id = r.id;
                    results[id] = std::move(r);
                    arrived.notify_all();
                },
                [](const std::string &) {});
            aster::ZenzOptions options;
            options.dictionaryPath = aster::toU8Path(dir / "dictionary.tsv");
            backend.setOptions(options);
            backend.setHistoryPath(aster::toU8Path(dir / "history.tsv"));
            auto request = [](uint64_t id, aster::RequestKind kind, const std::u32string &kana) {
                aster::ConversionRequest r;
                r.id = id;
                r.kind = kind;
                r.kana = kana;
                r.length = kana.size();
                return r;
            };
            auto result = [&](uint64_t id) {
                std::unique_lock lock(mutex);
                if (!arrived.wait_for(lock, std::chrono::seconds(10),
                                      [&] { return results.count(id) > 0; })) {
                    return std::string("<timeout>");
                }
                const auto &r = results[id];
                return r.candidates.empty() ? std::string("-") : r.candidates[0];
            };
            const std::u32string kana = U"がっこう\uEE01学校\uEE01べんきょうに\uEE01勉強に";
            std::string told;
            uint64_t id = 1;
            for (int i = 0; i < 2; ++i) {
                backend.submit(request(id, aster::RequestKind::Suggest, kana));
                told += result(id++);
            }
            // More was typed at once: counted, but not offered yet.
            backend.submit(request(id, aster::RequestKind::Suggest, kana));
            backend.submit(request(id + 1, aster::RequestKind::Conversion, U"がっこう"));
            expect("suggest-not-superseding", result(id + 1), "学校");
            const bool seen = result(id) != "-"; // (which came first is not known)
            id += 2;
            for (int i = 0; i < 2; ++i) {
                backend.submit(request(id, aster::RequestKind::Suggest, kana));
                told += result(id++);
            }
            expect("suggest-backend", told, seen ? "----" : "--学校勉強-");
            std::ofstream(dir / "forms.tsv") << "date\ty-m-d\n";
            backend.clearHistory();
            expect("suggest-backend-cleared",
                   fs::exists(dir / "word-counts.tsv") || fs::exists(dir / "forms.tsv") ? "there"
                                                                                        : "",
                   "");
        }
        // Cleared by hand, as docs/dictionary.md tells: the file is emptied or deleted.
        for (const std::string how : {"kept", "emptied", "deleted"}) {
            const fs::path place = dir / ("cleared-" + how);
            fs::create_directories(place);
            std::ofstream(place / "word-counts.tsv") << "がっこうべんきょう\t学校勉強\t2\t1\n";
            std::ofstream(place / "forms.tsv") << "date\ty-m-d\n";
            if (how != "deleted") {
                std::ofstream(place / "history.tsv")
                    << (how == "kept" ? "がっこう\t学校\t1\t1\t\n" : "");
            }
            aster::LocalBackend backend([](aster::ConversionResult) {}, {});
            backend.setHistoryPath(aster::toU8Path(place / "history.tsv"));
            expect("suggest-" + how, fs::exists(place / "word-counts.tsv") ? "there" : "",
                   how == "kept" ? "there" : "");
            expect("forms-" + how, fs::exists(place / "forms.tsv") ? "there" : "",
                   how == "kept" ? "there" : "");
        }
        { // (the files are in use until it ends)
        aster::Dictionary dictionary;
        aster::Connection connection;
        dictionary.load(aster::toU8Path(dir / "dictionary.tsv"));
        connection.assign(costs, pos);
        const aster::LatticeConverter lattice(dictionary, connection);
        aster::UserDictionary user;
        user.assign("かたばめ\t片喰\t人名\n");
        auto cut = [&](const std::string &text, const std::string &reading, bool data = true) {
            std::string out;
            for (const auto &segment : aster::findSegments(
                     aster::toU32(text), aster::toU32(reading),
                     data ? aster::SegmentData{&dictionary, &connection, &lattice, &user}
                          : aster::SegmentData{})) {
                out += aster::toU8(segment.text) + "/" + aster::toU8(segment.reading) + " ";
            }
            return out;
        };
        {
            const aster::SegmentData data{&dictionary, &connection, &lattice, &user};
            auto compound = [&](const char32_t *a, const char32_t *ar, const char32_t *b,
                                const char32_t *br) {
                const auto word = aster::compoundOf(a, ar, b, br, data);
                return word ? aster::toU8(word->text) + "/" + aster::toU8(word->reading) : "none";
            };
            expect("compound", compound(U"学校", U"がっこう", U"勉強に", U"べんきょうに"),
                   "学校勉強/がっこうべんきょう");
            expect("compound-no-particle", compound(U"勉強", U"べんきょう", U"学校", U"がっこう"),
                   "勉強学校/べんきょうがっこう");
            expect("compound-particle-between",
                   compound(U"学校に", U"がっこうに", U"勉強", U"べんきょう"), "none");
            expect("compound-verb", compound(U"勉強", U"べんきょう", U"読む", U"よむ"), "none");
            expect("compound-suru", compound(U"学校", U"がっこう", U"勉強し", U"べんきょうし"),
                   "none");
            expect("compound-one-character", compound(U"学校", U"がっこう", U"茶", U"ちゃ"), "none");
            aster::UserDictionary known;
            known.assign("がっこうべんきょう\t学校勉強\n");
            expect("compound-known",
                   aster::compoundOf(U"学校", U"がっこう", U"勉強", U"べんきょう",
                                     {&dictionary, &connection, &lattice, &known}) ? "y" : "n", "n");
        }
        {
            // Words in other kanji, the least common of them too rare to compare.
            std::ofstream(dir / "homophones.tsv", std::ios::binary)
                << "いがい\t以外\t1000\t1\t1\nいがい\t意外\t1200\t1\t1\n"
                   "いがい\t遺骸\t8000\t1\t1\nと\tと\t100\t3\t3\n"
                   "よむ\t読む\t1000\t4\t4\nよむ\t詠む\t3000\t4\t4\n";
            aster::Dictionary words;
            words.load(aster::toU8Path(dir / "homophones.tsv"));
            const aster::LatticeConverter converter(words, connection);
            auto found = [&](const char32_t *text, const char32_t *other, const char32_t *reading) {
                std::string out;
                for (const auto &word : aster::homophonesOf(
                         text, other, reading, {&words, &connection, &converter, nullptr})) {
                    out += std::to_string(word.begin) + "+" + std::to_string(word.length) + "=" +
                           aster::toU8(word.instead) + " ";
                }
                return out;
            };
            expect("homophones", found(U"以外と読む", U"意外と詠む", U"いがいとよむ"),
                   "0+2=意外 3+2=詠む ");
            expect("homophones-same", found(U"以外と読む", U"以外と読む", U"いがいとよむ"), "");
            expect("homophones-rare", found(U"以外と", U"遺骸と", U"いがいと"), "");
            expect("homophones-kana", found(U"いがいと", U"意外と", U"いがいと"), "");
        }
        expect("segments-particle", cut("学校に行く", "がっこうにいく"), "学校に/がっこうに 行く/いく ");
        expect("segments-verb", cut("学校を読む行く", "がっこうをよむいく"),
               "学校を/がっこうを 読む行く/よむいく ");
        expect("segments-suru", cut("学校に勉強します", "がっこうにべんきょうします"),
               "学校に/がっこうに 勉強します/べんきょうします ");
        expect("segments-prefix", cut("御茶を読む", "おちゃをよむ"), "御茶を/おちゃを 読む/よむ ");
        expect("segments-symbols", cut("「学校」、読む。", "「がっこう」、よむ。"),
               "「学校」、/「がっこう」、 読む。/よむ。 ");
        expect("segments-user", cut("片喰に行く", "かたばめにいく"), "片喰に/かたばめに 行く/いく ");
        // No dictionary has it; letters and their widths.
        expect("segments-guess", cut("嵯峨野に行く", "さがのにいく"), "嵯峨野に/さがのに 行く/いく ");
        expect("segments-letters", cut("ＡＢＣを読む", "ABCをよむ"), "ＡＢＣを/ABCを 読む/よむ ");
        expect("segments-kana", cut("ガッコウに行く", "がっこうにいく"), "ガッコウに/がっこうに 行く/いく ");
        {
            // Spellings. (Words the dictionary does not have so are left.)
            {
                std::ofstream out(dir / "spelling.tsv", std::ios::binary);
                out << "がっこう\t学校\t1000\t1\t1\nがっこう\tがっこう\t2000\t1\t1\n"
                       "がっこうがい\tがっこう外\t2000\t1\t1\nがっこうがい\t学校外\t1000\t1\t1\n"
                       "がっこうぐも\tがっこう雲\t1000\t1\t1\n"
                       "に\tに\t100\t3\t3\nよま\t読ま\t1000\t4\t4\nよむ\tよむ\t1500\t4\t4\n"
                       "よむ\t読む\t1000\t4\t4\nよむ\t詠む\t1000\t1\t1\n";
            }
            aster::Dictionary words;
            words.load(aster::toU8Path(dir / "spelling.tsv"));
            const aster::LatticeConverter wordLattice(words, connection);
            const aster::SegmentData data{&words, &connection, &wordLattice, &user};
            aster::Notation notation;
            notation.assign("# x\nがっこう\t名詞\tstem\tがっこう=がっこう\t学校=学校\n"
                            "よ\t動詞\tstem\tよむ=よ\t読む=読\n一つ\t\twhole\ta=a\n");
            auto written = [&](const std::string &text, const std::string &reading) {
                return notation.apply(text, aster::toU32(reading), data);
            };
            expect("notation-none", written("学校に", "がっこうに"), "学校に");
            notation.prefer("読む、がっこう, 知らない");
            expect("notation-apply", written("学校によむ", "がっこうによむ"), "がっこうに読む");
            expect("notation-compound", written("学校外に", "がっこうがいに"), "がっこう外に");
            notation.prefer("よむ 学校");
            expect("notation-form", written("読む", "よむ") + written("読ま", "よま"), "よむ読ま");
            expect("notation-unknown-word", written("がっこう雲", "がっこうぐも"), "がっこう雲");
            std::vector<std::string> list{"読む", "詠む", "よむ"};
            notation.applyTo(list, U"よむ", data);
            expect("notation-list", list[0] + list[1] + list[2] + std::to_string(list.size()),
                   "よむ読む詠む3");
            expect("notation-misfit", written("見る", "よむに"), "見る");
        }
        expect("segments-misfit", cut("学校に", "がっこうにいく") + cut("", "あ") + cut("学校に行く", "がっこうにいく", false),
               "");
        }
        fs::remove_all(dir);
    }

    aster::SessionConfig config;
    config.enablePrediction = false;
    config.enableEmoji = false;
    config.useContext = false; // (only the segments around each other)
    FakeBackend backend;
    FakeHost host;
    host.tells = true;
    aster::Session session(backend, host, config);
    auto press = [&](S sym, bool shift = false, bool ctrl = false) {
        Key key = Key::special(sym);
        key.shift = shift;
        key.ctrl = ctrl;
        session.processKey(key);
    };
    auto answer = [&](std::vector<std::string> candidates, std::vector<std::string> learned = {}) {
        auto result = resultFor(backend.submitted.back(), std::move(candidates), std::move(learned));
        session.onResult(result);
    };
    auto preedit = [&] {
        std::string out;
        for (const auto &s : host.view.preedit) {
            out += s.highlighted ? "[" + s.text + "]" : s.text + "|";
        }
        return out;
    };
    auto last = [&] {
        const auto &r = backend.submitted.back();
        return aster::toU8(r.kana) + "/" + r.condition.leftContext + "/" + r.condition.rightContext;
    };
    auto recorded = [&] {
        std::string out;
        for (const auto &[reading, text] : backend.recorded) out += reading + "=" + text + ";";
        backend.recorded.clear();
        return out;
    };
    auto begin = [&](bool last = false) { // はしをわたるひと
        for (char ch : std::string("hashiwowataruhito")) session.processKey(Key::character(ch));
        press(S::Space);
        answer({"箸を渡る人"});
        press(last ? S::Left : S::Right);
        answer({"箸を", "渡る", "人"}, {"はしを", "わたる", "ひと"});
    };
    for (char ch : std::string("hashiwowataruhito")) session.processKey(Key::character(ch));
    press(S::Space);
    answer({"箸を渡る人"});
    press(S::Right);
    expect("segment-request", last() + (backend.submitted.back().kind == aster::RequestKind::Segments
                                            ? " segments" : ""),
           "はしをわたるひと\xEE\xB8\x81箸を渡る人// segments");
    answer({"箸を", "渡る", "人"}, {"はしを", "わたる", "ひと"});
    expect("segment-first", last() + " " + preedit(), "はしを//渡る人 [箸を]渡る|人|");
    answer({"橋を", "箸を", "端を"});
    // What it was goes on being chosen.
    expect("segment-selected", std::to_string(host.view.selected) + preedit(), "1[箸を]渡る|人|");
    expect("segment-aux", host.view.aux.find("文節 1/3") != std::string::npos ? "y" : "n", "y");
    press(S::Up);
    expect("segment-chosen", preedit(), "[橋を]渡る|人|");
    press(S::Right);
    expect("segment-next", last() + " " + preedit(), "わたる/橋を/人 橋を|[渡る]人|");
    answer({"渡る", "亘る"});
    press(S::Left);
    press(S::Left); // around to the last, without waiting for the candidates
    expect("segment-around", last(), "ひと/橋を渡る/");
    answer({"人", "ヒト"});
    // A digit chooses, and the last one stays.
    session.processKey(Key::character('2'));
    expect("segment-digit", preedit() + host.committed, "橋を|渡る|[ヒト]");
    press(S::Return);
    expect("segment-commit", host.committed + " " + recorded(),
           "橋を渡るヒト はしを=橋を;ひと=ヒト;はしをわたるひと=橋を渡るヒト;");
    // Taken back with its segments.
    press(S::BackSpace, false, true);
    expect("segment-undo", host.committed + preedit() + std::to_string(backend.forgotten.size()),
           "橋を|渡る|[ヒト]3");
    press(S::Escape);
    expect("segment-escape", preedit(), "[箸を渡る人]");
    press(S::Escape);
    press(S::Escape);

    // Nothing chosen: only the whole is learned. A digit goes on.
    recorded();
    host.committed.clear();
    begin();
    answer({"箸を", "橋を"});
    session.processKey(Key::character('1'));
    expect("segment-digit-next", preedit(), "箸を|[渡る]人|");
    answer({"渡る"});
    press(S::Return);
    expect("segment-unchanged", host.committed + " " + recorded(),
           "箸を渡る人 はしをわたるひと=箸を渡る人;");

    // Moving a boundary: both sides are converted again, one after the other,
    // and the keys pressed meanwhile wait.
    host.committed.clear();
    begin();
    answer({"箸を"});
    press(S::Left, true);
    expect("segment-shrink", last() + " " + preedit(), "はし//をわたる人 [はし]をわたる|人|");
    press(S::Return);
    answer({"橋"});
    expect("segment-shrink-next", last() + " " + host.committed, "をわたる/橋/人 ");
    answer({"を渡る"});
    expect("segment-shrink-commit", host.committed + " " + recorded(),
           "橋を渡る人 はし=橋;はしをわたるひと=橋を渡る人;");
    // Twice: the neighbour is converted once. The last can give a kana, too.
    host.committed.clear();
    begin(true);
    expect("segment-last", last(), "ひと/箸を渡る/");
    answer({"人"});
    const size_t before = backend.submitted.size();
    press(S::Left, true);
    press(S::Right, true);
    press(S::Right, true); // (nothing more to take)
    answer({"日"});
    expect("segment-again", last(), "ひと/箸を渡る/");
    answer({"人", "一"});
    expect("segment-again-count", std::to_string(backend.submitted.size() - before) + preedit(),
           "2箸を|渡る|[人]");
    press(S::Left, true);
    answer({"日"});
    answer({"戸"});
    expect("segment-new", preedit(), "箸を|渡る|[日]戸|");
    press(S::Right);
    answer({"と", "戸"});
    press(S::Escape);
    expect("segment-whole", preedit(), "[箸を渡る人]");
    press(S::Escape);
    press(S::Escape);

    // Focus goes while converting: what is shown is committed.
    host.committed.clear();
    recorded();
    begin();
    session.reset();
    expect("segment-reset", host.committed + " " + recorded(), "箸を渡る人 ");
    // So is it when typing goes on.
    host.committed.clear();
    begin();
    answer({"橋を", "箸を"});
    press(S::Up);
    session.processKey(Key::character('a'));
    expect("segment-type", host.committed + preedit(), "橋を渡る人あ|");
    press(S::Escape);
    recorded();

    // Escape while one is being converted.
    begin();
    press(S::Escape);
    expect("segment-cancel", preedit(), "[箸を渡る人]");
    press(S::Right);
    press(S::Escape);
    expect("segment-cancel-request", preedit() + std::to_string(host.view.candidates.size() > 1),
           "[箸を渡る人]1");
    press(S::Escape);
    press(S::Escape);

    // One segment, or a server that does not know the request: back to typing,
    // as before.
    for (const bool old : {false, true}) {
        for (char ch : std::string("hashi")) session.processKey(Key::character(ch));
        press(S::Space);
        answer({"橋"});
        press(S::Left);
        session.processKey(Key::character('a')); // (waits)
        auto result = resultFor(backend.submitted.back(), {"橋"}, {"はし"});
        if (old) {
            result.kind = aster::RequestKind::Conversion;
        }
        session.onResult(result);
        expect("segment-none", preedit(), "はあし|");
        press(S::Escape);
    }
    // The start converted on its own, then the rest.
    for (char ch : std::string("hashiwowataru")) session.processKey(Key::character(ch));
    press(S::Space);
    answer({"箸を渡る"});
    for (int i = 0; i < 3; ++i) {
        press(S::Left, true);
        answer({"橋を"});
    }
    press(S::Right);
    expect("segment-partial", last() + " " + preedit(), "わたる/橋を/ 橋を|[わたる]");
    answer({"渡る", "亘る"});
    expect("segment-partial-first", preedit(), "橋を|[渡る]");
    // The keys of a segment.
    press(S::F10);
    expect("segment-keys", preedit(), "橋を|[wataru]");
    press(S::Escape);
    expect("segment-partial-back", preedit(), "[橋を]わたる|");
    press(S::Escape);
    press(S::Escape);

    // After what was committed before.
    config.useContext = true;
    begin();
    expect("segment-context", last().substr(last().size() - 40), "箸を渡る人橋を渡る人/渡る人");
    press(S::Escape);
    press(S::Escape);
    press(S::Escape);

    // Keys of the user's choice.
    aster::SessionConfig plain = config;
    plain.keymap.set(aster::KeyAction::PrevSegment, {});
    plain.keymap.set(aster::KeyAction::NextSegment, {});
    aster::Session other(backend, host, plain);
    for (char ch : std::string("hashi")) other.processKey(Key::character(ch));
    other.processKey(Key::special(S::Space));
    answer({"橋"}); // (not for this session)
    {
        auto result = resultFor(backend.submitted.back(), {"橋"});
        other.onResult(result);
    }
    other.processKey(Key::special(S::Right));
    expect("segment-off", preedit(), "はし|");

    {
        // The arrow keys may choose candidates instead.
        using A = aster::KeyAction;
        auto found = [](const aster::Keymap &keymap, const char *key) {
            const auto binding = *aster::parseKeyBinding(key);
            Key pressed = Key::special(binding.sym);
            pressed.shift = binding.shift;
            const auto action = keymap.lookup(pressed, aster::KeyState::Conversion);
            return action ? std::to_string(static_cast<int>(*action)) : std::string("none");
        };
        auto is = [](A action) { return std::to_string(static_cast<int>(action)); };
        aster::Keymap keymap;
        expect("segment-arrow", found(keymap, "Left"), is(A::PrevSegment));
        keymap.set(A::PrevCandidate, aster::parseKeyBindings("Left Up"));
        expect("segment-arrow-taken", found(keymap, "Left") + found(keymap, "Right"),
               is(A::PrevCandidate) + is(A::NextSegment));
        keymap.set(A::PrevSegment, aster::parseKeyBindings("Shift+Left"));
        expect("segment-own-key", found(keymap, "Shift+Left"), is(A::PrevSegment));
    }
    {
        // Each is learned after what was before it.
        aster::RecentRequests recent;
        auto request = [&](const std::string &reading, const std::string &left,
                           aster::RequestKind kind = aster::RequestKind::Conversion) {
            aster::ConversionRequest r;
            r.kind = kind;
            r.kana = aster::toU32(reading);
            r.condition.leftContext = left;
            recent.add(r);
        };
        request("はしをわたる", "川の");
        request("はしを", "川の");
        request("わたる", "川の橋を");
        request("わたる", "x", aster::RequestKind::Reading);
        expect("recent-contexts",
               recent.contextOf("はしをわたる") + "," + recent.contextOf("わたる") + "," +
                   recent.contextOf("わた") + "," + recent.contextOf("はし"),
               "川の,川の橋を,川の橋を,");
    }
}

// What is kept when there is too much, and the file it is in.
static void longHistoryTests() {
    namespace fs = std::filesystem;
    using aster::UserHistory;
    constexpr int64_t kDay = 24 * 60 * 60;
    {
        // Of what was chosen long ago, a sentence goes before a name, and that
        // before what was chosen again and again; the latest 1000 all stay.
        std::vector<UserHistory::Entry> entries;
        const int64_t now = 1000 * kDay;
        for (int i = 0; i < 1000; ++i) {
            entries.push_back({"よみがながとてもながいぶんしょう" + std::to_string(i), "文" + std::to_string(i),
                               now - i, 1, {}});
        }
        entries.push_back({"いちどだけえらんだぶんしょう", "一度だけ選んだ文章", now - 100 * kDay, 1, {}});
        entries.push_back({"さいとう", "齋藤", now - 300 * kDay, 1, {}});
        entries.push_back({"しどう", "志道", now - 500 * kDay, 2, {}});
        entries.push_back({"むかし", "昔", 0, 1, {}}); // (before 0.12.0)
        std::string told;
        for (size_t capacity = 1004; capacity >= 1000; --capacity) {
            UserHistory history(capacity);
            history.assign(entries);
            told += std::to_string(history.size()) + ":";
            for (const char *reading : {"いちどだけえらんだぶんしょう", "さいとう", "しどう", "むかし"}) {
                for (const auto &text : history.lookup(reading)) told += text.substr(0, 3);
            }
            told += " ";
        }
        expect("history-what-stays", told, "1004:一齋志昔 1003:一齋志 1002:齋志 1001:志 1000: ");
        // One at a time it is the same.
        UserHistory history(1002);
        for (auto it = entries.rbegin(); it != entries.rend(); ++it) {
            for (int i = 0; i < it->count; ++i) history.record(it->reading, it->text, "", it->time);
        }
        expect("history-what-stays-one-by-one",
               std::to_string(history.size()) + (history.lookup("さいとう").empty() ? "" : "齋") +
                   (history.lookup("しどう").empty() ? "" : "志") +
                   (history.lookup("いちどだけえらんだぶんしょう").empty() ? "" : "一"),
               "1002齋志");
        // After a long break: the latest 1000 stay, however long ago they were
        // chosen, and of those without a time the ones that were chosen first go.
        entries.clear();
        entries.push_back({"きょう", "今日", now, 1, {}});
        for (int i = 1; i < 1000; ++i) {
            entries.push_back({"よみがながとてもながいぶんしょう" + std::to_string(i), "文" + std::to_string(i),
                               now - 700 * kDay, 1, {}});
        }
        entries.push_back({"さいとう", "齋藤", now - 701 * kDay, 1, {}});
        for (const char *text : {"甲", "乙", "丙"}) entries.push_back({"おなじ", text, 0, 1, {}});
        told.clear();
        for (size_t capacity : {1003, 1001, 1000}) {
            UserHistory after(capacity);
            after.assign(entries);
            for (const char *reading : {"さいとう", "おなじ"}) {
                for (const auto &text : after.lookup(reading)) told += text.substr(0, 3);
            }
            told += after.lookup("よみがながとてもながいぶんしょう999").empty() ? "- " : "文 ";
        }
        expect("history-after-a-break", told, "齋甲乙文 齋文 文 ");
    }
    const fs::path dir = fs::temp_directory_path() / "aster-test-long-history";
    fs::remove_all(dir);
    fs::create_directories(dir);
    const std::string path = aster::toU8Path(dir / "history.tsv");
    auto contents = [&] { return aster::fileContents(dir / "history.tsv").value_or("none"); };
    auto same = [&](const UserHistory &history) {
        UserHistory loaded;
        return loaded.load(path) && loaded.entries() == history.entries();
    };
    {
        // Only what was chosen is added to the file.
        UserHistory history;
        history.record("はし", "橋", "川の", 100);
        history.saveLatest(path);
        const std::string first = contents();
        history.record("いぬ", "犬", "", 101);
        history.saveLatest(path);
        history.record("はし", "橋", "長い", 102);
        history.saveLatest(path);
        expect("history-added", contents(),
               first + "# later\nいぬ\t犬\t101\t1\nはし\t橋\t102\t2\t長い\t川の\n");
        expect("history-added-loaded", same(history) ? "y" : "n", "y");
        // A line that was cut off (the power failed) is not there at all, and
        // nothing is written behind it.
        std::ofstream(dir / "history.tsv", std::ios::app | std::ios::binary) << "ねこ\t猫";
        UserHistory after;
        after.load(path);
        expect("history-cut-off", std::to_string(after.size()) + after.entries().front().text, "2橋");
        after.record("うし", "牛", "", 103);
        after.saveLatest(path);
        expect("history-cut-off-written", contents(),
               "うし\t牛\t103\t1\nはし\t橋\t102\t2\t長い\t川の\nいぬ\t犬\t101\t1\n");
        // Emptied by hand while it runs: as if nothing had happened.
        std::ofstream(dir / "history.tsv", std::ios::trunc).close();
        after.record("うま", "馬", "", 104);
        after.saveLatest(path);
        expect("history-emptied", (same(after) ? "y" : "n") + std::to_string(after.size()), "y4");
        // The same before anything was written or read here.
        std::ofstream(dir / "history.tsv", std::ios::trunc).close();
        UserHistory unsaved;
        unsaved.record("うま", "馬", "", 104);
        unsaved.record("とり", "鳥", "", 105);
        unsaved.saveLatest(path);
        expect("history-emptied-before", same(unsaved) ? "y" : "n", "y");
        after.save(path);
        // After 500 of them, everything is written anew.
        std::string sizes;
        uintmax_t last = 0;
        for (int i = 0; i < 1200; ++i) {
            after.record("うま", "馬", "", 104);
            after.saveLatest(path);
            const auto size = fs::file_size(dir / "history.tsv");
            if (size < last) sizes += std::to_string(i) + " ";
            last = size;
        }
        expect("history-all-anew", sizes + (same(after) ? "y" : "n"), "500 1001 y");
    }
    {
        // Two input methods with one file: neither loses what it learned.
        UserHistory one, other;
        one.load(path);
        other.load(path);
        one.record("とり", "鳥", "", 105);
        one.saveLatest(path);
        other.record("さる", "猿", "", 106);
        other.saveLatest(path);
        one.record("しか", "鹿", "", 107);
        one.saveLatest(path);
        UserHistory loaded;
        loaded.load(path);
        std::string told;
        for (const auto &entry : loaded.entries()) told += entry.text;
        expect("history-two-programs", told, "鹿猿鳥馬牛橋犬");
    }
    {
        // As an older version writes a file it does not know the last part of.
        std::ofstream(dir / "history.tsv", std::ios::trunc | std::ios::binary)
            << "はし\t橋\t100\t1\nいぬ\t犬\t90\t1\nはし\t箸\t110\t1\nはし\t橋\t120\t2\n";
        UserHistory loaded;
        loaded.load(path);
        std::string told;
        for (const auto &e : loaded.entries()) told += e.text + std::to_string(e.count);
        expect("history-older-version", told, "橋2箸1犬1");
    }
    {
        // Whatever is done, the file says the same as what is in memory.
        std::mt19937 random(11);
        UserHistory history(1100);
        history.save(path);
        std::string wrong;
        size_t whole = 0, last = 0;
        for (int i = 0; i < 2600 && wrong.empty(); ++i) {
            const std::string reading = "よみ" + std::to_string(random() % 1500);
            if (random() % 40 == 0) {
                history.forget(reading, "語");
                history.save(path);
            } else {
                history.record(reading, "語", random() % 2 ? "前の文" + std::to_string(random() % 9) : "",
                               1000 + i);
                history.saveLatest(path);
            }
            const size_t size = fs::file_size(dir / "history.tsv");
            whole += size < last;
            last = size;
            if (i % 50 == 0 || i > 2550) {
                // (What was dropped is still in the file until all is written.)
                UserHistory loaded(1100);
                loaded.load(path);
                if (history.size() < 1100 && !(loaded.entries() == history.entries())) {
                    wrong = std::to_string(i);
                }
                if (loaded.size() != history.size() ||
                    !std::equal(loaded.entries().begin(), std::next(loaded.entries().begin(), 1000 < loaded.size() ? 1000 : 0),
                                history.entries().begin())) {
                    wrong = std::to_string(i) + " latest";
                }
            }
        }
        expect("history-file", wrong, "");
        expect("history-file-whole", whole > 3 && whole < 120 ? "now and then" : std::to_string(whole),
               "now and then");
    }
    fs::remove_all(dir);
}

static void historyChangesTests() {
    namespace fs = std::filesystem;
    const fs::path dir = fs::temp_directory_path() / "aster-test-changes";
    fs::remove_all(dir);
    fs::create_directories(dir);
    {
        // The text before a choice is kept only if the user wants that.
        const std::string path = aster::toU8Path(dir / "contexts.tsv");
        aster::LocalBackend backend([](aster::ConversionResult) {}, [](const std::string &) {});
        backend.setHistoryPath(path);
        backend.record("はし", "橋", "川の");
        backend.setKeepContexts(false);
        backend.record("はな", "花", "赤い");
        aster::UserHistory history;
        history.load(path);
        std::string kept;
        for (const auto &e : history.entries()) {
            kept += e.text + std::to_string(e.contexts.size());
        }
        expect("history-keep-contexts", kept, "花0橋1");
    }
    const std::string path = aster::toU8Path(dir / "history.tsv");
    auto shown = [](const aster::UserHistory &history) {
        std::string out;
        for (const auto &e : history.entries()) {
            out += e.reading + "/" + e.text + "/" + std::to_string(e.count) + ";";
        }
        return out;
    };
    auto saved = [&] {
        aster::UserHistory history;
        history.load(path);
        return shown(history);
    };
    {
        std::ofstream out(path, std::ios::binary);
        out << "きょう\t今日\t100\t3\nきょ\t今日\t90\t1\nはし\t橋\t80\t2\t川の\n";
    }
    aster::HistoryChanges changes;
    changes.forgotten = {{"きょ", "今日", 200}, {"きょ", "今日", 10}, // (twice: the later one counts)
                         {"はし", "橋", 70}};                         // (learned again after that)
    changes.learned = {{"はし", "橋", 300, 1, {"長い"}}, {"ねこ", "猫", 50, 4, {}}};
    expect("changes-leave", changes.leave(path) ? "y" : "n", "y");
    {
        // Shown as they will be, and left for the input method.
        aster::UserHistory history;
        history.load(path);
        aster::HistoryChanges::find(path).apply(history);
        expect("changes-shown", shown(history), "はし/橋/2;きょう/今日/3;ねこ/猫/4;");
        expect("changes-contexts", std::to_string(history.entries().front().contexts.size()), "2");
        expect("changes-not-taken", saved(), "きょう/今日/3;きょ/今日/1;はし/橋/2;");
    }
    auto files = [&] {
        std::vector<fs::path> found;
        aster::HistoryChanges::find(path, &found);
        return std::to_string(found.size());
    };
    {
        aster::LocalBackend backend([](aster::ConversionResult) {}, [](const std::string &) {});
        backend.setHistoryPath(path);
        backend.preload();
        expect("changes-taken", saved() + files(), "はし/橋/2;きょう/今日/3;ねこ/猫/4;0");
        // While it runs, and what it has learned meanwhile stays.
        backend.record("いぬ", "犬");
        aster::HistoryChanges more;
        more.forgotten = {{"ねこ", "猫", 60}};
        more.leave(path);
        aster::ConversionRequest request;
        request.id = 1;
        request.kana = U"あ";
        request.length = 1;
        backend.submit(request);
        expect("changes-taken-running", saved() + files(), "いぬ/犬/1;はし/橋/2;きょう/今日/3;0");
        // Files that are not changes are left alone.
        std::ofstream(dir / "history-changes-1.tsv") << "forget\tいぬ\t犬\t999999999999\n";
        backend.preload();
        expect("changes-other-file", saved().substr(0, 12), "いぬ/犬/1");
        fs::remove(dir / "history-changes-1.tsv");
    }
    {
        // With a shared folder: deleted on the others as well, and what comes
        // back from a copy is newer than its deletion.
        fs::create_directories(dir / "shared");
        aster::LocalBackend backend([](aster::ConversionResult) {}, [](const std::string &) {});
        backend.setHistoryPath(path);
        backend.setSyncFolder(aster::toU8Path(dir / "shared"), std::chrono::milliseconds(20));
        auto shared = [&] {
            const auto all = aster::SyncFolder().read(dir / "shared");
            return all ? std::to_string(all->learned.count({"いぬ", "犬"})) +
                             std::to_string(all->forgotten.count({"いぬ", "犬"}))
                       : std::string();
        };
        auto wait = [&](const std::string &want) {
            for (int i = 0; i < 200 && shared() != want; ++i) {
                std::this_thread::sleep_for(std::chrono::milliseconds(20));
            }
            return shared();
        };
        expect("changes-sync-before", wait("10"), "10");
        aster::HistoryChanges gone;
        gone.forgotten = {{"いぬ", "犬", int64_t{1} << 40}};
        gone.leave(path);
        backend.preload();
        expect("changes-sync-forgotten", wait("01"), "01");
        aster::HistoryChanges back;
        back.learned = {{"いぬ", "犬", 5, 1, {}}};
        back.leave(path);
        backend.preload();
        expect("changes-sync-back", wait("10"), "10");
    }
    {
        // What was chosen just before the program ends is shared, too, without
        // waiting for more.
        const auto shared = [&] {
            const auto all = aster::SyncFolder().read(dir / "last");
            return all ? std::to_string(all->learned.size()) : std::string();
        };
        fs::create_directories(dir / "last");
        const auto begin = std::chrono::steady_clock::now();
        {
            aster::LocalBackend backend([](aster::ConversionResult) {}, [](const std::string &) {});
            backend.setHistoryPath(aster::toU8Path(dir / "last.tsv"));
            backend.record("うし", "牛");
            backend.setSyncFolder(aster::toU8Path(dir / "last"), std::chrono::seconds(60));
            for (int i = 0; i < 200 && shared() != "1"; ++i) {
                std::this_thread::sleep_for(std::chrono::milliseconds(10));
            }
            backend.record("うま", "馬");
        }
        const auto took = std::chrono::steady_clock::now() - begin;
        expect("sync-at-the-end", shared() + (took < std::chrono::seconds(2) ? " at once" : " late"),
               "2 at once");
    }
    fs::remove_all(dir);
}

static void inflectionTests() {
    auto forms = [](const char *reading, const char *text, const char *pos) {
        std::string out;
        for (const auto &w : aster::inflect({reading, text, pos, ""})) {
            out += w.reading + "/" + w.text + " ";
        }
        return out;
    };
    expect("inflect-godan", forms("ぐぐる", "ググる", "動詞ラ行五段"),
           "ぐぐら/ググら ぐぐり/ググり ぐぐる/ググる ぐぐれ/ググれ ぐぐれ/ググれ ぐぐろ/ググろ "
           "ぐぐっ/ググっ ぐぐりゃ/ググりゃ ぐぐん/ググん ぐぐん/ググん ");
    expect("inflect-kuru", forms("もってくる", "持って来る", "動詞カ変"),
           "もってこ/持って来 もってき/持って来 もってくる/持って来る もってくれ/持って来れ "
           "もってこい/持って来い もってこよ/持って来よ もってくりゃ/持って来りゃ "
           "もってくん/持って来ん ");
    expect("inflect-katakana", forms("ばずる", "バズル", "動詞ラ行五段").substr(0, 19),
           "ばずら/バズラ");
    expect("inflect-adjective", forms("えもい", "エモい", "形容詞").substr(0, 39),
           "えもい/エモい えもく/エモく");
    expect("inflect-noun", forms("ぐぐる", "ググる", "名詞"), "");
    expect("inflect-other-form", forms("ぐぐり", "ググり", "動詞ラ行五段"), "");
    expect("inflect-mismatch", forms("はしる", "走", "動詞ラ行五段"), "");
    expect("inflect-pos", aster::inflect({"みる", "診る", "動詞一段", ""})[0].pos,
           "動詞,自立,*,*,一段,未然形,*");

    aster::UserDictionary user;
    user.assign("ぐぐる\tググる\t動詞ラ行五段\n");
    expect("inflect-size", std::to_string(user.size()) + " " + std::to_string(user.words().size()),
           "1 1");
    auto inside = [&user](const std::string &reading) {
        std::string out;
        for (const auto *w : user.inSentence(reading)) out += w->text + ",";
        return out;
    };
    expect("inflect-in-sentence", inside("ぐぐっ") + inside("ぐぐる"), "ググっ,ググる,");
    expect("inflect-lookup", std::to_string(user.lookup("ぐぐっ").size()), "0");
    expect("inflect-longest", std::to_string(user.longestReading()), "4");
}

static void alphaTests() {
    using aster::Key;
    using S = aster::Key::Sym;
    aster::SessionConfig config;
    config.enablePrediction = false;
    auto shown = [](const FakeHost &host) { return host.view.preeditText(); };
    {
        FakeBackend backend;
        FakeHost host;
        aster::Session session(backend, host, config);
        typeKeys(session, "kyou");
        std::string seen;
        for (int i = 0; i < 4; ++i) {
            session.processKey(Key::special(S::F10));
            seen += shown(host) + " ";
        }
        session.processKey(Key::special(S::F9));
        seen += shown(host);
        expect("half-alpha", seen, "kyou KYOU Kyou kyou ｋｙｏｕ");
        session.processKey(Key::special(S::F6));
        expect("half-alpha-back", shown(host), "きょう");
        session.processKey(Key::special(S::F10));
        session.processKey(Key::special(S::Return));
        expect("half-alpha-commit", host.committed, "kyou");
        expect("half-alpha-not-learned", std::to_string(backend.recorded.size()), "0");
    }
    {
        // The keys of what is left, and of what is typed after that.
        FakeBackend backend;
        FakeHost host;
        aster::Session session(backend, host, config);
        typeKeys(session, "kyou");
        session.processKey(Key::special(S::BackSpace));
        session.processKey(Key::special(S::F10));
        expect("half-alpha-edited", shown(host), "kyo");
        session.processKey(Key::special(S::Escape));
        typeKeys(session, "uo");
        session.processKey(Key::special(S::BackSpace));
        session.processKey(Key::special(S::F10));
        expect("half-alpha-retyped", shown(host), "kyou");
        session.processKey(Key::special(S::Escape));
        // A part of a key's kana: the keys that make it.
        for (int i = 0; i < 2; ++i) session.processKey(Key::special(S::BackSpace));
        session.processKey(Key::special(S::F10));
        expect("half-alpha-part", shown(host), "ki");
        session.processKey(Key::special(S::Escape));
        session.processKey(Key::special(S::BackSpace));
        typeKeys(session, "ka");
        session.processKey(Key::special(S::F10));
        expect("half-alpha-again", shown(host), "ka");
    }
    {
        aster::SessionConfig azik = config;
        azik.romajiTable = std::make_shared<const aster::RomajiTable>(
            *aster::RomajiTable::load(std::string(ASTER_SOURCE_DIR) + "/data/romaji-azik.tsv"));
        FakeBackend backend;
        FakeHost host;
        aster::Session session(backend, host, azik);
        typeKeys(session, "kzji");
        const std::string kana = shown(host);
        session.processKey(Key::special(S::F10));
        expect("half-alpha-azik", kana + " " + shown(host), "かんじ kzji");
    }
    {
        FakeBackend backend;
        FakeHost host;
        aster::Session session(backend, host, config);
        typeKeys(session, "Beautiful");
        session.processKey(Key::special(S::F10));
        std::string seen = shown(host);
        session.processKey(Key::special(S::F10));
        seen += " " + shown(host);
        session.processKey(Key::special(S::F9));
        seen += " " + shown(host);
        expect("half-alpha-english", seen, "Beautiful BEAUTIFUL Ｂｅａｕｔｉｆｕｌ");
    }
    {
        // What looks the same is there once: ． for 。 and the key in full width.
        aster::SessionConfig comma = config;
        aster::parsePunctuation("，．", comma);
        FakeBackend backend;
        FakeHost host;
        aster::Session session(backend, host, comma);
        typeKeys(session, ".");
        session.processKey(Key::special(S::F9));
        size_t same = 0;
        for (const auto &c : host.view.candidates) same += c.text == "．";
        expect("full-alpha-once", shown(host) + std::to_string(same), "．1");
        session.processKey(Key::special(S::F10));
        expect("half-alpha-period", shown(host), ".");
    }
    {
        // The width asked for stays, whatever the setting for symbols.
        aster::SessionConfig half = config;
        aster::setSymbols("", true, false, half);
        FakeBackend backend;
        FakeHost host;
        aster::Session session(backend, host, half);
        typeKeys(session, "ka!");
        session.processKey(Key::special(S::F9));
        expect("full-alpha-symbol", shown(host), "ｋａ！");
    }
    for (const bool half : {false, true}) {
        // ～ of the dictionary as 〜; the emoticons and F9 as they are.
        aster::SessionConfig wave = config;
        aster::setSymbols("", half, true, wave);
        FakeBackend backend;
        FakeHost host;
        host.extras["にこにこ"] = {{aster::Extra::Kind::Emoticon, "(^～^)", "顔文字"}};
        aster::Session session(backend, host, wave);
        typeKeys(session, "a-");
        session.processKey(Key::special(S::Space));
        auto result = resultFor(backend.submitted.back(), {"あ～", "あー"});
        session.onResult(result);
        std::string seen = shown(host);
        session.processKey(Key::special(S::Return));
        seen += " " + host.committed;
        for (const auto &[reading, text] : backend.recorded) seen += " " + reading + "=" + text;
        host.committed.clear();
        typeKeys(session, "nikoniko");
        session.processKey(Key::special(S::Space));
        auto faces = resultFor(backend.submitted.back(), {"ニコニコ"});
        session.onResult(faces);
        for (const auto &c : host.view.candidates) {
            if (c.comment == "顔文字") seen += " " + c.text;
        }
        session.processKey(Key::special(S::Escape));
        session.processKey(Key::special(S::Escape));
        typeKeys(session, "ka~");
        session.processKey(Key::special(S::F9));
        seen += " " + shown(host);
        expect(half ? "wave-dash-half" : "wave-dash", seen,
               half ? "あ~ あ~ あー=あ～ (^～^) ｋａ～" : "あ〜 あ〜 あー=あ～ (^～^) ｋａ～");
    }
    expect("key-f10", aster::parseKeyBinding("F10") ? "y" : "n", "y");
}

static void addWordTests() {
    using S = aster::Key::Sym;
    using aster::Key;
    FakeBackend backend;
    FakeHost host;
    aster::SessionConfig config;
    config.enablePrediction = false;
    config.profile = "山田";
    aster::Session session(backend, host, config);
    Key add = Key::character('d', true);
    add.ctrl = true;
    auto type = [&](const char *keys) {
        for (const char *c = keys; *c; ++c) session.processKey(Key::character(*c));
    };
    auto last = [&] {
        return backend.added.empty() ? std::string("-")
                                     : backend.added.back().first + "=" + backend.added.back().second;
    };
    expect("addword-idle", session.wantsKey(add) ? "y" : "n", "n");
    type("yumizu");
    session.processKey(Key::special(S::Space));
    expect("app-profile-none", backend.submitted.back().condition.profile, "山田");
    auto result = resultFor(backend.submitted.back(), {"弓水"});
    session.onResult(result);
    session.processKey(add);
    expect("addword-converting", last(), "ゆみず=弓水");
    expect("addword-notice", host.view.aux.find("登録しました") != std::string::npos ? "y" : "n", "y");
    // Again: to change it. A third time adds it once more.
    expect("editword-not-yet", host.edited, "-");
    session.processKey(add);
    expect("editword", host.edited + " " + std::to_string(backend.added.size()), "ゆみず=弓水 1");
    session.processKey(add);
    expect("editword-third", std::to_string(backend.added.size()), "2");
    host.canEdit = false;
    session.processKey(add);
    expect("editword-cannot", host.view.aux.find("開けません") != std::string::npos ? "y" : "n", "y");
    // Not after another key.
    host.edited = "-";
    session.processKey(add);
    session.processKey(Key::special(S::Down));
    session.processKey(Key::special(S::Up));
    session.processKey(add);
    expect("editword-other-key", host.edited, "-");
    Key pause = Key::character('p');
    pause.ctrl = true;
    config.keymap.set(aster::KeyAction::PauseLearning, {{Key::Sym::Char, 'p', false, true}});
    session.processKey(add); // (the second in a row)
    host.edited = "-";
    session.processKey(add);
    session.processKey(pause);
    session.processKey(pause);
    session.processKey(add);
    expect("editword-paused", host.edited, "-");
    host.canEdit = true;
    session.processKey(Key::special(S::Escape));
    session.processKey(Key::special(S::Escape));

    // A name made of two pieces, added whole after the commit.
    host.appProfile = "営業";
    type("yumihasi");
    session.processKey(Key::special(S::Space));
    expect("app-profile", backend.submitted.back().condition.profile, "営業");
    result = resultFor(backend.submitted.back(), {"弓箸"});
    session.onResult(result);
    session.processKey(Key::special(S::Left, true));
    result = resultFor(backend.submitted.back(), {"弓は"});
    session.onResult(result);
    session.processKey(Key::special(S::Left, true));
    result = resultFor(backend.submitted.back(), {"弓"});
    session.onResult(result);
    session.processKey(Key::special(S::Return));
    result = resultFor(backend.submitted.back(), {"端", "橋"});
    session.onResult(result);
    session.processKey(Key::special(S::Space));
    session.processKey(Key::special(S::Return));
    expect("addword-wanted", session.wantsKey(add) ? "y" : "n", "y");
    session.processKey(add);
    expect("addword-committed", host.committed + " " + last(), "弓橋 ゆみはし=弓橋");
    expect("addword-notified", host.notified.empty() ? "n" : "y", "y");

    // A prediction: with all of its reading, not only what was typed of it.
    config.enablePrediction = true;
    for (const bool click : {false, true}) {
        const std::string name = click ? "-click" : "-tab";
        type("kyo");
        const auto choose = [&](std::vector<std::string> texts) {
            auto predicted = resultFor(backend.submitted.back(), std::move(texts));
            session.onResult(predicted);
            if (click) {
                session.selectCandidate(0);
            } else {
                session.processKey(Key::special(S::Tab));
            }
        };
        choose({"今日"});
        const size_t before = backend.added.size();
        session.processKey(add);
        const auto asked = backend.submitted.back();
        expect("addword-predicted-asks" + name,
               std::to_string(backend.added.size() - before) + aster::toU8(asked.kana) +
                   (asked.kind == aster::RequestKind::Reading && !asked.useHistory ? "y" : "n"),
               "0今日y");
        session.processKey(Key::special(S::Return)); // waits
        result = resultFor(asked, {"きょう"});
        session.onResult(result);
        expect("addword-predicted" + name, last(), "きょう=今日");
        expect("addword-predicted-done" + name, host.view.preeditText(), "");
        // The reading is not known, is another, or is the text itself.
        for (const std::string reading : {"", "こんにち", "今日"}) {
            type("kyo");
            choose({"今日"});
            session.processKey(add);
            result = resultFor(backend.submitted.back(),
                               reading.empty() ? std::vector<std::string>{}
                                               : std::vector<std::string>{reading});
            session.onResult(result);
            expect("addword-predicted-typed" + name, last(), "きょ=今日");
            session.processKey(Key::special(S::Return));
        }
        // Taken back, it is still a prediction.
        host.tells = true;
        type("kyo");
        choose({"今日"});
        if (!click) {
            session.processKey(Key::special(S::Return));
            Key undo = Key::special(S::BackSpace);
            undo.ctrl = true;
            session.processKey(undo);
            session.processKey(add);
            expect("addword-predicted-undo",
                   backend.submitted.back().kind == aster::RequestKind::Reading ? "y" : "n", "y");
            session.processKey(Key::special(S::Escape)); // gives it up
            result = resultFor(backend.submitted.back(), {"きょう"});
            const size_t given = backend.added.size();
            session.onResult(result);
            expect("addword-predicted-escape", std::to_string(backend.added.size() - given), "0");
            session.processKey(Key::special(S::Escape));
        }
        host.tells = false;
    }
    config.enablePrediction = false;

    // Not a date, nor anything of a password field.
    const size_t count = backend.added.size();
    type("kyou");
    session.processKey(Key::special(S::Space));
    result = resultFor(backend.submitted.back(), {});
    session.onResult(result);
    while (host.view.candidates[host.view.selected].text != "2026/12/16") {
        session.processKey(Key::special(S::Space));
    }
    session.processKey(add);
    session.processKey(Key::special(S::Return));
    session.processKey(add);
    host.isSensitive = true;
    type("neko");
    session.processKey(Key::special(S::Space));
    result = resultFor(backend.submitted.back(), {"猫"});
    session.onResult(result);
    session.processKey(add);
    expect("addword-not", std::to_string(backend.added.size() - count), "0");

    auto profile = [](const char *program) {
        return aster::profileFor("foot, Visual Studio Code.exe = 山田/技術; thunderbird=営業 部;x=",
                                 program).value_or("(none)");
    };
    expect("profile-for", profile("/usr/bin/foot") + "," + profile("C:\\a\\Visual Studio Code.exe") +
                              "," + profile("org.mozilla.Thunderbird") + "," + profile("X") + "," +
                              profile("firefox"),
           "山田/技術,山田/技術,営業 部,,(none)");
}

// Two devices that share a folder.
static void syncTests() {
    namespace fs = std::filesystem;
    using aster::SyncData;
    using aster::UserHistory;
    const fs::path dir = fs::temp_directory_path() / "aster-test-sync";
    fs::remove_all(dir);
    fs::create_directories(dir / "shared");
    struct Device {
        fs::path dir, shared;
        UserHistory history;
        aster::Sync sync;
        aster::SyncFolder folder;
        Device(const fs::path &root, const std::string &name)
            : dir(root / name), shared(root / "shared"),
              sync((fs::create_directories(dir), aster::toU8Path(dir / "sync-state.tsv"))) {}
        std::string words() const { return aster::toU8Path(dir / "user-dictionary.tsv"); }
        void learn(const std::string &reading, const std::string &text, int64_t now,
                   const std::string &context = {}) {
            history.record(reading, text, context, sync.timeFor(reading, text, now));
        }
        void forget(const std::string &reading, const std::string &text, int64_t now) {
            for (const auto &e : history.entries()) {
                if (e.reading == reading && e.text == text) sync.forgot(e, now);
            }
            history.forget(reading, text);
        }
        void clear(int64_t now) {
            sync.clearedAll(history, now);
            history.clear();
        }
        bool run(int64_t now) {
            const bool changed = sync.update(history, words(), *folder.read(shared), now);
            return sync.save() && aster::SyncFolder::write(shared / sync.fileName(), sync.contents(history)) &&
                   changed;
        }
        std::string learned() const {
            std::string out;
            for (const auto &e : history.entries()) out += e.text + ";";
            return out;
        }
        std::string dictionary() const {
            aster::UserDictionary d;
            d.load(words());
            std::string out;
            for (const auto &w : d.words()) out += w.text + "/" + w.comment + ";";
            return out;
        }
    };
    auto word = [](const std::string &reading, const std::string &text,
                   const std::string &comment = {}) {
        return std::vector<aster::UserWord>{{reading, text, "", comment}};
    };
    {
        Device a(dir, "a"), b(dir, "b");
        a.learn("はし", "橋", 100, "川の");
        a.learn("はし", "橋", 101, "長い");
        b.learn("はし", "箸", 200);
        for (const int64_t time : {80, 85, 90}) b.learn("はし", "橋", time, "石の");
        aster::addUserWords(a.words(), word("あすた", "Aster", "ime"));
        aster::addUserWords(b.words(), word("べえ", "B"));
        a.run(300);
        b.run(301);
        a.run(302);
        expect("sync-learned", a.learned() + " " + b.learned(), "箸;橋; 箸;橋;");
        expect("sync-merged", std::to_string(a.history.entries().back().count) + "," +
                                  std::to_string(a.history.entries().back().contexts.size()),
               "3,3");
        expect("sync-words", a.dictionary() + " " + b.dictionary(), "Aster/ime;B/; Aster/ime;B/;");
        expect("sync-settled", a.run(303) || b.run(304) || a.run(305) ? "changed" : "same", "same");
        expect("sync-same-file", a.sync.contents(a.history) == b.sync.contents(b.history) ? "y" : "n", "y");
        {
            // Deleted and chosen again here, and there later still: what is
            // known of the deletion goes. (Texts too long for a string to keep
            // in itself.)
            fs::create_directories(dir / "long" / "shared");
            Device c(dir / "long", "c"), d(dir / "long", "d");
            const std::string reading = "しんぶんきしゃのさいとうさん", text = "新聞記者の齋藤さん";
            c.learn(reading, text, 100);
            c.run(100);
            d.run(101);
            d.learn(reading, text, 200);
            d.run(200);
            c.forget(reading, text, 150);
            c.learn(reading, text, 160);
            c.run(210);
            d.run(211);
            const std::string file = c.sync.contents(c.history);
            expect("sync-long-learned-again",
                   std::to_string(c.history.entries().front().time) +
                       (file.find(reading) == file.rfind(reading) ? " once" : " twice") +
                       (file == d.sync.contents(d.history) ? " same" : " other"),
                   "200 once same");
            // A device that joins adds what it has, though it was deleted on
            // the others.
            c.forget(reading, text, 300);
            c.run(300);
            d.run(301);
            Device e(dir / "long", "e");
            e.learn(reading, text, 100);
            expect("sync-joined-before", c.learned() + d.learned(), "");
            e.run(302);
            c.run(303);
            expect("sync-joined", c.learned() + e.learned(), text + ";" + text + ";");
            // After more than a year nobody has to know of a deletion.
            c.forget(reading, text, 400);
            for (Device *device : {&c, &d, &e}) device->run(401);
            std::string known;
            for (const int64_t now : {int64_t{402}, int64_t{402} + 401 * 24 * 60 * 60}) {
                c.run(now);
                known += c.sync.contents(c.history).find(reading) != std::string::npos ? "y" : "n";
            }
            expect("sync-deletion-forgotten", known + e.learned(), "yn");
        }

        // Deletions stay, and what is learned again comes back.
        a.forget("はし", "箸", 400);
        a.run(400);
        b.run(401);
        a.run(402);
        expect("sync-forget", a.learned() + " " + b.learned(), "橋; 橋;");
        b.learn("はし", "箸", 350); // the clock of b is behind
        b.run(403);
        a.run(404);
        expect("sync-again", a.learned(), "箸;橋;");

        // Words: changed here, deleted there, comments of the file kept.
        std::ofstream(a.words(), std::ios::app | std::ios::binary) << "# mine\n";
        aster::removeUserWords(b.words(), word("あすた", "Aster"));
        b.run(500);
        a.run(501);
        expect("sync-word-removed", a.dictionary(), "B/;");
        {
            std::ifstream in(a.words());
            const std::string text((std::istreambuf_iterator<char>(in)), {});
            expect("sync-comment", text.find("# mine\n") != std::string::npos ? "y" : "n", "y");
        }
        aster::replaceUserWord(a.words(), word("べえ", "B")[0], word("べえ", "B", "new")[0]);
        a.run(510);
        b.run(511);
        a.run(512);
        expect("sync-word-changed", a.dictionary() + b.dictionary(), "B/new;B/new;");
        // A dictionary that is gone is not a deletion; one that cannot be
        // read is left alone.
        fs::remove(b.words());
        b.run(520);
        a.run(521);
        expect("sync-word-file-gone", a.dictionary() + b.dictionary(), "B/new;B/new;");
        std::ofstream(b.words(), std::ios::binary | std::ios::trunc) << "\x82\xA0\tA\n";
        b.run(530);
        a.run(531);
        expect("sync-word-unreadable",
               a.dictionary() + std::to_string(fs::file_size(b.words())), "B/new;5");

        // Clearing: on every device that took part, not on a new one.
        a.clear(600);
        a.run(600);
        Device c(dir, "c");
        c.learn("あ", "亜", 50);
        c.run(601);
        b.run(602);
        a.run(603);
        expect("sync-clear", a.learned() + b.learned() + c.learned(), "亜;亜;亜;");
        b.learn("い", "位", 610);
        b.run(610);
        expect("sync-after-clear", b.learned(), "位;亜;");
        expect("sync-cleared-text",
               a.sync.contents(a.history).find("箸") == std::string::npos ? "y" : "n", "y");
    }
    {
        // The state is kept; emptying the file clears, its absence does not.
        Device a(dir, "a");
        a.run(700);
        expect("sync-file-gone", a.learned(), "位;亜;");
        Device again(dir, "a");
        expect("sync-id", again.sync.id() == a.sync.id() ? "y" : "n", "y");
        again.sync.foundEmpty(710);
        again.run(710);
        Device once(dir, "a");
        once.sync.foundEmpty(720); // still empty: not cleared again
        Device b(dir, "b");
        b.learn("う", "鵜", 715);
        b.run(716);
        once.run(720);
        expect("sync-emptied", once.learned() + b.learned(), "鵜;鵜;");
    }
    {
        // Nothing to do when nothing changed: what this device wrote itself is
        // no change, what another one wrote is.
        const fs::path shared = dir / "quiet";
        fs::create_directories(shared);
        aster::SyncFolder folder;
        const std::string head = "# aster-sync 1\n";
        folder.read(shared);
        folder.writeOwn(shared / "aster-own.tsv", head);
        folder.read(shared);
        expect("sync-own-unchanged", folder.changed() ? "y" : "n", "n");
        aster::SyncFolder::write(shared / "aster-other.tsv", head + "cleared\t5\n");
        folder.read(shared);
        expect("sync-other-changed", folder.changed() ? "y" : "n", "y");
        folder.read(shared);
        expect("sync-other-read", folder.changed() ? "y" : "n", "n");
        // (The same size, the same moment.)
        aster::SyncFolder::write(shared / "aster-other.tsv", head + "cleared\t6\n");
        folder.read(shared);
        expect("sync-other-again", folder.changed() ? "y" : "n", "y");
        // The dictionary too.
        Device d(dir, "quiet-device");
        aster::addUserWords(d.words(), word("あ", "A"));
        d.sync.update(d.history, d.words(), SyncData(), 1);
        expect("sync-dictionary-same", d.sync.dictionaryChanged(d.words()) ? "y" : "n", "n");
        aster::addUserWords(d.words(), word("い", "B"));
        expect("sync-dictionary-changed", d.sync.dictionaryChanged(d.words()) ? "y" : "n", "y");
        d.sync.update(d.history, d.words(), SyncData(), 2, false);
        expect("sync-words-kept", d.sync.contents(d.history).find("word\tあ\tA") != std::string::npos ? "y" : "n",
               "y");
    }
    {
        // The candidates not to show.
        const fs::path root = dir / "blocking";
        fs::create_directories(root / "shared");
        Device a(root, "a"), b(root, "b");
        auto use = [](Device &d) { d.sync.setBlockedPath(aster::toU8Path(d.dir / "blocked.tsv")); };
        auto list = [](const Device &d) {
            aster::BlockList blocked;
            blocked.setPath(aster::toU8Path(d.dir / "blocked.tsv"));
            return blocked;
        };
        auto shown = [&](const Device &d) {
            aster::BlockList blocked = list(d);
            blocked.refresh();
            std::string out;
            for (const auto &[reading, text] : blocked.entries()) out += reading + "/" + text + ";";
            return out;
        };
        use(a);
        use(b);
        list(a).add("はし", "🥢");
        list(b).add("", "💩");
        a.run(100);
        b.run(101);
        a.run(102);
        expect("sync-blocked", shown(a) + " " + shown(b), "/💩;はし/🥢; /💩;はし/🥢;");
        expect("sync-blocked-settled",
               (a.run(103), b.run(104), a.sync.contents(a.history) == b.sync.contents(b.history)) ? "y" : "n", "y");
        // Shown again on one, then blocked again on the other.
        list(b).remove("はし", "🥢");
        expect("sync-blocked-changed", b.sync.blockedChanged() ? "y" : "n", "y");
        b.run(110);
        a.run(111);
        expect("sync-unblocked", shown(a) + " " + shown(b), "/💩; /💩;");
        list(a).add("はし", "🥢");
        a.run(105); // (its clock is behind)
        b.run(112);
        a.run(113);
        expect("sync-blocked-again", shown(a) + " " + shown(b), "/💩;はし/🥢; /💩;はし/🥢;");
        // A file that is gone is no change of the user's, an empty one is.
        fs::remove(a.dir / "blocked.tsv");
        a.run(120);
        b.run(121);
        expect("sync-blocked-file-gone", shown(a) + " " + shown(b),
               "/💩;はし/🥢; /💩;はし/🥢;");
        std::ofstream(a.dir / "blocked.tsv", std::ios::trunc).close();
        a.run(130);
        b.run(131);
        expect("sync-blocked-emptied", shown(a) + shown(b), "");
        // The order of merging does not matter.
        const auto one = SyncData::parse("# aster-sync 1\nblocked\tあ\tA\t5\nunblocked\t\tB\t7\n");
        const auto two = SyncData::parse("# aster-sync 1\nunblocked\tあ\tA\t5\nblocked\t\tB\t8\n");
        SyncData x = *one, y = *two;
        x.merge(*two);
        y.merge(*one);
        expect("sync-blocked-order", x.format() == y.format() ? x.format() : "differs",
               "# aster-sync 1\nblocked\t\tB\t8\nunblocked\tあ\tA\t5\n");
    }
    // Files that are broken, or not meant for this.
    expect("sync-parse-other", SyncData::parse("はし\t橋\n") ? "y" : "n", "n");
    expect("sync-parse-encoding", SyncData::parse("# aster-sync 1\nlearned\t\x82\t") ? "y" : "n",
           "n");
    const auto parsed = SyncData::parse("# aster-sync 1\nlearned\tあ\t亜\t5\t-3\nfuture\t1\n"
                                        "learned\t\t亜\t5\t1\nword\tあ\tA\t1\t抑制単語\t\n"
                                        "word\tア\tA\t1\t名詞\t\nlearned\tい\t位\t5");
    expect("sync-parse", std::to_string(parsed->learned.size()) + std::to_string(parsed->words.size()),
           "10");

    // The whole, with its thread.
    {
        fs::remove_all(dir);
        fs::create_directories(dir / "shared");
        std::atomic<int> errors = 0;
        auto make = [&](const std::string &name) {
            auto backend = std::make_unique<aster::LocalBackend>(
                [](aster::ConversionResult) {}, [&](const std::string &) { ++errors; });
            backend->setUserDictionaryPath(aster::toU8Path(dir / name / "user-dictionary.tsv"));
            backend->setHistoryPath(aster::toU8Path(dir / name / "history.tsv"));
            backend->setSyncFolder(aster::toU8Path(dir / "shared"), std::chrono::milliseconds(20));
            return backend;
        };
        auto waitFor = [&](const std::string &name, const std::string &text, bool there) {
            for (int i = 0; i < 250; ++i) {
                UserHistory h;
                h.load(aster::toU8Path(dir / name / "history.tsv"));
                if ((h.readingOf(text) != "") == there) return "y";
                std::this_thread::sleep_for(std::chrono::milliseconds(20));
            }
            return "n";
        };
        auto a = make("a"), b = make("b");
        a->record("はし", "橋");
        expect("sync-backend", waitFor("b", "橋", true), "y");
        b->forget("はし", "橋");
        expect("sync-backend-forget", waitFor("a", "橋", false), "y");
        b->record("はし", "箸");
        expect("sync-backend-again", waitFor("a", "箸", true), "y");
        a->clearHistory();
        expect("sync-backend-clear", waitFor("b", "箸", false), "y");
        expect("sync-backend-errors", std::to_string(errors), "0");
        // A folder that is not there is told about once, and not made.
        a->setSyncFolder(aster::toU8Path(dir / "none"), std::chrono::milliseconds(20));
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
        a.reset();
        expect("sync-no-folder", std::to_string(errors) + (fs::exists(dir / "none") ? "y" : "n"),
               "1n");
    }
    fs::remove_all(dir);
}

// Thumb-shift input: which thumb key a key goes with.
static void thumbShiftTests() {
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
static void appSettingTests() {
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

// Slips of the fingers.
static void typoTests() {
    auto fixes = [](const char *typed, const char32_t *meant) {
        for (const auto &fix : aster::typoFixes(typed)) {
            if (fix.reading == meant) return std::to_string(static_cast<int>(fix.kind));
        }
        return std::string("-");
    };
    expect("typo-swap", fixes("arigatuo", U"ありがとう"), "0");
    expect("typo-neighbor", fixes("arigstou", U"ありがとう"), "1");
    expect("typo-extra", fixes("arigaatou", U"ありがとう"), "2");
    expect("typo-missing", fixes("arigtou", U"ありがとう"), "3");
    expect("typo-two", fixes("argiatuo", U"ありがとう"), "-");
    expect("typo-itself", fixes("arigatou", U"ありがとう"), "-");
    expect("typo-short", std::to_string(aster::typoFixes("aki").size()), "0");
    expect("typo-symbols", std::to_string(aster::typoFixes("12*3=abc").size()), "0");

    using S = aster::Key::Sym;
    using K = aster::RequestKind;
    using aster::Key;
    FakeBackend backend;
    FakeHost host;
    aster::SessionConfig config;
    config.enablePrediction = false;
    aster::Session session(backend, host, config);
    auto convert = [&](const char *keys, std::vector<std::string> learned = {}) {
        for (const char *c = keys; *c; ++c) session.processKey(Key::character(*c));
        session.processKey(Key::special(S::Space));
        auto result = resultFor(backend.submitted.back(), {"有賀津尾", "蟻が津尾"}, std::move(learned));
        session.onResult(result);
    };
    auto answer = [&](K kind) {
        auto result = resultFor(backend.submitted.back(), {"ありがとう"});
        result.kind = kind;
        result.kana = U"ありがとう";
        session.onResult(result);
    };
    auto escape = [&] {
        session.processKey(Key::special(S::Escape));
        session.processKey(Key::special(S::Escape));
    };
    convert("arigatuo");
    expect("typo-request", backend.submitted.back().kind == K::Correction
                               ? aster::toU8(backend.submitted.back().kana) : "-", "arigatuo");
    answer(K::Correction);
    expect("typo-second", host.view.candidates[1].text + " " + host.view.candidates[1].comment,
           "ありがとう もしかして: ありがとう");
    expect("typo-first", host.view.preeditText(), "有賀津尾");
    session.processKey(Key::special(S::Space));
    session.processKey(Key::special(S::Return));
    expect("typo-commit", host.committed, "ありがとう");
    expect("typo-learned", backend.recorded.back().first, "ありがとう");
    {
        // Added right after the commit, and chosen again after taking the
        // commit back: by what was meant, not by the slip.
        convert("arigatuo");
        auto result = resultFor(backend.submitted.back(), {"有難う"});
        result.kind = K::Correction;
        result.kana = U"ありがとう";
        session.onResult(result);
        session.processKey(Key::special(S::Space));
        session.processKey(Key::special(S::Return));
        Key add = Key::character('d', true);
        add.ctrl = true;
        session.processKey(add);
        expect("typo-add-word", backend.added.empty() ? "-"
                                                      : backend.added.back().first + "=" +
                                                            backend.added.back().second,
               "ありがとう=有難う");
        backend.recorded.clear();
        host.tells = true;
        Key undo = Key::special(S::BackSpace);
        undo.ctrl = true;
        session.processKey(undo);
        session.processKey(Key::special(S::Return));
        expect("typo-undo-learned", backend.recorded.empty() ? "-" : backend.recorded.back().first,
               "ありがとう");
        host.tells = false;
    }
    {
        // The correction is of that conversion only: what is chosen after
        // going back to typing is learned by what was typed.
        aster::SessionConfig typing;
        FakeBackend other;
        FakeHost app;
        aster::Session again(other, app, typing);
        typeKeys(again, "arigatuo");
        again.processKey(Key::special(S::Space));
        auto result = resultFor(other.submitted.back(), {"有賀津尾"});
        again.onResult(result);
        result = resultFor(other.submitted.back(), {"有難う"});
        result.kind = K::Correction;
        result.kana = U"ありがとう";
        again.onResult(result);
        again.processKey(Key::special(S::Escape));
        result = resultFor(other.submitted.back(), {"有難う"});
        again.onResult(result);
        again.selectCandidate(0);
        expect("typo-forgotten", app.committed + " " +
                                     (other.recorded.empty() ? "-" : other.recorded.back().first),
               "有難う ありがつお");
    }
    {
        // Blocked: for what is typed (chosen from the list), or for the reading
        // that may be meant.
        for (const char *reading : {"ありがつお", "ありがとう", "ほか"}) {
            FakeBackend other;
            FakeHost app;
            const auto path = std::filesystem::temp_directory_path() / "aster-test-blocked-typo.tsv";
            std::filesystem::remove(path);
            app.blocked.setPath(path.string());
            aster::Session again(other, app, config);
            auto correct = [&] {
                typeKeys(again, "arigatuo");
                again.processKey(Key::special(S::Space));
                auto result = resultFor(other.submitted.back(), {"有賀津尾", "蟻が津尾"});
                again.onResult(result);
                result = resultFor(other.submitted.back(), {"有難う"});
                result.kind = K::Correction;
                result.kana = U"ありがとう";
                again.onResult(result);
                const std::string shown = app.view.candidates[1].text;
                return shown;
            };
            expect("typo-block-before", correct(), "有難う");
            if (reading == std::string("ありがつお")) {
                again.processKey(Key::special(S::Space));
                Key block = Key::special(S::Delete, true);
                block.ctrl = true;
                again.processKey(block);
            } else {
                app.blocked.add(reading, "有難う");
            }
            again.processKey(Key::special(S::Escape));
            again.processKey(Key::special(S::Escape));
            expect(std::string("typo-blocked-") + reading, correct(),
                   reading == std::string("ほか") ? "有難う" : "蟻が津尾");
            std::filesystem::remove(path);
        }
    }
    // Too late to go second: the user is choosing already.
    convert("arigatuo");
    session.processKey(Key::special(S::Space));
    answer(K::Correction);
    expect("typo-late", host.view.candidates[1].text + "," + host.view.candidates.back().text,
           "蟻が津尾,ありがとう");
    escape();
    // A server before 0.12.0 converts the letters.
    convert("arigatuo");
    const size_t before = host.view.candidates.size();
    answer(K::Conversion);
    expect("typo-old-server", std::to_string(host.view.candidates.size() - before), "0");
    escape();
    convert("arigatuo", {"有賀津尾"});
    expect("typo-not-learned", backend.submitted.back().kind == K::Conversion ? "y" : "n", "y");
    escape();
    config.correctTypos = false;
    convert("arigatuo");
    expect("typo-off", backend.submitted.back().kind == K::Conversion ? "y" : "n", "y");
}

// Days told by their distance or week, units, phrases with the date in them
// and meanings next to the candidates.
static void phraseTests() {
    FakeHost host;
    auto first = [](const std::vector<aster::Computed> &list) {
        return list.empty() ? std::string("-") : list[0].text + " " + list[0].comment;
    };
    auto day = [&](const char32_t *reading, std::optional<std::tm> at = {}) {
        return first(aster::relativeDateCandidates(reading, at.value_or(host.now())));
    };
    expect("day-after", day(U"3にちご"), "2026/12/19 3日後");
    expect("day-kana", day(U"みっかまえ"), "2026/12/13 3日前");
    expect("day-week", day(U"にしゅうかんご"), "2026/12/30 2週間後");
    expect("day-month", day(U"いっかげつご"), "2027/01/16 1か月後");
    expect("day-year", day(U"10ねんまえ"), "2016/12/16 10年前");
    expect("day-next-week", day(U"らいしゅうのげつようび"), "2026/12/21 来週の月曜日");
    expect("day-next-sunday", day(U"らいしゅうのにちよう"), "2026/12/27 来週の日曜日");
    expect("day-this-sunday", day(U"こんしゅうのにちようび"), "2026/12/20 今週の日曜日");
    expect("day-last-week", day(U"せんしゅうのすいようび"), "2026/12/09 先週の水曜日");
    expect("day-month-end", day(U"らいげつまつ"), "2027/01/31 来月末");
    expect("day-not", day(U"らいしゅう") + day(U"みっか") + day(U"にちようび") + day(U"ご"), "----");
    std::tm leap{};
    leap.tm_year = 124, leap.tm_mon = 1, leap.tm_mday = 29;
    expect("day-leap-year", day(U"1ねんご", leap), "2025/02/28 1年後");
    leap.tm_mon = 0, leap.tm_mday = 31;
    expect("day-leap-month", day(U"1かげつご", leap), "2024/02/29 1か月後");
    leap.tm_mon = 11, leap.tm_mday = 29; // a Sunday
    expect("day-sunday-week", day(U"こんしゅうのげつようび", leap), "2024/12/23 今週の月曜日");
    expect("year-era", day(U"2026ねん") + "," + day(U"2019ねん") + "," + day(U"1989ねん"),
           "令和8年 2026年,令和元年 2019年,平成元年 1989年");
    expect("year-western", day(U"れいわ8ねん") + "," + day(U"しょうわがんねん") + "," +
                               day(U"へいせい40ねん"),
           "2026年 令和8年,1926年 昭和元年,-");

    // Working days: not weekends and holidays, nor December 29 to January 3.
    auto on = [](int y, int m, int d) {
        std::tm t{};
        t.tm_year = y - 1900, t.tm_mon = m - 1, t.tm_mday = d;
        return t;
    };
    expect("working-day", day(U"3えいぎょうびご", on(2026, 12, 22)), "2026/12/25 3営業日後");
    expect("working-day-kana", day(U"さんえいぎょうびまえ", on(2026, 12, 22)), "2026/12/17 3営業日前");
    expect("working-day-wide", day(U"１０えいぎょうびまえ", on(2026, 11, 30)), "2026/11/13 10営業日前");
    expect("working-day-five", day(U"ごえいぎょうびご", on(2026, 9, 18)), "2026/09/30 5営業日後");
    expect("working-day-next", day(U"よくえいぎょうび", on(2026, 5, 1)), "2026/05/07 翌営業日");
    expect("working-day-weekend", day(U"1えいぎょうびご", on(2026, 12, 19)), "2026/12/21 1営業日後");
    expect("working-day-before", day(U"ぜんえいぎょうび", on(2026, 9, 24)), "2026/09/18 前営業日");
    expect("working-day-new-year", day(U"よくえいぎょうび", on(2026, 12, 28)),
           "2027/01/04 翌営業日（12/29〜1/3 も除く）");
    expect("working-day-new-year-before", day(U"1えいぎょうびまえ", on(2027, 1, 4)),
           "2026/12/28 1営業日前（12/29〜1/3 も除く）");
    // (January 2 of 2023 was a holiday too, and the 3rd is left out.)
    expect("working-day-2023", day(U"よくえいぎょうび", on(2022, 12, 28)),
           "2023/01/04 翌営業日（12/29〜1/3 も除く）");
    expect("working-day-not", day(U"えいぎょうびご") + day(U"3えいぎょうび") + day(U"0えいぎょうびご") +
                                  day(U"99999えいぎょうびご") + day(U"3えいぎょうびまえに"),
           "-----");
    expect("day-holiday", day(U"いっしゅうかんご", on(2026, 11, 16)), "2026/11/23 1週間後（勤労感謝の日）");

    auto units = [](const char *text) {
        std::string out;
        for (const auto &c : aster::unitCandidates(text)) out += c.text + " ";
        return out;
    };
    expect("unit-km", units("5km"), "5000m 3.107mi ");
    expect("unit-point", units("2.5kg"), "2500g 5.512lb ");
    expect("unit-temperature", units("100F") + units("36.5c"), "37.78℃ 97.7°F ");
    expect("unit-data", units("2GB"), "2000MB 2048MB ");
    expect("unit-tsubo", units("30つぼ"), "99.17㎡ ");
    expect("unit-none", units("km") + units("5") + units("5x") + units("5.km"), "");

    expect("relative-huge",
           std::to_string(aster::relativeDateCandidates(U"65000ねんご", host.now()).size() +
                          aster::relativeDateCandidates(U"99999かげつまえ", host.now()).size()), "0");
    expect("template", aster::expandTemplate("日報 {date:年}（{weekday}）{br}{x}", host.now()).value_or("-"),
           "日報 2026年12月16日（水）\n{x}");
    expect("template-none", aster::expandTemplate("{^o^}", host.now()).value_or("-"), "-");

    using S = aster::Key::Sym;
    using aster::Key;
    FakeBackend backend;
    aster::SessionConfig config;
    config.enablePrediction = false;
    aster::Session session(backend, host, config);
    auto convert = [&](const char *keys, std::vector<std::string> candidates,
                       std::vector<std::string> learned = {}) {
        for (const char *c = keys; *c; ++c) session.processKey(Key::character(*c));
        session.processKey(Key::special(S::Space));
        auto result = resultFor(backend.submitted.back(), std::move(candidates), std::move(learned));
        session.onResult(result);
    };
    convert("nippou", {"{date} 日報{br}以上", "日報"});
    expect("template-shown", host.view.preeditText() + " " + host.view.candidates[0].comment,
           "2026/12/16 日報⏎以上 定型文");
    expect("template-cursor", std::to_string(host.view.cursor),
           std::to_string(host.view.preeditText().size()));
    session.processKey(Key::special(S::Return));
    expect("template-commit", host.committed, "2026/12/16 日報\n以上");
    expect("template-learned", backend.recorded.back().second, "{date} 日報{br}以上");
    {
        Key add = Key::character('d', true);
        add.ctrl = true;
        session.processKey(add);
        expect("template-add-word", backend.added.empty() ? "-" : backend.added.back().second,
               "{date} 日報{br}以上");
        Key undo = Key::special(S::BackSpace);
        undo.ctrl = true;
        host.tells = host.tellsSigns = true;
        session.processKey(undo);
        expect("template-undo", host.committed + host.view.preeditText(), "2026/12/16 日報⏎以上");
        host.tells = host.tellsSigns = false;
        session.processKey(Key::special(S::Return));
    }
    host.committed.clear();
    convert("nippou", {"日報"}, {"{date} 日報{br}以上"});
    expect("template-recalled", host.view.preeditText(), "2026/12/16 日報⏎以上");
    session.processKey(Key::special(S::Escape));
    session.processKey(Key::special(S::Escape));
    // No old form of a phrase: it would be learned with the date of today.
    host.extras["学"] = {{aster::Extra::Kind::Variant, "學", "旧字体"}};
    convert("gakkou", {"{date} 学校"});
    expect("template-old-form", candidateTexts(host.view).find("學") == std::string::npos ? "n" : "y",
           "n");
    session.processKey(Key::special(S::Escape));
    session.processKey(Key::special(S::Escape));

    // The unit as typed: romaji makes 5み of 5mi.
    convert("5mi", {"5み"});
    expect("unit-typed", host.view.candidates[1].text, "8.047km");
    session.processKey(Key::special(S::Escape));
    session.processKey(Key::special(S::Escape));

    host.meanings = {{"意思", "何かをしようとする考え"}, {"意志", "物事を成し遂げようとする積極的な心の働き"}};
    convert("isi", {"意思", "石", "意志"});
    expect("meaning-list", host.view.candidates[0].comment + "," + host.view.candidates[1].comment +
                               "," + host.view.candidates[2].comment,
           "何かをしようとする考え,,物事を成し遂げようとする積極的…");
    session.processKey(Key::special(S::Escape));
    session.processKey(Key::special(S::Escape));
    convert("isi", {"意思", "石"});
    expect("meaning-list-one", host.view.candidates[0].comment, "");
}

// What was chosen after some text comes first after that text only.
static void historyContextTests() {
    auto show = [](const std::vector<aster::UserHistory::Found> &found) {
        std::string out;
        for (const auto &f : found) out += f.text + (f.fits ? "+" : "-");
        return out;
    };
    aster::UserHistory h;
    h.record("はし", "橋", "川にかかる", 100);
    expect("context-other", show(h.find("はし", "ご飯を")), "橋-");
    expect("context-same", show(h.find("はし", "海にかかる")), "橋+");
    expect("context-none", show(h.find("はし", "")), "橋+");
    expect("context-sentence", show(h.find("はし", "食べた。")), "橋+");
    h.record("はし", "橋", "長い", 101);
    expect("context-always", show(h.find("はし", "ご飯を")), "橋+");
    h.record("はし", "箸", "ご飯を", 102);
    expect("context-two", show(h.find("はし", "昨日ご飯を")), "箸+橋-");
    expect("context-two-back", show(h.find("はし", "川にかかる")), "橋+箸-");
    expect("context-two-neither", show(h.find("はし", "端の")), "箸-橋-");
    expect("context-predict", h.predict("は", 1, "川にかかる").front(), "橋");
    expect("context-kept", aster::UserHistory::contextOf("昨日は雨。あいうえおかきくけこさ"),
           "いうえおかきくけこさ");

    const std::string path =
        (std::filesystem::temp_directory_path() / "aster-context-test.tsv").string();
    h.save(path);
    aster::UserHistory loaded;
    loaded.load(path);
    expect("context-loaded", show(loaded.find("はし", "川にかかる")), "橋+箸-");
    std::ofstream(path, std::ios::binary) << "はし\t橋\r\nいぬ\t犬\n"; // before 0.12.0
    loaded.load(path);
    expect("context-old-file", show(loaded.find("はし", "ご飯を")) + show(loaded.find("いぬ", "")),
           "橋+犬+");
    std::filesystem::remove(path);

    // The backend gives them to the session in a way older ones understand.
    using S = aster::Key::Sym;
    using aster::Key;
    FakeBackend backend;
    FakeHost host;
    aster::SessionConfig config;
    config.enablePrediction = false;
    aster::Session session(backend, host, config);
    for (char c : std::string("hasi")) session.processKey(Key::character(c));
    session.processKey(Key::special(S::Space));
    auto result = resultFor(backend.submitted.back(), {"箸", "橋", "端", "橋"}, {"橋"});
    session.onResult(result);
    auto first = [&] {
        std::string out;
        for (size_t i = 0; i < 3; ++i) out += host.view.candidates[i].text;
        return out;
    };
    expect("context-session", first(), "箸橋端");
    session.processKey(Key::special(S::Space));
    Key ctrlDelete = Key::special(S::Delete);
    ctrlDelete.ctrl = true;
    session.processKey(ctrlDelete);
    expect("context-session-forget",
           backend.forgotten.size() == 1 ? backend.forgotten[0].second + first() : "", "橋箸橋端");
}

// Forgetting what was learned, and not learning for a while.
void learningTests() {
    using aster::Key;
    using S = aster::Key::Sym;
    Key ctrlDelete = Key::special(S::Delete);
    ctrlDelete.ctrl = true;
    aster::SessionConfig config;
    config.enablePrediction = false;
    {
        FakeBackend backend;
        FakeHost host;
        aster::Session session(backend, host, config);
        typeKeys(session, "kisha");
        session.processKey(Key::special(S::Space));
        auto result = resultFor(backend.submitted.back(), {"記者", "汽車", "貴社"},
                                {"貴社", "帰社"});
        session.onResult(result);
        expect("forget-before", candidateTexts(host.view).substr(0, 28), "貴社,帰社,記者,汽車,");
        session.processKey(ctrlDelete);
        // Back where the model has it.
        expect("forget-after", candidateTexts(host.view).substr(0, 28), "帰社,記者,汽車,貴社,");
        expect("forget-backend", backend.forgotten.size() == 1 ? backend.forgotten[0].first + "/" +
                                                                     backend.forgotten[0].second
                                                               : "",
               "きしゃ/貴社");
        expect("forget-notice",
               host.view.aux.find("学習を削除しました") != std::string::npos ? "y" : "n", "y");
        session.processKey(Key::special(S::Space)); // 記者: not learned
        expect("forget-notice-once",
               host.view.aux.find("学習を削除しました") == std::string::npos ? "y" : "n", "y");
        session.processKey(ctrlDelete);
        expect("forget-not-learned", std::to_string(backend.forgotten.size()) +
                                         host.view.preeditText(),
               "1記者");
        session.processKey(Key::special(S::Up));
        session.processKey(ctrlDelete); // 帰社: only learned, so it goes
        expect("forget-gone", candidateTexts(host.view).substr(0, 21), "記者,汽車,貴社,");
    }
    {
        // Among predictions.
        aster::SessionConfig predicting;
        FakeBackend backend;
        FakeHost host;
        aster::Session session(backend, host, predicting);
        typeKeys(session, "ohayo");
        auto result = resultFor(backend.submitted.back(), {"おはよう"}, {"お早うさん"});
        session.onResult(result);
        session.processKey(Key::special(S::Tab));
        session.processKey(ctrlDelete);
        expect("forget-prediction", candidateTexts(host.view), "おはよう,おはよ,");
        expect("forget-prediction-backend",
               backend.forgotten.empty() ? "" : backend.forgotten[0].first, "おはよ");
    }
    {
        // Paused: nothing is learned or asked of what was learned.
        aster::SessionConfig keyed = config;
        keyed.keymap.set(aster::KeyAction::PauseLearning, aster::parseKeyBindings("Control+q"));
        FakeBackend backend;
        FakeHost host;
        aster::Session session(backend, host, keyed);
        Key ctrlQ = Key::character('q');
        ctrlQ.ctrl = true;
        Key ctrlW = Key::character('w');
        ctrlW.ctrl = true;
        expect("pause-wants", std::string(session.wantsKey(ctrlQ) ? "y" : "n") +
                                  (session.wantsKey(ctrlW) ? "y" : "n"),
               "yn");
        expect("pause-key", session.processKey(ctrlQ) && host.paused ? "y" : "n", "y");
        typeKeys(session, "kisha");
        expect("pause-shown", host.view.aux, "学習停止中");
        session.processKey(Key::special(S::Space));
        expect("pause-history", backend.submitted.back().useHistory ? "y" : "n", "n");
        auto result = resultFor(backend.submitted.back(), {"記者"});
        session.onResult(result);
        session.processKey(Key::special(S::Return));
        expect("pause-committed", host.committed, "記者");
        expect("pause-not-recorded", std::to_string(backend.recorded.size()), "0");
        session.processKey(ctrlQ);
        typeKeys(session, "kisha");
        expect("pause-over", host.view.aux, "");
        session.processKey(Key::special(S::Space));
        result = resultFor(backend.submitted.back(), {"記者"});
        session.onResult(result);
        session.processKey(Key::special(S::Return));
        expect("pause-recorded", std::to_string(backend.recorded.size()), "1");
    }
}

// Words to learn in texts of the user's.
void textWordTests() {
    namespace fs = std::filesystem;
    // What one program tells the other.
    {
        const aster::TextWord word{"さいとう", "齋藤", "斎藤", "齋藤さんに", 12, 5};
        const std::string all = aster::TextWordsReport::progressLine(120) +
                                aster::TextWordsReport::wordLine(word) + "word\tあ\tい\n\nnew\tkind\n" +
                                aster::TextWordsReport::unreadableLine("/a\tb\nc.txt") +
                                aster::TextWordsReport::endLine(34);
        for (const size_t step : {size_t{1}, size_t{7}, all.size()}) {
            aster::TextWordsReport report;
            for (size_t at = 0; at < all.size(); at += step) {
                report.read(std::string_view(all).substr(at, step));
                if (at + step < all.size() && report.clauses) {
                    report.clauses = 0; // (too early)
                }
            }
            expect("text-report", report.words == std::vector{word} && report.progress == 120 &&
                                          report.unreadable == std::vector<std::string>{"/a b c.txt"} &&
                                          report.clauses == 34u
                                      ? "y"
                                      : "n",
                   "y");
        }
    }
    {
        auto decoded = [](const std::string &bytes) { return aster::decodeText(bytes).value_or("-"); };
        expect("decode-utf8", decoded("\xEF\xBB\xBF" "日本") + decoded("") + decoded("a"), "日本a");
        expect("decode-sjis", decoded("\x93\xFA\x96\x7B"), "-");
        expect("decode-utf16", decoded(std::string("\xFF\xFE\xE5\x65\x42\xD8\xB7\xDF\x0A\x00", 10)) +
                                   decoded(std::string("\xFE\xFF\x65\xE5", 4)),
               "日𠮷\n日");
    }

    const fs::path dir = fs::temp_directory_path() / "aster-test-texts";
    fs::remove_all(dir);
    fs::create_directories(dir);
    const std::string pos = "0 BOS/EOS,*,*,*,*,*,*\n1 名詞,一般,*,*,*,*,*\n2 助詞,格助詞,一般,*,*,*,*\n"
                            "3 名詞,固有名詞,人名,姓,*,*,*\n4 名詞,サ変接続,*,*,*,*,*\n"
                            "5 名詞,接尾,人名,*,*,*,*\n6 動詞,自立,*,*,五段・ラ行,基本形,*\n"
                            "7 動詞,自立,*,*,五段・ラ行,連用タ接続,*\n8 助動詞,*,*,*,特殊・タ,基本形,た\n"
                            "9 記号,一般,*,*,*,*,*\n";
    std::string costs = "10\n";
    for (int i = 0; i < 100; ++i) costs += "100\n";
    std::ofstream(dir / "mozc-connection.txt", std::ios::binary) << costs;
    std::ofstream(dir / "mozc-pos.txt", std::ios::binary) << pos;
    std::ofstream(dir / "dictionary.tsv", std::ios::binary)
        << "いちば\t一場\t2900\t1\t1\nいちば\t市場\t3000\t1\t1\nかわふね\t川舩\t6000\t3\t3\n"
           "くち\t口\t3000\t1\t1\nこうえん\t公園\t3000\t1\t1\nこうえん\t講演\t3400\t4\t4\n"
           "さいとう\t斎藤\t3300\t3\t3\nさいとう\t齋藤\t3600\t3\t3\n"
           "さいとうさん\t斉藤さん\t3000\t3\t5\nさいとうさん\t齋藤さん\t3600\t3\t5\nさん\tさん\t500\t5\t5\n"
           "しじょう\t市場\t3100\t1\t1\nしりょう\t資料\t3000\t1\t1\n"
           "すべて\t全て\t3000\t1\t1\nすべて\tすべて\t3100\t1\t1\nた\tた\t100\t8\t8\n"
           "と\tと\t100\t2\t2\nに\tに\t100\t2\t2\nの\tの\t100\t2\t2\nは\tは\t100\t2\t2\n"
           "はし\t箸\t3000\t1\t1\nはし\t橋\t3400\t1\t1\n"
           "はなす\t話す\t3000\t6\t6\nはなす\t離す\t3400\t6\t6\n"
           "むすびつく\t結び付く\t3000\t6\t6\nむすびつく\t結びつく\t3200\t6\t6\n"
           "わかっ\tわかっ\t3000\t7\t7\nわかっ\t分かっ\t3200\t7\t7\nわかる\tわかる\t3000\t6\t6\n"
           "わかる\t分かる\t3200\t6\t6\n";
    { // (the files are in use until it ends)
        aster::Dictionary dictionary;
        aster::Connection connection;
        aster::KanjiReadings readings;
        dictionary.load(aster::toU8Path(dir / "dictionary.tsv"));
        connection.assign(costs, pos);
        readings.assign("いま\t今\t1\tkanji\t\nひ\t日\t1\tkanji\t\n");
        const aster::LatticeConverter lattice(dictionary, connection);
        aster::ConversionData data;
        data.dictionary = &dictionary;
        data.readings = &readings;
        data.lattice = &lattice;
        data.connection = &connection;

        // How sure the readings are.
        std::string sure;
        const auto read =
            aster::findWords(U"市場の講演、ん", {&dictionary, &connection, &readings, nullptr});
        for (const auto &word : *read) {
            sure += word.otherwise == std::numeric_limits<int>::max() ? "- "
                                                                      : std::to_string(word.otherwise) + " ";
        }
        expect("reading-otherwise", sure, "100 - - 0 0 ");

        aster::LearnedWords::Choices chosen;
        auto foundIn = [&](const std::vector<std::u32string> &texts, aster::Zenz *zenz = nullptr) {
            const auto found = aster::findTextWords(texts, zenz, data, chosen);
            std::string out = std::to_string(found.clauses);
            for (const auto &word : found.words) {
                out += " " + word.reading + "/" + word.text + "/" + word.instead + "/" +
                       std::to_string(word.count) + "/" + std::to_string(word.mended) + "/" + word.example;
            }
            return out;
        };
        for (const auto &[text, want] : {
                 // A name, once, without its title.
                 std::pair(U"齋藤さんの資料", "1 さいとう/齋藤/斉藤/1/1/齋藤さんの資料"),
                 std::pair(U"齋藤と斎藤", "1"),       // (written in two ways)
                 std::pair(U"川舩の資料", "1"),       // (comes out right)
                 // Another word: only if it is there twice.
                 std::pair(U"講演の資料", "1"),
                 std::pair(U"講演の資料、\nABC講演は1、2", "2 こうえん/講演/公園/2/2/講演の資料"),
                 std::pair(U"講演と講演に", "1 こうえん/講演/公園/2/1/講演と講演に"),
                 std::pair(U"講演と講演と公園と", "1"),
                 std::pair(U"すべてはすべての", "1"), // (in kana)
                 std::pair(U"市場の資料、市場に", "2"), // (しじょう?)
                 std::pair(U"齋藤口に", "1"), std::pair(U"口齋藤に", "1"), // (a longer name, perhaps)
                 std::pair(U"橋は、橋に", "2"),       // (one kanji)
                 std::pair(U"分かる、分かるとは", "2 わかる/分かる/わかる/2/1/分かる"),
                 std::pair(U"結びつくと、結びつくのは", "2 むすびつく/結びつく/結び付く/2/1/結びつくと"),
                 std::pair(U"分かった、分かったとは", "2"), // (a part of a verb)
                 std::pair(U"離す、離すと", "2"),     // (another verb)
                 std::pair(U"ABC, 123", "0"), std::pair(U"", "0")}) {
            expect("texts-words " + aster::toU8(text), foundIn({text}), want);
        }
        expect("texts-order", foundIn({U"齋藤の資料", U"講演は。講演に", U"講演の"}),
               "4 こうえん/講演/公園/3/2/講演は さいとう/齋藤/斎藤/1/1/齋藤の資料");
        chosen = {{"さいとうさん", "齋藤さん"}};
        expect("texts-known", foundIn({U"齋藤の資料"}), "1");
        chosen.clear();
        // Written as the user prefers to anyway, or not written as they say.
        aster::Notation notation;
        notation.load(ASTER_SOURCE_DIR "/data/notation.tsv");
        data.notation = &notation;
        std::string preferred;
        for (const char *form : {"分かる", "わかる", ""}) {
            notation.prefer(form);
            preferred += foundIn({U"分かる、分かるとは"}) == "2" ? "-" : "y";
        }
        expect("texts-notation", preferred, "--y");
        data.notation = nullptr;
        // It can be stopped, and works with nothing to look words up in.
        for (const int most : {0, 1, 2}) {
            int told = 0;
            const auto found = aster::findTextWords({U"講演は、講演に"}, nullptr, data, {},
                                                    [&](double) { return told++ < most; });
            expect("texts-stopped", (found.stopped ? "y" : "n") + std::to_string(found.words.size()), "y0");
        }
        expect("texts-no-data", std::to_string(aster::findTextWords({U"講演は、講演に"}, nullptr, {}, {}).clauses),
               "2");

        // The files.
        std::ofstream(dir / "a.txt", std::ios::binary) << "\xEF\xBB\xBF講演は、講演に";
        std::ofstream(dir / "b.txt", std::ios::binary) << "\x93\xFA\x96\x7B";
        std::vector<std::string> files;
        for (const char *name : {"a.txt", "b.txt", "none.txt"}) {
            files.push_back(aster::toU8Path(dir / name));
        }
        aster::TextWordsReport report;
        int lines = 0;
        std::set<std::string> different;
        const bool finished =
            aster::reportTextWords(files, nullptr, data, {}, [&](const std::string &line) {
                report.read(line);
                different.insert(line);
                return ++lines > 0;
            });
        expect("texts-files-lines", std::to_string(lines - static_cast<int>(different.size())), "0");
        expect("texts-files", std::to_string(finished) + std::to_string(report.words.size()) +
                                  std::to_string(report.unreadable.size()) +
                                  std::to_string(report.clauses.value_or(0)),
               "1122");
        expect("texts-files-named", report.unreadable == std::vector(files.begin() + 1, files.end()) ? "y" : "n",
               "y");
        std::string stopped;
        for (int most = 0; most < lines; ++most) { // (nobody reads them any more)
            int written = 0;
            stopped += aster::reportTextWords(files, nullptr, data, {},
                                              [&](const std::string &) { return written++ < most; })
                           ? "?"
                           : written == most + 1 ? "" : "!";
        }
        expect("texts-files-stopped", stopped, "");

        if (const char *path = std::getenv("ASTER_MODEL"); path && *path) {
            aster::ZenzOptions options;
            options.modelPath = path;
            aster::Zenz zenz;
            expect("texts-model", zenz.load(options) ? "y" : "n", "y");
            auto sum = [&](const char *reading, const char *text) {
                const auto scores = zenz.scoreCharacters(reading, {}, text);
                return std::pair(scores.size(), std::accumulate(scores.begin(), scores.end(), 0.0f));
            };
            const auto [size, right] = sum("にほんご", "日本語");
            const auto [otherSize, wrong] = sum("にほんご", "二本後");
            expect("score-characters", size == 3 && otherSize == 3 && right > -1.0f && wrong < right - 5.0f
                                           ? "y"
                                           : "n",
                   "y");
            // (A character of several tokens, and the probability of the whole.)
            const auto [rareSize, rare] = sum("よしのや", "𠮷野家");
            const float whole = zenz.score("よしのや", {}, {"𠮷野家"}).front();
            expect("score-characters-rare",
                   std::to_string(rareSize) + (std::abs(rare - whole) < 1.0f ? "y" : "n"), "3y");
            expect("score-characters-none",
                   std::to_string(sum("あ", "").first) +
                       std::to_string(zenz.scoreCharacters(std::string(3000, 'a'), {}, "あ").size()),
                   "00");
            // (The same when several are scored at once.)
            std::vector<std::vector<float>> each;
            const std::vector<std::string> texts = {"𠮷野家", "", "吉野屋"};
            const auto totals = zenz.score("よしのや", {}, texts, {}, &each);
            std::string together = std::to_string(each.size());
            for (const size_t i : {0, 2}) {
                const auto alone = zenz.scoreCharacters("よしのや", {}, texts[i]);
                bool same = i < each.size() && each[i].size() == alone.size() &&
                            std::accumulate(each[i].begin(), each[i].end(), 0.0f) >= totals[i];
                for (size_t c = 0; same && c < alone.size(); ++c) {
                    same = std::abs(each[i][c] - alone[c]) < 0.2f;
                }
                together += same ? "y" : "n";
            }
            expect("score-characters-together", together, "3yy");
            const std::string found = foundIn({U"齋藤さんの資料", U"資料は公園に"}, &zenz);
            expect("texts-words-model",
                   found.starts_with("2 さいとう/齋藤/") && found.ends_with("/1/1/齋藤さんの資料") ? "y" : found,
                   "y");
            // After it in the same line, the model takes the word from there: only
            // the first one of a line tells what comes out.
            expect("texts-words-lines", foundIn({U"齋藤の資料。齋藤さんに。齋藤は\n齋藤と"}, &zenz),
                   "4 さいとう/齋藤/斎藤/4/2/齋藤の資料");
            // (No word of the dictionary: only the model can tell that it fits.)
            const std::string unknown = foundIn({U"フィグマの、フィグマに"}, &zenz);
            expect("texts-words-katakana", unknown.starts_with("2 ふぃぐま/フィグマ/") ? "y" : unknown, "y");
        }
    }
    std::error_code ec;
    fs::remove_all(dir, ec);
}

// The words in what was chosen, in other sentences.
void learnedWordTests() {
    namespace fs = std::filesystem;
    using aster::LearnedWords;
    const fs::path dir = fs::temp_directory_path() / "aster-test-learned";
    fs::remove_all(dir);
    fs::create_directories(dir);
    // 0 BOS, 1 noun, 2 particle, 3 surname, 4 sahen, 5 suffix, 6 verb, 7 symbol
    const std::string pos = "0 BOS/EOS,*,*,*,*,*,*\n1 名詞,一般,*,*,*,*,*\n"
                            "2 助詞,格助詞,一般,*,*,*,*\n3 名詞,固有名詞,人名,姓,*,*,*\n"
                            "4 名詞,サ変接続,*,*,*,*,*\n5 名詞,接尾,人名,*,*,*,*\n"
                            "6 動詞,自立,*,*,サ変・スル,基本形,*\n7 記号,一般,*,*,*,*,*\n";
    std::string costs = "8\n";
    for (int i = 0; i < 64; ++i) costs += "100\n";
    std::vector<std::string> rows = {
        "さいとう\t斎藤\t3300\t3\t3", "さいとう\t齋藤\t3600\t3\t3",
        "さいとう\t再登\t7500\t4\t4", // (too rare to matter)
        "さいとうさん\t斉藤さん\t3000\t3\t5", "さいとうさん\t齋藤さん\t3600\t3\t5",
        "しどう\t指導\t3400\t4\t4", "しどう\t志道\t5000\t3\t3",
        "こうえん\t公園\t3000\t1\t1", "こうえん\t講演\t3400\t4\t4",
        "はし\t橋\t3000\t1\t1", "はし\t箸\t3400\t1\t1", "すべて\t全て\t3000\t1\t1",
        "すべて\tすべて\t3100\t1\t1", "しりょう\t資料\t3000\t1\t1", "さん\tさん\t500\t5\t5",
        "れんらく\t連絡\t3000\t4\t4", "する\tする\t500\t6\t6", "に\tに\t100\t2\t2",
        "の\tの\t100\t2\t2", "は\tは\t100\t2\t2", "きょ\t居\t6000\t1\t1",
        "けっか\t結果\t3000\t1\t1", "ひょう\t表\t3000\t1\t1", "ひょう\t票\t3200\t1\t1",
        "けい\t計\t3000\t1\t1", "けい\t渓\t5000\t3\t3",
        "さいたま\t埼玉\t3500\t3\t3", "みき\t美樹\t4000\t3\t3", "かわふね\t川舩\t6000\t3\t3", "ください\tください\t2900\t6\t6", "ください\t下さい\t3000\t6\t6"};
    std::sort(rows.begin(), rows.end(), [](const std::string &a, const std::string &b) {
        const auto reading = [](const std::string &row) { return row.substr(0, row.find('\t')); };
        const auto cost = [](const std::string &row) {
            const size_t at = row.find('\t', row.find('\t') + 1) + 1;
            return std::stoi(row.substr(at));
        };
        return std::pair(reading(a), cost(a)) < std::pair(reading(b), cost(b));
    });
    {
        std::ofstream out(dir / "dictionary.tsv", std::ios::binary);
        for (const auto &row : rows) out << row << '\n';
        std::ofstream(dir / "mozc-connection.txt", std::ios::binary) << costs;
        std::ofstream(dir / "mozc-pos.txt", std::ios::binary) << pos;
    }
    const std::string kanji = "いま\t今\t1\tkanji\t\nひ\t日\t1\tkanji\t\nけつ\t結\t1\tkanji\t\n"
                              "か\t果\t1\tkanji\t\nひょう\t票\t1\tkanji\t\n";
    std::ofstream(dir / "extras.tsv", std::ios::binary) << kanji;
    { // (the files are in use until it ends)
        aster::Dictionary dictionary;
        aster::Connection connection;
        aster::KanjiReadings readings;
        dictionary.load(aster::toU8Path(dir / "dictionary.tsv"));
        connection.assign(costs, pos);
        readings.assign(kanji);
        const aster::LatticeConverter lattice(dictionary, connection);
        aster::UserDictionary user;
        user.assign("さいとう\t西藤\t姓\n");
        const aster::SegmentData data{&dictionary, &connection, &lattice, nullptr};
        const aster::SegmentData withUser{&dictionary, &connection, &lattice, &user};
        for (const auto &[reading, text, want] : {
                 std::tuple("さいとうさんに", "齋藤さんに", "さいとう 齋藤 7"),
                 std::tuple("さいとう", "齋藤", "さいとう 齋藤 7"),
                 std::tuple("しどうの", "志道の", "しどう 志道 5"), // (指導 is in use, too)
                 std::tuple("けい", "渓", "けい 渓 2"),             // (a name, but one of many)
                 std::tuple("こうえんしています", "講演しています", "こうえん 講演 2"),
                 std::tuple("すべての", "すべての", "すべて すべて 2"),
                 // Not in the dictionary, but it reads as that.
                 std::tuple("けっかひょうを", "結果票を", "けっかひょう 結果票 7"),
                 std::tuple("きょ", "今日", "-"),              // (a prediction chosen early)
                 std::tuple("しりょうのけっか", "資料の結果", "-"), // two words
                 std::tuple("こうえんで", "講演に", "-"), std::tuple("に", "に", "-"),
                 std::tuple("はし", "🥢", "-"), std::tuple("githubに", "GitHubに", "-"),
                 std::tuple("", "", "-")}) {
            const auto word = LearnedWords::wordIn({reading, text}, data, &readings);
            expect(std::string("learned-word-") + text,
                   word ? aster::toU8(word->reading) + " " + aster::toU8(word->text) + " " +
                              std::to_string(static_cast<int>(word->allowance))
                        : "-",
                   want);
        }
        LearnedWords learned;
        auto found = [&](std::u32string_view reading) {
            const auto *word = learned.find(reading);
            return word ? aster::toU8(word->text) + std::to_string(static_cast<int>(word->allowance))
                        : std::string("-");
        };
        LearnedWords::Choices chosen = {
            {"さいとうさんに", "齋藤さんに"}, {"こうえんの", "講演の"}, {"はしを", "橋を"},
            {"はし", "箸"},                 {"すべて", "すべて"},      {"こうえん", "講演"}};
        auto assign = [&] {
            learned.assign(std::make_shared<const LearnedWords::Choices>(chosen), data, &readings);
        };
        assign();
        expect("learned-find", found(U"さいとう") + found(U"こうえん") + found(U"はし") +
                                   found(U"すべて") + found(U"しりょう"),
               "齋藤7講演2---");
        // What was chosen long ago counts less, but a name does not, and it does
        // not contradict what was chosen lately.
        chosen.clear();
        for (int i = 0; i < 200; ++i) chosen.push_back({"に", "に"});
        chosen.push_back({"こうえん", "講演"});
        chosen.push_back({"さいとう", "齋藤"});
        chosen.push_back({"はし", "橋"}); // (one of many: not if it was long ago)
        assign();
        std::string told = found(U"こうえん") + found(U"さいとう") + found(U"はし");
        chosen.front() = {"はし", "箸"};
        chosen[1] = {"こうえん", "公園"};
        assign();
        told += found(U"はし") + found(U"こうえん");
        chosen[1] = {"に", "に"};
        chosen.push_back({"こうえん", "公園"}); // (now it is not known which one is meant)
        assign();
        told += found(U"こうえん");
        expect("learned-older", told, "講演1齋藤7-箸2公園2-");
        // Of what was chosen very long ago only the names count, but not one of
        // the many ways to write something as short as けい.
        chosen.assign(2000, {"に", "に"});
        chosen.insert(chosen.end(), {{"さいとうさんに", "齋藤さんに"}, {"こうえん", "講演"},
                                     {"しどう", "志道"}, {"けい", "渓"}});
        assign();
        told = found(U"こうえん") + found(U"さいとう") + found(U"しどう") + found(U"けい");
        // Another one since then, or both long ago.
        chosen[1000] = {"さいとう", "斎藤"};
        assign();
        told += " " + found(U"さいとう") + std::to_string(learned.size());
        chosen[1000] = {"に", "に"};
        chosen.push_back({"さいとう", "斎藤"});
        assign();
        told += " " + found(U"さいとう") + " " + std::to_string(learned.size());
        expect("learned-oldest", told, "-齋藤7志道5- 斎藤72 - 2");
        // The words of the latest sentences count, too: 公園 there is a reason
        // not to write 講演.
        chosen = {{"こうえんのしりょう", "公園の資料"}, {"さいとうにれんらくする", "齋藤に連絡する"}};
        assign();
        told = found(U"こうえん") + found(U"さいとう") + found(U"れんらく") + " ";
        chosen.push_back({"こうえん", "講演"});
        assign();
        told += found(U"こうえん") + found(U"しりょう") + " ";
        // (Older ones are not taken apart.)
        chosen.insert(chosen.begin(), 200, {"に", "に"});
        assign();
        told += found(U"こうえん") + found(U"さいとう");
        expect("learned-sentence", told, "公園2齋藤7連絡2 -資料2 講演1-");

        // Only what changed is looked at: the same as looking at everything.
        {
            const LearnedWords::Choices words = {
                {"こうえん", "講演"}, {"こうえん", "公園"},       {"こうえんの", "講演の"},
                {"はし", "橋"},       {"はし", "箸"},             {"はしを", "橋を"},
                {"しりょう", "資料"}, {"さいとうさんに", "齋藤さんに"}, {"さいとう", "斉藤"},
                {"すべて", "すべて"}, {"れんらく", "連絡"},       {"に", "に"},
                {"しどう", "指導"},   {"しどうの", "志道の"},     {"けい", "渓"}};
            std::mt19937 random(7);
            std::string wrong;
            size_t behind = 200; // how many others are later (with nothing to learn in them)
            chosen.clear();
            for (int round = 0; round < 1200 && wrong.empty(); ++round) {
                const size_t kind = random() % 10;
                if (random() % 40 == 0) {
                    behind = std::array{size_t{0}, size_t{200}, size_t{1980}}[random() % 3];
                }
                if (kind == 0) { // many at once
                    for (size_t n = random() % 90; n > 0; --n) {
                        chosen.insert(chosen.begin() + static_cast<std::ptrdiff_t>(
                                                           random() % (chosen.size() + 1)),
                                      words[random() % words.size()]);
                    }
                } else if (kind < 4 && !chosen.empty()) { // forgotten
                    chosen.erase(chosen.begin() +
                                 static_cast<std::ptrdiff_t>(random() % chosen.size()));
                } else { // chosen, perhaps again
                    const auto &word = words[random() % words.size()];
                    if (const auto at = std::find(chosen.begin(), chosen.end(), word);
                        at != chosen.end() && kind < 8) {
                        chosen.erase(at);
                    }
                    chosen.insert(chosen.begin(), word);
                }
                if (chosen.size() > (behind > 0 ? 60 : 400)) {
                    chosen.resize(behind > 0 ? 5 : 230);
                }
                LearnedWords::Choices all(behind, {"に", "に"});
                all.insert(all.end(), chosen.begin(), chosen.end());
                learned.assign(std::make_shared<const LearnedWords::Choices>(all), data, &readings);
                LearnedWords fresh;
                fresh.assign(std::make_shared<const LearnedWords::Choices>(all), data, &readings);
                for (const auto reading :
                     {U"こうえん", U"はし", U"しりょう", U"さいとう", U"すべて", U"れんらく", U"に",
                      U"しどう", U"けい"}) {
                    const auto *one = learned.find(reading), *other = fresh.find(reading);
                    if ((one == nullptr) != (other == nullptr) || (one && !(*one == *other))) {
                        wrong = std::to_string(round) + aster::toU8(reading);
                    }
                }
                if (learned.size() != fresh.size()) {
                    wrong += " size";
                }
            }
            expect("learned-changes", wrong, "");
        }

        chosen = {{"さいとうさんに", "齋藤さんに"}, {"こうえんの", "講演の"}};
        assign();
        auto variants = [&](const char *text, const char *reading, const aster::SegmentData &with) {
            std::string out;
            for (const auto &v : learned.variantsOf(aster::toU32(text), aster::toU32(reading), with)) {
                out += v.text + std::to_string(static_cast<int>(v.allowance)) + " ";
            }
            return out;
        };
        expect("learned-variants", variants("斎藤さんに連絡する", "さいとうさんにれんらくする", data),
               "齋藤さんに連絡する7 ");
        // 斉藤さん is one word of the dictionary.
        expect("learned-variants-within",
               variants("斉藤さんに連絡する", "さいとうさんにれんらくする", data),
               "齋藤さんに連絡する7 ");
        expect("learned-variants-all",
               variants("斎藤の公園の資料", "さいとうのこうえんのしりょう", data),
               "齋藤の公園の資料7 斎藤の講演の資料2 齋藤の講演の資料9 ");
        expect("learned-variants-katakana", variants("公園の資料", "コウエンのしりょう", data),
               "講演の資料2 ");
        expect("learned-variants-none",
               variants("齋藤さんに連絡する", "さいとうさんにれんらくする", data) +
                   variants("資料の結果", "しりょうのけっか", data),
               "");
        // The words of the user's dictionary stay.
        expect("learned-variants-user", variants("西藤に連絡する", "さいとうにれんらくする", withUser),
               "");

        // While a learned word is being typed: half of it, or more, at the end.
        {
            auto begun = [&](const char *text, const char *reading) {
                const auto found = learned.begunIn(aster::toU32(text), aster::toU32(reading), data);
                return found.empty() ? std::string("-") : found;
            };
            const auto before = chosen;
            chosen = {{"しりょう", "資料"}, {"しどうの", "志道の"}, {"さいとうさんに", "齋藤さんに"},
                      {"さいとうけい", "齋藤渓"}, {"けっかひょうを", "結果票を"}, {"みき", "美樹"}};
            assign();
            expect("learned-begun",
                   begun("公園の再と", "こうえんのさいと") + " " + begun("公園の再", "こうえんのさい") +
                       " " + begun("さ射", "さい") + " " + begun("公園の知ど", "コウエンノシド") + " " +
                       begun("公園のしりょ", "こうえんのしりょ") + " " +
                       begun("公園の斎藤", "こうえんのさいとう") + " " +
                       begun("斎藤け", "さいとうけ"),
                   "公園の齋藤 公園の齋藤 齋藤 公園の志道 公園の資料 公園の齋藤渓 齋藤渓");
            // Too little of it, a word like any other of which there are only two
            // kana (知り), or all of it.
            expect("learned-begun-not",
                   begun("公園の見", "こうえんのみ") + begun("公園のけっ", "こうえんのけっ") +
                       begun("公園の知り", "こうえんのしり") +
                       begun("公園の志道", "こうえんのしどう") + begun("さ", "さ") + begun("", ""),
                   "------");
            // Of those chosen before the latest 200 only names, and before the
            // latest 2,000 not for two kana. Always the one chosen last.
            std::string told;
            for (const size_t others : {10, 199, 200, 2000}) {
                chosen.assign(others, {"に", "に"});
                chosen.insert(chosen.end(), {{"しりょう", "資料"}, {"さいたま", "埼玉"},
                                             {"さいとう", "齋藤"}});
                assign();
                told += begun("しりょ", "しりょ") + begun("再", "さい") + begun("再と", "さいと");
                std::swap(chosen[others + 1], chosen[others + 2]);
                assign();
                told += begun("再", "さい") + " ";
            }
            expect("learned-begun-older", told,
                   "資料埼玉齋藤齋藤 資料埼玉齋藤齋藤 -埼玉齋藤齋藤 --齋藤- ");
            // The same when they were chosen one after the other.
            told.clear();
            chosen.clear();
            for (const auto &word : LearnedWords::Choices{
                     {"さいとう", "齋藤"}, {"さいたま", "埼玉"}, {"さいとう", "齋藤"}}) {
                std::erase(chosen, word);
                chosen.insert(chosen.begin(), word);
                assign();
                told += begun("再", "さい");
                for (int i = 0; i < 201; ++i) {
                    chosen.insert(chosen.begin(), {"に", "に"});
                    assign();
                }
                told += begun("再", "さい") + " ";
            }
            expect("learned-begun-again", told, "齋藤齋藤 埼玉埼玉 齋藤齋藤 ");
            chosen = before;
            assign();
        }

        // Where such a variant goes tells how likely it is.
        aster::ConversionData with{&dictionary, &readings, &lattice, nullptr, &connection};
        with.learned = &learned;
        auto placed = [&](float variant) {
            std::vector<std::string> candidates = {"公園の資料", "公演の資料", "講演の資料"};
            aster::ConversionWorker::preferLearned(
                candidates, U"こうえんのしりょう", with, [&](const std::vector<std::string> &texts) {
                    std::vector<float> scores(texts.size(), variant);
                    scores[0] = -1.0f;
                    return scores;
                });
            std::string out;
            for (const auto &c : candidates) out += c.substr(0, 6) + " ";
            return out;
        };
        expect("learned-first", placed(-2.9f), "講演 公園 公演 ");
        expect("learned-second", placed(-3.1f), "公園 講演 公演 ");
        expect("learned-not-likely", placed(-5.1f), "公園 公演 講演 ");
        {
            std::vector<std::string> candidates = {"公園の資料", "公演の資料", "講演の資料"};
            aster::ConversionWorker::preferLearned(
                candidates, U"こうえんのしりょう", with,
                [&](const std::vector<std::string> &texts) {
                    return std::vector<float>(texts.size(),
                                              -std::numeric_limits<float>::infinity());
                });
            expect("learned-not-scored", candidates[0] + candidates[2], "公園の資料講演の資料");
        }
        // Without the model the costs of the words tell.
        aster::ConversionRequest request;
        request.kana = U"こうえんのしりょう";
        request.length = request.kana.size();
        std::string first;
        for (const auto *words : {static_cast<const LearnedWords *>(nullptr), &std::as_const(learned)}) {
            with.learned = words;
            const auto candidates = aster::ConversionWorker::convert(nullptr, with, request);
            first += candidates.empty() ? "-" : candidates[0] + "/" + candidates[1] + " ";
        }
        expect("learned-lattice", first, "公園の資料/講演の資料 講演の資料/公園の資料 ");

        // With the model (as in CI) the predictions have them, too.
        if (const char *path = std::getenv("ASTER_MODEL"); path && *path) {
            aster::ZenzOptions options;
            options.modelPath = path;
            aster::Zenz zenz;
            std::string error;
            expect("learned-model", zenz.load(options, &error) ? "ok" : error, "ok");
            chosen = {{"かわふねさんに", "川舩さんに"}, {"ください", "下さい"}};
            assign();
            const LearnedWords nothing;
            std::string predicted, next;
            std::vector<std::vector<std::string>> lists;
            for (const auto *words :
                 {static_cast<const LearnedWords *>(nullptr), &nothing, &std::as_const(learned)}) {
                with.learned = words;
                for (const auto kana : {U"しりょうはかわふねさん", U"しりょうはかわ"}) {
                    request.kind = aster::RequestKind::Prediction;
                    request.kana = kana;
                    request.length = request.kana.size();
                    request.numCandidates = 4;
                    lists.push_back(aster::ConversionWorker::predict(zenz, request, {}, with));
                    const auto &list = lists.back();
                    predicted += list.size() > 4 ? "?"
                                 : std::any_of(list.begin(), list.end(),
                                               [](const std::string &text) {
                                                   return text.starts_with("資料は川舩");
                                               })
                                     ? "y"
                                     : "n";
                }
                aster::ConversionRequest after;
                after.kind = aster::RequestKind::Next;
                after.condition.leftContext = "何かあればご連絡";
                after.numCandidates = 3;
                const auto found = aster::ConversionWorker::next(zenz, after, {}, with);
                next += (found.empty() ? "-" : found.front().first) + " ";
            }
            expect("learned-predict", predicted, "nnnnyy");
            expect("learned-predict-none", lists[0] == lists[2] && lists[1] == lists[3] ? "y" : "n",
                   "y");
            expect("learned-next", next, "ください ください 下さい ");
        }
    }
    {
        // From choice to conversion, through the backend.
        std::mutex mutex;
        std::condition_variable arrived;
        std::map<uint64_t, aster::ConversionResult> results;
        aster::LocalBackend backend(
            [&](aster::ConversionResult r) {
                std::lock_guard lock(mutex);
                const uint64_t id = r.id;
                results[id] = std::move(r);
                arrived.notify_all();
            },
            [](const std::string &) {});
        aster::ZenzOptions options;
        options.dictionaryPath = aster::toU8Path(dir / "dictionary.tsv");
        options.extrasPath = aster::toU8Path(dir / "extras.tsv");
        backend.setOptions(options);
        backend.setHistoryPath(aster::toU8Path(dir / "history.tsv"));
        uint64_t id = 0;
        auto first = [&](bool useHistory = true) {
            aster::ConversionRequest r;
            r.id = ++id;
            r.kana = U"こうえんのしりょう";
            r.length = r.kana.size();
            r.useHistory = useHistory;
            backend.submit(r);
            std::unique_lock lock(mutex);
            if (!arrived.wait_for(lock, std::chrono::seconds(10),
                                  [&] { return results.count(id) > 0; })) {
                return std::string("<timeout>");
            }
            const auto &result = results[id];
            return result.candidates.empty() ? std::string("-") : result.candidates[0];
        };
        std::string told = first() + " ";
        backend.record("こうえん", "講演", "");
        told += first() + " ";
        told += first(false) + " "; // (as in a password field)
        backend.forget("こうえん", "講演");
        told += first() + " ";
        backend.record("こうえん", "講演", "");
        told += first() + " ";
        backend.clearHistory();
        told += first();
        expect("learned-backend", told,
               "公園の資料 講演の資料 公園の資料 公園の資料 講演の資料 公園の資料");
        if (const char *path = std::getenv("ASTER_MODEL"); path && *path) {
            options.modelPath = path;
            backend.setOptions(options);
            backend.record("かわふねさんに", "川舩さんに", "");
            backend.record("ください", "下さい", "");
            auto answered = [&](aster::RequestKind kind, const char32_t *kana, const char *left,
                                const std::string &want, bool useHistory) {
                aster::ConversionRequest r;
                r.id = ++id;
                r.kind = kind;
                r.kana = kana;
                r.length = r.kana.size();
                r.numCandidates = 4;
                r.condition.leftContext = left;
                r.useHistory = useHistory;
                backend.submit(r);
                std::unique_lock lock(mutex);
                if (!arrived.wait_for(lock, std::chrono::seconds(60),
                                      [&] { return results.count(id) > 0; })) {
                    return std::string("<timeout>");
                }
                const auto &found = results[id].candidates;
                return std::string(std::find(found.begin(), found.end(), want) != found.end()
                                       ? "y"
                                       : "n");
            };
            told.clear();
            for (const bool useHistory : {true, false}) {
                told += answered(aster::RequestKind::Prediction, U"しりょうはかわ", "", "資料は川舩",
                                 useHistory);
                told += answered(aster::RequestKind::Next, U"\uEE01", "何かあればご連絡", "下さい",
                                 useHistory);
            }
            expect("learned-backend-predict", told, "yynn");
        }
    }
    std::error_code ec;
    fs::remove_all(dir, ec);
}

// Names that the dictionary does not have.
void nameTests() {
    namespace fs = std::filesystem;
    const fs::path dir = fs::temp_directory_path() / "aster-test-names";
    fs::remove_all(dir);
    fs::create_directories(dir);
    const std::string pos = "0 BOS/EOS,*,*,*,*,*,*\n1 名詞,一般,*,*,*,*,*\n"
                            "2 助詞,格助詞,一般,*,*,*,*\n3 名詞,固有名詞,一般,*,*,*,*\n"
                            "4 名詞,固有名詞,人名,姓,*,*,*\n5 名詞,固有名詞,人名,名,*,*,*\n"
                            "6 動詞,自立,*,*,一段,連用形,*\n7 記号,一般,*,*,*,*,*\n";
    std::string costs = "8\n";
    for (int right = 0; right < 8; ++right) {
        for (int left = 0; left < 8; ++left) {
            costs += std::to_string(100 + (right * 5 + left * 3) % 8 * 60) + "\n";
        }
    }
    std::vector<std::string> rows = {
        "あいす\tアイス\t4000\t1\t1", "あいす\t愛す\t5500\t6\t6", "いながき\t稲垣\t4500\t4\t4",
        "いな\t稲\t6500\t1\t1", "がき\t柿\t6000\t1\t1", "くるみ\tくるみ\t5500\t5\t5",
        "くるみ\t胡桃\t5600\t1\t1", "と\tと\t300\t2\t2", "を\tを\t300\t2\t2",
        "が\tが\t300\t2\t2", "たべ\t食べ\t3000\t6\t6", "きた\t来た\t3500\t6\t6",
        "こうえん\t公園\t3500\t1\t1", "で\tで\t300\t2\t2", "みた\t見た\t3500\t6\t6",
        "はんき\t半期\t5500\t1\t1", "れお\tレオ\t6000\t5\t5", "かんしゅう\t監修\t4500\t1\t1",
        "じ\t寺\t4500\t1\t1", "かんしゅうじ\t勧修寺\t7000\t3\t3", "びゅー\tビュー\t5000\t1\t1"};
    std::sort(rows.begin(), rows.end(), [](const std::string &a, const std::string &b) {
        const auto reading = [](const std::string &row) { return row.substr(0, row.find('\t')); };
        const auto cost = [](const std::string &row) {
            return std::stoi(row.substr(row.find('\t', row.find('\t') + 1) + 1));
        };
        return std::pair(reading(a), cost(a)) < std::pair(reading(b), cost(b));
    });
    std::string dictionaryText;
    for (const auto &row : rows) dictionaryText += row + "\n";
    std::ofstream(dir / "dictionary.tsv", std::ios::binary) << dictionaryText;
    std::ofstream(dir / "mozc-connection.txt", std::ios::binary) << costs;
    std::ofstream(dir / "mozc-pos.txt", std::ios::binary) << pos;
    std::ofstream(dir / "none.tsv", std::ios::binary) << "んんん\tン・ンン\n";
    // (くる: too short. いながきくるみ is written as the dictionary has it, too.)
    std::ofstream(dir / "names.tsv", std::ios::binary)
        << "あいす\tアイス\nあいす\t愛洲\nいながきくるみ\t稲垣来泉\nかんしゅうじれお\t勧修寺玲旺\n"
           "かんしゅうてら\t監修寺\nくいべ\t食べ\nくる\t来\nくるみ\t来泉\nこうえんで\t公演出\nびゅー\tVIEW\n";
    {
        aster::Dictionary dictionary, names, none;
        aster::Connection connection;
        dictionary.load(aster::toU8Path(dir / "dictionary.tsv"));
        names.load(aster::toU8Path(dir / "names.tsv"));
        none.load(aster::toU8Path(dir / "none.tsv"));
        connection.assign(costs, pos);
        const aster::LatticeConverter lattice(dictionary, connection);
        aster::UserDictionary user;
        user.assign("いながきくるみ\t稲垣くるみ\t人名\n");

        // What a conversion costs with one word more in it: as when the dictionary
        // has the word.
        {
            std::string wrong;
            const std::u32string reading = U"いながきくるみとあいすをたべ";
            const auto best = lattice.convert(reading, 1);
            int tried = 0;
            for (const auto &[begin, end, id, cost] :
                 {std::tuple(0, 7, 3, 9000), std::tuple(0, 7, 3, 12000), std::tuple(4, 7, 5, 5000),
                  std::tuple(2, 9, 1, 300), std::tuple(8, 11, 3, 4100), std::tuple(8, 14, 6, 7000),
                  std::tuple(0, 14, 3, 20000), std::tuple(7, 8, 2, 250)}) {
                const std::string kana = aster::toU8(reading.substr(begin, end - begin));
                std::vector<std::string> with = rows;
                with.push_back(kana + "\t■\t" + std::to_string(cost) + "\t" + std::to_string(id) +
                               "\t" + std::to_string(id));
                std::sort(with.begin(), with.end(), [](const auto &a, const auto &b) {
                    return a.substr(0, a.find('\t')) < b.substr(0, b.find('\t'));
                });
                {
                    std::ofstream out(dir / "with.tsv", std::ios::binary);
                    for (const auto &row : with) out << row << "\n";
                }
                aster::Dictionary more;
                more.load(aster::toU8Path(dir / "with.tsv"));
                int through = -1;
                for (const auto &path : aster::LatticeConverter(more, connection).convert(reading, 400)) {
                    if (path.text().find("■") != std::string::npos) {
                        through = path.cost;
                        break;
                    }
                }
                const auto behind = lattice.behindWith(
                    reading, {{"", static_cast<size_t>(begin), static_cast<size_t>(end), id, id, cost}});
                ++tried;
                if (through < 0 || behind.size() != 1 || behind[0] != through - best[0].cost) {
                    wrong += kana + " " + std::to_string(behind.empty() ? 0 : behind[0]) + " not " +
                             std::to_string(through - best[0].cost) + " ";
                }
            }
            expect("lattice-behind", wrong + std::to_string(tried), "8");
            expect("lattice-behind-none",
                   std::to_string(lattice.behindWith(reading, {}).size()) + " " +
                       (lattice.behindWith(U"", {{"", 0, 0, 1, 1, 1}}).front() > 1000000 ? "y" : "n"),
                   "0 y");
        }

        const aster::NameData where{&names, &dictionary, &connection, &lattice, nullptr};
        auto places = [&](std::u32string_view reading, float least = -100.0f, int cost = 7650,
                          const aster::UserDictionary *own = nullptr) {
            std::string out;
            aster::NameData data = where;
            data.user = own;
            for (const auto &place : aster::findNames(reading, data, cost, least)) {
                out += std::to_string(place.begin) + "-" + std::to_string(place.end);
                for (const auto &name : place.names) out += " " + name;
                out += place.lead > 0 ? "+ " : "- ";
            }
            return out;
        };
        expect("names-places", places(U"きのういながきくるみと"), "3-10 稲垣来泉+ 7-10 来泉- ");
        expect("names-known", places(U"あいすを"), "0-3 愛洲- "); // (アイス is in the dictionary)
        expect("names-katakana", places(U"イナガキクルミ"), "0-7 稲垣来泉+ 4-7 来泉- ");
        expect("names-none", places(U"こうえん") + places(U"くると") + places(U""), "");
        expect("names-least", places(U"いながきくるみ", -1.0f) + places(U"あいすを", -1.0f) +
                                  places(U"あいす", -1.0f),
               "0-7 稲垣来泉+ 0-3 愛洲- "); // (of the whole reading always)
        expect("names-cost", places(U"いながきくるみ", -100.0f, 20000), "0-7 稲垣来泉- 4-7 来泉- ");
        expect("names-user", places(U"いながきくるみ", -100.0f, 7650, &user),
               "0-7 稲垣来泉- 4-7 来泉- "); // (the user's word is likelier)
        // And how they are read: as names rather than as two words, but not than as
        // one in common use.
        std::string readings;
        for (const auto *use : {static_cast<const aster::Dictionary *>(nullptr),
                                static_cast<const aster::Dictionary *>(&names)}) {
            for (const auto text : {U"稲垣来泉が来た", U"アイスを食べ", U"来と", U"監修寺"}) {
                const auto found =
                    aster::findReading(text, {&dictionary, &connection, nullptr, nullptr, use});
                readings += (found ? aster::toU8(*found) : "-") + " ";
            }
        }
        expect("names-reading", readings, "- あいすをたべ - かんしゅうじ "
                                          "いながきくるみがきた あいすをたべ - かんしゅうてら ");
        aster::NameData without = where;
        without.lattice = nullptr;
        expect("names-no-lattice", std::to_string(aster::findNames(U"あいす", without, 1, 0).size()),
               "0");

        // Without the model.
        aster::ConversionData data{&dictionary, nullptr, &lattice, nullptr, &connection};
        auto convert = [&](aster::Zenz *zenz, const std::u32string &reading, size_t length = 0) {
            aster::ConversionRequest request;
            request.kana = reading;
            request.length = length ? length : reading.size();
            request.numCandidates = 6;
            return aster::ConversionWorker::convert(zenz, data, request);
        };
        auto at = [](const std::vector<std::string> &list, const std::string &text) {
            const auto found = std::find(list.begin(), list.end(), text);
            return found == list.end() ? std::string("- ")
                                       : std::to_string(found - list.begin() + 1) + " ";
        };
        const std::u32string both = U"いながきくるみとかんしゅうじれおがきた";
        std::string alone;
        for (const auto *use : {static_cast<const aster::Dictionary *>(nullptr),
                                static_cast<const aster::Dictionary *>(&names)}) {
            data.names = use;
            alone += at(convert(nullptr, U"いながきくるみがきた"), "稲垣来泉が来た");
            alone += at(convert(nullptr, U"いながきくるみがきた", 8), "稲垣来泉が");
            alone += at(convert(nullptr, U"あいすをたべ"), "アイスを食べ");
            const auto ice = convert(nullptr, U"あいす");
            alone += at(ice, "アイス") + (at(ice, "愛洲") != "- " ? "y / " : "n / ");
        }
        expect("names-lattice", alone, "- - 1 1 n / 1 1 1 1 y / ");

        if (const char *path = std::getenv("ASTER_MODEL"); path && *path) {
            aster::ZenzOptions options;
            options.modelPath = path;
            aster::Zenz zenz;
            std::string error;
            expect("names-model", zenz.load(options, &error) ? "ok" : error, "ok");
            const std::vector<std::u32string> readings = {U"いながきくるみ", U"いながきくるみがきた",
                                                          U"あいす", U"あいすをたべ", U"びゅー", both};
            std::vector<std::vector<std::string>> plain;
            data.names = nullptr;
            for (const auto &reading : readings) plain.push_back(convert(&zenz, reading));
            data.names = &none;
            bool same = true;
            for (size_t i = 0; i < readings.size(); ++i) {
                same = same && convert(&zenz, readings[i]) == plain[i];
            }
            expect("names-model-none", same ? "y" : "n", "y");
            data.names = &names;
            std::vector<std::vector<std::string>> named;
            for (const auto &reading : readings) named.push_back(convert(&zenz, reading));
            expect("names-model-first", named[0][0] + " " + named[1][0], "稲垣来泉 稲垣来泉が来た");
            // Words in common use stay where they were; the names are among the others.
            expect("names-model-words",
                   std::string(named[2][0] == plain[2][0] && named[3][0] == plain[3][0] &&
                                       named[4][0] == plain[4][0]
                                   ? "y "
                                   : "n ") +
                       (at(named[2], "愛洲") != "- " && at(named[4], "VIEW") != "- " ? "y" : "n"),
                   "y y");
            expect("names-model-both", named[5][0], "稲垣来泉と勧修寺玲旺が来た");
            expect("names-model-segment", convert(&zenz, both, 7)[0], "稲垣来泉");
            // (Names that go on after the segment, or begin there, are not in it.)
            const auto segment = convert(&zenz, readings[1], 4);
            data.names = &none;
            expect("names-model-beyond", segment == convert(&zenz, readings[1], 4) ? "y" : "n", "y");
            data.names = &names;
            // One that the costs speak against counts as the texts of the lattice do.
            aster::ConversionData far = data;
            far.ranking.nameCost = 30000.0f;
            std::vector<float> ranks;
            for (const float weight : {0.0f, 0.5f}) {
                far.ranking.latticeWeight = weight;
                const auto with = aster::ConversionWorker::withNames(
                    zenz, far, U"あいす", {}, {"アイス", -1.0f}, -1.0f, std::u32string::npos);
                ranks.push_back(with.empty() ? 0.0f : with.front().logProb);
            }
            expect("names-model-far",
                   std::to_string(std::lround((ranks[0] - ranks[1]) * 100.0f)),
                   std::to_string(std::lround(50.0f * far.ranking.latticeCap)));
            // One that zenz thinks of itself, but not first, goes up as others do.
            const auto isKanji = [](char32_t c) { return c >= U'一' && c <= U'鿿'; };
            const auto last = std::find_if(plain[0].rbegin(), plain[0].rend(), [&](const auto &text) {
                const std::u32string all = aster::toU32(text);
                return std::any_of(all.begin(), all.end(), isKanji);
            });
            std::ofstream(dir / "known.tsv", std::ios::binary) << "いながきくるみ\t" << *last << "\n";
            aster::Dictionary known;
            known.load(aster::toU8Path(dir / "known.tsv"));
            data.names = &known;
            expect("names-model-known",
                   *last == plain[0][0] ? "(it is the first)" : convert(&zenz, readings[0])[0], *last);
            data.names = &names;
            data.user = &user;
            expect("names-model-user", convert(&zenz, readings[0])[0], "稲垣くるみ");
            data.user = nullptr;
            aster::ConversionRequest request;
            request.kind = aster::RequestKind::Prediction;
            request.kana = U"いながきくるみ";
            request.length = request.kana.size();
            request.numCandidates = 4;
            std::string predicted;
            for (const auto *use : {&none, &names}) {
                data.names = use;
                predicted += at(aster::ConversionWorker::predict(zenz, request, {}, data), "稲垣来泉");
            }
            expect("names-model-predict", predicted, "- 1 ");
        }
    }
    {
        // The file is one of the options.
        std::mutex mutex;
        std::condition_variable arrived;
        std::map<uint64_t, aster::ConversionResult> results;
        std::string errors;
        aster::LocalBackend backend(
            [&](aster::ConversionResult r) {
                std::lock_guard lock(mutex);
                const uint64_t id = r.id;
                results[id] = std::move(r);
                arrived.notify_all();
            },
            [&](const std::string &error) {
                std::lock_guard lock(mutex);
                errors += error.find("no-such.tsv") != std::string::npos ? "!" : "";
            });
        aster::ZenzOptions options;
        options.dictionaryPath = aster::toU8Path(dir / "dictionary.tsv");
        std::string told;
        uint64_t id = 0;
        for (const char *file : {"", "names.tsv", "no-such.tsv", ""}) {
            options.namesPath = *file ? aster::toU8Path(dir / file) : std::string();
            backend.setOptions(options);
            aster::ConversionRequest r;
            r.id = ++id;
            r.kana = U"いながきくるみ";
            r.length = r.kana.size();
            backend.submit(r);
            std::unique_lock lock(mutex);
            if (!arrived.wait_for(lock, std::chrono::seconds(10),
                                  [&] { return results.count(id) > 0; })) {
                told += "<timeout> ";
                continue;
            }
            const auto &list = results[id].candidates;
            told += (list.empty() ? "-" : list[0]) + " ";
            r.id = ++id;
            r.kind = aster::RequestKind::Reading;
            r.kana = U"稲垣来泉";
            r.length = r.kana.size();
            backend.submit(r);
            if (!arrived.wait_for(lock, std::chrono::seconds(10),
                                  [&] { return results.count(id) > 0; })) {
                told += "<timeout> ";
                continue;
            }
            told += results[id].candidates.empty() ? "- " : results[id].candidates[0] + " ";
        }
        expect("names-option", told + errors,
               "稲垣くるみ - 稲垣来泉 いながきくるみ 稲垣くるみ - 稲垣くるみ - !");
    }
    std::error_code ec;
    fs::remove_all(dir, ec);
}

void computedTests() {
    auto join = [](const std::vector<aster::Computed> &list) {
        std::string out;
        for (const auto &c : list) out += c.text + ",";
        return out;
    };
    auto at = [](int y, int m, int d, int hour = 0, int minute = 0) {
        std::tm t{};
        t.tm_year = y - 1900, t.tm_mon = m - 1, t.tm_mday = d;
        t.tm_hour = hour, t.tm_min = minute;
        return t;
    };
    auto date = [&](const std::u32string &reading, const std::tm &now) {
        return join(aster::dateCandidates(reading, now));
    };
    const std::tm now = at(2026, 12, 16, 14, 5);
    expect("date-today", date(U"きょう", now),
           "2026/12/16,2026-12-16,12月16日（水）,2026年12月16日,令和8年12月16日,12月16日,");
    expect("date-katakana", date(U"キョウ", now).substr(0, 10), "2026/12/16");
    expect("date-other", date(U"きょうと", now), "");
    expect("date-month-end", date(U"あした", at(2026, 4, 30)).substr(0, 10), "2026/05/01");
    expect("date-year-end", date(U"あさって", at(2026, 12, 31)).substr(0, 10), "2027/01/02");
    expect("date-leap", date(U"あした", at(2028, 2, 28)).substr(0, 10), "2028/02/29");
    expect("date-no-leap", date(U"きのう", at(2027, 3, 1)).substr(0, 10), "2027/02/28");
    expect("date-century", date(U"あした", at(2100, 2, 28)).substr(0, 10), "2100/03/01");
    expect("date-era-first", date(U"きょう", at(2019, 5, 1)),
           "2019/05/01,2019-05-01,5月1日（水）,2019年5月1日,令和元年5月1日,5月1日,");
    expect("date-era-before", date(U"きのう", at(2019, 5, 1)),
           "2019/04/30,2019-04-30,4月30日（火）,2019年4月30日,平成31年4月30日,4月30日,");
    expect("date-weekday-today", date(U"すいようび", now).substr(0, 10), "2026/12/16");
    expect("date-weekday-next", date(U"かようび", now).substr(0, 10), "2026/12/22");
    auto told = [&](const std::u32string &reading, const std::tm &day) {
        const auto list = aster::dateCandidates(reading, day);
        return list.empty() ? "-" : list[0].text + " " + list[0].comment;
    };
    expect("date-holiday", told(U"あした", at(2026, 9, 20)), "2026/09/21 明日（敬老の日）");
    expect("date-holiday-weekday", told(U"もくようび", at(2026, 4, 25)), "2026/04/30 5日後");
    expect("date-holiday-name", told(U"けいろうのひ", now), "2027/09/20 次の敬老の日");
    expect("date-holiday-today", told(U"スポーツのひ", at(2026, 10, 12)), "2026/10/12 今日（スポーツの日）");
    expect("date-holiday-equinox", told(U"しゅんぶんのひ", at(2026, 3, 21)), "2027/03/21 次の春分の日");
    expect("date-holiday-far", told(U"がんじつ", at(2099, 1, 2)), "-");
    {
        // All of them, as the Cabinet Office lists them (syukujitsu.csv).
        namespace chrono = std::chrono;
        std::string all;
        int year = 0;
        for (auto day = chrono::sys_days(chrono::year(2021) / 1 / 1);
             day < chrono::sys_days(chrono::year(2028) / 1 / 1); day += chrono::days(1)) {
            if (aster::holidayOn(day).empty()) {
                continue;
            }
            const chrono::year_month_day date(day);
            if (year != static_cast<int>(date.year())) {
                year = static_cast<int>(date.year());
                all += (all.empty() ? "" : "\n") + std::to_string(year);
            }
            all += " " + std::to_string(static_cast<unsigned>(date.month())) + "/" +
                   std::to_string(static_cast<unsigned>(date.day()));
        }
        expect("holidays", all,
               "2022 1/1 1/10 2/11 2/23 3/21 4/29 5/3 5/4 5/5 7/18 8/11 9/19 9/23 10/10 11/3 11/23\n"
               "2023 1/1 1/2 1/9 2/11 2/23 3/21 4/29 5/3 5/4 5/5 7/17 8/11 9/18 9/23 10/9 11/3 11/23\n"
               "2024 1/1 1/8 2/11 2/12 2/23 3/20 4/29 5/3 5/4 5/5 5/6 7/15 8/11 8/12 9/16 9/22 9/23 "
               "10/14 11/3 11/4 11/23\n"
               "2025 1/1 1/13 2/11 2/23 2/24 3/20 4/29 5/3 5/4 5/5 5/6 7/21 8/11 9/15 9/23 10/13 11/3 "
               "11/23 11/24\n"
               "2026 1/1 1/12 2/11 2/23 3/20 4/29 5/3 5/4 5/5 5/6 7/20 8/11 9/21 9/22 9/23 10/12 11/3 "
               "11/23\n"
               "2027 1/1 1/11 2/11 2/23 3/21 3/22 4/29 5/3 5/4 5/5 7/19 8/11 9/20 9/23 10/11 11/3 "
               "11/23");
        auto name = [](int y, unsigned m, unsigned d) {
            return std::string(aster::holidayOn(chrono::year(y) / static_cast<int>(m) / static_cast<int>(d)));
        };
        expect("holidays-named", name(2026, 5, 6) + name(2026, 9, 22) + name(2026, 9, 23),
               "振替休日国民の休日秋分の日");
    }
    expect("date-month", date(U"らいげつ", now), "2027年1月,2027/01,1月,令和9年1月,");
    expect("date-month-before", date(U"せんせんげつ", at(2027, 1, 31)),
           "2026年11月,2026/11,11月,令和8年11月,");
    expect("date-year", date(U"おととし", now), "2024年,令和6年,");
    expect("date-time", date(U"いま", now), "14:05,14時5分,午後2時5分,");
    expect("date-midnight", date(U"いま", at(2026, 1, 1, 0, 0)), "00:00,0時0分,午前0時0分,");
    expect("date-noon", date(U"いま", at(2026, 1, 1, 12, 30)), "12:30,12時30分,午後0時30分,");

    // Days, times and the like that are typed in digits.
    auto texts = [](const std::vector<aster::Computed> &list, size_t most = 99) {
        std::string out;
        for (size_t i = 0; i < std::min(most, list.size()); ++i) out += list[i].text + ",";
        return list.empty() ? "-" : out + list[0].comment;
    };
    auto day = [&](const std::u32string &reading, const std::tm &today, size_t most = 99) {
        return texts(aster::typedDateCandidates(reading, today), most);
    };
    expect("typed-date", day(U"12/25", now),
           "12月25日,12月25日（金）,2026/12/25,2026-12-25,2026年12月25日,令和8年12月25日,9日後");
    expect("typed-date-kana", day(U"12・16", now, 1) + " " + day(U"１２／１５", now, 1),
           "12月16日,今日 12月15日,1日前");
    expect("typed-date-year", day(U"2027/1/5", now, 3), "1月5日,1月5日（火）,2027/01/05,20日後");
    expect("typed-date-dashes", day(U"2027ー01ー05", now, 3), "1月5日,1月5日（火）,2027/01/05,20日後");
    expect("typed-date-same", day(U"2027/01/05", now, 3), "1月5日,1月5日（火）,2027-01-05,20日後");
    // (In the year in which it is nearest.)
    expect("typed-date-nearest",
           day(U"12/9", now, 3) + " " + day(U"12/28", at(2027, 1, 4), 3) + " " + day(U"1/3", now, 3),
           "12月9日,12月9日（水）,2026/12/09,7日前 12月28日,12月28日（月）,2026/12/28,7日前 "
           "1月3日,1月3日（日）,2027/01/03,18日後");
    expect("typed-date-leap", day(U"2/29", now, 3), "2月29日,2月29日（火）,2028/02/29,440日後");
    expect("typed-date-holiday", day(U"1/1", now, 1), "1月1日,16日後（元日）");
    for (const auto *none : {U"13/1", U"2/30", U"3-4", U"12/", U"/25", U"12/25/", U"1/2/3", U"12/32", U"0/5",
                             U"5/0", U"2026/2/29", U"12がつ25にち", U"12:25", U"12/25=", U"2026/12",
                             U"20261/2/3", U"12がつまで", U"25まで", U""}) {
        expect("typed-date-none " + aster::toU8(none), day(none, now), "-");
    }
    const std::tm christmas = at(2026, 12, 23, 20, 30);
    expect("until", day(U"12/31まで", christmas),
           "あと8日,残り8日,あと3営業日,12月31日（木）まで");
    expect("until-words", day(U"12がつ31にちまで", christmas), day(U"12/31まで", christmas));
    expect("until-new-year", aster::typedDateCandidates(U"12・31まで", christmas).back().comment,
           "12月31日（木）まで（12/29〜1/3 も除く）");
    expect("until-weekend", day(U"12/27まで", at(2026, 12, 25)), "あと2日,残り2日,12月27日（日）まで");
    expect("until-next", day(U"12/22まで", christmas, 1), "あと364日,12月22日（水）まで");
    expect("until-year", day(U"2027/3/31まで", christmas) + " " + day(U"2027ねん3がつ31にちまで", christmas, 1),
           "あと98日,残り98日,あと62営業日,3月31日（水）まで あと98日,3月31日（水）まで");
    expect("until-today", day(U"12/23まで", christmas), "今日まで,本日まで,12月23日（水）まで");
    expect("until-past", day(U"2026/12/22まで", christmas), "-");

    auto time = [&](const std::u32string &reading, size_t most = 99, int hour = 14, int minute = 35) {
        return texts(aster::timeCandidates(reading, at(2026, 12, 16, hour, minute)), most);
    };
    expect("time-after", time(U"30ぷんご"), "15:05,15時5分,午後3時5分,30分後");
    expect("time-kana", time(U"さんじゅっぷんまえ", 1) + " " + time(U"じゅうごふんご", 1) + " " +
                            time(U"いちじかんごふんご", 1) + " " + time(U"くじかんはんまえ", 1),
           "14:05,30分前 14:50,15分後 15:40,1時間5分後 05:05,9時間半前");
    expect("time-both", time(U"1じかん20ぷんまえ", 1) + " " + time(U"90ぷんご", 1),
           "13:15,1時間20分前 16:05,90分後");
    expect("time-tomorrow", time(U"10じかんご", 1) + " " + time(U"15じかんまえ", 1) + " " +
                                time(U"48じかんご", 1),
           "00:35,10時間後（明日） 23:35,15時間前（昨日） 14:35,48時間後（12/18）");
    expect("between", time(U"14:35-15:10") + " " + time(U"14:35ー15:10", 1),
           "35分,0:35,14:35〜15:10 35分,14:35〜15:10");
    expect("between-hours", time(U"9:00〜17:45"), "8時間45分,525分,8:45,8.75時間,9:00〜17:45");
    expect("between-night", time(U"22:00から6:00まで"), "8時間,480分,8:00,8時間,22:00〜翌6:00");
    expect("between-late", time(U"23:10-25:15"), "2時間5分,125分,2:05,23:10〜25:15");
    for (const auto *none : {U"30ぷん", U"ふんご", U"0ふんご", U"1じかんはん5ふんご", U"1じかん60ぷんご", U"ごご",
                             U"14:35", U"14:35-", U"14:35-14:35", U"14:3-15:10", U"14:60-15:10", U"30:00-31:00",
                             U"14:35-15:10-", U"114:35-15:10", U"3-4", U""}) {
        expect("time-none " + aster::toU8(none), time(none), "-");
    }

    {
        const auto list = aster::unixTimeCandidates("UnixTime", now);
        std::tm local = now;
        local.tm_isdst = -1;
        const std::string seconds = std::to_string(static_cast<long long>(std::mktime(&local)));
        expect("unixtime", texts(list), seconds + "," + seconds + "000,現在の UNIX 時間（秒）");
        expect("unixtime-not", texts(aster::unixTimeCandidates("unixtimes", now)) +
                                   texts(aster::unixTimeCandidates("", now)), "--");
        std::string ids;
        const auto one = aster::uuidCandidates("uuid"), other = aster::uuidCandidates("UUID");
        for (const auto &id : one) {
            std::string shape;
            for (size_t i = 0; i < id.text.size(); ++i) {
                const char c = id.text[i];
                shape += i == 14                                       ? c // the version
                         : i == 19 && std::string("89abAB").find(c) != std::string::npos ? 'v'
                         : c == '-'                                    ? '-'
                         : (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') ? 'x'
                         : c >= 'A' && c <= 'F'                         ? 'X'
                                                                        : '?';
            }
            ids += (ids.empty() ? "" : " ") + shape.substr(9);
        }
        expect("uuid", ids.substr(0, 55), "xxxx-4xxx-vxxx-xxxxxxxxxxxx xxxx-7xxx-vxxx-xxxxxxxxxxxx");
        expect("uuid-new", one[0].text != other[0].text && one[1].text != other[1].text ? "y" : "n", "y");
        std::string lower = one[2].text;
        for (char &c : lower) c = c >= 'A' && c <= 'F' ? static_cast<char>(c - 'A' + 'a') : c;
        expect("uuid-upper", lower, one[0].text);
        expect("uuid-not", texts(aster::uuidCandidates("uui")) + texts(aster::uuidCandidates("")), "--");
    }

    auto calc = [&](const std::u32string &reading) {
        return join(aster::calculatorCandidates(reading));
    };
    expect("calc", calc(U"12*3="), "36,12*3=36,");
    expect("calc-typed", calc(U"10ー4・2="), "8,10-4/2=8,"); // - and / in romaji
    expect("calc-wide", calc(U"（１＋２）×３＝"), "9,(1+2)*3=9,");
    expect("calc-negative", calc(U"3ー5="), "-2,3-5=-2,");
    expect("calc-sign", calc(U"ー3*ー2="), "6,-3*-2=6,");
    expect("calc-fraction", calc(U"0。1+0。2="), "0.3,0.1+0.2=0.3,");
    expect("calc-third", calc(U"10・3=").substr(0, 14), "3.33333333333,");
    expect("calc-group", calc(U"1、200*1000="), "1200000,1,200,000,1,200*1000=1200000,");
    expect("calc-group-negative", calc(U"0ー1234。5="), "-1234.5,-1,234.5,0-1234.5=-1234.5,");
    for (const auto *bad : {U"1・0=", U"1・(2ー2)=", U"12=", U"=", U"1+=", U"(1+2=", U"1+2)=",
                            U"1+2", U"1++2*=", U"1。2。3+1=", U"あ+1=", U"1。+2=",
                            U"999999999*999999999=", U"1・99999999999999="}) {
        expect("calc-bad " + aster::toU8(bad), calc(bad), "");
    }
    auto missing = [](const std::u32string &reading) {
        return std::to_string(aster::missingBrackets(reading));
    };
    expect("calc-missing", missing(U"1+2)・4="), "1");
    expect("calc-missing-two", missing(U"1+2)*3)・2="), "2");
    expect("calc-missing-none", missing(U"(1+2)・4="), "0");
    expect("calc-missing-unfinished", missing(U"1+2)・4"), "0");
    expect("calc-missing-text", missing(U"あ)="), "0");
    expect("calc-missing-many", missing(U"1+2" + std::u32string(60, U')') + U"="), "0");
    expect("calc-long", calc(std::u32string(100, U'(') + U"1+1="), "");

    auto number = [&](const std::u32string &reading) {
        return join(aster::numberCandidates(reading));
    };
    expect("number", number(U"1234"), "1,234,千二百三十四,一二三四,１２３４,");
    expect("number-short", number(U"110"), "百十,一一〇,１１０,");
    expect("number-zero", number(U"0"), "〇,〇,０,");
    expect("number-leading-zero", number(U"0120"), "〇一二〇,０１２０,");
    expect("number-large", number(U"10000000"), "10,000,000,一千万,一〇〇〇〇〇〇〇,１０００００００,");
    expect("number-gap", number(U"100000001").substr(0, 22), "100,000,001,一億一,");
    expect("number-max", number(std::u32string(21, U'1')).find("京") == std::string::npos ? "y" : "n",
           "y");
    expect("number-decimal", number(U"3。14"), "3.14,３．１４,");
    expect("number-bad", number(U"3。") + number(U"。5") + number(U"12ー3") + number(U""), "");

    expect("postal-code", aster::postalCode(U"1000001") + aster::postalCode(U"100ー0001") +
                              aster::postalCode(U"１００－０００１"),
           "100000110000011000001");
    expect("postal-code-bad", aster::postalCode(U"100000") + aster::postalCode(U"10ー00001") +
                                  aster::postalCode(U"10000012") + aster::postalCode(U"100ー000"),
           "");

    using aster::Key;
    using S = aster::Key::Sym;
    aster::SessionConfig config;
    config.enablePrediction = false;
    auto convert = [](aster::Session &session, FakeBackend &backend, const std::string &keys,
                      std::vector<std::string> candidates) {
        typeKeys(session, keys);
        session.processKey(Key::special(S::Space));
        auto result = resultFor(backend.submitted.back(), std::move(candidates));
        session.onResult(result);
    };
    {
        FakeBackend backend;
        FakeHost host;
        host.postalCodes["1000001"] = {"東京都千代田区千代田"};
        aster::Session session(backend, host, config);
        convert(session, backend, "kyou", {"今日", "強", "京", "教"});
        expect("computed-date", candidateTexts(host.view).substr(0, 37),
               "今日,強,京,2026/12/16,2026-12-16,");
        expect("computed-comment", host.view.candidates[3].comment, "今日");
        for (int i = 0; i < 3; ++i) session.processKey(Key::special(S::Space));
        session.processKey(Key::special(S::Return));
        expect("computed-commit", host.committed, "2026/12/16");
        expect("computed-not-learned", std::to_string(backend.recorded.size()), "0");
        convert(session, backend, "kyou", {"今日"});
        session.processKey(Key::special(S::Return));
        expect("computed-model-learned", std::to_string(backend.recorded.size()), "1");
        convert(session, backend, "3eigyoubigo", {"3営業日後", "三営業日後"});
        expect("computed-working-day", candidateTexts(host.view).substr(0, 24), "3営業日後,2026/12/21");
        session.processKey(Key::special(S::Escape));
        session.processKey(Key::special(S::Escape));

        // As the keys arrive: - is ー and / is ・ by then.
        host.committed.clear();
        convert(session, backend, "10-4/2=", {"10ー4・2="});
        session.processKey(Key::special(S::Space));
        session.processKey(Key::special(S::Return));
        expect("computed-calc", host.committed, "8");
        host.committed.clear();
        convert(session, backend, "100-0001", {"100ー0001"});
        expect("computed-postal", host.view.candidates[1].text + host.view.candidates[1].comment,
               "東京都千代田区千代田〒100-0001");
        session.processKey(Key::special(S::Escape));
    }
    {
        // The start of a longer reading is not today.
        FakeBackend backend;
        FakeHost host;
        aster::Session session(backend, host, config);
        convert(session, backend, "kyouto", {"京都"});
        Key shorter = Key::special(S::Left);
        shorter.shift = true;
        session.processKey(shorter);
        const auto &request = backend.submitted.back();
        expect("computed-partial-length", std::to_string(request.length), "3");
        auto result = resultFor(request, {"今日"});
        session.onResult(result);
        expect("computed-partial",
               candidateTexts(host.view).find("2026") == std::string::npos ? "y" : "n", "y");
    }
    {
        aster::SessionConfig off = config;
        off.enableDateTime = off.enableCalculator = off.enablePostalCode = false;
        FakeBackend backend;
        FakeHost host;
        host.postalCodes["1000001"] = {"東京都千代田区千代田"};
        aster::Session session(backend, host, off);
        for (const auto &[keys, text] : {std::pair<std::string, std::string>{"kyou", "今日"},
                                         {"1+2=", "1+2="},
                                         {"1000001", "1000001"}}) {
            convert(session, backend, keys, {text});
            const std::string all = candidateTexts(host.view);
            expect("computed-off " + keys,
                   all.find("2026") == std::string::npos && all.find("=3") == std::string::npos &&
                           all.find("東京都") == std::string::npos &&
                           all.find("百万") == std::string::npos
                       ? "y"
                       : "n",
                   "y");
            session.processKey(Key::special(S::Return));
        }
    }
    {
        // The data in the repository.
        aster::Dictionary postal;
        auto first = [&](const std::string &code) {
            const auto found = postal.lookup(code, 100);
            return found.empty() ? std::string() : found[0].word;
        };
        expect("postal-data", postal.load(std::string(ASTER_SOURCE_DIR) + "/data/postal-codes.tsv")
                                  ? first("1000001") + "," + first("7660001") + "," + first("9998531")
                                  : "-",
               "東京都千代田区千代田,香川県仲多度郡琴平町,山形県飽海郡遊佐町菅里");
    }
}

// How dates and numbers were written before comes first.
void formsTests() {
    namespace fs = std::filesystem;
    using aster::Key;
    using S = aster::Key::Sym;
    const fs::path path = fs::temp_directory_path() / "aster-test-forms.tsv";
    fs::remove_all(path);
    auto contents = [&path] {
        std::ifstream in(path, std::ios::binary);
        std::string text, line;
        while (std::getline(in, line)) {
            text += line.rfind("#", 0) == 0 ? "" : line + "|";
        }
        return text;
    };
    {
        auto sorted = [](const aster::Forms &forms, std::vector<aster::Computed> list) {
            forms.sort(list);
            std::string out;
            for (const auto &item : list) out += item.text;
            return out;
        };
        const std::vector<aster::Computed> list = {{"1", "", "a", "x"}, {"2", "", "a", "y"}, {"3", "", "a", "z"},
                                                   {"4", "", "b", "x"}, {"5", "", "b", "y"}, {"6", ""}, {"7", ""}};
        aster::Forms forms;
        expect("forms-none", sorted(forms, list) + sorted(forms, {}), "1234567");
        forms.assign("# comment\na\tz\ty\r\n\nb\n\tx\nb\ty\t\tq\nc\tx");
        expect("forms-read", sorted(forms, list), "3215467");
        forms.note("a", "y"); // (without a file: only here)
        forms.note("", "y");
        expect("forms-note", sorted(forms, list), "2315467");

        aster::Forms one, other;
        one.setPath(path.string());
        other.setPath(path.string());
        one.note("a", "y");
        other.note("b", "y");
        one.note("a", "z");
        one.note("a", "z");
        expect("forms-file", contents(), "a\tz\ty|b\ty|");
        other.refresh();
        expect("forms-shared", sorted(other, list), "3215467");
        // Gone: nothing is known any more.
        fs::remove(path);
        other.refresh();
        expect("forms-gone", sorted(other, list), "1234567");
        // One that cannot be written: known here nevertheless.
        fs::create_directory(path);
        aster::Forms stuck;
        stuck.setPath(path.string());
        stuck.note("a", "z");
        stuck.refresh();
        expect("forms-unwritable", sorted(stuck, list) + (fs::is_directory(path) ? "y" : "n"), "3124567y");
        fs::remove(path);
        aster::Forms nowhere;
        nowhere.setPath((path / "forms.tsv").string());
        std::ofstream(path).close(); // (a file where the directory should be)
        nowhere.note("a", "z");
        nowhere.note("b", "y");
        nowhere.refresh();
        expect("forms-nowhere", sorted(nowhere, list), "3125467");
        fs::remove(path);
    }

    aster::SessionConfig config;
    config.enablePrediction = false;
    FakeBackend backend;
    FakeHost host;
    host.written.setPath(path.string());
    aster::Session session(backend, host, config);
    auto convert = [&](const std::string &keys, std::vector<std::string> candidates) {
        typeKeys(session, keys);
        session.processKey(Key::special(S::Space));
        if (backend.submitted.back().kind == aster::RequestKind::English) { // (there is none)
            auto none = resultFor(backend.submitted.back(), {});
            session.onResult(none);
        }
        auto result = resultFor(backend.submitted.back(), std::move(candidates));
        session.onResult(result);
    };
    auto choose = [&](const std::string &text) {
        const auto &list = host.view.candidates;
        for (size_t i = 0; i < list.size(); ++i) {
            if (list[i].text == text) {
                session.selectCandidate(static_cast<int>(i));
                return;
            }
        }
        expect("forms-choose", candidateTexts(host.view), text);
    };
    auto escape = [&] {
        for (int i = 0; i < 3; ++i) session.processKey(Key::special(S::Escape));
    };
    // The first `n` after the first candidate.
    auto listed = [&](size_t from, size_t n) {
        std::string out;
        for (size_t i = from; i < std::min(from + n, host.view.candidates.size()); ++i) {
            out += host.view.candidates[i].text + ",";
        }
        return out;
    };
    convert("kyou", {"今日", "強", "京", "教"});
    choose("2026年12月16日");
    expect("forms-commit", host.committed + contents(), "2026年12月16日date\ty年m月d日|");
    convert("asita", {"明日", "朝", "足田", "芦田"});
    expect("forms-date", listed(3, 3), "2026年12月17日,2026/12/17,2026-12-17,");
    choose("12月17日（木）");
    convert("mikkago", {"三日後"});
    expect("forms-relative", listed(1, 3), "12月19日（土）,2026年12月19日,2026/12/19,");
    escape();
    convert("12/25", {"12/25"});
    expect("forms-typed", listed(0, 4), "12/25,12月25日（金）,2026年12月25日,12月25日,");
    escape();
    expect("forms-escaped", contents(), "date\tm月d日（曜）\ty年m月d日|");
    // Another kind is written its own way.
    convert("ima", {"今", "居間", "いま", "胃魔"});
    expect("forms-time", listed(3, 3), "14:05,14時5分,午後2時5分,");
    choose("14時5分");
    convert("30punngo", {"30分後"});
    expect("forms-later", listed(1, 2), "14時35分,14:35,");
    escape();
    convert("14:35-15:40", {"14:35-15:40"});
    expect("forms-between", listed(1, 3), "1時間5分,65分,1:05,");
    choose("1:05");
    convert("9:00-9:30", {"9:00-9:30"});
    expect("forms-between-again", listed(1, 3), "0:30,30分,0.5時間,");
    escape();
    // A number the model lists itself: it is learned, and its form comes first as well.
    convert("1234", {"1234", "千二百三十四", "１２３４"});
    backend.recorded.clear();
    choose("１２３４");
    expect("forms-listed", backend.recorded.empty() ? "-" : backend.recorded.back().second, "１２３４");
    convert("5678", {"5678", "五千六百七十八", "５６７８"});
    expect("forms-listed-first", listed(0, 4), "5678,５６７８,5,678,五六七八,");
    escape();
    convert("12*30=", {"12*30="});
    choose("12*30=360");
    convert("1000+234=", {"1000+234="});
    expect("forms-result", listed(1, 3), "1000+234=1234,1234,1,234,");
    escape();
    const std::string known = contents();
    // Nothing is noted where nothing is learned, nor is what was learned used.
    for (bool FakeHost::*off : {&FakeHost::paused, &FakeHost::isSensitive, &FakeHost::noLearning}) {
        host.*off = true;
        convert("kyou", {"今日", "強", "京", "教"});
        if (!host.view.candidates.empty()) {
            expect("forms-off", listed(3, 2), "2026/12/16,2026-12-16,");
            choose("2026-12-16");
        }
        escape();
        host.*off = false;
    }
    expect("forms-off-file", contents(), known);
    // In a segment.
    auto segments = [&] {
        convert("kyouiku", {"今日行く"});
        session.processKey(Key::special(S::Right));
        auto taken = resultFor(backend.submitted.back(), {"今日", "行く"}, {"きょう", "いく"});
        session.onResult(taken);
        auto today = resultFor(backend.submitted.back(), {"今日", "強", "京"});
        session.onResult(today);
    };
    segments();
    expect("forms-segment", listed(3, 2), "12月16日（水）,2026年12月16日,");
    session.processKey(Key::special(S::Return)); // (as it was: nothing chosen)
    expect("forms-segment-not-chosen", contents(), known);
    segments();
    choose("2026-12-16");
    host.committed.clear();
    session.processKey(Key::special(S::Return));
    expect("forms-segment-chosen", host.committed + " " + contents().substr(0, 12),
           "2026-12-16行く date\ty-m-d\tm");
    // The names: typed as letters.
    convert("uuid", {"ううid"});
    expect("forms-uuid", host.view.candidates.size() > 3 ? host.view.candidates[1].comment : "-", "新しい UUID（v4）");
    const std::string id = host.view.candidates[2].text;
    choose(id);
    expect("forms-uuid-commit", host.committed.size() >= 36 &&
                                        host.committed.substr(host.committed.size() - 36) == id
                                    ? "y"
                                    : "n",
           "y");
    convert("uuid", {"ううid"});
    expect("forms-uuid-again", host.view.candidates[1].comment, "新しい UUID（v7、時刻順）");
    escape();
    convert("unixtime", {"うにxちめ"});
    expect("forms-unixtime", host.view.candidates.size() > 2 ? host.view.candidates[2].comment : "-",
           "現在の UNIX 時間（ミリ秒）");
    escape();
    expect("forms-no-dates", contents().find("2026") == std::string::npos &&
                                     contents().find(id) == std::string::npos
                                 ? "y"
                                 : contents(),
           "y");
    fs::remove(path);
}

// Taking back what was just committed (Control+BackSpace).
// Several commits in a row, taken back one after the other and converted as one;
// and in a terminal, where BackSpaces do that.
void formerTests() {
    using aster::Key;
    using aster::RequestKind;
    using S = aster::Key::Sym;
    Key undo = Key::special(S::BackSpace);
    undo.ctrl = true;
    struct Case {
        aster::SessionConfig config;
        FakeBackend backend;
        FakeHost host;
        std::unique_ptr<aster::Session> session;
        Case() {
            config.enablePrediction = false;
            host.tells = true;
        }
        void start() {
            session = std::make_unique<aster::Session>(backend, host, config);
            host.passed = [this](const Key &key) { session->keyPassed(key); };
        }
        void answer(std::vector<std::string> candidates, std::vector<std::string> learned = {}) {
            auto result = resultFor(backend.submitted.back(), std::move(candidates), std::move(learned));
            session->onResult(result);
        }
        // Types the keys, converts them to the candidates and commits the first.
        void write(const std::string &keys, std::vector<std::string> candidates) {
            typeKeys(*session, keys);
            press(S::Space);
            answer(std::move(candidates));
            press(S::Return);
        }
        bool press(S sym) { return session->processKey(Key::special(sym)); }
        bool press(const Key &key) { return session->processKey(key); }
        std::string state() const { return host.committed + "|" + host.view.preeditText(); }
        std::string asked() const { return aster::toU8(backend.submitted.back().kana); }
    };
    {
        Case c;
        c.start();
        c.host.committed = "前。";
        c.write("kyouha", {"今日は", "京は"});
        c.write("iitenki", {"良い天気"});
        c.write("desu", {"です"});
        expect("former-written", c.state(), "前。今日は良い天気です|");
        expect("former-wants", c.session->wantsKey(undo) ? "y" : "n", "y");
        c.press(undo);
        expect("former-first", c.state(), "前。今日は良い天気|です");
        c.press(Key{}); // Control goes up
        expect("former-takes", c.press(undo) ? "y" : "n", "y");
        expect("former-second", c.asked() + " " + c.host.committed, "いいてんきです 前。今日は");
        expect("former-learned", c.backend.forgotten.back().second, "良い天気");
        c.answer({"いい天気です"});
        expect("former-second-shown", c.state(), "前。今日は|いい天気です");
        expect("former-offers", candidateTexts(c.host.view).substr(0, 37), "いい天気です,良い天気です");
        expect("former-comment", c.host.view.candidates[1].comment, "元のまま");
        c.press(undo);
        expect("former-third", c.asked() + " " + c.host.committed, "きょうはいいてんきです 前。");
        c.answer({"今日は良い天気です"}); // (the same as it was)
        expect("former-same", candidateTexts(c.host.view).substr(0, 52),
               "今日は良い天気です,きょうはいいてん");
        c.press(undo); // (there is nothing before it)
        expect("former-none", c.state(), "前。|今日は良い天気です");
        c.press(S::Return);
        expect("former-again", c.state(), "前。今日は良い天気です|");
        c.press(undo);
        expect("former-whole", c.state(), "前。|今日は良い天気です");
        c.press(S::Return);
        // It was far down among the candidates: second now.
        c.write("ka", {"か"});
        c.press(undo);
        c.press(undo);
        c.answer({"今日はいい天気ですか", "京は良い天気ですか", "今日は良い天気ですか"});
        expect("former-moved-up", candidateTexts(c.host.view).substr(0, 61),
               "今日はいい天気ですか,今日は良い天気ですか");
    }
    {
        // Something else happened between them, or since: that is as far as it goes.
        Case c;
        c.start();
        for (const char *what : {"left", "space", "moved", "chosen", "escape", "insert"}) {
            const std::string name = what;
            c.host.committed.clear();
            c.session->forgetCommit();
            c.write("kyouha", {"今日は"});
            if (name == "left") c.press(S::Left);
            if (name == "space") c.press(S::Space); // (a wide one)
            if (name == "insert") c.press(Key{});
            if (name == "escape") {
                typeKeys(*c.session, "a");
                c.press(S::Escape); // (nothing was changed by that)
            }
            c.write("iitenki", {"良い天気", "いい天気"});
            if (name == "moved") c.host.committed = "他の良い天気";
            c.press(undo);
            if (name == "chosen") c.press(S::Space);
            const size_t before = c.backend.submitted.size();
            c.press(undo);
            const std::string want = name == "left"     ? "今日は|良い天気"
                                     : name == "space"  ? "今日は　|良い天気"
                                     : name == "moved"  ? "他の|良い天気"
                                     : name == "chosen" ? "今日は|いい天気"
                                                        : "|きょうはいいてんき";
            expect("former-" + name, c.state(), want);
            expect("former-asked-" + name, std::to_string(c.backend.submitted.size() - before),
                   want[0] == '|' ? "1" : "0");
            if (want[0] == '|') c.answer({"今日は良い天気"});
            c.press(S::Return);
        }
    }
    {
        // At most five of them.
        Case c;
        c.start();
        for (const char *key : {"a", "i", "u", "e", "o", "ka"}) {
            typeKeys(*c.session, key);
            c.press(S::Return);
        }
        for (int i = 0; i < 8; ++i) {
            c.press(undo);
            if (c.session->busy()) c.answer({"x"});
        }
        expect("former-five", c.host.committed + "|" + c.asked(), "あ|いうえおか");
    }
    {
        // きょ → 今日 (a prediction): how it reads is asked for first.
        Case c;
        c.config.enablePrediction = true;
        c.start();
        auto predict = [&](const std::string &keys, const std::string &text) {
            typeKeys(*c.session, keys);
            c.answer({text});
            c.press(S::Tab);
            c.press(S::Return);
        };
        predict("kyo", "今日は");
        predict("iite", "良い天気");
        c.press(undo);
        c.press(undo);
        expect("former-predicted", c.asked() + std::to_string(static_cast<int>(c.backend.submitted.back().kind)),
               "良い天気" + std::to_string(static_cast<int>(RequestKind::Reading)));
        c.answer({"いいてんき"});
        expect("former-predicted-also", c.asked() + "|" + c.host.committed, "今日は|今日は");
        c.press(S::Escape); // (not after all)
        expect("former-predicted-stop", c.state(), "今日は|良い天気");
        c.press(S::Escape);
        c.press(S::Escape);
        predict("iite", "良い天気");
        c.press(undo);
        c.press(undo);
        c.answer({"よいてんき"}); // (it is not what was typed)
        c.answer({"きょうは"});
        expect("former-predicted-joined", c.asked() + "|" + c.host.committed, "きょうはいいて|");
    }
    {
        // An English word, as it was typed, and a date, which is not learned.
        Case c;
        c.start();
        typeKeys(*c.session, "Git ");
        c.press(S::Return);
        c.write("no", {"の"});
        c.press(undo);
        c.press(undo);
        c.answer({"Gitの"});
        expect("former-english", c.state(), "|Gitの");
        c.press(S::Return);
        c.write("kyou", {"今日"});
        c.press(undo);
        c.press(S::Down);
        c.press(S::Down);
        c.press(S::Down);
        expect("former-date-chosen", c.state(), "Gitの|12月16日（水）");
        c.press(S::Return);
        c.write("desu", {"です"});
        c.press(undo);
        c.press(undo);
        c.answer({"今日です"});
        c.press(S::Space);
        expect("former-date", c.state(), "Gitの|12月16日（水）です");
        const size_t learned = c.backend.recorded.size();
        c.press(S::Return);
        expect("former-date-not-learned", std::to_string(c.backend.recorded.size() - learned), "0");
    }
    {
        // In the forms of the settings, and with what was chosen as it is.
        Case c;
        aster::parsePunctuation("，．", c.config);
        c.config.alnumWidth = aster::SessionConfig::AlnumWidth::Full;
        c.start();
        c.write("ichi,", {"1、"});
        c.write("ni.", {"2。"});
        expect("former-forms", c.state(), "１，２．|");
        c.press(undo);
        c.press(undo);
        c.answer({"一、二。"});
        c.press(S::Space);
        expect("former-forms-kept", c.state(), "|１，２．");
        c.press(S::Return);
        expect("former-forms-learned", c.backend.recorded.back().second, "1、2。");
    }
    {
        // The field is left before it is converted: it is put back as it was.
        Case c;
        c.start();
        c.write("kyouha", {"今日は"});
        c.write("iitenki", {"良い天気"});
        c.press(undo);
        c.press(undo);
        const size_t learned = c.backend.recorded.size();
        c.session->reset();
        expect("former-left", c.state() + std::to_string(c.backend.recorded.size() - learned),
               "今日は良い天気|2");
    }
    {
        // Nothing of a password is kept.
        Case c;
        c.host.isSensitive = true;
        c.start();
        c.write("kisha", {"記者"});
        c.host.isSensitive = false;
        c.host.tells = false;
        typeKeys(*c.session, "aiu");
        c.press(S::Space);
        expect("password-context", c.backend.submitted.back().condition.leftContext, "");
    }
    // In a terminal.
    for (const bool slow : {false, true}) {
        const std::string name = slow ? "-slow" : "";
        Case c;
        c.host.tells = false;
        c.host.isTerminal = true;
        c.host.slow = slow;
        c.start();
        auto arrive = [&] {
            if (slow) {
                expect("terminal-waits" + name, c.session->busy() ? "y" : "n", "y");
                c.host.underway = false;
                c.session->keyArrived();
            }
        };
        c.host.committed = "$ ";
        c.write("kyouha", {"今日は", "京は"});
        c.write("iitenki", {"良い天気"});
        expect("terminal-wants" + name, c.session->wantsKey(undo) ? "y" : "n", "y");
        c.press(undo);
        expect("terminal-erased" + name, c.host.committed + std::to_string(c.host.backspaces), "$ 今日は4");
        arrive();
        expect("terminal-undone" + name, c.state(), "$ 今日は|良い天気");
        c.press(undo);
        arrive();
        expect("terminal-second" + name, c.asked() + " " + c.host.committed, "きょうはいいてんき $ ");
        c.answer({"今日はいい天気"});
        c.press(S::Return);
        // Typed ahead: the same.
        c.write("desu", {"です"});
        c.host.settlesAtOnce = false; // (Control is held)
        c.press(undo);
        c.press(undo);
        expect("terminal-held" + name, c.state(), "$ 今日はいい天気です|");
        c.host.settlesAtOnce = true;
        std::exchange(c.host.settling, nullptr)(true);
        arrive();
        arrive();
        expect("terminal-held-twice" + name, c.asked() + " " + c.host.committed,
               "きょうはいいてんきです $ ");
        c.answer({"今日はいい天気です"});
        c.press(S::Return);
        // Held for too long, or given up: it stays.
        for (const bool escape : {false, true}) {
            c.host.settlesAtOnce = false;
            c.press(undo);
            if (escape) {
                c.press(S::Escape);
            }
            std::exchange(c.host.settling, nullptr)(escape);
            c.host.settlesAtOnce = true;
            expect("terminal-stays" + name, c.state(), "$ 今日はいい天気です|");
            expect("terminal-stays-wants" + name, c.session->wantsKey(undo) ? "y" : "n", "y");
        }
        c.host.refusesKeys = true;
        c.press(undo);
        c.host.refusesKeys = false;
        expect("terminal-refused" + name, c.state(), "$ 今日はいい天気です|");
        // The key that converts it again; Escape puts it back.
        c.press(S::Henkan);
        arrive();
        expect("terminal-reconvert" + name, c.state(), "$ |今日はいい天気です");
        c.press(S::Escape);
        expect("terminal-reconvert-escape" + name, c.state(), "$ 今日はいい天気です|");
        // Something went to the terminal since, or it may not be one key each.
        c.press(S::Left);
        expect("terminal-late" + name, c.session->wantsKey(undo) ? "y" : "n", "n");
        c.write("kyouha", {"今日は"});
        c.press(Key{}); // (Insert)
        expect("terminal-insert" + name, c.session->wantsKey(undo) ? "y" : "n", "n");
        c.write("kyouha", {"今日は"});
        Key shift;
        shift.shift = shift.modifier = true;
        c.press(shift);
        expect("terminal-shift" + name, c.session->wantsKey(undo) ? "y" : "n", "y");
        c.session->forgetCommit();
        expect("terminal-focus" + name, c.session->wantsKey(undo) ? "y" : "n", "n");
        for (const char *text : {"🍣", "❤\uFE0F", "が\u3099", "ｶﾞ", "一\n二"}) {
            c.write("a", {text});
            expect(std::string("terminal-emoji ") + text, c.session->wantsKey(undo) ? "y" : "n", "n");
        }
        c.write("a", {"𠮷"});
        expect("terminal-surrogates" + name, c.session->wantsKey(undo) ? "y" : "n", "n");
        // The focus goes while the BackSpaces are on their way: nothing is lost.
        if (slow) {
            c.host.committed = "$ ";
            c.write("kyouha", {"今日は"});
            c.press(undo);
            expect("terminal-gone", c.state(), "$ |");
            c.session->reset();
            c.session->forgetCommit();
            expect("terminal-put-back", c.state(), "$ 今日は|");
        }
    }
}

void undoTests() {
    using aster::Key;
    using S = aster::Key::Sym;
    Key undo = Key::special(S::BackSpace);
    undo.ctrl = true;
    aster::SessionConfig config;
    config.enablePrediction = false;
    auto convert = [](aster::Session &session, FakeBackend &backend, const std::string &keys,
                      std::vector<std::string> candidates, std::vector<std::string> learned = {}) {
        typeKeys(session, keys);
        session.processKey(Key::special(S::Space));
        auto result = resultFor(backend.submitted.back(), std::move(candidates), std::move(learned));
        session.onResult(result);
    };
    {
        FakeBackend backend;
        FakeHost host;
        host.tells = true;
        aster::Session session(backend, host, config);
        expect("undo-nothing", session.wantsKey(undo) || session.processKey(undo) ? "y" : "n", "n");
        host.committed = "前の";
        convert(session, backend, "kisha", {"記者", "汽車", "貴社"});
        session.processKey(Key::special(S::Space));
        const std::string before = candidateTexts(host.view);
        session.processKey(Key::special(S::Return));
        expect("undo-committed", host.committed, "前の汽車");
        session.processKey(Key{}); // Control goes down
        expect("undo-wants", session.wantsKey(undo) ? "y" : "n", "y");
        expect("undo-takes", session.processKey(undo) ? "y" : "n", "y");
        expect("undo-deleted", host.committed, "前の");
        expect("undo-candidates", candidateTexts(host.view), before);
        expect("undo-selected", host.view.preeditText(), "汽車");
        expect("undo-forgets", backend.forgotten.size() == 1 ? backend.forgotten[0].second : "",
               "汽車");
        session.processKey(Key::special(S::Space));
        session.processKey(Key::special(S::Return));
        expect("undo-other", host.committed, "前の貴社");
        // Once another key is typed the commit stays.
        session.processKey(Key::special(S::Left));
        expect("undo-late", session.wantsKey(undo) || session.processKey(undo) ? "y" : "n", "n");
    }
    {
        // What was learned before stays learned.
        FakeBackend backend;
        FakeHost host;
        host.tells = true;
        aster::Session session(backend, host, config);
        convert(session, backend, "kisha", {"記者"}, {"貴社"});
        session.processKey(Key::special(S::Return));
        session.processKey(undo);
        expect("undo-keeps-learned", std::to_string(backend.forgotten.size()), "0");
        session.processKey(Key::special(S::Escape));
        session.processKey(Key::special(S::Escape));
        // Hiragana comes back as it was typed.
        typeKeys(session, "aiu");
        session.processKey(Key::special(S::Return));
        session.processKey(undo);
        expect("undo-hiragana", host.view.preeditText() + "/" + host.committed, "あいう/");
        typeKeys(session, "e");
        expect("undo-go-on", host.view.preeditText(), "あいうえ");
        // F10 gives the keys typed, as before the commit.
        for (const auto &[keys, want] : std::vector<std::pair<std::string, std::string>>{
                 {"warai", "warai"}, {"warai ", "warai"}, {"xtu", "xtu"}}) {
            session.processKey(Key::special(S::Escape));
            session.processKey(Key::special(S::Escape));
            for (const char c : keys) {
                session.processKey(c == ' ' ? Key::special(S::Space) : Key::character(c));
            }
            if (session.busy()) {
                auto result = resultFor(backend.submitted.back(), {"笑い"});
                session.onResult(result);
            }
            session.processKey(Key::special(S::Return));
            session.processKey(undo);
            session.processKey(Key::special(S::F10));
            expect("undo-f10 " + keys, host.view.preeditText(), want);
        }
    }
    {
        // An application that does not tell, or has something else there.
        FakeBackend backend;
        FakeHost host;
        aster::Session session(backend, host, config);
        typeKeys(session, "aiu");
        session.processKey(Key::special(S::Return));
        expect("undo-silent", session.wantsKey(undo) || session.processKey(undo) ? "y" : "n", "n");
        host.tells = true;
        typeKeys(session, "aiu");
        session.processKey(Key::special(S::Return));
        host.committed += "x";
        expect("undo-changed", session.wantsKey(undo) || session.processKey(undo) ? "y" : "n", "n");
        typeKeys(session, "aiu");
        session.processKey(Key::special(S::Return));
        session.forgetCommit();
        expect("undo-focus", session.wantsKey(undo) ? "y" : "n", "n");
        host.isSensitive = true;
        typeKeys(session, "aiu");
        session.processKey(Key::special(S::Return));
        expect("undo-password", session.wantsKey(undo) ? "y" : "n", "n");
    }
    {
        // Committed piece by piece: all of it comes back.
        FakeBackend backend;
        FakeHost host;
        host.tells = true;
        aster::Session session(backend, host, config);
        convert(session, backend, "kyouhaare", {"今日は晴れ"});
        Key shorter = Key::special(S::Left);
        shorter.shift = true;
        for (int i = 0; i < 2; ++i) {
            session.processKey(shorter);
            auto result = resultFor(backend.submitted.back(), {"今日は"});
            session.onResult(result);
        }
        session.processKey(Key::special(S::Return));
        expect("undo-piece", host.committed, "今日は");
        auto rest = resultFor(backend.submitted.back(), {"晴れ"});
        session.onResult(rest);
        session.processKey(Key::special(S::Return));
        expect("undo-pieces", host.committed, "今日は晴れ");
        session.processKey(undo);
        expect("undo-pieces-deleted", host.committed, "");
        expect("undo-pieces-reading", aster::toU8(backend.submitted.back().kana), "きょうはあれ");
        expect("undo-pieces-forgotten", std::to_string(backend.forgotten.size()), "2");
    }
    {
        // What a clicked prediction or the live conversion taught is taken
        // back too, unless it was learned before.
        auto last = [](const std::vector<std::pair<std::string, std::string>> &list) {
            return list.empty() ? std::string("-") : list.back().first + "=" + list.back().second;
        };
        for (const bool live : {false, true}) {
            const std::string name = live ? "-live" : "-click";
            aster::SessionConfig typing;
            typing.enablePrediction = !live;
            typing.liveConversion = live;
            for (const bool known : {false, true}) {
                FakeBackend backend;
                FakeHost host;
                host.tells = true;
                aster::Session session(backend, host, typing);
                typeKeys(session, "kyou");
                auto result = resultFor(backend.submitted.back(), {"今日"},
                                        known ? std::vector<std::string>{"今日"}
                                              : std::vector<std::string>{});
                session.onResult(result);
                if (live) {
                    session.processKey(Key::special(S::Return));
                } else {
                    session.selectCandidate(0);
                }
                expect("undo-learns" + name, host.committed + " " + last(backend.recorded),
                       "今日 きょう=今日");
                session.processKey(undo);
                expect("undo-taken-back" + name, host.committed, "");
                expect("undo-forgets" + name + (known ? "-known" : ""), last(backend.forgotten),
                       known ? "-" : "きょう=今日");
            }
            // A phrase goes into the dictionary with its marks.
            FakeBackend backend;
            FakeHost host;
            aster::Session session(backend, host, typing);
            typeKeys(session, "nippou");
            auto result = resultFor(backend.submitted.back(), {"{date} 日報"});
            session.onResult(result);
            if (live) {
                session.processKey(Key::special(S::Return));
            } else {
                session.selectCandidate(0);
            }
            Key add = Key::character('d', true);
            add.ctrl = true;
            session.processKey(add);
            expect("undo-template" + name, host.committed + " " + last(backend.added),
                   "2026/12/16 日報 にっぽう={date} 日報");
        }
    }
}

// Punctuation and symbols as the user sets them (，．, ! ?): shown and
// committed so, but read and learned as 、。.
void punctuationTests() {
    using aster::Key;
    using S = aster::Key::Sym;
    auto pair = [](const std::vector<std::pair<std::string, std::string>> &list) {
        return list.empty() ? std::string("-") : list.back().first + "=" + list.back().second;
    };
    {
        aster::SessionConfig config;
        std::string got = aster::parsePunctuation("，．", config) ? "y" : "n";
        got += aster::parsePunctuation("、", config) ? "y" : "n";
        got += aster::parsePunctuation(",.", config) ? "y" : "n";
        expect("punctuation-parse", got + aster::toU8(std::u32string{config.comma, config.period}),
               "ynn，．");
    }
    aster::SessionConfig config;
    config.enablePrediction = false;
    aster::parsePunctuation("，．", config);
    Key undo = Key::special(S::BackSpace);
    undo.ctrl = true;
    {
        FakeBackend backend;
        FakeHost host;
        host.tells = true;
        host.extras["きょうは、いいてんき。"] = {{aster::Extra::Kind::Emoticon, "(。_。)", ""}};
        aster::Session session(backend, host, config);
        typeKeys(session, "kyouha,iitenki.");
        expect("punctuation-preedit", host.view.preeditText(), "きょうは，いいてんき．");
        session.processKey(Key::special(S::Space));
        expect("punctuation-reading", aster::toU8(backend.submitted.back().kana),
               "きょうは、いいてんき。");
        auto result = resultFor(backend.submitted.back(), {"今日は、いい天気。"});
        session.onResult(result);
        expect("punctuation-candidates",
               host.view.candidates.empty() ? "-" : host.view.candidates.front().text,
               "今日は，いい天気．");
        expect("punctuation-emoticon",
               candidateTexts(host.view).find("(。_。)") != std::string::npos ? "y" : "n", "y");
        expect("punctuation-converting", host.view.preeditText(), "今日は，いい天気．");
        session.processKey(Key::special(S::Return));
        expect("punctuation-committed", host.committed, "今日は，いい天気．");
        expect("punctuation-learned", pair(backend.recorded),
               "きょうは、いいてんき。=今日は、いい天気。");
        Key add = Key::character('d', true);
        add.ctrl = true;
        session.processKey(add);
        expect("punctuation-added", pair(backend.added), "きょうは、いいてんき。=今日は、いい天気。");
        session.processKey(undo);
        expect("punctuation-undo", host.committed, "");
    }
    {
        // Emoticons stay as they are.
        FakeBackend backend;
        FakeHost host;
        host.extras["にこ"] = {{aster::Extra::Kind::Emoticon, "(^。^)", ""}};
        aster::Session session(backend, host, config);
        typeKeys(session, "niko");
        session.processKey(Key::special(S::Space));
        auto result = resultFor(backend.submitted.back(), {"二個"});
        session.onResult(result);
        const auto &list = host.view.candidates;
        const auto it = std::find_if(list.begin(), list.end(),
                                     [](const auto &c) { return c.text == "(^。^)"; });
        session.selectCandidate(it == list.end() ? 0 : static_cast<int>(it - list.begin()));
        expect("punctuation-emoticon-committed", host.committed, "(^。^)");
    }
    {
        // Committed as typed, and piece by piece.
        FakeBackend backend;
        FakeHost host;
        aster::Session session(backend, host, config);
        typeKeys(session, "hai.");
        session.processKey(Key::special(S::Return));
        expect("punctuation-kana", host.committed, "はい．");
        typeKeys(session, "a,i");
        Key shrink = Key::special(S::Left);
        shrink.shift = true;
        session.processKey(Key::special(S::Space));
        auto whole = resultFor(backend.submitted.back(), {"あ、い"});
        session.onResult(whole);
        session.processKey(shrink);
        auto first = resultFor(backend.submitted.back(), {"あ、"});
        session.onResult(first);
        expect("punctuation-piece", host.view.preeditText(), "あ，い");
        session.processKey(Key::special(S::Return));
        auto rest = resultFor(backend.submitted.back(), {"胃"});
        session.onResult(rest);
        session.processKey(Key::special(S::Return));
        expect("punctuation-pieces", host.committed, "はい．あ，胃");
    }
    {
        aster::SessionConfig half = config;
        aster::setSymbols("", true, false, half);
        aster::parsePunctuation("、。", half);
        FakeBackend backend;
        FakeHost host;
        aster::Session session(backend, host, half);
        typeKeys(session, "nani?");
        expect("symbols-half-preedit", host.view.preeditText(), "なに?");
        session.processKey(Key::special(S::Return));
        expect("symbols-half-committed", host.committed, "なに?");
    }
    {
        // A selection with ，． is read as it would be with 、。.
        FakeBackend backend;
        FakeHost host;
        host.tells = true;
        host.selected = "今日は，雨．";
        aster::Session session(backend, host, config);
        session.processKey(Key::special(S::Henkan));
        expect("punctuation-reconvert",
               backend.submitted.empty() ? "-" : aster::toU8(backend.submitted.back().kana),
               "今日は、雨。");
    }
}

// English typed by mistake with kana on (hello: へっぉ): the letters first.
void englishTests() {
    using aster::Key;
    using S = aster::Key::Sym;
    {
        aster::WordList words;
        words.assign("the\nHello\nmade\n");
        expect("english-rank",
               std::to_string(words.rank("hello").value_or(9)) +
                   std::to_string(words.rank("Made").value_or(9)) +
                   std::to_string(words.rank("hell").value_or(9)),
               "129");
        std::string natural;
        for (const char *typed : {"hello", "the", "made", "kyouha", "dhi", "att", "tottemo"}) {
            natural += aster::isNaturalReading(aster::readingOf(typed)) ? "y" : "n";
        }
        expect("english-natural", natural, "nnyyyny");
    }
    aster::SessionConfig config;
    config.enablePrediction = false;
    auto convert = [](aster::Session &session, FakeBackend &backend, FakeHost &host,
                      const std::string &keys, std::vector<std::string> candidates) {
        typeKeys(session, keys);
        session.processKey(Key::special(S::Space));
        const std::string before = host.view.preeditText();
        if (backend.submitted.back().kind == aster::RequestKind::English) {
            auto none = resultFor(backend.submitted.back(), {});
            session.onResult(none);
        }
        auto result = resultFor(backend.submitted.back(), std::move(candidates));
        session.onResult(result);
        return before;
    };
    {
        FakeBackend backend;
        FakeHost host;
        host.words.assign("the\nhello\nmade\n");
        aster::Session session(backend, host, config);
        expect("english-before", convert(session, backend, host, "hello", {"へっぉ"}), "hello");
        expect("english-first", candidateTexts(host.view).substr(0, 6), "hello,");
        expect("english-comment", host.view.candidates.empty() ? "" : host.view.candidates[0].comment,
               "英単語");
        session.processKey(Key::special(S::Return));
        expect("english-committed", host.committed, "hello");
        expect("english-not-learned", std::to_string(backend.recorded.size()), "0");
        // Japanese that is also English stays Japanese.
        host.committed.clear();
        convert(session, backend, host, "made", {"まで", "迄"});
        session.processKey(Key::special(S::Return));
        expect("english-japanese", host.committed, "まで");
        // Not in the list: as before.
        host.committed.clear();
        convert(session, backend, host, "hellp", {"へっp"});
        expect("english-unknown", candidateTexts(host.view).find("hellp") == 0 ? "y" : "n", "n");
        session.processKey(Key::special(S::Escape));
        session.processKey(Key::special(S::Escape));
    }
    {
        aster::SessionConfig off = config;
        off.correctEnglish = false;
        FakeBackend backend;
        FakeHost host;
        host.words.assign("hello\n");
        aster::Session session(backend, host, off);
        expect("english-off", convert(session, backend, host, "hello", {"へっぉ"}), "へっぉ");
    }
    {
        // Taken back and committed again: still not learned.
        FakeBackend backend;
        FakeHost host;
        host.tells = true;
        host.words.assign("hello\njava\n");
        aster::Session session(backend, host, config);
        convert(session, backend, host, "hello", {"へっぉ"});
        session.processKey(Key::special(S::Return));
        Key undo = Key::special(S::BackSpace);
        undo.ctrl = true;
        session.processKey(undo);
        expect("english-undone", host.committed + host.view.preeditText(), "hello");
        session.processKey(Key::special(S::Return));
        expect("english-undo-not-learned", host.committed + std::to_string(backend.recorded.size()),
               "hello0");
        // What was chosen before comes first, but not the kana as they are.
        for (const std::string learned : {"ジャヴァ", "じゃゔぁ"}) {
            typeKeys(session, "java");
            session.processKey(Key::special(S::Space));
            auto none = resultFor(backend.submitted.back(), {});
            session.onResult(none);
            auto result = resultFor(backend.submitted.back(), {learned});
            result.learned = {learned};
            session.onResult(result);
            expect("english-learned", candidateTexts(host.view).substr(0, learned.size() + 5),
                   learned == "ジャヴァ" ? "ジャヴァ,java" : "java,じゃゔぁ");
            session.processKey(Key::special(S::Escape));
            session.processKey(Key::special(S::Escape));
        }
    }
}

// English words among romaji (kyouhagithubnipushsuru): the backend finds them.
void mixedTests() {
    using aster::Key;
    using S = aster::Key::Sym;
    {
        std::string may;
        for (const char *reading : {"きょうは", "ぎてゅb", "へっぉ", "10ー4・2=", "12がつ", "5km",
                                    "ゔぁいおりん", "あ、ぃ"}) {
            may += aster::mayHaveEnglish(aster::toU32(reading)) ? "y" : "n";
        }
        expect("mixed-may", may, "nyynnyyy");
        aster::EnglishNames names;
        names.assign("# a comment\ngithub\tGitHub\r\nnpm\tnpm\nbroken\n\tno\nempty\t\n");
        expect("mixed-names", (names.find("github") ? *names.find("github") : "-") + "," +
                                  (names.find("npm") ? *names.find("npm") : "-") + "," +
                                  (names.find("broken") || names.find("empty") || names.find("")
                                       ? "?" : "-"),
               "GitHub,npm,-");
    }
    {
        // With a tiny dictionary.
        const char *pos = "0 BOS/EOS,*,*,*,*,*,*\n1 名詞,一般,*,*,*,*,*\n"
                          "2 助詞,格助詞,一般,*,*,*,*\n3 記号,一般,*,*,*,*,*\n"
                          "4 名詞,サ変接続,*,*,*,*,*\n5 動詞,自立,*,*,サ変・スル,基本形,*\n";
        const int costs[6][6] = {{0, 0, 4000, 0, 0, 2000},   {0, 3000, 0, 0, 3000, 5000},
                                 {3000, 0, 2000, 0, 0, 0},   {0, 0, 0, 0, 0, 0},
                                 {0, 3000, 0, 0, 3000, 0},   {0, 3000, 3000, 0, 3000, 3000}};
        std::string connectionText = "6\n";
        for (const auto &row : costs) {
            for (const int c : row) connectionText += std::to_string(c) + "\n";
        }
        aster::Connection connection;
        connection.assign(connectionText, pos);
        const auto path = std::filesystem::temp_directory_path() / "aster-test-mixed.tsv";
        std::vector<std::string> rows = {"きょう\t今日\t3000\t1\t1", "は\tは\t100\t2\t2",
                                         "に\tに\t100\t2\t2",       "を\tを\t100\t2\t2",
                                         "する\tする\t1000\t5\t5",   "ほん\t本\t3000\t1\t1",
                                         "ばいおりん\tバイオリン\t4000\t1\t1",
                                         "ゔぁいおりん\tヴァイオリン\t4000\t1\t1",
                                         "ありがとう\t有難う\t2000\t1\t1"};
        std::sort(rows.begin(), rows.end());
        {
            std::ofstream out(path, std::ios::binary);
            for (const auto &row : rows) out << row << '\n';
        }
        {
            aster::Dictionary dictionary;
            dictionary.load(path.string());
            const aster::LatticeConverter lattice(dictionary, connection);
            aster::WordList words;
            words.assign("the\npush\npull\nrequest\nhub\napple\ntou\n");
            aster::EnglishNames names;
            names.assign("github\tGitHub\nkm\tkm\n");
            aster::UserDictionary user;
            user.assign("fcitx\tFcitx 5\t固有名詞\n");
            const aster::MixedData data{&dictionary, &connection, &lattice, &user, &words, &names};
            for (const auto &[typed, want] : {
                     std::pair("kyouhagithubnipushsuru", "きょうはgithubにpushする/GitHub,push"),
                     std::pair("pullrequestwosuru", "pullrequestをする/pull request"),
                     std::pair("honnapple", "ほんapple/apple"),
                     std::pair("honapplewo", "ほんappleを/apple"), // (n before a vowel)
                     std::pair("fcitxha", "fcitxは/Fcitx 5"),        // the user's
                     std::pair("5kmha", "5kmは/km"),
                     std::pair("github", "github/GitHub"),
                     std::pair("vaiorinwo", "-"),  // a word of Japanese
                     std::pair("arigtou", "-"),    // a slip: an a is missing
                     std::pair("kyouhawwww", "-"), // laughing
                     std::pair("kyouha", "-"), std::pair("ok", "-")}) {
                const auto found = aster::findEnglish(typed, data);
                std::string got = found ? aster::toU8(found->reading) + "/" : "-";
                for (size_t i = 0; found && i < found->words.size(); ++i) {
                    got += (i ? "," : "") + found->words[i].written;
                }
                expect(std::string("mixed-") + typed, got, want);
            }
            // In chords: by the letters as they were pressed.
            for (const auto &[keys, want] : {
                     std::pair("kyo u ha g i t h ub ni p us h su ru", "きょうはgithubにpushする"),
                     std::pair("ho n ap p l e ow", "ほんappleを"),
                     std::pair("ow su ru", "-"), std::pair("a ri ga to u", "-")}) {
                aster::TypedKeys typed;
                typed.chorded = true;
                std::istringstream chords(keys);
                for (std::string letters; chords >> letters;) {
                    for (const auto &chord : aster::readChord(letters)) {
                        typed.chords.push_back({typed.keys.size(), chord.romaji, chord.pressed, chord.gap});
                        typed.keys += chord.romaji;
                    }
                }
                const auto found = aster::findEnglish(typed, data);
                expect(std::string("mixed-chords-") + keys, found ? aster::toU8(found->reading) : "-", want);
            }
        }
        std::error_code ec;
        std::filesystem::remove(path, ec);
    }
    aster::SessionConfig config;
    config.enablePrediction = false;
    // The answer of the backend: the reading, and the words.
    auto answer = [](aster::Session &session, FakeBackend &backend, const std::string &reading,
                     std::vector<std::string> words, std::vector<std::string> written) {
        auto result = resultFor(backend.submitted.back(), std::move(words), std::move(written));
        result.kana = aster::toU32(reading);
        result.length = result.kana.size();
        session.onResult(result);
    };
    auto converted = [](aster::Session &session, FakeBackend &backend,
                        std::vector<std::string> candidates, std::vector<std::string> learned = {}) {
        auto result = resultFor(backend.submitted.back(), std::move(candidates), std::move(learned));
        session.onResult(result);
    };
    auto asked = [](const FakeBackend &backend) {
        const auto &request = backend.submitted.back();
        return std::string(request.kind == aster::RequestKind::English ? "English " : "") +
               aster::toU8(request.kana);
    };
    {
        FakeBackend backend;
        FakeHost host;
        host.tells = true;
        aster::Session session(backend, host, config);
        typeKeys(session, "kyouhagithubnipushsuru");
        session.processKey(Key::special(S::Space));
        expect("mixed-ask", asked(backend), "English kyouhagithubnipushsuru");
        expect("mixed-wait", host.view.aux, "変換中…");
        session.processKey(Key::special(S::Return)); // waits for both answers
        answer(session, backend, "きょうはgithubにpushする", {"github", "push"}, {"GitHub", "push"});
        expect("mixed-convert", asked(backend), "きょうはgithubにpushする");
        expect("mixed-queued", host.committed, "");
        converted(session, backend, {"今日はgithubにpushする", "京はgithubにpushする"});
        expect("mixed-committed", host.committed, "今日はgithubにpushする");
        expect("mixed-learned", backend.recorded.empty() ? "" : backend.recorded[0].first,
               "きょうはgithubにpushする");
        // Taken back: the candidates are there again, with the usual spelling
        // second and the keys as they were typed.
        Key undo = Key::special(S::BackSpace);
        undo.ctrl = true;
        session.processKey(undo);
        expect("mixed-candidates", candidateTexts(host.view),
               "今日はgithubにpushする,今日はGitHubにpushする,京はgithubにpushする,"
               "きょうはgithubにpushする,キョウハgithubニpushスル,ｷｮｳﾊgithubﾆpushｽﾙ,"
               "きょうはｇｉｔｈｕｂにｐｕｓｈする,kyouhagithubnipushsuru,");
        expect("mixed-aux", host.view.aux, "きょうはgithubにpushする  [1/8]");
        session.processKey(Key::special(S::F10));
        expect("mixed-f10", host.view.preeditText(), "kyouhagithubnipushsuru");
        // Back to typing: the words are there, and are not asked for again.
        session.processKey(Key::special(S::Escape));
        expect("mixed-back", host.view.preeditText(), "きょうはgithubにpushする");
        session.processKey(Key::special(S::Space));
        expect("mixed-again", asked(backend), "きょうはgithubにpushする");
        converted(session, backend, {"今日はgithubにpushする"});
        expect("mixed-again-written", candidateTexts(host.view).substr(0, 57),
               "今日はgithubにpushする,今日はGitHubにpushする");
        session.processKey(Key::special(S::Escape));
        session.processKey(Key::special(S::Escape));
        expect("mixed-escape", host.view.preeditText(), "");
    }
    {
        // A word by itself: the kana may be meant, too.
        FakeBackend backend;
        FakeHost host;
        host.words.assign("google\n");
        aster::Session session(backend, host, config);
        typeKeys(session, "google");
        session.processKey(Key::special(S::Space));
        expect("mixed-alone-wait", asked(backend) + " " + host.view.preeditText(),
               "English google google");
        answer(session, backend, "google", {"google"}, {"Google"});
        expect("mixed-alone-convert", asked(backend), "ごおgぇ");
        converted(session, backend, {"語をgぇ"});
        expect("mixed-alone", candidateTexts(host.view).substr(0, 24), "google,Google,語をgぇ");
        session.processKey(Key::special(S::Space));
        session.processKey(Key::special(S::Return));
        expect("mixed-alone-written", host.committed + std::to_string(backend.recorded.size()),
               "Google1");
        // It comes first the next time, until google is chosen again.
        for (const bool again : {false, true}) {
            backend.recorded.clear();
            typeKeys(session, "google");
            session.processKey(Key::special(S::Space));
            answer(session, backend, "google", {"google"}, {"Google"});
            converted(session, backend, {"語をgぇ"}, {"Google"});
            expect("mixed-alone-learned", candidateTexts(host.view).substr(0, 14), "Google,google,");
            if (again) session.processKey(Key::special(S::Space));
            session.processKey(Key::special(S::Return));
            expect("mixed-alone-again", backend.recorded.empty() ? "" : backend.recorded[0].second,
                   again ? "google" : "Google");
        }
    }
    {
        // Not known (or the server is of another version): converted as it is.
        FakeBackend backend;
        FakeHost host;
        aster::Session session(backend, host, config);
        typeKeys(session, "kyouhagithubni");
        session.processKey(Key::special(S::Space));
        auto old = resultFor(backend.submitted.back(), {"kyouhagithubni"}, {"kyouhagithubni"});
        old.kind = aster::RequestKind::Conversion;
        session.onResult(old);
        expect("mixed-old-server", asked(backend), "きょうはぎてゅbに");
        converted(session, backend, {"今日はぎてゅbに"});
        session.processKey(Key::special(S::Return));
        expect("mixed-old-committed", host.committed, "今日はぎてゅbに");
        // Escape while it is asked for.
        host.committed.clear();
        typeKeys(session, "kyouhagithubni");
        session.processKey(Key::special(S::Space));
        const auto late = backend.submitted.back();
        session.processKey(Key::special(S::Escape));
        expect("mixed-cancelled", host.view.preeditText() + host.view.aux, "きょうはぎてゅbに");
        auto result = resultFor(late, {"github"}, {"GitHub"});
        result.kana = U"きょうはgithubに";
        session.onResult(result);
        expect("mixed-late", host.view.preeditText() + host.view.aux, "きょうはぎてゅbに");
        session.processKey(Key::special(S::Escape));
        // Japanese is not asked about; a word that was corrected is.
        typeKeys(session, "kyouha");
        session.processKey(Key::special(S::Space));
        expect("mixed-japanese", asked(backend), "きょうは");
        session.processKey(Key::special(S::Escape));
        session.processKey(Key::special(S::Escape));
        typeKeys(session, "kyouhagitb");
        session.processKey(Key::special(S::BackSpace));
        typeKeys(session, "hub");
        session.processKey(Key::special(S::Space));
        expect("mixed-edited", asked(backend), "English kyouhagithub");
        session.processKey(Key::special(S::Escape));
        session.processKey(Key::special(S::Escape));
    }
    // Live conversion.
    config.liveConversion = true;
    config.enablePrediction = true;
    // The answer for the first `length` keys.
    auto answerLive = [](aster::Session &session, FakeBackend &backend, const std::string &reading,
                         size_t length, std::vector<std::string> words,
                         std::vector<std::string> written) {
        auto result = resultFor(backend.submitted.back(), std::move(words), std::move(written));
        result.kana = aster::toU32(reading);
        result.length = length;
        session.onResult(result);
    };
    {
        FakeBackend backend;
        FakeHost host;
        host.tells = true;
        aster::Session session(backend, host, config);
        typeKeys(session, "kyouha");
        converted(session, backend, {"今日は"});
        typeKeys(session, "gi");
        converted(session, backend, {"今日は義"});
        // Not asked about before the kana are odd; then with the letters that
        // are no kana yet.
        const size_t before = backend.submitted.size();
        typeKeys(session, "th");
        expect("live-mixed-natural", std::to_string(backend.submitted.size() - before) + " " +
                                         host.view.preeditText(), "0 今日は義th");
        typeKeys(session, "u");
        expect("live-mixed-ask", asked(backend), "English kyouhagithu\uee01");
        answerLive(session, backend, "きょうはgithu", 11, {"githu"}, {"githu"});
        converted(session, backend, {"今日はgithu"});
        expect("live-mixed-beginning", host.view.preeditText(), "今日はgithu");
        typeKeys(session, "b");
        expect("live-mixed-ask-rest", asked(backend), "English kyouhagithu\uee01b");
        expect("live-mixed-meanwhile", host.view.preeditText(), "今日はgithub");
        answerLive(session, backend, "きょうはgithub", 12, {"github"}, {"GitHub"});
        expect("live-mixed-convert", asked(backend), "きょうはgithub");
        converted(session, backend, {"今日はgithub", "京はgithub"});
        expect("live-mixed-shown", host.view.preeditText(), "今日はgithub");
        expect("live-mixed-no-predictions", asked(backend), "きょうはgithub");
        // A consonant after it: nothing else to convert.
        typeKeys(session, "n");
        expect("live-mixed-consonant", asked(backend), "English kyouhagithub\uee01n");
        const size_t requests = backend.submitted.size();
        answerLive(session, backend, "きょうはgithub", 12, {"github"}, {"GitHub"});
        expect("live-mixed-same", std::to_string(backend.submitted.size() - requests) + " " +
                                      host.view.preeditText(), "0 今日はgithubn");
        // The letters at the end become a kana: what was there before that is
        // shown until the answer is there.
        typeKeys(session, "i");
        expect("live-mixed-kana", asked(backend), "English kyouhagithubni\uee01");
        expect("live-mixed-kana-meanwhile", host.view.preeditText(), "今日はgithubに");
        // Enter waits for both answers, and commits what the last one gives.
        session.processKey(Key::special(S::Return));
        expect("live-mixed-waits", host.committed + host.view.aux, "変換中…");
        answerLive(session, backend, "きょうはgithubに", 14, {"github"}, {"GitHub"});
        expect("live-mixed-waits-still", host.committed + host.view.aux, "変換中…");
        converted(session, backend, {"今日はgithubに"});
        expect("live-mixed-committed", host.committed, "今日はgithubに");
        expect("live-mixed-learned",
               backend.recorded.empty() ? "" : backend.recorded.back().first + "=" +
                                                   backend.recorded.back().second,
               "きょうはgithubに=今日はgithubに");
        // Taken back: the word is in what is composed, and is not asked for.
        Key undo = Key::special(S::BackSpace);
        undo.ctrl = true;
        session.processKey(undo);
        expect("live-mixed-undo", asked(backend) + " " + host.committed, "きょうはgithubに ");
        expect("live-mixed-forgotten", backend.forgotten.empty() ? "" : backend.forgotten.back().first,
               "きょうはgithubに");
        converted(session, backend, {"今日はgithubに"});
        session.processKey(Key::special(S::Space));
        converted(session, backend, {"今日はgithubに"});
        expect("live-mixed-undo-written", candidateTexts(host.view).substr(0, 37),
               "今日はgithubに,今日はGitHubに");
        session.processKey(Key::special(S::Escape));
        session.processKey(Key::special(S::Escape));
    }
    {
        // A word by itself, with other text learned for its kana or not.
        for (const bool learned : {false, true}) {
            FakeBackend backend;
            FakeHost host;
            host.tells = true;
            aster::Session session(backend, host, config);
            typeKeys(session, "googl");
            answerLive(session, backend, "", 0, {}, {}); // none yet
            expect("live-alone-none", asked(backend), "ごおg");
            converted(session, backend, {"語をg"});
            expect("live-alone-letters", host.view.preeditText(), "語をgl");
            typeKeys(session, "e");
            expect("live-alone-meanwhile", host.view.preeditText(), "語をgぇ");
            answerLive(session, backend, "google", 6, {"google"}, {"Google"});
            expect("live-alone-convert", asked(backend), "ごおgぇ");
            converted(session, backend, {"語をgぇ"},
                      learned ? std::vector<std::string>{"Google"} : std::vector<std::string>{});
            expect("live-alone-shown", host.view.preeditText(), learned ? "Google" : "google");
            session.processKey(Key::special(S::Return));
            expect("live-alone-committed",
                   host.committed + std::to_string(backend.recorded.size()),
                   learned ? "Google1" : "google0");
            Key undo = Key::special(S::BackSpace);
            undo.ctrl = true;
            session.processKey(undo);
            expect("live-alone-undo", asked(backend), "English google\uee01");
            session.processKey(Key::special(S::Escape));
        }
    }
    {
        // Committed for the focus went elsewhere, with letters after the word;
        // and a server that does not know the request.
        FakeBackend backend;
        FakeHost host;
        aster::Session session(backend, host, config);
        typeKeys(session, "githubwos");
        answerLive(session, backend, "githubを", 8, {"github"}, {"GitHub"});
        converted(session, backend, {"githubを"});
        expect("live-mixed-rest", host.view.preeditText(), "githubをs");
        session.reset();
        expect("live-mixed-reset", host.committed, "githubをs");
        host.committed.clear();
        typeKeys(session, "githu");
        auto old = resultFor(backend.submitted.back(), {"githu"}, {"githu"});
        old.kind = aster::RequestKind::Conversion;
        session.onResult(old);
        expect("live-mixed-old-server", asked(backend), "ぎてゅ");
        converted(session, backend, {"儀てゅ"});
        expect("live-mixed-old-shown", host.view.preeditText(), "儀てゅ");
        expect("live-mixed-old-predictions",
               std::to_string(static_cast<int>(backend.submitted.back().kind)), "1");
        // っ before the consonant that makes it is as good as any kana.
        session.processKey(Key::special(S::Escape));
        typeKeys(session, "kitt");
        expect("live-mixed-doubled", asked(backend), "きっ");
        session.processKey(Key::special(S::Escape));
    }
}

// Addresses, names of files and numbers are typed as they are (3.14, main.cpp).
void tokenTests() {
    using aster::Key;
    using S = aster::Key::Sym;
    {
        std::string kept;
        for (const char *keys : {"3.14", "2,3", "1,000", "1,234,567", "1,0000", "-5", "12/25", "3-4", "5-",
                                 "03-1234-5678", "3.", "3..5", "1.234,567", "100,00", "1/2/3"}) {
            for (const bool symbol : aster::symbolsOfNumber(keys)) kept += symbol ? "x" : ".";
            kept += " ";
        }
        expect("number-symbols", kept,
               ".x.. ... .x... .x...x... ...... x. ..x.. .x. .. ..x....x.... .. .... .x....... ...... .x.x. ");
    }
    // What the keys make; <: BackSpace, { and }: the caret left and right.
    auto typed = [](const std::string &keys, bool keep = true) {
        aster::Composer composer;
        composer.setKeepTyped(keep);
        for (const char c : keys) {
            c == '<'   ? composer.backspace()
            : c == '{' ? composer.moveLeft()
            : c == '}' ? composer.moveRight()
                       : composer.insert(c);
        }
        return aster::toU8(composer.displayText());
    };
    for (const auto &[keys, want] : {
             std::pair("3.14", "3.14"), std::pair("2,3niti", "2、3にち"), std::pair("1,000", "1,000"),
             std::pair("1,00", "1、00"), std::pair("-5do", "-5ど"), std::pair("a-", "あー"),
             std::pair("5-", "5ー"), std::pair("12/25ni", "12/25に"), std::pair("12/", "12・"),
             std::pair("z/", "・"), std::pair("12:30-13:00", "12:30-13:00"), std::pair("12:-5", "12:ー5"),
             std::pair(".21.1v0", "。21.1v0"), std::pair("1.5n3.2", "1.5ん3.2"),
              std::pair("3.a", "3。あ"), std::pair("a.5", "あ。5"),
             // A key less, and what is there already.
             std::pair("3.1<", "3。"), std::pair("3.1<<", "3"), std::pair("3.1<4", "3.4"),
             std::pair("1,000<", "1、00"), std::pair("12/25{{}", "12/25"), std::pair("12/25{{1", "12/125"),
             std::pair("12.{}5", "12。5"), // (the 。 is one by then)
             // From https:// and ~/ on there is no romaji, up to an end that is none either.
             std::pair("https:/", "hっtps:・"), std::pair("https://", "https://"),
             std::pair("https://github.com/", "https://github.com/"),
             std::pair("konohttps://a.jp", "このhttps://a.jp"), std::pair("~/.config/", "~/.config/"),
             std::pair("./a", "./a"), std::pair("../ka", "../ka"), std::pair("--no", "--no"),
             std::pair("a--no", "あーーの"), std::pair("a./a", "あ。・あ"), std::pair("c:\\ka", "c:\\ka"),
             std::pair("https://<", "hっtps:・"), std::pair("https://a<<", "hっtps:・"),
             std::pair("https://ab{<c", "https://cb"), std::pair("ky<a", "か"), std::pair("nn<", "")}) {
        expect(std::string("token-typed-") + keys, typed(keys), want);
    }
    expect("token-typed-off", typed("3.14", false) + typed("https://a", false), "3。14hっtps:・・あ");
    {
        std::string of;
        auto rank = [](const std::string &word) {
            return word == "main" || word == "x" ? std::optional<size_t>(9) : std::nullopt;
        };
        for (const char *keys : {"kyouha", "main.cpp", "3.14", "v0.21", "x86_64", "kyou.kaeru", "origin/main",
                                 "npmjs.com", "karada.kara", "sugo--i", "git--no-verify", "sha-256"}) {
            of += aster::mayHaveToken(keys) ? "m" : "-";
            of += aster::showsToken(keys) ? "s" : "-";
            of += aster::isWholeToken(keys, rank) ? "w" : "-";
            of += " ";
        }
        expect("token-may", of, "--- m-w --- m-w m-w m-- msw msw m-- m-- ms- msw ");
        expect("token-is", std::string(aster::isToken("main.cpp") ? "y" : "n") + (aster::isToken("v3") ? "y" : "n") +
                               (aster::isToken("push") ? "y" : "n"),
               "yyn");
    }
    {
        // With a tiny dictionary.
        const char *pos = "0 BOS/EOS,*,*,*,*,*,*\n1 名詞,一般,*,*,*,*,*\n"
                          "2 助詞,格助詞,一般,*,*,*,*\n3 記号,一般,*,*,*,*,*\n"
                          "4 名詞,サ変接続,*,*,*,*,*\n5 動詞,自立,*,*,サ変・スル,基本形,*\n";
        const int costs[6][6] = {{0, 0, 4000, 0, 0, 2000},   {0, 3000, 0, 0, 3000, 5000},
                                 {3000, 0, 2000, 0, 0, 0},   {0, 0, 0, 0, 0, 0},
                                 {0, 3000, 0, 0, 3000, 0},   {0, 3000, 3000, 0, 3000, 3000}};
        std::string connectionText = "6\n";
        for (const auto &row : costs) {
            for (const int c : row) connectionText += std::to_string(c) + "\n";
        }
        aster::Connection connection;
        connection.assign(connectionText, pos);
        const auto path = std::filesystem::temp_directory_path() / "aster-test-tokens.tsv";
        std::vector<std::string> rows = {"きょう\t今日\t3000\t1\t1", "は\tは\t100\t2\t2",
                                         "に\tに\t100\t2\t2",       "を\tを\t100\t2\t2",
                                         "の\tの\t100\t2\t2",       "で\tで\t100\t2\t2",
                                         "する\tする\t1000\t5\t5",   "からだ\t体\t3000\t1\t1",
                                         "しお\t塩\t3000\t1\t1",     "まいん\tマイン\t6000\t1\t1",
                                         "こむ\t込む\t3000\t1\t1",   "すごい\t凄い\t3000\t1\t1"};
        std::sort(rows.begin(), rows.end());
        {
            std::ofstream out(path, std::ios::binary);
            for (const auto &row : rows) out << row << '\n';
        }
        {
            aster::Dictionary dictionary;
            dictionary.load(path.string());
            const aster::LatticeConverter lattice(dictionary, connection);
            aster::WordList words;
            words.assign("the\nmain\nuser\nname\ntext\ndecoder\nserver\ntest\nopen\n");
            aster::EnglishNames names;
            names.assign("github\tGitHub\n");
            aster::MixedData data{&dictionary, &connection, &lattice, nullptr, &words, &names, true, true};
            auto read = [&](const char *keys) {
                const auto found = aster::findEnglish(keys, data);
                std::string got = found ? aster::toU8(found->reading) + "/" : "-";
                for (size_t i = 0; found && i < found->words.size(); ++i) {
                    got += (i ? "," : "") + found->words[i].written;
                }
                return got;
            };
            for (const auto &[keys, want] : {
                     std::pair("main.cppwosuru", "main.cppをする/main.cpp"),
                     std::pair("kyouhamain.cppwo", "きょうはmain.cppを/main.cpp"),
                     std::pair("githubnomain.cppwo", "githubのmain.cppを/GitHub,main.cpp"),
                     std::pair("textdecoder.js", "textdecoder.js/textdecoder.js"),
                     std::pair("v0.21.1wosuru", "v0.21.1をする/v0.21.1"),
                     std::pair("openai.comni", "openai.comに/openai.com"),
                     std::pair("user@example.comni", "user@example.comに/user@example.com"),
                     std::pair("https://github.com/wosuru", "https://github.com/をする/https://github.com/"),
                     std::pair("user_namewosuru", "user_nameをする/user_name"),
                     std::pair("/usr/binni", "/usr/binに//usr/bin"),
                     std::pair("192.168.0.1ni", "-"), // (a number, as the composer has it)
                     std::pair("utf-8desuru", "utf-8でする/utf-8"),
                     // Japanese with the symbols that these have.
                     std::pair("karada.komu", "-"), std::pair("sio/karada", "-"),
                     std::pair("sugo--i", "-"), std::pair("kyouha.main", "-")}) {
                expect(std::string("token-") + keys, read(keys), want);
            }
            data.tokens = false;
            expect("token-off", read("main.cppwosuru"), "-");
            data.tokens = true;
            // A period that may be in one that goes on, or end a sentence.
            auto before = [&](const char *keys) {
                return aster::nameBeforePeriod(std::string(keys), data).value_or("-");
            };
            for (const auto &[keys, want] : {
                     std::pair("main.", "main"), std::pair("githubnomain.", "main"),
                     std::pair("test.", "test"), // (as one with letters, though these are asked for otherwise)
                     std::pair("karada.", "-"), std::pair("sugoi.", "-"),
                     std::pair("kyouhasugoi.", "-"), std::pair("githubwosuru.", "-"),
                     std::pair("main", "-"), std::pair("main?", "-"), std::pair("", "-"),
                     std::pair(".", "-")}) {
                expect(std::string("period-") + keys, before(keys), want);
            }
            data.tokens = false;
            expect("period-off", before("main."), "-");
            data.tokens = true;
            data.english = false; // the one without the other
            expect("token-without-english", read("main.cppwosuru") + " " + read("githubnisuru"),
                   "main.cppをする/main.cpp -");
        }
        std::error_code ec;
        std::filesystem::remove(path, ec);
    }
    aster::SessionConfig config;
    config.enablePrediction = false;
    auto asked = [](const FakeBackend &backend) {
        if (backend.submitted.empty()) return std::string("nothing");
        const auto &request = backend.submitted.back();
        return std::string(request.kind == aster::RequestKind::English ? "English " : "") +
               aster::toU8(request.kana);
    };
    // The words found in the first `length` keys of the last request.
    auto answer = [](aster::Session &session, FakeBackend &backend, const std::string &reading, size_t length,
                     std::vector<std::string> words) {
        auto result = resultFor(backend.submitted.back(), words, words);
        result.kana = aster::toU32(reading);
        result.length = length;
        session.onResult(result);
    };
    auto converted = [](aster::Session &session, FakeBackend &backend, std::vector<std::string> candidates) {
        auto result = resultFor(backend.submitted.back(), std::move(candidates));
        session.onResult(result);
    };
    {
        // Shown as typed while typing, without live conversion too.
        FakeBackend backend;
        FakeHost host;
        host.tells = true;
        aster::Session session(backend, host, config);
        typeKeys(session, "main.c");
        expect("token-none-yet", std::to_string(backend.submitted.size()) + host.view.preeditText(), "0まいん。c");
        typeKeys(session, "p");
        expect("token-asked", asked(backend), "English main.c\uee01p");
        answer(session, backend, "main.cp", 7, {"main.cp"});
        expect("token-shown", host.view.preeditText(), "main.cp");
        typeKeys(session, "p");
        expect("token-asked-again", asked(backend) + " " + host.view.preeditText(),
               "English main.cp\uee01p main.cpp");
        answer(session, backend, "main.cpp", 8, {"main.cpp"});
        expect("token-shown-all", host.view.preeditText(), "main.cpp");
        session.processKey(Key::special(S::BackSpace));
        expect("token-one-key-less", asked(backend), "English main.c\uee01p");
        answer(session, backend, "main.cp", 7, {"main.cp"});
        expect("token-one-key-less-shown", host.view.preeditText(), "main.cp");
        typeKeys(session, "p");
        // Enter waits for the answer, and commits what is shown. Nothing is learned.
        session.processKey(Key::special(S::Return));
        expect("token-waits", host.committed, "");
        answer(session, backend, "main.cpp", 8, {"main.cpp"});
        expect("token-committed", host.committed + std::to_string(backend.recorded.size()), "main.cpp0");
        // Converted: as it is typed, whatever the kana would be.
        host.committed.clear();
        typeKeys(session, "main.cppwo");
        session.processKey(Key::special(S::Space));
        answer(session, backend, "main.cppを", 10, {"main.cpp"});
        expect("token-converted", asked(backend), "main.cppを");
        converted(session, backend, {"main.cppを"});
        session.processKey(Key::special(S::Return));
        expect("token-converted-committed", host.committed, "main.cppを");
    }
    {
        // The caret moves into it: it is text from then on.
        FakeBackend backend;
        FakeHost host;
        aster::Session session(backend, host, config);
        typeKeys(session, "main.cp");
        session.processKey(Key::special(S::Left)); // before the answer
        expect("token-left-waits", host.view.preeditText(), "まいん。cp");
        answer(session, backend, "main.cp", 7, {"main.cp"});
        expect("token-left", host.view.preeditText() + std::to_string(host.view.cursor), "main.cp6");
        typeKeys(session, "a");
        expect("token-left-typed", host.view.preeditText(), "main.cap");
        // Or a capital letter comes after it: helloWorld, docs/README.
        session.reset();
        typeKeys(session, "main.cp");
        answer(session, backend, "main.cp", 7, {"main.cp"});
        typeKeys(session, "Pa");
        expect("token-capital", host.view.preeditText(), "main.cpPa");
        session.reset();
        typeKeys(session, "main.cpP"); // before the answer
        answer(session, backend, "main.cp", 7, {"main.cp"});
        expect("token-capital-waits", host.view.preeditText(), "main.cpP");
        session.reset();
        typeKeys(session, "konodocs/README.md");
        expect("token-directory", host.view.preeditText(), "このdocs/README.md");
        session.reset();
        typeKeys(session, "a/README");
        expect("token-no-directory", host.view.preeditText(), "あ・README");
        // Or a shortcode: it stays as well.
        session.reset();
        typeKeys(session, "main.cpp");
        answer(session, backend, "main.cpp", 8, {"main.cpp"});
        typeKeys(session, "wo:");
        answer(session, backend, "main.cppを", 10, {"main.cpp"});
        expect("token-shortcode", host.view.preeditText(), "main.cppを:");
        typeKeys(session, "bu");
        expect("token-shortcode-typed", host.view.preeditText(), "main.cppを:bu");
        // A BackSpace that leaves a part of a kana (きゃ) loses no word before it.
        session.reset();
        typeKeys(session, "main.cppwokya");
        answer(session, backend, "main.cppをきゃ", 13, {"main.cpp"});
        session.processKey(Key::special(S::BackSpace));
        expect("token-part", asked(backend), "English main.cppwoki\uEE01");
    }
    {
        // An address needs no answer and no conversion.
        FakeBackend backend;
        FakeHost host;
        host.tells = true;
        aster::SessionConfig live = config;
        live.enablePrediction = true;
        for (const bool on : {false, true}) {
            live.liveConversion = on;
            backend.submitted.clear();
            host.committed.clear();
            aster::Session session(backend, host, live);
            typeKeys(session, "https://github.com/");
            const auto predictions = std::count_if(
                backend.submitted.begin(), backend.submitted.end(), [](const auto &request) {
                    return request.kind == aster::RequestKind::Prediction &&
                           request.kana.find(U'/') != std::u32string::npos;
                });
            typeKeys(session, "kata/");
            expect("address-typed", host.view.preeditText(), "https://github.com/kata/");
            expect("address-predictions", std::to_string(predictions), "0");
            session.processKey(Key::special(S::Space));
            if (backend.submitted.back().kind == aster::RequestKind::English) {
                answer(session, backend, "https://github.com/kata/", 24, {"https://github.com/kata/"});
            }
            expect("address-converted", candidateTexts(host.view).substr(0, 25) + host.view.aux.substr(0, 3),
                   "https://github.com/kata/,htt");
            session.processKey(Key::special(S::Return));
            expect("address-committed", host.committed, "https://github.com/kata/");
        }
    }
    {
        // Live conversion: the word at the end goes on, though its kana become
        // others (cp: っ), until the new conversion is there.
        aster::SessionConfig live = config;
        live.liveConversion = true;
        FakeBackend backend;
        FakeHost host;
        host.tells = true;
        aster::Session session(backend, host, live);
        typeKeys(session, "kyouhamain.cp");
        answer(session, backend, "きょうはmain.cp", 13, {"main.cp"});
        converted(session, backend, {"今日はmain.cp"});
        expect("token-live", host.view.preeditText(), "今日はmain.cp");
        typeKeys(session, "p");
        expect("token-live-goes-on", host.view.preeditText() + " " + asked(backend),
               "今日はmain.cpp English kyouhamain.cp\uee01p");
        answer(session, backend, "きょうはmain.cpp", 14, {"main.cpp"});
        expect("token-live-convert", asked(backend) + " " + host.view.preeditText(),
               "きょうはmain.cpp 今日はmain.cpp");
        typeKeys(session, "wo"); // before that is there
        expect("token-live-kana", host.view.preeditText(), "今日はmain.cppを");
        answer(session, backend, "きょうはmain.cppを", 16, {"main.cpp"});
        session.processKey(Key::special(S::Return));
        converted(session, backend, {"今日はmain.cppを"});
        expect("token-live-committed", host.committed, "今日はmain.cppを");
        // It goes on as something else.
        host.committed.clear();
        typeKeys(session, "kyouhamain.cp");
        answer(session, backend, "きょうはmain.cp", 13, {"main.cp"});
        converted(session, backend, {"今日はmain.cp"});
        typeKeys(session, "p");
        answer(session, backend, "", 0, {});
        expect("token-live-otherwise", host.view.preeditText(), "きょうはまいん。cっp");
        session.reset();
        expect("token-live-reset", host.committed, "きょうはまいん。cっp");
        // The focus goes elsewhere before the answer: what is shown is committed.
        host.committed.clear();
        typeKeys(session, "kyouhamain.cp");
        answer(session, backend, "きょうはmain.cp", 13, {"main.cp"});
        converted(session, backend, {"今日はmain.cp"});
        typeKeys(session, "p");
        session.reset();
        expect("token-live-reset-guess", host.committed, "今日はmain.cpp");
    }
    {
        // Numbers: 3・11 can be chosen for 3/11.
        FakeBackend backend;
        FakeHost host;
        aster::Session session(backend, host, config);
        typeKeys(session, "3/11");
        expect("number-typed", host.view.preeditText(), "3/11");
        session.processKey(Key::special(S::Space));
        converted(session, backend, {"3/11"});
        const std::string candidates = candidateTexts(host.view);
        expect("number-candidates", candidates.substr(0, 5) + (candidates.find("3・11,") != std::string::npos ? "y" : "n"),
               "3/11,y");
    }
    {
        // The settings of widths and symbols are not for tokens.
        FakeBackend backend;
        FakeHost host;
        host.tells = true;
        aster::SessionConfig wide = config;
        wide.alnumWidth = aster::SessionConfig::AlnumWidth::Full;
        aster::parsePunctuation("，．", wide);
        aster::Session session(backend, host, wide);
        typeKeys(session, "3.14to");
        session.processKey(Key::special(S::Return));
        typeKeys(session, "main.cppto5.");
        if (backend.submitted.back().kind == aster::RequestKind::English) {
            answer(session, backend, "main.cppと5。", 12, {"main.cpp"});
        }
        session.processKey(Key::special(S::Return));
        expect("token-widths", host.committed, "３．１４とmain.cppと５．");
    }
    {
        // Off: as before.
        aster::SessionConfig off = config;
        off.keepTyped = false;
        FakeBackend backend;
        FakeHost host;
        aster::Session session(backend, host, off);
        typeKeys(session, "3.14main.c");
        expect("token-setting-off", host.view.preeditText() + std::to_string(backend.submitted.size()),
               "3。14まいん。c0");
    }
}

// The text right of the caret goes with the requests (typing in the middle of
// a sentence), unless the context is not to be used.
void rightContextTests() {
    using aster::Key;
    using S = aster::Key::Sym;
    for (const bool use : {true, false}) {
        aster::SessionConfig config;
        config.useContext = use;
        FakeBackend backend;
        FakeHost host;
        host.after = "が良い";
        aster::Session session(backend, host, config);
        typeKeys(session, "tenki");
        const std::string predicted = backend.submitted.back().condition.rightContext;
        session.processKey(Key::special(S::Space));
        expect(std::string("right-context") + (use ? "" : "-off"),
               predicted + "," + backend.submitted.back().condition.rightContext,
               use ? "が良い,が良い" : ",");
    }
}

// Punctuation set as the user writes it, where a text is learned or looks like
// another one.
void punctuationCandidateTests() {
    using aster::Key;
    using S = aster::Key::Sym;
    const std::string face = "(。・ω・。)";
    for (const bool live : {false, true}) {
        // An emoticon stays as it is, learned or predicted too.
        aster::SessionConfig config;
        config.liveConversion = live;
        aster::parsePunctuation("，．", config);
        FakeBackend backend;
        FakeHost host;
        host.extras["かお"] = {{aster::Extra::Kind::Emoticon, face, "顔"}};
        aster::Session session(backend, host, config);
        typeKeys(session, "kao");
        auto result = resultFor(backend.submitted.back(), {face, "顔。"});
        result.learned = {face};
        session.onResult(result);
        if (live) {
            expect("emoticon-live", host.view.preeditText(), face);
            session.processKey(Key::special(S::Return));
        } else {
            expect("emoticon-predicted", candidateTexts(host.view), face + ",顔．,");
            session.processKey(Key::special(S::Space));
            result = resultFor(backend.submitted.back(), {face, "顔。"});
            result.learned = {face};
            session.onResult(result);
            expect("emoticon-learned", candidateTexts(host.view).substr(0, face.size() + 8),
                   face + ",顔．,");
            session.processKey(Key::special(S::Return));
        }
        expect("emoticon-committed", host.committed, face);
    }
    // ！ is ! by the setting, and can still be chosen.
    aster::SessionConfig config;
    config.enablePrediction = false;
    aster::setSymbols("", true, false, config);
    for (const bool second : {false, true}) {
        FakeBackend backend;
        FakeHost host;
        host.extras["びっくり"] = {{aster::Extra::Kind::Symbol, "！", ""}};
        aster::Session session(backend, host, config);
        typeKeys(session, "!");
        session.processKey(Key::special(S::Space));
        auto result = resultFor(backend.submitted.back(), {"！"});
        session.onResult(result);
        expect("half-width-candidates", candidateTexts(host.view), "!,！,");
        if (second) session.processKey(Key::special(S::Space));
        session.processKey(Key::special(S::Return));
        expect("half-width-committed", host.committed, second ? "！" : "!");
    }
    aster::Extras extras;
    expect("extras-load", extras.load(std::string(ASTER_SOURCE_DIR) + "/data/mozc-extras.tsv") ? "y" : "n", "y");
    std::string got;
    for (const char *text : {"(^。^)", "！", "今日。", "←"}) got += extras.isSymbol(text) ? "y" : "n";
    expect("extras-symbol", got, "yynn"); // (← has no punctuation)
}

// What was learned, in figures (aster-cli --stats, the settings window).
void statsTests() {
    aster::UserHistory history;
    std::vector<aster::UserHistory::Entry> entries = {
        {"きょう", "今日", 1000, 3, {}}, {"きしゃ", "記者", 900, 1, {}},
        {"にほん", "日本", 100, 3, {}}, {"あめ", "雨", 0, 1, {}}};
    history.assign(entries);
    const auto stats = history.stats(3, 1000 + 7 * 24 * 60 * 60 - 200);
    std::string top;
    for (const auto &entry : stats.top) top += entry.text + std::to_string(entry.count) + ",";
    expect("stats", std::to_string(stats.entries) + " " + std::to_string(stats.choices) + " " +
                        std::to_string(stats.lastWeek) + " " + top,
           "4 8 2 今日3,日本3,記者1,");
}

// Which models take the right context, by the name of the file (the path is
// UTF-8, and may not be one in the code page of Windows).
// Fewer threads run the model while other programs use the CPUs.
void cpuShareTests() {
    auto threads = [](std::vector<int> others, int cpus, int most) {
        std::string all;
        for (const int count : others) {
            all += std::to_string(aster::threadsBeside(count, cpus, most)) + " ";
        }
        return all;
    };
    expect("threads-beside-32", threads({-1, 0, 16, 20, 24, 32, 99}, 32, 16), "16 16 16 12 8 8 8 ");
    expect("threads-beside-8", threads({-1, 0, 4, 5, 6, 8, 99}, 8, 4), "4 4 4 3 2 2 2 ");
    // (Two are worth it even where they have to share their CPUs.)
    expect("threads-beside-4", threads({-1, 0, 3, 99}, 4, 2), "2 2 2 2 ");
    expect("threads-beside-1", threads({-1, 0, 1, 99}, 1, 1), "1 1 1 1 ");
    std::string running;
    for (const char *told : {"0.42 0.36 0.30 2/2722 1295308\n", "9.0 7.5 3.1 33/2722 5", "0 0 0 1/9 9",
                             "", "0.42 0.36"}) {
        running += std::to_string(aster::othersIn(told)) + " ";
    }
    expect("others-running", running, "1 32 0 -1 -1 ");
#ifdef __linux__
    // The threads that one starts have its slices, where the system knows them.
    utsname system{};
    int major = 0, minor = 0;
    uname(&system);
    std::sscanf(system.release, "%d.%d", &major, &minor);
    std::string slices;
    bool asked = false; // (a sandbox may not let it)
    std::thread([&slices, &asked] {
        auto slice = [] {
            std::ifstream in("/proc/thread-self/sched");
            for (std::string line; std::getline(in, line);) {
                if (line.starts_with("se.slice")) {
                    return line.substr(line.rfind(' ') + 1);
                }
            }
            return std::string("unknown");
        };
        asked = aster::askForShortSlices();
        slices = slice();
        std::thread([&] { slices += " " + slice(); }).join();
    }).join();
    const bool known = asked && std::pair(major, minor) >= std::pair(6, 12) && slices[0] != 'u';
    expect("short-slices", slices, known ? "100000 100000" : slices);
#endif
}

void modelNameTests() {
    std::string got;
    for (const char *path : {"/m/zenz-v3.2-small.gguf", "C:\\v1\\モデル\\zenz-v3.2-small.gguf",
                             "C:\\モデル\\zenz-v3.1-small.gguf", "zenz-v2.gguf", "モデル.gguf"}) {
        got += aster::Zenz::takesRightContext(path) ? "y" : "n";
    }
    expect("model-right-context", got, "yynny");
}

// Candidates the user does not want to see (Control+Shift+Delete).
void blockTests() {
    using aster::Key;
    using S = aster::Key::Sym;
    const auto path = std::filesystem::temp_directory_path() / "aster-test-blocked.tsv";
    std::filesystem::remove(path);
    {
        aster::BlockList list;
        list.assign("# comment\nねこ\t🐱\n\t嘔吐\nきょ\t今日\n");
        std::string got;
        for (const auto &[reading, text, prefix] :
             {std::tuple{"ねこ", "🐱", false}, {"いぬ", "🐱", false}, {"おうと", "嘔吐", false},
              {"きょう", "今日", false}, {"きょう", "今日", true}, {"き", "今日", true},
              {"あ", "今日", true}}) {
            got += (prefix ? list.blocksPrefix(reading, text) : list.blocks(reading, text)) ? "y"
                                                                                            : "n";
        }
        expect("block-match", got, "ynynyyn");
        aster::BlockList file;
        file.setPath(path.string());
        file.refresh();
        const bool added = file.add("ねこ", "🐱") && file.add("いぬ", "🐶");
        aster::BlockList other;
        other.setPath(path.string());
        other.refresh();
        const bool removed = other.remove("いぬ", "🐶");
        file.refresh();
        expect("block-file", std::string(added && removed ? "y" : "n") +
                                 std::to_string(file.entries().size()) +
                                 (file.blocks("ねこ", "🐱") ? "y" : "n"),
               "y1y");
        // A file that is there but cannot be read (here: a directory) is not
        // written over, and what was read stays.
        std::filesystem::remove(path);
        std::filesystem::create_directory(path);
        const bool refused = !file.add("とり", "🐦") && !file.remove("ねこ", "🐱");
        expect("block-unreadable", std::string(refused ? "y" : "n") +
                                       (std::filesystem::is_directory(path) ? "y" : "n") +
                                       std::to_string(file.entries().size()),
               "yy1");
        std::filesystem::remove(path);
    }
    aster::SessionConfig config;
    config.enablePrediction = false;
    Key block = Key::special(S::Delete);
    block.ctrl = true;
    block.shift = true;
    auto convert = [](aster::Session &session, FakeBackend &backend, const std::string &keys,
                      std::vector<std::string> candidates, std::vector<std::string> learned = {}) {
        typeKeys(session, keys);
        session.processKey(Key::special(S::Space));
        auto result = resultFor(backend.submitted.back(), std::move(candidates), std::move(learned));
        session.onResult(result);
    };
    {
        FakeBackend backend;
        FakeHost host;
        host.blocked.setPath(path.string());
        host.extras["ねこ"] = {{aster::Extra::Kind::Symbol, "🐈", ""}};
        aster::Session session(backend, host, config);
        convert(session, backend, "neko", {"猫", "寝子"}, {"寝子"});
        // The learned one comes first: block it, and it is forgotten too.
        expect("block-before", candidateTexts(host.view).rfind("寝子,猫,", 0) == 0 ? "y" : "n", "y");
        session.processKey(block);
        expect("block-gone", candidateTexts(host.view).find("寝子") == std::string::npos ? "y" : "n",
               "y");
        expect("block-forgotten", backend.forgotten.empty() ? "-" : backend.forgotten.back().second,
               "寝子");
        expect("block-notice", host.view.aux.find("今後出しません") != std::string::npos ? "y" : "n",
               "y");
        // The reading itself stays.
        while (host.view.selected >= 0 &&
               host.view.candidates[host.view.selected].text != "ねこ") {
            session.processKey(Key::special(S::Space));
        }
        session.processKey(block);
        expect("block-reading", candidateTexts(host.view).find("ねこ,") != std::string::npos ? "y" : "n",
               "y");
        session.processKey(Key::special(S::Escape));
        session.processKey(Key::special(S::Escape));
        // Next time, and in another application (the same file).
        FakeHost other;
        other.blocked.setPath(path.string());
        other.extras = host.extras;
        aster::Session again(backend, other, config);
        convert(again, backend, "neko", {"寝子", "猫"}, {"寝子"});
        expect("block-stays", candidateTexts(other.view).find("寝子") == std::string::npos ? "y" : "n",
               "y");
        again.processKey(Key::special(S::Escape));
        again.processKey(Key::special(S::Escape));
        // Another reading still has it.
        convert(again, backend, "neko", {"寝子"});
        again.processKey(Key::special(S::Escape));
        again.processKey(Key::special(S::Escape));
        convert(again, backend, "nekko", {"寝子"});
        expect("block-other-reading", candidateTexts(other.view).rfind("寝子,", 0) == 0 ? "y" : "n",
               "y");
        again.processKey(Key::special(S::Escape));
        again.processKey(Key::special(S::Escape));
        // A symbol the session adds itself.
        while (true) {
            convert(session, backend, "neko", {"猫"});
            const auto &list = host.view.candidates;
            const auto it = std::find_if(list.begin(), list.end(),
                                         [](const auto &c) { return c.text == "🐈"; });
            if (it == list.end()) {
                expect("block-symbol", "missing", "found");
                break;
            }
            while (host.view.selected >= 0 && host.view.candidates[host.view.selected].text != "🐈") {
                session.processKey(Key::special(S::Space));
            }
            session.processKey(block);
            session.processKey(Key::special(S::Escape));
            session.processKey(Key::special(S::Escape));
            convert(session, backend, "neko", {"猫"});
            expect("block-symbol", candidateTexts(host.view).find("🐈") == std::string::npos ? "y" : "n",
                   "y");
            break;
        }
    }
    {
        // Predictions leave it out too.
        aster::SessionConfig typing;
        FakeBackend backend;
        FakeHost host;
        host.blocked.assign("きょう\t今日\n");
        aster::Session session(backend, host, typing);
        typeKeys(session, "kyo");
        auto result = resultFor(backend.submitted.back(), {"今日", "京都"});
        session.onResult(result);
        expect("block-prediction", candidateTexts(host.view), "京都,");
    }
    std::filesystem::remove(path);
}

// Converting the selected text again (変換).
void reconversionTests() {
    using aster::Key;
    using S = aster::Key::Sym;
    using K = aster::RequestKind;
    const Key henkan = Key::special(S::Henkan);
    aster::SessionConfig config;
    config.enablePrediction = false;
    auto reading = [](aster::Session &session, FakeBackend &backend, const std::string &text) {
        auto result = resultFor(backend.submitted.back(), text.empty()
                                                              ? std::vector<std::string>{}
                                                              : std::vector<std::string>{text});
        session.onResult(result);
    };
    auto setUp = [](FakeHost &host, const std::string &selected) {
        host.tells = true;
        host.selected = selected;
    };
    {
        FakeBackend backend;
        FakeHost host;
        aster::Session session(backend, host, config);
        expect("reconvert-nothing", session.wantsKey(henkan) || session.processKey(henkan) ? "y" : "n",
               "n");
        for (const std::string &bad :
             {std::string("hello"), std::string("記者\n汽車"), std::string("、。"),
              aster::toU8(std::u32string(41, U'字'))}) {
            setUp(host, bad);
            expect("reconvert-bad", session.wantsKey(henkan) ? "y" : "n", "n");
        }
        setUp(host, "記者");
        host.isSensitive = true;
        expect("reconvert-password", session.wantsKey(henkan) ? "y" : "n", "n");
        host.isSensitive = false;
        expect("reconvert-wants", session.wantsKey(henkan) ? "y" : "n", "y");
        session.processKey(henkan);
        expect("reconvert-request", backend.submitted.back().kind == K::Reading
                                        ? aster::toU8(backend.submitted.back().kana)
                                        : "",
               "記者");
        expect("reconvert-untouched", std::to_string(host.deletedSelections), "0");
        session.processKey(Key::special(S::Space)); // typed ahead
        reading(session, backend, "きしゃ");
        expect("reconvert-deleted", std::to_string(host.deletedSelections), "1");
        expect("reconvert-conversion", backend.submitted.back().kind == K::Conversion
                                           ? aster::toU8(backend.submitted.back().kana)
                                           : "",
               "きしゃ");
        auto result = resultFor(backend.submitted.back(), {"記者", "汽車"});
        session.onResult(result);
        expect("reconvert-ahead", host.view.preeditText(), "汽車");
        session.processKey(Key::special(S::Return));
        expect("reconvert-commit", host.committed, "汽車");
    }
    {
        // The application asks for it (a menu of it).
        FakeBackend backend;
        FakeHost host;
        aster::Session session(backend, host, config);
        expect("reconvert-asked-can",
               std::string(session.canReconvert("記者") ? "y" : "n") +
                   (session.canReconvert("kyouha") ? "y" : "n") +
                   (session.canReconvert("hello") ? "y" : "n") + (session.canReconvert("") ? "y" : "n"),
               "yynn");
        expect("reconvert-asked-nothing", session.reconvert() ? "y" : "n", "n");
        setUp(host, "記者");
        expect("reconvert-asked", session.reconvert() && session.busy() &&
                                          backend.submitted.back().kind == K::Reading
                                      ? "y"
                                      : "n",
               "y");
        expect("reconvert-asked-busy", session.reconvert() ? "y" : "n", "n");
        reading(session, backend, "きしゃ");
        auto result = resultFor(backend.submitted.back(), {"記者", "汽車"});
        session.onResult(result);
        expect("reconvert-asked-converted", host.view.preeditText(), "記者");
        expect("reconvert-asked-composing", session.reconvert() ? "y" : "n", "n");
        session.processKey(Key::special(S::Space));
        session.processKey(Key::special(S::Return));
        expect("reconvert-asked-commit", host.committed, "汽車");
        host.isSensitive = true;
        setUp(host, "記者");
        expect("reconvert-asked-password",
               session.canReconvert("記者") || session.reconvert() ? "y" : "n", "n");
    }
    {
        // What was offered after a commit goes with it, and an older commit is not
        // taken back any more.
        FakeBackend backend;
        FakeHost host;
        host.tells = true;
        aster::SessionConfig next = config;
        next.predictNext = true;
        aster::Session session(backend, host, next);
        typeKeys(session, "a");
        session.processKey(Key::special(S::Return));
        auto offered = resultFor(backend.submitted.back(), {"い"}, {"い"});
        session.onResult(offered);
        expect("reconvert-asked-offered", candidateTexts(host.view), "い,");
        host.selected = "記者";
        expect("reconvert-asked-offer", session.reconvert() ? candidateTexts(host.view) : "no", "");
        reading(session, backend, "きしゃ");
        expect("reconvert-asked-offer-reading", host.view.preeditText(), "きしゃ");
    }
    for (const bool editing : {false, true}) {
        // Escape puts the text back, also after going back to the reading.
        FakeBackend backend;
        FakeHost host;
        aster::Session session(backend, host, config);
        setUp(host, "記者");
        session.processKey(henkan);
        reading(session, backend, "きしゃ");
        auto result = resultFor(backend.submitted.back(), {"汽車"});
        session.onResult(result);
        if (editing) {
            session.processKey(Key::special(S::BackSpace));
            session.processKey(Key::special(S::BackSpace));
        }
        session.processKey(Key::special(S::Escape));
        expect("reconvert-escape", host.committed + "/" + host.view.preeditText(), "記者/");
        expect("reconvert-escape-learns", std::to_string(backend.recorded.size()), "0");
    }
    {
        // Escape while converting.
        FakeBackend backend;
        FakeHost host;
        aster::Session session(backend, host, config);
        setUp(host, "記者");
        session.processKey(henkan);
        reading(session, backend, "きしゃ");
        session.processKey(Key::special(S::Escape));
        expect("reconvert-escape-pending", host.committed + "/" + host.view.preeditText(), "記者/");
        // Focus moving away before the conversion arrives.
        setUp(host, "記者");
        host.committed.clear();
        session.processKey(henkan);
        reading(session, backend, "きしゃ");
        session.reset();
        expect("reconvert-reset", host.committed + "/" + host.view.preeditText(), "記者/");
        // And while the reading is looked up: nothing was touched yet.
        setUp(host, "記者");
        session.processKey(henkan);
        session.processKey(Key::special(S::Escape));
        expect("reconvert-escape-reading", host.committed + "/" + host.selected, "記者/記者");
        // No reading, an older server's answer, or another selection by then.
        session.processKey(henkan);
        reading(session, backend, "");
        session.processKey(henkan);
        auto old = resultFor(backend.submitted.back(), {"記者"});
        old.kind = K::Conversion;
        session.onResult(old);
        session.processKey(henkan);
        host.selected = "汽車";
        reading(session, backend, "きしゃ");
        expect("reconvert-unknown", host.selected + host.view.preeditText() +
                                        (session.busy() || session.composing() ? "y" : "n"),
               "汽車n");
        typeKeys(session, "a");
        expect("reconvert-after", host.view.preeditText(), "あ");
    }
    {
        // Letters typed while the input method was off.
        auto wants = [&](const std::string &selected, const aster::SessionConfig &with) {
            FakeBackend backend;
            FakeHost host;
            aster::Session session(backend, host, with);
            setUp(host, selected);
            if (!session.wantsKey(henkan)) {
                return std::string("-");
            }
            session.processKey(henkan);
            session.releaseKey(henkan); // (with thumb-shift it does its work then)
            if (backend.submitted.empty()) {
                return std::string("nothing");
            }
            const auto &request = backend.submitted.back();
            return (request.kind == K::Conversion ? "" : "?") + aster::toU8(request.kana) +
                   std::to_string(host.deletedSelections);
        };
        expect("letters", wants("kyouhaiitenki", config), "きょうはいいてんき1");
        expect("letters-n", wants("nihon", config), "にほん1");
        expect("letters-marks", wants("ko-hi-,", config), "こーひー、1");
        for (const char *bad : {"apple", "hello", "ka ki", " ka", "123", "-", "kak", "ka\nki"}) {
            expect(std::string("letters-bad-") + bad, wants(bad, config), "-");
        }
        expect("letters-long", wants(std::string(82, 'a'), config), "-");
        aster::SessionConfig other = config;
        other.kanaInput = true;
        expect("letters-kana", wants("t@s", other), "がと1");
        expect("letters-kana-mark", wants("y@", other), "-");
        other.thumbShift = true;
        expect("letters-thumb", wants("kisha", other), "きしゃ1");
        other = config;
        other.romajiTable = aster::RomajiTable::load(std::string(ASTER_SOURCE_DIR) + "/data/romaji-azik.tsv");
        expect("letters-azik", wants("kzji", other), "かんじ1");

        FakeBackend backend;
        FakeHost host;
        aster::Session session(backend, host, config);
        setUp(host, "kisha");
        session.processKey(henkan);
        session.processKey(Key::special(S::Escape));
        expect("letters-escape", host.committed + "/" + host.view.preeditText(), "kisha/");
        host.committed.clear();
        setUp(host, "kisha");
        session.processKey(henkan);
        auto result = resultFor(backend.submitted.back(), {"記者"});
        session.onResult(result);
        session.processKey(Key::special(S::Return));
        expect("letters-commit", host.committed, "記者");
    }
    // Nothing selected: what is left of the caret, with either key.
    Key alt = Key::character(';');
    alt.alt = true;
    struct Left {
        FakeBackend backend;
        FakeHost host;
        aster::Session session;
        Left(const aster::SessionConfig &config, const std::string &text)
            : session(backend, host, config) {
            host.tells = true;
            host.committed = text;
        }
        std::string asked() const {
            if (backend.submitted.empty()) {
                return "-";
            }
            const auto &r = backend.submitted.back();
            return (r.kind == K::Reading ? "reading " : r.kind == K::Segments ? "segments " : "") +
                   aster::toU8(r.kana);
        }
        void answer(std::vector<std::string> words, std::vector<std::string> readings = {}) {
            auto result = resultFor(backend.submitted.back(), std::move(words), std::move(readings));
            session.onResult(result);
        }
        std::string state() const { return host.committed + "[" + host.view.preeditText() + "]"; }
        std::string wants(const Key &key) { return session.wantsKey(key) ? "y" : "n"; }
    };
    for (const Key &key : {alt, henkan}) {
        const std::string name = key.alt ? "-alt" : "-henkan";
        // What was committed last, with its candidates; Escape puts it back,
        // and what was learned with it.
        Left c(config, "前の");
        typeKeys(c.session, "kisha");
        c.session.processKey(Key::special(S::Space));
        c.answer({"記者", "汽車"});
        c.session.processKey(Key::special(S::Return));
        expect("left-wants" + name, c.wants(key), "y");
        c.session.processKey(key);
        expect("left-last" + name, c.state() + candidateTexts(c.host.view).substr(0, 14),
               "前の[記者]記者,汽車,");
        c.session.processKey(Key::special(S::Escape));
        expect("left-last-escape" + name, c.state(), "前の記者[]");
        expect("left-last-learns" + name,
               std::to_string(c.backend.recorded.size()) + std::to_string(c.backend.forgotten.size()),
               "21");
        c.session.processKey(key); // (again)
        c.session.processKey(Key::special(S::Space));
        c.session.processKey(Key::special(S::Return));
        expect("left-last-other" + name, c.state(), "前の汽車[]");
        // Committed as typed: it is converted now.
        Left d(config, "");
        typeKeys(d.session, "kisha");
        d.session.processKey(Key::special(S::Return));
        d.session.processKey(key);
        expect("left-typed" + name, d.asked() + d.state(), "きしゃ[きしゃ]");
        d.session.processKey(Key::special(S::Escape));
        expect("left-typed-escape" + name, d.state(), "きしゃ[]");
        // Letters typed with the input method off.
        Left e(config, "I am kyouha,");
        expect("left-letters-wants" + name, e.wants(key), "y");
        e.session.processKey(key);
        expect("left-letters" + name, e.asked() + e.state(), "きょうは、I am [きょうは、]");
        e.session.processKey(Key::special(S::Escape));
        expect("left-letters-escape" + name, e.state(), "I am kyouha,[]");
        Left f(config, "x(kyouha,");
        f.session.processKey(key);
        expect("left-letters-only" + name, f.asked() + f.state(), "きょうは、x([きょうは、]");
        // Japanese: the last segment since the mark before it.
        Left g(config, "前。第3回は今日の天気");
        expect("left-japanese-wants" + name, g.wants(key), "y");
        g.session.processKey(key);
        expect("left-japanese" + name, g.asked(), "reading 第3回は今日の天気");
        g.session.processKey(Key::special(S::Space)); // typed ahead
        g.answer({"だい3かいはきょうのてんき"});
        expect("left-segments" + name, g.asked() + g.state(),
               "segments だい3かいはきょうのてんき\uEE01第3回は今日の天気前。第3回は今日の天気[]");
        g.answer({"第3回は", "今日の", "天気"}, {"だい3かいは", "きょうの", "てんき"});
        expect("left-converts" + name, g.asked() + g.state(), "てんき前。第3回は今日の[てんき]");
        g.answer({"天気", "転機"});
        expect("left-ahead" + name, g.state(), "前。第3回は今日の[転機]");
        g.session.processKey(Key::special(S::Escape));
        expect("left-escape" + name, g.state(), "前。第3回は今日の天気[]");
        // Taken back after it was committed, the text before can be had still.
        g.session.processKey(key);
        g.answer({"だい3かいはきょうのてんき"});
        g.answer({"第3回は", "今日の", "天気"}, {"だい3かいは", "きょうの", "てんき"});
        g.answer({"転機"});
        g.session.processKey(Key::special(S::Return));
        expect("left-committed" + name, g.state(), "前。第3回は今日の転機[]");
        g.session.processKey(key);
        expect("left-again" + name, g.state(), "前。第3回は今日の[転機]");
        g.session.processKey(Key::special(S::Escape));
        expect("left-again-escape" + name, g.state(), "前。第3回は今日の転機[]");
        Key undo = Key::special(S::BackSpace);
        undo.ctrl = true;
        g.session.processKey(undo);
        g.session.processKey(Key::special(S::Escape));
        expect("left-undo-escape" + name, g.state(), "前。第3回は今日の天気[]");
        // It cannot be taken apart, or read; or it changed meanwhile.
        Left h(config, "東京");
        h.session.processKey(key);
        h.answer({"とうきょう"});
        h.answer({});
        expect("left-whole" + name, h.asked() + h.state(), "とうきょう[とうきょう]");
        for (const int when : {0, 1, 2}) {
            Left i(config, "東京");
            i.session.processKey(key);
            if (when == 0) {
                i.answer({});
            } else {
                if (when == 2) {
                    i.answer({"とうきょう"});
                }
                i.host.committed = "京都";
                i.answer({"とうきょう"});
            }
            expect("left-stays" + name + std::to_string(when),
                   i.state() + i.host.notified + (i.session.busy() ? "y" : "n"),
                   when == 0 ? "東京[]読みが分かりませんn" : "京都[]n");
        }
        // Nothing to convert.
        for (const char *text : {"", "です。", "東京 ", "hello", "12", "東京\n"}) {
            Left i(config, text);
            expect(std::string("left-none ") + text, i.wants(key), "n");
            i.session.processKey(key);
            expect(std::string("left-none-asked ") + text, i.asked(), "-");
        }
        Left i(config, "東京");
        i.host.isSensitive = true;
        expect("left-password" + name, i.wants(key), "n");
        i.host.isSensitive = false;
        i.host.selected = "二\n行"; // (something is selected, but nothing to change)
        expect("left-selected" + name, i.wants(key), "n");
        i.host.tells = false;
        expect("left-silent" + name, i.wants(key), "n");
        // Alt+; is Excel's own.
        Left j(config, "東京");
        j.host.app = "C:\\Program Files\\Microsoft Office\\EXCEL.EXE";
        expect("left-excel" + name, j.wants(key) + (j.session.processKey(key) ? "y" : "n"),
               key.alt ? "nn" : "yy");
        // A key that turns the input method on, or a thumb key.
        Left k(config, "東京");
        k.host.turnsOnWith = true;
        expect("left-turns-on" + name, k.wants(key), key.alt ? "y" : "n");
        aster::SessionConfig thumbs = config;
        thumbs.thumbShift = true;
        Left l(thumbs, "東京");
        l.session.processKey(key);
        l.session.releaseKey(key);
        expect("left-thumb" + name, l.asked(), key.alt ? "reading 東京" : "-");
        // After another key the last commit is as any other text.
        Left m(config, "");
        typeKeys(m.session, "kisha");
        m.session.processKey(Key::special(S::Return));
        m.session.processKey(Key::special(S::Left));
        m.session.processKey(key);
        expect("left-later" + name, m.asked(), "reading きしゃ");
    }
    {
        // The selected text goes into the user's dictionary.
        Key add = Key::character('d');
        add.ctrl = add.shift = true;
        FakeBackend backend;
        FakeHost host;
        aster::Session session(backend, host, config);
        expect("add-selected-none", session.wantsKey(add) ? "y" : "n", "n");
        setUp(host, "apple");
        expect("add-selected-letters", session.wantsKey(add) ? "y" : "n", "n");
        setUp(host, "潟爽");
        host.isSensitive = true;
        expect("add-selected-secret", session.wantsKey(add) ? "y" : "n", "n");
        host.isSensitive = false;
        expect("add-selected-wants", session.wantsKey(add) ? "y" : "n", "y");
        session.processKey(add);
        expect("add-selected-asks", backend.submitted.back().kind == K::Reading
                                        ? aster::toU8(backend.submitted.back().kana) : "", "潟爽");
        reading(session, backend, "かたそう");
        expect("add-selected", backend.added.size() == 1
                   ? backend.added[0].first + "/" + backend.added[0].second : "", "かたそう/潟爽");
        expect("add-selected-stays", host.selected + std::to_string(host.deletedSelections), "潟爽0");
        session.processKey(add);
        expect("add-selected-edit", host.edited, "かたそう=潟爽");
        setUp(host, "潟爽子"); // another one is another word
        session.processKey(add);
        setUp(host, "別子");
        reading(session, backend, "かたそうこ");
        session.processKey(add);
        reading(session, backend, "べっし");
        expect("add-selected-another", std::to_string(backend.added.size()), "3");
        session.processKey(Key::special(S::Left));
        for (const char *none : {"", "ひらがな"}) { // not known, or of no use
            setUp(host, "ひらがな");
            session.processKey(add);
            reading(session, backend, none);
        }
        expect("add-selected-useless", std::to_string(backend.added.size()), "3");
        typeKeys(session, "a");
        expect("add-selected-after", host.view.preeditText(), "あ");
    }
    {
        // An application where nothing is to be learned.
        FakeBackend backend;
        FakeHost host;
        host.noLearning = true;
        aster::Session session(backend, host, config);
        typeKeys(session, "kisha");
        session.processKey(Key::special(S::Space));
        expect("no-learning-history", backend.submitted.back().useHistory ? "y" : "n", "n");
        auto result = resultFor(backend.submitted.back(), {"記者"});
        session.onResult(result);
        session.processKey(Key::special(S::Return));
        expect("no-learning", std::to_string(backend.recorded.size()) + host.committed, "0記者");
    }
    for (const auto &[list, program, want] :
         {std::tuple<const char *, const char *, const char *>{"firefox, foot", "firefox", "y"},
          {"firefox, foot", "/usr/bin/foot", "y"},
          {"Code.exe", "C:\\Programs\\code.exe", "y"},
          {"code", "Code.exe", "y"},
          {"firefox", "org.mozilla.firefox", "y"},
          {"fox", "firefox", "n"},
          {"fox", "org.mozilla.firefox", "n"},
          {"", "firefox", "n"},
          {" , ", "firefox", "n"},
          {"Code.exe, Adobe Premiere Pro.exe ,foot", "C:\\Adobe\\Adobe Premiere Pro.exe", "y"},
          {"Adobe Premiere Pro.exe", "Adobe Premiere Rush.exe", "n"},
          {"firefox foot", "foot", "y"},
          {"firefox", "", "n"}}) {
        expect(std::string("app ") + list + " " + program, aster::listsApp(list, program) ? "y" : "n",
               want);
    }
    {
        // Finding the reading, with parts of speech: 0 the sentence's ends,
        // 1 nouns, 2 particles.
        namespace fs = std::filesystem;
        const fs::path dir = fs::temp_directory_path() / "aster-test-reading";
        fs::create_directories(dir);
        const std::string path = (dir / "dictionary.tsv").string();
        {
            std::ofstream out(path, std::ios::binary);
            out << "きょう\t今日\t3000\t1\t1\nこんにち\t今日\t5000\t1\t1\n"
                   "さん3\t三\t1\t1\t1\nじん\t人\t4000\t1\t1\nは\tは\t100\t2\t2\n"
                   "ひと\t人\t3000\t1\t1\n";
        }
        { // (Windows does not delete a file that is mapped.)
            aster::Dictionary dictionary;
            dictionary.load(path);
            aster::Connection connection;
            // Nouns after nouns cost much.
            connection.assign("3\n0\n0\n5000\n0\n5000\n0\n0\n0\n5000\n",
                              "1 名詞,一般,*,*,*,*,*\n2 助詞\n");
            aster::KanjiReadings kanji;
            kanji.assign("か\t花\t100009\tkanji\t\nはな\t花\t100000\tkanji\t\n"
                         "さん\t三\t100000\tkanji\t\n");
            aster::UserDictionary user;
            user.assign("あすた\t今日人\t名詞\n");
            auto read = [&](const std::u32string &text, const aster::ReadingData &data) {
                const auto found = aster::findReading(text, data);
                return found ? aster::toU8(*found) : std::string("-");
            };
            const aster::ReadingData data{&dictionary, &connection, &kanji, nullptr};
            expect("reading", read(U"今日は", data), "きょうは");
            expect("reading-kanji", read(U"花は三", data), "はなはさん");
            expect("reading-other", read(U"今日、Aアは", data), "きょう、Aあは");
            expect("reading-unknown", read(U"今日は鬱", data), "-");
            expect("reading-empty", read(U"", data), "-");
            expect("reading-user", read(U"今日人", {&dictionary, &connection, &kanji, &user}), "あすた");
            expect("reading-plain", read(U"今日は", {&dictionary, nullptr, nullptr, nullptr}), "きょうは");
            expect("reading-nothing", read(U"今日", {}), "-");
        }
        {
            // What a kanji by itself hardly is costs the least here: 4 suffixes.
            std::ofstream out(path, std::ios::binary);
            out << "いち\t市\t200\t4\t4\nうえ\t上\t600\t3\t3\nうえ\t上\t200\t4\t4\n"
                   "かみ\t上\t400\t3\t3\nし\t市\t400\t4\t4\nじょう\t上\t400\t4\t4\n"
                   "の\tの\t100\t2\t2\nもの\t者\t900\t1\t1\nれきし\t歴史\t3000\t1\t1\n";
        }
        {
            aster::Dictionary dictionary;
            dictionary.load(path);
            aster::Connection connection;
            // (A suffix after a noun, a noun after a particle.)
            connection.assign("5\n0\n0\n0\n0\n9000\n0\n5000\n0\n5000\n0\n0\n0\n5000\n0\n9000\n"
                              "0\n5000\n0\n5000\n0\n0\n5000\n0\n5000\n5000\n",
                              "1 名詞,一般,*,*,*,*,*\n2 助詞\n3 名詞,一般,*,*,*,*,上\n"
                              "4 名詞,接尾,一般,*,*,*,*\n");
            std::string read;
            for (const auto text : {U"歴史市", U"歴史上", U"歴史の上", U"歴史の者"}) {
                read += aster::toU8(
                            aster::findReading(text, {&dictionary, &connection, nullptr, nullptr})
                                .value_or(U"-")) + " ";
            }
            expect("reading-odd", read, "れきしし れきしじょう れきしのうえ れきしのもの ");
        }
        fs::remove_all(dir);
    }
    {
        // Through the backend: a text chosen before has its reading.
        std::mutex mutex;
        std::condition_variable arrived;
        std::vector<aster::ConversionResult> results;
        aster::LocalBackend backend(
            [&](aster::ConversionResult r) {
                std::lock_guard lock(mutex);
                results.push_back(std::move(r));
                arrived.notify_all();
            },
            [](const std::string &) {});
        backend.record("ひと", "人");
        backend.record("もの", "人");
        auto ask = [&](uint64_t id, bool history) {
            aster::ConversionRequest request;
            request.id = id;
            request.kind = K::Reading;
            request.kana = U"人";
            request.length = 1;
            request.useHistory = history;
            backend.submit(request);
            std::unique_lock lock(mutex);
            arrived.wait_for(lock, std::chrono::seconds(10),
                             [&] { return !results.empty() && results.back().id == id; });
            return results.empty() || results.back().candidates.empty()
                       ? std::string("-")
                       : results.back().candidates[0];
        };
        expect("reading-history", ask(1, true) + ask(2, false), "もの-");
    }
}

// Cases found by reading through the session code.
void sessionStateTests() {
    using aster::Key;
    using S = aster::Key::Sym;
    {
        // Live conversion, back to a reading converted already while a longer
        // one was being converted: the predictions supersede that request,
        // whose result never comes. Enter must not wait for it.
        aster::SessionConfig config;
        config.liveConversion = true;
        FakeBackend backend;
        FakeHost host;
        aster::Session session(backend, host, config);
        typeKeys(session, "kisha");
        auto result = resultFor(backend.submitted.back(), {"記者"});
        session.onResult(result);
        typeKeys(session, "ga"); // converting きしゃが
        session.processKey(Key::special(S::BackSpace));
        expect("live-back-shown", host.view.preeditText(), "記者");
        expect("live-back-prediction",
               backend.submitted.back().kind == aster::RequestKind::Prediction ? "y" : "n", "y");
        // Typed again: converted again.
        typeKeys(session, "ga");
        expect("live-back-again", aster::toU8(backend.submitted.back().kana), "きしゃが");
        expect("live-back-again-kind",
               backend.submitted.back().kind == aster::RequestKind::Conversion ? "y" : "n", "y");
        session.processKey(Key::special(S::BackSpace));
        session.processKey(Key::special(S::Return));
        expect("live-back-enter", host.committed, "記者");
        expect("live-back-busy", session.busy() ? "y" : "n", "n");
    }
    {
        // A clicked prediction is learned, as one chosen with Tab is.
        aster::SessionConfig config;
        FakeBackend backend;
        FakeHost host;
        aster::Session session(backend, host, config);
        typeKeys(session, "arigato");
        auto result = resultFor(backend.submitted.back(), {"ありがとう"});
        session.onResult(result);
        session.selectCandidate(0);
        expect("suggestion-click", host.committed, "ありがとう");
        expect("suggestion-click-learned",
               backend.recorded.empty()
                   ? ""
                   : backend.recorded[0].first + "/" + backend.recorded[0].second,
               "ありがと/ありがとう");
    }
    {
        // A live conversion still running is dropped with its session.
        aster::SessionConfig config;
        config.liveConversion = true;
        FakeBackend backend;
        FakeHost host;
        {
            aster::Session session(backend, host, config);
            typeKeys(session, "kisha");
        }
        expect("live-destroyed-cancels", std::to_string(backend.cancels), "1");
    }
    {
        // Enter while the first keys of a chord are down: ours, although
        // nothing is being composed yet.
        aster::SessionConfig config;
        config.chordInput = true;
        config.enablePrediction = false;
        FakeBackend backend;
        FakeHost host;
        aster::Session session(backend, host, config);
        session.processKey(Key::character('k'));
        session.processKey(Key::character('o'));
        expect("chord-pending-wants", session.wantsKey(Key::special(S::Return)) ? "y" : "n", "y");
        session.processKey(Key::special(S::Return));
        expect("chord-pending-enter", host.committed, "こ");
        // Typed: the keys still held do not keep others from the application.
        expect("chord-held-wants", session.wantsKey(Key::special(S::Return)) ? "y" : "n", "n");
        // Focus moves away before they come up: forgotten.
        expect("chord-pending-composing", session.composing() ? "y" : "n", "y");
        session.reset();
        expect("chord-reset-composing", session.composing() ? "y" : "n", "n");
        session.processKey(Key::character('k'));
        session.processKey(Key::character('a'));
        session.releaseKey(Key::character('a'));
        expect("chord-after-reset", host.view.preeditText(), "か");
    }
    {
        // A hand on the keyboard: no search through every order.
        const auto start = std::chrono::steady_clock::now();
        expect("chord-many", aster::chordRomaji("qwrtpsdfg"), "qwrtpsdfg");
        const auto took = std::chrono::steady_clock::now() - start;
        expect("chord-many-fast", took < std::chrono::milliseconds(20) ? "y" : "n", "y");
    }
    {
        // Shift going down (for Shift+Tab) does not take the completion.
        const auto path = std::filesystem::temp_directory_path() / "aster-test-shift-words.txt";
        {
            std::ofstream out(path, std::ios::binary);
            out << "hello\nhelp\n";
        }
        aster::SessionConfig config;
        FakeBackend backend;
        FakeHost host;
        host.words.load(path.string());
        aster::Session session(backend, host, config);
        session.processKey(Key::character('H', true));
        typeKeys(session, "el");
        session.processKey(Key::special(S::Tab));
        session.processKey(Key::special(S::Other)); // Shift_L
        session.processKey(Key::special(S::Tab, true));
        expect("completion-shift-tab", host.view.preeditText(), "Help");
        expect("completion-shift-choosing", host.view.conversion ? "y" : "n", "y");
        std::error_code ec;
        std::filesystem::remove(path, ec);
    }
    {
        // The keys of an earlier correction are not offered for a reading
        // edited since.
        aster::SessionConfig config;
        config.enablePrediction = false;
        FakeBackend backend;
        FakeHost host;
        aster::Session session(backend, host, config);
        typeKeys(session, "lupijs");
        session.processKey(Key::special(S::Space));
        auto result = resultFor(backend.submitted.back(), {"今日は"});
        session.onResult(result);
        session.processKey(Key::special(S::Escape));
        session.processKey(Key::special(S::BackSpace));
        session.processKey(Key::special(S::F7));
        expect("keyshift-stale", host.view.aux.find("lupijs") == std::string::npos &&
                                         candidateTexts(host.view).find("lupijs") ==
                                             std::string::npos
                                     ? "y"
                                     : host.view.aux + " " + candidateTexts(host.view),
               "y");
    }
    {
        // Converting ends a shortcode: going back, letters make kana and the
        // status line says so.
        aster::SessionConfig config;
        config.enablePrediction = false;
        FakeBackend backend;
        FakeHost host;
        aster::Session session(backend, host, config);
        typeKeys(session, ":zz");
        session.processKey(Key::special(S::F7));
        session.processKey(Key::special(S::Escape));
        expect("shortcode-after-conversion", host.view.aux, "");
    }
}

void protocolTests() {
    namespace pr = aster::protocol;
    pr::Message submit;
    submit.type = pr::Type::Submit;
    submit.request.id = 0x123456789abcULL;
    submit.request.kind = aster::RequestKind::Prediction;
    submit.request.kana = U"にほんご";
    submit.request.length = 3;
    submit.request.condition.profile = "プロフィール";
    submit.request.condition.leftContext = "前の文\t";
    submit.request.numCandidates = 7;
    submit.request.useHistory = false;

    pr::Message result;
    result.type = pr::Type::Result;
    result.result.id = 42;
    result.result.kana = U"きしゃ";
    result.result.length = 3;
    result.result.modelAvailable = true;
    result.result.candidates = {"記者", "汽車", ""};
    result.result.learned = {"貴社"};

    pr::Message record;
    record.type = pr::Type::Record;
    record.reading = "えもじ";
    record.text = "絵文字";

    pr::Message cancel;
    cancel.type = pr::Type::Cancel;

    // Several frames in one stream, delivered a byte at a time.
    const std::string stream = pr::encode(submit) + pr::encode(result) + pr::encode(record) +
                               pr::encode(cancel);
    pr::FrameReader reader;
    std::vector<pr::Message> got;
    for (char ch : stream) {
        reader.append(&ch, 1);
        std::string payload;
        bool error = false;
        while (reader.next(payload, error)) {
            pr::Message m;
            expect("protocol-decode", pr::decode(payload, m) ? "ok" : "ng", "ok");
            got.push_back(m);
        }
        expect("protocol-stream", error ? "error" : "ok", "ok");
    }
    for (const auto kind : {aster::RequestKind::Correction, aster::RequestKind::Segments,
                            aster::RequestKind::Assist}) {
        pr::Message sent, back;
        sent.type = pr::Type::Submit;
        sent.request.kind = kind;
        sent.request.kana = U"がっこうに\uEE01学校に";
        expect("protocol-kind", pr::decode(pr::encode(sent).substr(4), back) &&
                                        back.request == sent.request ? "y" : "n", "y");
    }
    expect("protocol-count", std::to_string(got.size()), "4");
    if (got.size() == 4) {
        expect("protocol-submit", got[0].request == submit.request ? "same" : "differs", "same");
        expect("protocol-result", got[1].result == result.result ? "same" : "differs", "same");
        expect("protocol-record", got[2].reading + "/" + got[2].text, "えもじ/絵文字");
        expect("protocol-cancel", got[3].type == pr::Type::Cancel ? "y" : "n", "y");
    }

    {
        // Applications keep an older DLL after an update: what they know must
        // not change.
        auto hex = [](const std::string &bytes) {
            std::string out;
            for (const unsigned char c : bytes) {
                char buf[3];
                std::snprintf(buf, sizeof buf, "%02x", c);
                out += buf;
            }
            return out;
        };
        pr::Message fixed;
        fixed.type = pr::Type::Result;
        fixed.result.id = 1;
        fixed.result.kana = U"a";
        fixed.result.length = 1;
        fixed.result.candidates = {"b"};
        fixed.result.learned = {"c"};
        expect("protocol-result-bytes", hex(pr::encode(fixed)),
               "26000000" "05" "0100000000000000" "00" "0100000061" "01000000" "00"
               "010000000100000062" "010000000100000063");
        pr::Message forget;
        forget.type = pr::Type::Forget;
        forget.reading = "a";
        forget.text = "b";
        expect("protocol-forget-bytes", hex(pr::encode(forget)), "0b000000" "07" "0100000061"
                                                                  "0100000062");
        pr::Message got;
        forget.type = pr::Type::AddWord;
        expect("protocol-addword", pr::decode(pr::encode(forget).substr(4), got) &&
                                           got.type == pr::Type::AddWord && got.reading == "a"
                                       ? "y"
                                       : "n",
               "y");
        // The right context goes after the other fields of a Submit, and only
        // when there is one: the frame is then as before 0.14.0.
        pr::Message submit;
        submit.type = pr::Type::Submit;
        submit.request.kana = U"あ";
        submit.request.length = 1;
        const std::string plain = pr::encode(submit);
        submit.request.condition.rightContext = "が";
        const std::string withRight = pr::encode(submit);
        expect("protocol-submit-right",
               withRight.substr(4, plain.size() - 4) == plain.substr(4) &&
                       pr::decode(withRight.substr(4), got) &&
                       got.request.condition.rightContext == "が"
                   ? "y"
                   : "n",
               "y");
        expect("protocol-submit-old",
               pr::decode(plain.substr(4), got) && got.request.condition.rightContext.empty() &&
                       got.request.kana == U"あ"
                   ? "y"
                   : "n",
               "y");
        pr::Message hello;
        hello.type = pr::Type::Hello;
        expect("protocol-hello", hex(pr::encode(hello)) + (pr::decode(pr::encode(hello).substr(4), got) &&
                                                                   got.type == pr::Type::Hello
                                                               ? "y"
                                                               : "n"),
               "010000000ay");
        forget.type = pr::Type::Forget;
        expect("protocol-forget", pr::decode(pr::encode(forget).substr(4), got) &&
                                          got.type == pr::Type::Forget && got.text == "b"
                                      ? "y"
                                      : "n",
               "y");
    }

    pr::Message usage;
    usage.type = pr::Type::Usage;
    usage.characters = 1234;
    usage.conversions = 5;
    {
        pr::FrameReader r;
        const std::string frame = pr::encode(usage);
        r.append(frame.data(), frame.size());
        std::string payload;
        bool error = false;
        pr::Message u;
        const bool ok = r.next(payload, error) && pr::decode(payload, u);
        expect("protocol-usage", ok && u.type == pr::Type::Usage
                                     ? std::to_string(u.characters) + "/" +
                                           std::to_string(u.conversions)
                                     : "ng",
               "1234/5");
    }

    // Malformed input is rejected, not trusted.
    pr::Message m;
    const std::string frame = pr::encode(result);
    const std::string payload = frame.substr(4);
    {
        pr::Message clear, got;
        clear.type = pr::Type::ClearHistory;
        expect("protocol-clear", pr::decode(pr::encode(clear).substr(4), got) &&
                                         got.type == pr::Type::ClearHistory ? "y" : "n", "y");
    }
    expect("protocol-truncated", pr::decode(payload.substr(0, payload.size() - 1), m) ? "ok" : "ng",
           "ng");
    expect("protocol-trailing", pr::decode(payload + "x", m) ? "ok" : "ng", "ng");
    expect("protocol-type", pr::decode(std::string("\x63", 1), m) ? "ok" : "ng", "ng");
    std::string huge = "\x05" + std::string(8, '\0') + std::string(1, '\0') +
                       std::string("\xff\xff\xff\x7f", 4);
    expect("protocol-huge", pr::decode(huge, m) ? "ok" : "ng", "ng");
    pr::FrameReader big;
    big.append("\xff\xff\xff\xff", 4);
    std::string out;
    bool error = false;
    big.next(out, error);
    expect("protocol-frame-limit", error ? "error" : "ok", "error");
}

// A consonant typed again and again stays as it is.
static void repeatTests() {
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
static void emojiTests() {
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
static void romajiEditorTests() {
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
static void romajiTableTests() {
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

    using aster::Key;
    using S = Key::Sym;
    aster::SessionConfig config;
    config.romajiTable = azik;
    config.chordInput = true; // only with the standard table
    FakeBackend backend;
    FakeHost host;
    aster::Session session(backend, host, config);
    for (char ch : std::string("ra:mq")) session.processKey(Key::character(ch));
    expect("azik-session", host.view.preeditText(), "らーまい");
    // The correction of shifted hands is for the standard table.
    session.processKey(Key::special(S::Escape));
    for (char ch : std::string("lupijs")) session.processKey(Key::character(ch));
    const std::string typed = host.view.preeditText();
    session.processKey(Key::special(S::Space));
    expect("azik-no-key-shift", backend.submitted.empty()
                                    ? "" : aster::toU8(backend.submitted.back().kana), typed);
}

static void kanaInputTests() {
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

// The list of what was committed lately (KeyAction::RecentCommits).
void recentTests() {
    using aster::Key;
    using aster::KeyAction;
    using aster::RequestKind;
    using S = aster::Key::Sym;
    auto listed = [](const aster::RecentCommits &recent) {
        std::string out;
        for (const auto &text : recent.texts()) out += text + ",";
        return out;
    };
    {
        aster::RecentCommits recent;
        for (const char *text : {"", "は", "ア", "a", "1", " ", "　", "。", "、", "「", "！", "Ａ", "ー", "?",
                                 "\n", "  "}) {
            recent.add(text);
        }
        expect("recent-too-short", listed(recent), "");
        for (const char *text : {"はい", "齋", "🍣", "OK", "←", "はい"}) {
            recent.add(text);
        }
        expect("recent-order", listed(recent), "はい,←,OK,🍣,齋,");
        recent.remove("OK");
        recent.remove("ない");
        expect("recent-removed", listed(recent), "はい,←,🍣,齋,");
        std::string longest;
        for (size_t i = 0; i < 1000; ++i) longest += "字";
        recent.add(longest + "字");
        expect("recent-too-long", listed(recent), "はい,←,🍣,齋,");
        recent.add(longest);
        expect("recent-long", recent.texts().front() == longest ? "y" : "n", "y");
        for (int i = 0; i < 30; ++i) {
            recent.add("文" + std::to_string(i));
        }
        const auto texts = recent.texts();
        expect("recent-most", std::to_string(texts.size()) + texts.front() + texts.back(), "20文29文10");
        recent.clear();
        expect("recent-cleared", listed(recent), "");
    }

    aster::SessionConfig config;
    config.enablePrediction = false;
    config.keymap.set(KeyAction::RecentCommits, aster::parseKeyBindings("Alt+r"));
    Key open = Key::character('r');
    open.alt = true;
    Key undo = Key::special(S::BackSpace);
    undo.ctrl = true;
    Key forget = Key::special(S::Delete);
    forget.ctrl = true;
    Key again = Key::special(S::Henkan);
    struct Host : FakeHost {
        std::optional<std::string> surroundingText() override { return committed; }
    };
    struct Case {
        FakeBackend backend;
        Host host;
        aster::Session session;
        explicit Case(const aster::SessionConfig &config) : session(backend, host, config) {
            host.tells = true;
        }
        // Whether the input method took it.
        bool key(const Key &key) {
            if (session.wantsKey(key)) {
                return session.processKey(key);
            }
            session.keyPassed(key);
            return false;
        }
        void convert(const std::string &keys, std::vector<std::string> candidates) {
            typeKeys(session, keys);
            key(Key::special(S::Space));
            answer(backend.submitted.back(), std::move(candidates));
        }
        void answer(const aster::ConversionRequest &request, std::vector<std::string> candidates) {
            auto result = resultFor(request, std::move(candidates));
            session.onResult(result);
        }
        void commit(const std::string &keys, const std::string &text) {
            convert(keys, {text});
            key(Key::special(S::Return));
        }
        std::string lines() const {
            std::string all;
            for (size_t i = 0; i < host.view.candidates.size(); ++i) {
                all += (i == 0 ? "" : "/") +
                       std::string(static_cast<int>(i) == host.view.selected ? "*" : "") +
                       host.view.candidates[i].text;
            }
            return all;
        }
    };
    {
        Case c(config);
        expect("recent-empty", c.session.wantsKey(open) ? "y" : "n", "n");
        c.commit("kaigi", "会議");
        typeKeys(c.session, "desu");
        c.key(Key::special(S::Return));
        c.commit("ashita", "明日");
        c.commit("ha", "は");
        expect("recent-kept", listed(c.host.recent), "明日,です,会議,");
        expect("recent-opens", c.key(open) ? "y" : "n", "y");
        expect("recent-view", c.lines() + "|" + c.host.view.aux + "|" + c.host.view.description + "|" +
                                  std::to_string(c.host.view.pageSize) + "|" + c.host.view.preeditText(),
               "*明日/です/会議|最近の確定（Ctrl+Delete で一覧から消す）||10|");
        // The keys of the list; letters are for nothing.
        c.key(Key::special(S::Down));
        c.key(Key::character('a'));
        c.key(Key::special(S::Down));
        expect("recent-down", c.lines(), "明日/です/*会議");
        c.key(Key::special(S::Up));
        expect("recent-up", c.lines() + "|" + c.host.committed, "明日/*です/会議|会議です明日は");
        c.key(Key::special(S::Return));
        expect("recent-put", c.host.committed + "|" + c.lines() + "|" + listed(c.host.recent),
               "会議です明日はです||です,明日,会議,");
        // By its number, and by the one after it.
        c.key(open);
        c.key(Key::character('3'));
        expect("recent-digit", c.host.committed + "|" + listed(c.host.recent),
               "会議です明日はです会議|会議,です,明日,");
        c.key(open);
        c.key(Key::character('4'));
        expect("recent-no-digit", c.host.committed + "|" + c.lines(),
               "会議です明日はです会議|*会議/です/明日");
        // It is taken away again, with nothing composed; it stays in the list.
        c.key(Key::character('2'));
        expect("recent-undo-wants", c.session.wantsKey(undo) ? "y" : "n", "y");
        c.key(undo);
        expect("recent-undo", c.host.committed + "|" + c.host.view.preeditText() + c.lines() + "|" +
                                  listed(c.host.recent),
               "会議です明日はです会議||です,会議,明日,");
        expect("recent-undo-once", c.session.wantsKey(undo) ? "y" : "n", "n");
        // Neither registered as a word nor converted again.
        c.key(open);
        c.key(Key::character('2'));
        c.key(forget); // (nothing: the list is closed)
        expect("recent-closed-forget", listed(c.host.recent), "会議,です,明日,");
    }
    {
        Case c(config);
        c.commit("kaigi", "会議");
        c.commit("ashita", "明日");
        // Closed: by Escape, BackSpace and the key itself. Other keys go on to the
        // application.
        for (const Key &key : {Key::special(S::Escape), Key::special(S::BackSpace), open}) {
            c.key(open);
            const std::string shown = c.lines();
            const bool taken = c.key(key);
            expect("recent-stops", shown + "|" + (taken ? "y" : "n") + "|" + c.lines() + "|" +
                                       c.host.committed,
                   "*明日/会議|y||会議明日");
        }
        c.key(open);
        const bool taken = c.key(Key::special(S::Home));
        expect("recent-other-key", std::string(taken ? "y" : "n") + "|" + c.lines(), "n|");
        // Not wanted there any more.
        c.key(open);
        c.key(forget);
        expect("recent-forgets", c.lines() + "|" + listed(c.host.recent), "*会議|会議,");
        c.key(forget);
        expect("recent-forgets-last", c.lines() + "|" + listed(c.host.recent) + "|" + c.host.committed,
               "||会議明日");
        expect("recent-forgets-learned", std::to_string(c.backend.forgotten.size()), "0");
    }
    {
        // What was taken back is not in the list, but once it is committed again.
        Case c(config);
        c.commit("kaigi", "会議");
        c.commit("ashita", "明日");
        c.key(undo);
        expect("recent-taken-back", listed(c.host.recent), "会議,");
        c.key(undo);
        c.answer(c.backend.submitted.back(), {"会議あした"});
        expect("recent-taken-back-both", listed(c.host.recent) + "|" + c.host.committed, "|");
        c.key(Key::special(S::Return));
        expect("recent-as-one", listed(c.host.recent), "会議あした,");
        // Converted again, and left as it was.
        c.key(again);
        const std::string meanwhile = listed(c.host.recent);
        c.key(Key::special(S::Escape));
        expect("recent-put-back", meanwhile + "|" + listed(c.host.recent) + "|" + c.host.committed,
               "|会議あした,|会議あした");
        // With the first part of it being committed alone, all of it is one.
        c.convert("kyouhaame", {"今日は雨", "今日は"});
        c.key(Key::special(S::Return));
        expect("recent-whole", listed(c.host.recent), "今日は雨,会議あした,");
    }
    {
        // Given up on while it is converted again as one: it is put back.
        Case c(config);
        c.commit("kaigi", "会議");
        c.commit("ashita", "明日");
        c.key(undo);
        c.key(undo);
        c.session.reset();
        expect("recent-joined-back", listed(c.host.recent) + "|" + c.host.committed, "会議明日,|会議明日");
    }
    {
        // Nowhere kept: without a key for it, passwords, while learning is stopped, and in
        // applications where nothing is learned.
        Case c(config);
        c.host.isSensitive = true;
        c.commit("himitu", "秘密");
        c.host.isSensitive = false;
        c.host.paused = true;
        c.commit("himitu", "秘密");
        c.host.paused = false;
        c.host.noLearning = true;
        c.commit("himitu", "秘密");
        c.host.noLearning = false;
        expect("recent-not-kept", listed(c.host.recent), "");
        auto without = config;
        without.keymap.set(KeyAction::RecentCommits, {});
        aster::Session other(c.backend, c.host, without);
        typeKeys(other, "himitu");
        other.processKey(Key::special(S::Return));
        expect("recent-no-key", listed(c.host.recent), "");
        // It can be used where nothing is learned, but not for passwords.
        c.commit("kaigi", "会議");
        c.host.paused = true;
        expect("recent-paused", c.session.wantsKey(open) ? "y" : "n", "y");
        c.key(open);
        c.key(Key::special(S::Return));
        expect("recent-paused-put", c.host.committed.ends_with("会議会議") ? "y" : "n", "y");
        c.host.isSensitive = true;
        expect("recent-password", c.session.wantsKey(open) ? "y" : "n", "n");
        c.host.isSensitive = false;
        c.host.keepsRecent = false;
        expect("recent-no-list", c.session.wantsKey(open) ? "y" : "n", "n");
        c.commit("asa", "朝");
    }
    {
        // Not while something is composed.
        Case c(config);
        c.commit("kaigi", "会議");
        typeKeys(c.session, "asa");
        c.key(open);
        expect("recent-composing", c.lines() + "|" + c.host.view.preeditText(), "|あさ");
    }
    for (const bool chords : {false, true}) {
        // Typed ahead of a conversion, the next letter with it.
        auto typing = config;
        typing.chordInput = chords;
        Case c(typing);
        auto type = [&](char ch) {
            c.key(Key::character(ch));
            if (c.session.wantsRelease(Key::character(ch))) c.session.releaseKey(Key::character(ch));
        };
        for (const char ch : {'a', 's', 'a'}) type(ch);
        c.key(Key::special(S::Space));
        const auto asked = c.backend.submitted.back();
        c.key(Key::special(S::Return));
        c.key(open);
        c.key(Key::character('k')); // (of a chord: still down)
        c.answer(asked, {"朝"});
        expect("recent-typed-ahead", c.lines() + "|" + c.host.committed + "|" +
                                         std::to_string(c.host.forwarded.size()),
               "*朝|朝|0");
        if (c.session.wantsRelease(Key::character('k'))) c.session.releaseKey(Key::character('k'));
        c.key(Key::special(S::Return));
        expect("recent-typed-ahead-put", c.host.committed + "|" + c.host.view.preeditText(), "朝朝|");
    }
    {
        // On lines of their own; the rest of a long one below.
        Case c(config);
        c.host.recent.add("一行目\n二行目\tと");
        c.host.recent.add("一二三四五六七八九十一二三四五六七八九十一二三四五六七八九十終");
        c.key(open);
        expect("recent-lines", c.lines() + "|" + c.host.view.description,
               "*一二三四五六七八九十一二三四五六七八九十一二三四五六七八九十…/一行目⏎二行目 と|"
               "一二三四五六七八九十一二三四五六七八九十一二三四五六七八九十終");
        c.key(Key::character('2'));
        expect("recent-line-break", c.host.committed, "一行目\n二行目\tと");
    }
    {
        // In pages of ten.
        Case c(config);
        for (int i = 0; i < 12; ++i) {
            c.host.recent.add("文" + std::to_string(i));
        }
        c.key(open);
        expect("recent-page", c.host.view.aux.substr(c.host.view.aux.find('[')) + c.host.view.candidates[0].text,
               "[1/2]文11");
        c.key(Key::special(S::PageDown));
        expect("recent-next-page", c.host.view.aux.substr(c.host.view.aux.find('[')) +
                                       std::to_string(c.host.view.selected),
               "[2/2]10");
        c.key(Key::character('2'));
        expect("recent-page-digit", c.host.committed, "文0");
        c.key(open);
        c.key(Key::character('0'));
        expect("recent-tenth", c.host.committed, "文0文3");
    }
    {
        // With the space next to letters where it goes, not in the list.
        auto spaced = config;
        spaced.spaceAroundAlnum = true;
        Case c(spaced);
        c.host.committed = "これ";
        c.key(Key::character('O')); // (a capital: letters as typed)
        c.key(Key::character('K'));
        c.key(Key::special(S::Return));
        expect("recent-spaced", c.host.committed + "|" + listed(c.host.recent), "これ OK|OK,");
        c.commit("desu", "です");
        expect("recent-spaced-next", c.host.committed + "|" + listed(c.host.recent), "これ OK です|です,OK,");
        c.key(open);
        c.key(Key::character('2'));
        expect("recent-spaced-put", c.host.committed + "|" + listed(c.host.recent),
               "これ OK です OK|OK,です,");
        c.key(undo);
        expect("recent-spaced-undo", c.host.committed, "これ OK です");
        c.key(undo);
        c.host.committed = "";
        c.key(open);
        c.key(Key::special(S::Return));
        expect("recent-spaced-first", c.host.committed, "OK");
    }
    {
        // Where something is selected it takes its place, as what is typed does; another
        // selection closes the list.
        Case c(config);
        c.host.recent.add("会議");
        c.host.selected = "予定";
        c.key(open);
        expect("recent-selected", c.lines(), "*会議");
        c.host.selected = "";
        c.session.checkOffer();
        expect("recent-elsewhere", c.lines(), "");
    }
    {
        // In a terminal, too: BackSpaces take it away.
        Case c(config);
        c.host.isTerminal = true;
        c.commit("kaigi", "会議");
        c.key(open);
        c.key(Key::special(S::Return));
        const std::string put = c.host.committed;
        c.key(undo);
        expect("recent-terminal", put + "|" + c.host.committed + "|" + std::to_string(c.host.backspaces),
               "会議会議|会議|2");
    }
    {
        // Not a word to register.
        Case c(config);
        c.host.recent.add("会議室");
        c.key(open);
        c.key(Key::special(S::Return));
        Key add = Key::special(S::Other);
        for (const auto &binding : config.keymap.keys(KeyAction::AddWord)) {
            add.sym = binding.sym, add.ch = binding.ch;
            add.ctrl = binding.ctrl, add.shift = binding.shift, add.alt = binding.alt;
            break;
        }
        c.key(add);
        expect("recent-not-a-word", c.host.telling + std::to_string(c.backend.added.size()),
               "一覧から入れた文字列は登録できません0");
        // Nor something to convert again as it was typed.
        expect("recent-not-reconverted", c.host.committed, "会議室");
    }
    {
        // Put right after another word followed: the right one is in the list.
        auto checking = config;
        checking.checkHomophones = true;
        Case c(checking);
        c.commit("kisya", "記者");
        for (size_t i = c.backend.submitted.size(); i-- > 0;) {
            if (c.backend.submitted[i].kind == RequestKind::Review) {
                c.answer(c.backend.submitted[i], {});
                break;
            }
        }
        c.commit("ninoru", "に乗る");
        expect("recent-asked", c.backend.submitted.back().kind == RequestKind::Review ? "y" : "n", "y");
        c.answer(c.backend.submitted.back(), {"汽車に乗る"});
        Key fix = Key::special(S::Other);
        for (const auto &binding : config.keymap.keys(KeyAction::FixCommit)) {
            fix.sym = binding.sym, fix.ch = binding.ch;
            fix.ctrl = binding.ctrl, fix.shift = binding.shift, fix.alt = binding.alt;
            break;
        }
        c.key(fix);
        expect("recent-put-right", c.host.committed + "|" + listed(c.host.recent), "汽車に乗る|汽車,に乗る,");
    }
}

int main() {
    sessionTests();
    translationTests();
    romajiCandidateTests();
    furiganaTests();
    afterCommitTests();
    suggestWordTests();
    sentencePhraseTests();
    restyleTests();
    userSpaceTests();
    conjugationTests();
    rephraseTests();
    rephraseVerbTests();
    proofreadTests();
    assistantTests();
    assistTests();
    recentTests();
    selectionTests();
    settlingTests();
    kanjiPartsTests();
    escapeTests();
    appSettingTests();
    typedAheadTests();
    autoCommitTests();
    noticeTests();
    symbolTests();
    alnumTests();
    bracketTests();
    chordTests();
    liveConversionTests();
    usageTests();
    discordTests();
    sessionStateTests();
    userDictionaryTests();
    learningTests();
    learnedWordTests();
    nameTests();
    textWordTests();
    computedTests();
    undoTests();
    formerTests();
    punctuationTests();
    englishTests();
    mixedTests();
    tokenTests();
    blockTests();
    formsTests();
    punctuationCandidateTests();
    modelNameTests();
    cpuShareTests();
    rightContextTests();
    statsTests();
    reconversionTests();
    protocolTests();
    expect("basic", romaji("konnnichiha"), "こんにちは");
    expect("n-cons", romaji("kanji"), "かんじ");
    expect("n-end", romaji("hon"), "ほん");
    expect("sokuon", romaji("kitte"), "きって");
    expect("sokuon-ch", romaji("macchi"), "まっち");
    expect("youon", romaji("kyouha"), "きょうは");
    expect("symbols", romaji("a-,.[]"), "あー、。「」");
    expect("n-apos", romaji("kan'i"), "かんい");
    expect("n-y", romaji("konnya"), "こんや");
    expect("shi", romaji("shinbun"), "しんぶん");
    expect("tsu", romaji("tsukue"), "つくえ");
    expect("ltu", romaji("ltu"), "っ");
    expect("fa", romaji("fairu"), "ふぁいる");
    expect("upper", romaji("Aster"), "Asてr");

    {
        aster::Composer c;
        for (char ch : std::string("aiu")) c.insert(ch);
        c.moveLeft();
        c.insert('k');
        expect("display-pending", aster::toU8(c.displayText()), "あいkう");
        c.insert('a');
        expect("insert-mid", aster::toU8(c.kana()), "あいかう");
        c.backspace();
        expect("backspace", aster::toU8(c.kana()), "あいう");
    }

    {
        aster::Composer c;
        c.setAlphaMode(true);
        for (char ch : std::string("Apple")) c.insert(ch);
        c.setAlphaMode(false);
        for (char ch : std::string("nokanji")) c.insert(ch);
        expect("alpha-mode", aster::toU8(c.kana()), "Appleのかんじ");
        c.clear();
        expect("alpha-reset", c.alphaMode() ? "on" : "off", "off");
    }

    romajiTableTests();
    romajiEditorTests();
    emojiTests();
    repeatTests();
    kanaInputTests();

    expect("kata", aster::toU8(aster::hiraganaToKatakana(U"きょうはいいてんき")), "キョウハイイテンキ");
    expect("half", aster::toU8(aster::toHalfWidth(U"がっこう")), "ｶﾞｯｺｳ");

    aster::ZenzCondition cond;
    cond.leftContext = "今日は";
    cond.profile = "開発者";
    expect("prompt", aster::Zenz::buildPrompt("てんき", cond),
           "\xEE\xB8\x83開発者\xEE\xB8\x82今日は\xEE\xB8\x80テンキ\xEE\xB8\x81");
    cond.rightContext = "が良い ので散歩に行く。それから家に帰って昼ご飯を食べた。午後はずっと本を読んで過ごした";
    expect("prompt-right", aster::Zenz::buildPrompt("てんき", cond),
           "\xEE\xB8\x83開発者\xEE\xB8\x82今日は\xEE\xB8\x87が良い　ので散歩に行く。それから家に帰って昼ご飯を食べた。午後はずっと本を読んで"
           "\xEE\xB8\x80テンキ\xEE\xB8\x81");

    auto align = [](const char32_t *out, const char32_t *reading, bool complete) {
        return aster::alignsWithReading(out, reading, complete) ? "yes" : "no";
    };
    expect("align-ok", align(U"橋を渡る", U"はしをわたる", true), "yes");
    expect("align-kata", align(U"アイス", U"あいす", true), "yes");
    expect("align-ascii", align(U"ICE", U"あいす", true), "yes");
    expect("align-echo", align(U"汽堂の歴史を調べた。", U"きしゃがはしる", true), "no");
    expect("align-prefix", align(U"橋を", U"はしをわたる", false), "yes");
    expect("align-short", align(U"橋を", U"はしをわたる", true), "no");
    expect("align-kana-mismatch", align(U"箸が", U"はしをわたる", false), "no");

    expect("align-english", align(U"AppleのiPhone", U"Appleのiphone", true), "no");
    expect("align-english-ok", align(U"AppleのiPhoneを買う", U"AppleのiPhoneをかう", true), "yes");
    expect("align-english-kanji", align(U"林檎の", U"Appleの", true), "no");
    expect("align-repeated-kanji", align(U"返還与与与与与与与与与", U"へんかん", true), "no");
    expect("align-repeated-kanji-partial", align(U"返還与与与", U"へんかん", false), "no");
    expect("align-kanji-one-kana-each", align(U"返還", U"へんかん", true), "yes");
    expect("align-jukujikun", align(U"今日は", U"きょうは", true), "yes");
    expect("align-jukujikun-short", align(U"雪崩", U"なだれ", true), "yes");
    expect("align-digits", align(U"2000円", U"にせんえん", true), "yes");
    expect("align-fullwidth-digits", align(U"２０００", U"にせん", true), "yes");
    expect("align-english-prefix", align(U"App", U"Appleの", false), "yes");
    // What the user typed besides kana stays: emoji, arrows, brackets.
    expect("align-emoji", align(U"了解👍です", U"りょうかい👍です", true), "yes");
    expect("align-emoji-prefix", align(U"了解👍", U"りょうかい👍です", false), "yes");
    expect("align-emoji-swallowed", align(U"粒間田ね", U"りょう🎉またね", true), "no");
    expect("align-emoji-other", align(U"了解◎", U"りょうかい👍", true), "no");
    expect("align-emoji-dropped", align(U"了解", U"りょうかい👍", true), "no");
    expect("align-arrow", align(U"次→", U"つぎ→", true), "yes");
    expect("align-brackets", align(U"（括弧）", U"（かっこ）", true), "yes");
    expect("align-typed-digit", align(U"午前９時", U"ごぜん９じ", true), "yes");
    expect("align-typed-digit-swallowed", align(U"午前餐", U"ごぜん９じ", true), "no");
    expect("align-invisible", align(U"hello\u00A0世界", U"helloせかい", true), "no");
    expect("align-english-too-long", align(U"Apples", U"Apple", false), "no");
    expect("align-space", align(U"New　York", U"New York", true), "yes");
    // Numbers read as numbers; the model copies them from the context.
    expect("align-copied-number", align(U"PHP8.2", U"へんこう", true), "no");
    expect("align-copied-number-partial", align(U"PHP8", U"へんこう", false), "no");
    expect("align-decimal", align(U"8.2", U"はってんに", true), "yes");
    expect("align-number-open", align(U"バージョン2", U"ばーじょんにてんいち", false), "yes");
    expect("align-number-unit", align(U"3.5倍", U"さんてんごばい", true), "yes");
    expect("align-number-mixed", align(U"１2", U"じゅうに", true), "yes");
    // Numbers also read the Japanese way (2つ, 1人, 3日, 20歳).
    expect("align-number-native", align(U"2つ目の角", U"ふたつめのかど", true), "yes");
    expect("align-number-native-person", align(U"1人で", U"ひとりで", true), "yes");
    expect("align-number-native-day", align(U"3日後", U"みっかご", true), "yes");
    expect("align-number-native-first", align(U"1日", U"ついたち", true), "yes");
    expect("align-number-native-twenty", align(U"20歳", U"はたち", true), "yes");
    expect("align-number-native-twentieth", align(U"2月20日", U"にがつはつか", true), "yes");
    expect("align-number-hundreds", align(U"300回", U"さんびゃっかい", true), "yes");
    expect("align-number-native-open", align(U"2", U"ふたつめ", false), "yes");
    expect("align-number-word", align(U"５", U"ご", true), "yes");
    expect("align-number-not-word", align(U"5", U"う", true), "no");
    {
        // Words in Latin letters and how they read (a word and its kana, one
        // space apart): words the model writes for what was typed, and words
        // it copies from the context.
        const char *reads[] = {
        "Linux りなっくす", "Windows ういんどうず", "Chrome くろーむ", "Google ぐーぐる", "Gmail じーめーる",
        "Excel えくせる", "iPhone あいふぉん", "Python ぱいそん", "Java じゃば", "Docker どっかー",
        "computer こんぴゅーたー", "update あっぷでーと", "server さーばー", "smartphone すまーとふぉん",
        "keyboard きーぼーど", "Microsoft まいくろそふと", "Amazon あまぞん", "Apple あっぷる", "Facebook ふぇいすぶっく",
        "YouTube ゆーちゅーぶ", "Twitter ついったー", "ThinkPad しんくぱっど", "theme てーま", "Node のーど",
        "React りあくと", "Vue びゅー", "Rust らすと", "GitHub ぎっとはぶ", "Slack すらっく", "Zoom ずーむ",
        "Ubuntu うぶんつ", "Fedora ふぇどら", "Wi-Fi わいふぁい", "Bluetooth ぶるーとぅーす", "Kubernetes くばねてす",
        "Tango たんご", "OneDrive わんどらいぶ", "Office おふぃす", "Edge えっじ", "Christmas くりすます",
        "Steam すちーむ", "Japan じゃぱん", "knife ないふ", "night ないと", "Photoshop ふぉとしょっぷ",
        "Xcode えっくすこーど", "eBay いーべい", "Unity ゆにてぃ", "Netflix ねっとふりっくす", "Instagram いんすたぐらむ",
        "LINE らいん", "Discord でぃすこーど", "Mozc もずく", "macOS まっくおーえす", "Word わーど",
        "PowerPoint ぱわーぽいんと", "HTML えいちてぃーえむえる", "USB ゆーえすびー", "PC ぴーしー", "AI えーあい",
        "NHK えぬえいちけー", "SNS えすえぬえす", "PHP ぴーえいちぴー", "ICE あいす", "NASA なさ", "Ice あいす",
        "Fcitx ふぁいてぃくす", "Vim ゔぃむ", "Emacs いーまっくす", "Git ぎっと", "Firefox ふぁいあふぉっくす",
        "Safari さふぁり", "Android あんどろいど", "Kotlin ことりん", "Swift すうぃふと", "Ruby るびー", "Perl ぱーる",
        "JavaScript じゃばすくりぷと", "TypeScript たいぷすくりぷと", "Go ごー", "CPU しーぴーゆー", "GPU じーぴーゆー",
        "Intel いんてる", "AMD えーえむでぃー", "NVIDIA えぬびでぃあ", "Nintendo にんてんどう", "Sony そにー",
        "Toyota とよた", "Tokyo とうきょう", "email いーめーる", "password ぱすわーど", "login ろぐいん",
        "download だうんろーど", "cloud くらうど", "database でーたべーす", "program ぷろぐらむ", "software そふとうぇあ",
        "hardware はーどうぇあ", "internet いんたーねっと", "network ねっとわーく", "project ぷろじぇくと",
        "manager まねーじゃー", "design でざいん", "chat ちゃっと", "check ちぇっく", "coffee こーひー", "cake けーき",
        "game げーむ", "music みゅーじっく", "party ぱーてぃー", "happy はっぴー", "OK おーけー", "Xerox ぜろっくす",
        "Wikipedia うぃきぺでぃあ", "Zenzai ぜんざい", "Aster あすたー", "Debian でびあん", "Arch あーち",
        "Steam すてぃーむ", "Visual びじゅある", "Studio すたじお", "Code こーど", "Claude くろーど",
        "Anthropic あんそろぴっく", "OpenAI おーぷんえーあい", "ChatGPT ちゃっとじーぴーてぃー", "white ほわいと",
        "what わっと", "station すてーしょん", "Tesla てすら", "Uber うーばー", "Spotify すぽてぃふぁい",
        "Notion のーしょん", "Figma ふぃぐま", "Canva きゃんば", "Excel えくせる", "Teams ちーむず",
        "Outlook あうとるっく", "Dropbox どろっぷぼっくす", "Adobe あどび", "Mac まっく", "iPad あいぱっど",
        "Kindle きんどる", "Switch すいっち", "PlayStation ぷれいすてーしょん", "Xbox えっくすぼっくす",
        };
        const char *doesNotRead[] = {
        "Linux へんこう", "Hinux へんこう", "React へんこう", "PHP へんこう", "Linuxinux へんこう", "Tango おなじたんご",
        "Windows せってい", "Google けんさく", "Docker せってい", "Python かんすう", "Linux かーねる",
        "Windows きのうのよる", "iPhone あいぼう", "Apple あっぷでーと", "Excel えき", "Zoom ずっと", "Slack すくらっぷ",
        };
        auto check = [](const char *pair) {
            const std::string text = pair;
            const size_t space = text.find(' ');
            return aster::latinReads(aster::toU32(text.substr(0, space)),
                                     aster::toU32(text.substr(space + 1)));
        };
        for (const char *pair : reads) {
            expect(std::string("latin-reads ") + pair, check(pair) ? "yes" : "no", "yes");
        }
        for (const char *pair : doesNotRead) {
            expect(std::string("latin-does-not-read ") + pair, check(pair) ? "yes" : "no", "no");
        }
    }
    // A word in Latin letters starts with its sound or its letter's name.
    expect("align-copied-word", align(U"Linux", U"へんこう", true), "no");
    expect("align-copied-word-dash", align(U"-React", U"へんこう", true), "no");
    expect("align-latin-sound", align(U"Linux", U"りなっくす", true), "yes");
    expect("align-latin-letter-name", align(U"HTML", U"えいちてぃーえむえる", true), "yes");
    expect("align-latin-prefix", align(U"Win", U"うぃんどうず", false), "yes");
    expect("align-copied-similar-word", align(U"Hinux", U"へんこう", true), "no");
    expect("align-camel-case", align(U"GitHubで", U"ぎっとはぶで", true), "yes");

    auto utf8 = [](const std::string &s) {
        switch (aster::checkUtf8(s)) {
        case aster::Utf8State::Valid: return "valid";
        case aster::Utf8State::IncompleteTail: return "incomplete";
        default: return "invalid";
        }
    };
    expect("utf8-valid", utf8("絵文字🐱"), "valid");
    expect("utf8-tail", utf8(std::string("絵") + std::string("\xF0\x9F\x90")), "incomplete");
    expect("utf8-invalid", utf8(std::string("\xF0\x9F") + "缶"), "invalid");
    {
        char32_t lo = 0, hi = 0;
        const bool ok = aster::incompleteTailRange("\xF0\x9F", &lo, &hi);
        expect("tail-range", ok && lo == 0x1F000 && hi == 0x1FFFF ? "ok" : "ng", "ok");
        expect("tail-complete", aster::incompleteTailRange("猫", &lo, &hi) ? "yes" : "no", "no");
    }
    expect("emoji", aster::isEmoji(U'🐱') && !aster::isEmoji(U'絵') && !aster::isEmoji(U'★') ? "ok" : "ng", "ok");

    {
        aster::UserHistory h(3);
        h.record("えもじ", "絵文字");
        h.record("はし", "箸");
        h.record("はし", "橋");
        std::vector<std::string> cands = {"♥", "絵文字", "絵もじ"};
        h.rerank("えもじ", cands);
        expect("rerank", cands[0] + cands[1] + cands[2] + std::to_string(cands.size()), "絵文字♥絵もじ3");
        expect("lookup-recent", h.lookup("はし").front(), "橋");
        expect("predict", h.predict("えも", 5).empty() ? "" : h.predict("えも", 5).front(), "絵文字");
        h.record("あ", "亜"); // evicts the oldest (えもじ)
        expect("capacity", h.lookup("えもじ").empty() ? "evicted" : "kept", "evicted");
        const std::string path = (std::filesystem::temp_directory_path() / "aster-history-test.tsv").string();
        h.save(path);
        aster::UserHistory loaded;
        loaded.load(path);
        expect("load", loaded.lookup("はし").front() + loaded.lookup("あ").front(), "橋亜");
        std::filesystem::remove(path);
    }
    deletedLetterTests();
    evaluationTests();
    gpuStateTests();
    modelTests();
    historyContextTests();
    backupTests();
    notationDataTests();
    respellTests();
    segmentTests();
    longHistoryTests();
    historyChangesTests();
    inflectionTests();
    alphaTests();
    addWordTests();
    phraseTests();
    typoTests();
    thumbShiftTests();
    syncTests();

    {
        const std::string path = (std::filesystem::temp_directory_path() / "aster-dict-test.tsv").string();
        {
            std::ofstream out(path);
            out << "あ\t亜\t3000\n"
                   "おう\t王\t2000\n"
                   "おう\t追う\t2500\n"
                   "おうと\t嘔吐\t4872\n"
                   "おうと\t王都\t5551\n"
                   "おうとつ\t凹凸\t5000\n"
                   "ん\tん\t100\n";
        }
        aster::Dictionary dict;
        expect("dict-load", dict.load(path) ? "ok" : "ng", "ok");
        auto words = [&](const char *reading, size_t limit = 10) {
            std::string joined;
            for (const auto &e : dict.lookup(reading, limit)) joined += e.word + ",";
            return joined;
        };
        expect("dict-exact", words("おうと"), "嘔吐,王都,");
        expect("dict-prefix-shorter", words("おう"), "王,追う,");
        expect("dict-longer", words("おうとつ"), "凹凸,");
        expect("dict-first", words("あ"), "亜,");
        expect("dict-last", words("ん"), "ん,");
        expect("dict-missing", words("おうとう"), "");
        expect("dict-limit", words("おうと", 1), "嘔吐,");
        std::filesystem::remove(path);
    }

    if (failures == 0) std::cout << "all tests passed\n";
    return failures == 0 ? 0 : 1;
}
