// Unit tests: the states of a Session, before and after the commit.
#include "tests.h"

#include "fill.h"
#include "trial.h"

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
        // Phrases that were chosen there before, with the date in them, or to be filled in. What
        // is learned keeps their marks.
        Case c(true, false);
        c.commit("osewaninatte", {"お世話になって"});
        c.answer({"{date}に", "{?名前}様"}, {"きょうに", "なまえさま"});
        expect("next-phrases", c.state(), "お世話になって||2026/12/16に,〔名前〕様,");
        c.backend.recorded.clear();
        c.session->processKey(tab);
        c.session->processKey(enter);
        expect("next-phrase", c.host.committed + "," + (c.backend.recorded.empty() ? "" : c.backend.recorded[0].second),
               "お世話になって2026/12/16に,{date}に");
        c.answer({"{?名前}様"}, {"なまえさま"});
        c.session->processKey(tab);
        c.session->processKey(enter);
        typeKeys(*c.session, "a");
        c.session->processKey(enter);
        c.session->processKey(enter);
        expect("next-blanks", c.host.committed, "お世話になって2026/12/16にあ様");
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

    {
        // While typing: another homophone that is nearly as likely.
        aster::SessionConfig config;
        config.liveConversion = config.hintHomophones = true;
        config.enablePrediction = config.correctTypos = false;
        FakeBackend backend;
        FakeHost host;
        aster::Session session(backend, host, config);
        auto answer = [&](std::vector<std::string> candidates, std::vector<std::string> learned = {}) {
            auto result = resultFor(backend.submitted.back(), std::move(candidates),
                                    std::move(learned));
            session.onResult(result);
        };
        auto isRival = [&] {
            return backend.submitted.back().kind == RequestKind::Review
                       ? aster::toU8(backend.submitted.back().kana)
                       : std::string("none");
        };
        typeKeys(session, "ishi");
        expect("rival-not-yet", isRival(), "none");
        answer({"意思", "意志"});
        expect("rival-asked", isRival(), "いし\uEE01意思\uEE0100\uEE01rival");
        answer({"意志"}, {"意思", "意志"});
        expect("rival-told", host.view.preeditText() + "|" + host.view.aux,
               "意思|意思 / 意志（Ctrl+Shift+H で替える）");
        const size_t asked = backend.submitted.size();
        session.processKey(fix);
        expect("rival-taken", host.view.preeditText() + "|" + host.view.aux,
               "意志|意志 / 意思（Ctrl+Shift+H で替える）");
        expect("rival-asked-once", std::to_string(backend.submitted.size() - asked), "0");
        session.processKey(fix);
        expect("rival-back", host.view.preeditText(), "意思");
        session.processKey(fix);
        backend.recorded.clear();
        session.processKey(enter);
        expect("rival-committed", host.committed + (backend.recorded.empty()
                                                        ? "" : "|" + backend.recorded[0].second),
               "意志|意志");
        // It goes when more is typed, and what comes late is not shown.
        host.committed.clear();
        typeKeys(session, "ishi");
        answer({"意思"});
        auto late = resultFor(backend.submitted.back(), {"意志"}, {"意思", "意志"});
        typeKeys(session, "ga");
        answer({"意思が"});
        session.onResult(late);
        expect("rival-late", host.view.preeditText() + "|" + host.view.aux, "意思が|");
        expect("rival-asked-again", isRival(), "いしが\uEE01意思が\uEE01000\uEE01rival");
        session.processKey(fix);
        expect("rival-nothing", host.view.preeditText(), "意思が");
        // An old server: nothing, or what is no answer to this.
        answer({"石が"});
        expect("rival-old-server", host.view.preeditText() + "|" + host.view.aux, "意思が|");
        session.processKey(enter);
        expect("rival-enter", host.committed, "意思が");
        // What was chosen before is what is meant.
        typeKeys(session, "ishi");
        answer({"意思"}, {"意思"});
        expect("rival-learned", isRival(), "none");
    }

    {
        // A long sentence: only the first candidate is asked for with each key, and Space has what
        // was seen before the others.
        aster::SessionConfig config;
        config.liveConversion = true;
        config.enablePrediction = config.correctTypos = false;
        FakeBackend backend;
        FakeHost host;
        aster::Session session(backend, host, config);
        auto answer = [&](std::vector<std::string> candidates) {
            auto result = resultFor(backend.submitted.back(), std::move(candidates));
            session.onResult(result);
        };
        typeKeys(session, "sito");
        expect("live-one", std::to_string(backend.submitted.back().numCandidates), "1");
        answer({"使途"});
        session.processKey(Key::special(S::Space));
        expect("live-space", std::to_string(backend.submitted.back().numCandidates), "6");
        answer({"人", "使徒", "使途"}); // (what was seen stays first)
        expect("live-first", host.view.candidates.at(0).text + " " + host.view.candidates.at(1).text + " " +
                                 host.view.candidates.at(2).text, "使途 人 使徒");
        session.processKey(Key::special(S::Escape));
        session.processKey(Key::special(S::Escape));
        typeKeys(session, "sito");
        answer({"使途"});
        session.processKey(Key::special(S::F7)); // (this asks for nothing, and what is asked for next is another)
        session.processKey(Key::special(S::Escape));
        session.processKey(Key::special(S::Left));
        session.processKey(Key::special(S::Space));
        answer({"人", "使徒"});
        expect("live-first-only-then", host.view.candidates.at(0).text, "人");
        // With words of English in it, too. One alone comes first by itself, and in the width of letters.
        host.words.assign("the\ngithub\n");
        session.processKey(Key::special(S::Escape));
        session.processKey(Key::special(S::Escape));
        config.alnumWidth = aster::SessionConfig::AlnumWidth::Full;
        auto words = [&](const std::string &kana, size_t length) {
            auto result = resultFor(backend.submitted.back(), {"github"}, {"GitHub"});
            result.kana = aster::toU32(kana);
            result.length = length;
            session.onResult(result);
        };
        typeKeys(session, "githubni");
        words("githubに", 8);
        answer({"githubに"});
        session.processKey(Key::special(S::Space));
        words("githubに", 8);
        answer({"github似", "githubに"});
        expect("live-first-words", candidateTexts(host.view).substr(0, candidateTexts(host.view).find("似")),
               "githubに,ＧｉｔＨｕｂに,github");
        session.processKey(Key::special(S::Escape));
        session.processKey(Key::special(S::Escape));
        typeKeys(session, "github");
        words("github", 6);
        answer({"ギテュb"});
        expect("live-word", host.view.preeditText(), "github");
        session.processKey(Key::special(S::Space));
        words("github", 6);
        answer({"ギテュb"});
        expect("live-first-word", candidateTexts(host.view).substr(0, 14), "github,GitHub,");
        config.alnumWidth = aster::SessionConfig::AlnumWidth::Keep;
        host.words.assign("");
        session.processKey(Key::special(S::Escape));
        session.processKey(Key::special(S::Escape));
        for (int i = 0; i < 20; ++i) {
            typeKeys(session, "sito");
        }
        expect("long-live-short", std::to_string(backend.submitted.back().numCandidates), "1");
        typeKeys(session, "ka");
        expect("long-live", std::to_string(backend.submitted.back().numCandidates), "1");
        answer({"人々か"});
        session.processKey(Key::special(S::Space));
        expect("long-live-space", std::to_string(backend.submitted.back().numCandidates), "6");
        answer({"使徒か", "人々か"});
        expect("long-live-first", host.view.candidates.at(0).text + " " + host.view.candidates.at(1).text,
               "人々か 使徒か");
    }

    {
        // While typing: what was meant, if the keys were a slip.
        aster::SessionConfig config;
        config.liveConversion = true;
        config.enablePrediction = false;
        FakeBackend backend;
        FakeHost host;
        aster::Session session(backend, host, config);
        auto answer = [&](std::vector<std::string> candidates, std::vector<std::string> learned = {}) {
            auto result = resultFor(backend.submitted.back(), std::move(candidates),
                                    std::move(learned));
            session.onResult(result);
        };
        auto meant = [&](const char32_t *reading, std::vector<std::string> candidates) {
            auto result = resultFor(backend.submitted.back(), std::move(candidates));
            result.kana = reading;
            session.onResult(result);
        };
        auto asked = [&] {
            return backend.submitted.back().kind == RequestKind::Correction
                       ? aster::toU8(backend.submitted.back().kana)
                       : std::string("none");
        };
        auto state = [&] { return host.view.preeditText() + "|" + host.view.aux; };
        typeKeys(session, "arigatuo");
        expect("meant-not-yet", asked(), "none");
        answer({"蟻が津尾"});
        expect("meant-asked", asked(), "arigatuo\uEE01");
        meant(U"ありがとう", {"ありがとう"});
        expect("meant-told", state(), "蟻が津尾|もしかして: ありがとう（Ctrl+Shift+H で直す）");
        const size_t before = backend.submitted.size();
        session.processKey(fix);
        expect("meant-taken", state(), "ありがとう|打ち間違いを直しました（Ctrl+Shift+H で戻す）");
        session.processKey(fix);
        expect("meant-back", state(), "蟻が津尾|");
        session.processKey(fix);
        expect("meant-once", state() + std::to_string(backend.submitted.size() - before), "蟻が津尾|0");
        session.processKey(Key::special(S::Escape));
        // What is typed next goes on from what was meant.
        typeKeys(session, "arigatuo");
        answer({"蟻が津尾"});
        meant(U"ありがとう", {"ありがとう"});
        session.processKey(fix);
        typeKeys(session, "gozaimasu");
        expect("meant-goes-on", aster::toU8(backend.submitted.back().kana), "ありがとうございます");
        answer({"ありがとうございます"});
        expect("meant-keys", asked(), "arigatougozaimasu\uEE01");
        meant(U"ありがとうございます", {});
        backend.recorded.clear();
        session.processKey(enter);
        expect("meant-committed", host.committed + (backend.recorded.empty() ? "" : "|" + backend.recorded[0].first),
               "ありがとうございます|ありがとうございます");
        // A long sentence: only where it is another one.
        host.committed.clear();
        typeKeys(session, "asitanokaigihasanjikaradesyun");
        answer({"明日の会議は三時からでしゅ"});
        expect("meant-letters-wait", asked(), "none"); // (more is to come)
        typeKeys(session, "e");
        answer({"明日の会議は三時からでしゅね"});
        meant(U"あしたのかいぎはさんじからですね", {"明日の会議は三時からですね"});
        expect("meant-part", state(),
               "明日の会議は三時からでしゅね|もしかして: 明日の会議は三時からですね（Ctrl+Shift+H で直す）");
        typeKeys(session, "ga");
        answer({"明日の会議は三時からでしゅねが、よろしくお願いします"});
        meant(U"あしたのかいぎはさんじからですねが", {"明日の会議は三時からですねが、よろしくお願いします"});
        expect("meant-around", host.view.aux, "もしかして: …時からですねが、よ…（Ctrl+Shift+H で直す）");
        session.processKey(enter);
        // Nothing for what was chosen before, where the keys are not known, from an old server, and
        // when it is switched off.
        typeKeys(session, "arigatuo");
        answer({"蟻が津尾"}, {"蟻が津尾"});
        expect("meant-learned", asked(), "none");
        session.processKey(Key::special(S::Escape));
        typeKeys(session, "arigatuo");
        answer({"蟻が津尾"});
        auto old = resultFor(backend.submitted.back(), {"有賀都緒"});
        old.kind = RequestKind::Conversion;
        session.onResult(old);
        expect("meant-old-server", state(), "蟻が津尾|");
        session.processKey(Key::special(S::Escape));
        config.correctTypos = false;
        typeKeys(session, "arigatuo");
        answer({"蟻が津尾"});
        expect("meant-off", asked(), "none");
        session.processKey(Key::special(S::Escape));
    }

    {
        // Phrases with blanks.
        aster::SessionConfig config;
        config.enablePrediction = false;
        FakeBackend backend;
        FakeHost host;
        aster::Session session(backend, host, config);
        auto answer = [&](std::vector<std::string> candidates) {
            auto result = resultFor(backend.submitted.back(), std::move(candidates));
            session.onResult(result);
        };
        auto type = [&](const std::string &keys, const std::string &text) {
            typeKeys(session, keys);
            session.processKey(Key::special(S::Space));
            answer({text});
        };
        auto state = [&] { return host.committed + "|" + host.view.preeditText() + "|" + host.view.aux; };
        const std::string phrase = "{?名前}様{br}{?日}の件、{?名前}様へ";
        host.committed = "前";
        type("rei", phrase);
        expect("fill-candidate", host.view.preeditText(), "〔名前〕様⏎〔日〕の件、〔名前〕様へ");
        session.processKey(enter);
        expect("fill-starts", state(), "前|〔名前〕様⏎〔日〕の件、〔名前〕様へ|名前  [1/2]  Enter で次へ");
        expect("fill-wants", std::string(session.wantsKey(Key::special(S::Right)) ? "y" : "n") +
                                 (session.composing() ? "y" : "n"), "yy");
        type("yamada", "山田");
        expect("fill-converting", host.view.preeditText(), "山田様⏎〔日〕の件、〔名前〕様へ");
        session.processKey(enter);
        expect("fill-one", state(), "前|山田様⏎〔日〕の件、山田様へ|名前  [1/2]  Enter で次へ");
        session.processKey(Key::special(S::BackSpace));
        expect("fill-erase", host.view.preeditText(), "山様⏎〔日〕の件、山様へ");
        type("ta", "田");
        session.processKey(enter);
        session.processKey(enter);
        expect("fill-next", state(), "前|山田様⏎〔日〕の件、山田様へ|日  [2/2]  Enter で確定");
        typeKeys(session, "ka");
        session.processKey(Key::special(S::Space));
        expect("fill-context", backend.submitted.back().condition.leftContext + "/" +
                                   backend.submitted.back().condition.rightContext,
               "山田様\n/の件、山田様へ");
        // Typed ahead: the second Enter is for the phrase.
        session.processKey(enter);
        session.processKey(enter);
        answer({"火"});
        expect("fill-done", state(), "前山田様\n火の件、山田様へ||");
        expect("fill-learned", backend.recorded.empty() ? "" : backend.recorded[0].second, phrase);
        expect("fill-over", session.composing() ? "y" : "n", "n");

        // Escape: as it was before.
        host.committed.clear();
        type("rei", phrase);
        session.processKey(enter);
        typeKeys(session, "a");
        session.processKey(Key::special(S::Escape));
        expect("fill-escape-typed", host.view.preeditText(), "〔名前〕様⏎〔日〕の件、〔名前〕様へ");
        session.processKey(Key::special(S::Escape));
        expect("fill-escape", state(),
               "|〔名前〕様⏎〔日〕の件、〔名前〕様へ|れい  [1/6]");
        // The field is left: what is seen goes in, without the blanks.
        session.processKey(enter);
        typeKeys(session, "a");
        session.reset();
        expect("fill-left", state(), "あ様\nの件、あ様へ||");
        expect("fill-left-over", session.composing() ? "y" : "n", "n");
        // Typing on commits the candidate: that letter is in the blank, too, also typed ahead.
        for (const bool ahead : {false, true}) {
            host.committed.clear();
            typeKeys(session, "rei");
            session.processKey(Key::special(S::Space));
            if (ahead) {
                typeKeys(session, "ka");
            }
            answer({phrase});
            if (!ahead) {
                typeKeys(session, "ka");
            }
            expect("fill-typed-on", host.view.preeditText(), "か様⏎〔日〕の件、〔名前〕様へ");
            session.reset();
        }
        // A list that is open in a blank has its keys first: Return chooses, Escape and BackSpace
        // close it, and the phrase stays.
        Key alt = Key::character(';');
        alt.alt = true;
        host.clip = "田中";
        host.committed.clear();
        type("rei", phrase);
        session.processKey(enter);
        session.processKey(alt);
        expect("fill-operations", std::to_string(host.view.candidates.size()) + host.view.candidates[0].text,
               "6クリップボードから整えて貼り付ける"); // (no windows: the phrase would go in)
        for (const S sym : {S::Escape, S::BackSpace}) {
            session.processKey(Key::special(sym));
            expect("fill-list-closed", state(), "|〔名前〕様⏎〔日〕の件、〔名前〕様へ|名前  [1/2]  Enter で次へ");
            session.processKey(alt);
        }
        session.processKey(enter);
        session.processKey(enter);
        expect("fill-pasted", state(), "|田中様⏎〔日〕の件、田中様へ|名前  [1/2]  Enter で次へ");
        session.processKey(Key::special(S::Tab));
        session.processKey(alt);
        session.selectCandidate(0);
        session.selectCandidate(0);
        expect("fill-clicked", host.view.preeditText(), "田中様⏎田中の件、田中様へ");
        session.reset();
        // In a terminal a line break would run what is before it, also by way of a blank.
        for (const bool terminal : {false, true}) {
            host.isTerminal = terminal;
            host.clip = "ls\n-l\n";
            type("rei", "{?日}の件");
            session.processKey(enter);
            session.processKey(alt);
            session.processKey(enter);
            expect("fill-pasted-lines", candidateTexts(host.view),
                   terminal ? "文字だけを貼り付ける,"
                            : "文字だけを貼り付ける,改行を取る,引用にする,箇条書きにする（- ）,");
            session.processKey(enter);
            host.committed.clear();
            session.processKey(enter);
            expect("fill-pasted-line", host.committed, terminal ? "ls -lの件" : "ls\n-lの件");
        }
        host.isTerminal = false;
        session.reset();
        // What is switched there is so at once, for what is typed in it as well.
        {
            struct Switching : FakeHost {
                aster::SessionConfig *config = nullptr;
                void switchSettings(const aster::Switched &what) override { what.apply(*config); }
            } other;
            aster::SessionConfig own = config;
            Key live = Key::character('l');
            live.alt = true;
            own.keymap.set(aster::KeyAction::ToggleLive, {aster::bindingOf(live)});
            other.config = &own;
            FakeBackend asked;
            aster::Session there(asked, other, own);
            typeKeys(there, "rei");
            there.processKey(Key::special(S::Space));
            auto result = resultFor(asked.submitted.back(), {phrase});
            there.onResult(result);
            there.processKey(enter);
            there.processKey(live);
            typeKeys(there, "ao");
            expect("fill-switched", std::string(own.liveConversion ? "y" : "n") + other.notified +
                                        aster::toU8(asked.submitted.back().kana), "yライブ変換: オンあお");
        }
        // Typed ahead of a conversion in a blank: Return twice goes to the next one, where the
        // letters are typed. So it does where all of it is done, and after an Escape.
        host.committed.clear();
        type("rei", phrase);
        session.processKey(enter);
        typeKeys(session, "yamada");
        for (const S sym : {S::Space, S::Return, S::Return}) session.processKey(Key::special(sym));
        typeKeys(session, "ka");
        answer({"山田"});
        expect("fill-ahead-next", state(), "|山田様⏎かの件、山田様へ|日  [2/2]");
        for (const S sym : {S::Space, S::Return, S::Return}) session.processKey(Key::special(sym));
        typeKeys(session, "ki");
        answer({"火"});
        expect("fill-ahead-done", state(), "山田様\n火の件、山田様へ|き|");
        session.processKey(Key::special(S::Escape));
        host.committed.clear();
        type("rei", phrase);
        session.processKey(enter);
        typeKeys(session, "a");
        for (const S sym : {S::Space, S::Return, S::BackSpace, S::BackSpace}) session.processKey(Key::special(sym));
        typeKeys(session, "ki");
        answer({"亜"});
        expect("fill-ahead-erased", host.view.preeditText(), "き様⏎〔日〕の件、〔名前〕様へ");
        session.reset();
        // Chords are typed once, whether they go over the candidate or ahead of it, and a key of
        // the next one that is down already is not lost.
        for (const bool ahead : {false, true}) {
            aster::SessionConfig own = config;
            own.chordInput = true;
            FakeBackend asked;
            FakeHost other;
            aster::Session there(asked, other, own);
            uint32_t now = 1000;
            auto chord = [&](const std::string &keys) {
                for (const bool down : {true, false}) {
                    for (const char ch : keys) {
                        Key key = Key::character(ch);
                        key.time = now += 10;
                        down ? there.processKey(key) : there.releaseKey(key);
                    }
                }
                now += 200;
            };
            auto reply = [&] {
                auto result = resultFor(asked.submitted.back(), {phrase});
                there.onResult(result);
            };
            chord("er");
            chord("i");
            there.processKey(Key::special(S::Space));
            if (!ahead) reply();
            chord("at");
            if (ahead) reply();
            chord("ki");
            expect("fill-chords", other.view.preeditText(), "たき様⏎〔日〕の件、〔名前〕様へ");
        }
        // So are the keys that are down when the answer comes, typed ahead by then: of a chord, of a
        // layout, and a thumb key. They go on in the next blank, and behind the phrase.
        for (const auto &[name, both, wanted] : {std::tuple{"chord", "ka", "か"}, {"layout", "ka", "ほ"}, {"thumb", ">h", "み"}}) {
            const std::string kind = name, keys = both, kana = wanted;
            aster::SessionConfig own = config;
            own.chordInput = kind == "chord";
            own.thumbShift = kind == "thumb";
            if (kind == "layout") {
                aster::setKanaLayout(aster::KanaLayout::parse("[配列]\n名称=試し\n\n[ローマ字シフト無し]\n無\n無\n"
                                                              "の,無,無,無,無,無,無,い\n\n<k>\n無\n無\nほ\n"), own);
            }
            FakeBackend asked;
            FakeHost other;
            aster::Session there(asked, other, own);
            uint32_t now = 1000;
            auto press = [&](char ch, bool down) {
                Key key = ch == '>' ? Key::special(own.thumbRight.sym) : Key::character(ch);
                key.code = ch == '>' ? 92 : ch == 'k' ? 37 : ch == 'h' ? 35 : 30;
                key.time = now += 10;
                down ? there.processKey(key) : there.releaseKey(key);
            };
            auto ahead = [&](const std::string &text) { // one key before the answer, one after it
                for (const S sym : {S::Space, S::Return, S::Return}) there.processKey(Key::special(sym));
                now += 200;
                press(keys[0], true);
                auto result = resultFor(asked.submitted.back(), {text});
                there.onResult(result);
                press(keys[1], true);
                press(keys[0], false);
                press(keys[1], false);
                now += 200;
            };
            press('a', true);
            press('a', false);
            ahead(phrase);
            expect("fill-down-" + kind, other.committed + "|" + other.view.preeditText(),
                   "|〔名前〕様⏎" + kana + "の件、〔名前〕様へ");
            ahead("火");
            expect("fill-down-after-" + kind, other.committed + "|" + other.view.preeditText(),
                   "様\n火の件、様へ|" + kana);
            there.reset();
            expect("fill-down-over-" + kind, there.composing() ? "y" : "n", "n");
            if (kind != "thumb") continue;
            // Typed over the candidate, a key goes into the blank. The thumb key belongs to it, and not
            // to a digit that chose the candidate.
            for (const char typed : {'h', '1'}) {
                other.committed.clear();
                now += 200;
                press('k', true);
                press('k', false);
                there.processKey(Key::special(S::Space));
                auto result = resultFor(asked.submitted.back(), {phrase, "例"});
                there.onResult(result);
                now += 200;
                Key over = Key::character(typed);
                over.code = typed == 'h' ? 35 : 2;
                over.time = now += 10;
                there.processKey(over);
                press('>', true);
                press('>', false);
                expect(std::string("fill-thumb-over-") + typed, other.view.preeditText(),
                       typed == 'h' ? "み様⏎〔日〕の件、〔名前〕様へ" : "〔名前〕様⏎〔日〕の件、〔名前〕様へ");
                there.reset();
            }
        }
        // Shown as the settings have letters and digits in it.
        for (const bool wide : {false, true}) {
            aster::SessionConfig own = config;
            own.spaceAroundAlnum = !wide;
            own.alnumWidth = wide ? aster::SessionConfig::AlnumWidth::Full : aster::SessionConfig::AlnumWidth::Keep;
            FakeBackend asked;
            FakeHost other;
            aster::Session there(asked, other, own);
            typeKeys(there, "rei");
            there.processKey(Key::special(S::Space));
            auto result = resultFor(asked.submitted.back(), {"{?名前}様のURLは{?ID}です"});
            there.onResult(result);
            there.processKey(enter);
            expect("fill-styled", other.view.preeditText() + other.view.aux,
                   wide ? "〔名前〕様のＵＲＬは〔ID〕です名前  [1/2]  Enter で次へ"
                        : "〔名前〕様の URL は〔ID〕です名前  [1/2]  Enter で次へ");
        }
        // Chosen for the beginning of what was typed, it goes in with the rest, and once.
        host.committed.clear();
        typeKeys(session, "reito");
        session.processKey(Key::special(S::Space));
        answer({"例と"});
        session.processKey(Key::special(S::Left, true));
        answer({"{?名前}様"});
        session.processKey(enter);
        expect("fill-part", state(), "|〔名前〕様と|変換中…");
        answer({"と"});
        session.processKey(enter);
        typeKeys(session, "ka");
        session.processKey(enter);
        session.processKey(enter);
        expect("fill-part-done", host.committed, "か様と");
        // And after something that is in already: Escape leaves that alone.
        for (const bool cancels : {false, true}) {
            host.committed.clear();
            typeKeys(session, "torei");
            session.processKey(Key::special(S::Space));
            answer({"と例"});
            for (int i = 0; i < 2; ++i) {
                session.processKey(Key::special(S::Left, true));
                answer({"都"});
            }
            session.processKey(enter);
            answer({"{?名前}様"});
            session.processKey(enter);
            expect("fill-rest", state().substr(0, state().rfind('|')), "都|〔名前〕様");
            if (cancels) {
                session.processKey(Key::special(S::Escape));
                expect("fill-rest-escape", state().substr(0, state().rfind('|')), "都|れい");
                answer({"例"});
                session.processKey(enter);
            } else {
                typeKeys(session, "ka");
                session.processKey(enter);
                session.processKey(enter);
            }
            expect("fill-rest-done", host.committed, cancels ? "都例" : "都か様");
        }
        // In the input mode there is, and that goes on afterwards.
        host.committed.clear();
        type("rei", phrase);
        session.setKanaMode(aster::KanaMode::Katakana);
        session.processKey(enter);
        typeKeys(session, "ka");
        expect("fill-mode", host.view.preeditText(), "カ様⏎〔日〕の件、〔名前〕様へ");
        session.setKanaMode(aster::KanaMode::HalfKatakana);
        session.processKey(enter);
        session.processKey(enter);
        typeKeys(session, "ga");
        session.processKey(enter);
        session.processKey(enter);
        expect("fill-mode-done", host.committed, "ｶ様\nｶﾞの件、ｶ様へ");
        expect("fill-mode-after", session.kanaMode() == aster::KanaMode::HalfKatakana ? "y" : "n", "y");
        session.setKanaMode(aster::KanaMode::Hiragana);
        // One that is not to be filled in.
        expect("fill-none", std::to_string(aster::Fill::piecesOf("〔x〕", {"{date}"}).size()), "0");
        expect("fill-unnamed", std::to_string(aster::Fill::piecesOf("a〔〕b〔〕", {"a{?}b{?}"}).size()), "4");
    }
    {
        // Blanks that have something in them, one of some choices, and what is on the clipboard.
        aster::SessionConfig config;
        config.enablePrediction = false;
        FakeBackend backend;
        FakeHost host;
        aster::Session session(backend, host, config);
        auto type = [&](const std::string &keys, const std::string &text) {
            typeKeys(session, keys);
            session.processKey(Key::special(S::Space));
            auto result = resultFor(backend.submitted.back(), {text});
            session.onResult(result);
        };
        auto state = [&] {
            return host.committed + "|" + host.view.preeditText() + "|" + host.view.aux + "|" +
                   candidateTexts(host.view);
        };
        auto press = [&](S sym) { session.processKey(Key::special(sym)); };
        const std::string phrase = "{?名前=田中}{?敬称=様|さん|御中}へ、{?敬称}";
        type("rei", phrase);
        expect("fill-default-candidate", host.view.preeditText(), "〔名前〕〔敬称〕へ、〔敬称〕");
        press(S::Return);
        expect("fill-default", state(), "|田中様へ、様|名前  [1/2]  打つと置き換え、Enter で次へ|");
        press(S::Return);
        expect("fill-choices", state(), "|田中様へ、様|敬称  [2/2]  Space で選ぶ、Enter で確定|様,さん,御中,");
        press(S::Space);
        expect("fill-choice", state() + std::to_string(host.view.selected),
               "|田中さんへ、さん|敬称  [2/2]  Space で選ぶ、Enter で確定|様,さん,御中,1");
        press(S::Up);
        press(S::Up);
        expect("fill-choice-before", host.view.preeditText(), "田中御中へ、御中");
        press(S::Return);
        expect("fill-choice-done", state(), "田中御中へ、御中|||");
        // Something else typed in the place of each, and a digit for one of them.
        host.committed.clear();
        type("rei", phrase);
        press(S::Return);
        typeKeys(session, "ka");
        expect("fill-default-typed", host.view.preeditText(), "か様へ、様");
        press(S::Return);
        expect("fill-default-replaced", host.view.preeditText(), "か様へ、様");
        press(S::Return);
        session.processKey(Key::character('2'));
        expect("fill-choice-digit", state(), "かさんへ、さん|||");
        host.committed.clear();
        type("rei", phrase);
        press(S::Return);
        press(S::BackSpace);
        expect("fill-default-emptied", host.view.preeditText(), "〔名前〕様へ、様");
        press(S::Return);
        typeKeys(session, "ki");
        expect("fill-choice-typed", state(), "|〔名前〕きへ、様|敬称  [2/2]|");
        for (int i = 0; i < 4; ++i) { // (what is typed, the phrase, the candidates, the reading)
            press(S::Escape);
        }
        expect("fill-choice-left", state(), "|||");
        // Keys that were typed ahead choose as well: of the conversion, and of that in a blank.
        for (const bool digit : {false, true}) {
            auto choose = [&] {
                if (digit) {
                    session.processKey(Key::character('3'));
                } else {
                    for (const S sym : {S::Space, S::Space, S::Return}) press(sym);
                }
                typeKeys(session, "a");
            };
            auto answer = [&](const std::string &text) {
                auto result = resultFor(backend.submitted.back(), {text});
                session.onResult(result);
            };
            const std::string name = digit ? "-digit" : "";
            host.committed.clear();
            typeKeys(session, "rei");
            for (const S sym : {S::Space, S::Return, S::Return}) press(sym);
            choose();
            answer(phrase);
            expect("fill-choice-ahead" + name, state(), "田中御中へ、御中|あ||");
            session.reset();
            host.committed.clear();
            type("rei", phrase);
            press(S::Return);
            typeKeys(session, "ka");
            for (const S sym : {S::Space, S::Return, S::Return}) press(sym);
            choose();
            answer("課");
            expect("fill-choice-ahead-blank" + name, state(), "課御中へ、御中|あ||");
            session.reset();
            host.committed.clear();
        }
        {
            // A space after the keys of a chord that are still down is for what these type.
            aster::SessionConfig own = config;
            own.chordInput = true;
            FakeBackend asked;
            FakeHost other;
            aster::Session there(asked, other, own);
            auto letter = [&](char ch, bool down) {
                down ? there.processKey(Key::character(ch)) : there.releaseKey(Key::character(ch));
            };
            letter('a', true);
            letter('a', false);
            there.processKey(Key::special(S::Space));
            auto result = resultFor(asked.submitted.back(), {phrase});
            there.onResult(result);
            there.processKey(Key::special(S::Return));
            there.processKey(Key::special(S::Return));
            letter('k', true);
            letter('a', true);
            there.processKey(Key::special(S::Space));
            expect("fill-choice-chord", other.view.preeditText() + aster::toU8(asked.submitted.back().kana), "田中かへ、様か");
        }
        // The clipboard is read once the phrase goes in, and not before.
        host.clip = "二行の\n文章\n";
        type("rei", "「{clipboard}」{?日}");
        expect("fill-clipboard-candidate", host.view.preeditText() + std::to_string(host.clipRead), "「〔クリップボード〕」〔日〕0");
        press(S::Return);
        expect("fill-clipboard", state() + std::to_string(host.clipRead), "|「二行の⏎文章」〔日〕|日  [1/1]  Enter で確定|1");
        for (int i = 0; i < 3; ++i) {
            press(S::Escape);
        }
        type("rei", "「{clipboard}」");
        press(S::Return);
        expect("fill-clipboard-alone", state(), "「二行の\n文章」|||");
        Key undo = Key::special(S::BackSpace);
        undo.ctrl = true;
        host.tells = true;
        session.processKey(undo);
        expect("fill-clipboard-undone", state(), "|||");
        host.clip.clear();
        type("rei", "「{clipboard}」");
        press(S::Return);
        expect("fill-clipboard-empty", host.committed + host.notified, "「」クリップボードに文字がありません");
    }
    for (const bool old : {false, true}) {
        // The phrases of the dictionary, from a list.
        aster::SessionConfig config;
        config.enablePrediction = false;
        config.keymap.set(aster::KeyAction::Phrases, {*aster::parseKeyBinding("Control+t")});
        FakeBackend backend;
        FakeHost host;
        aster::Session session(backend, host, config);
        Key open = Key::character('t');
        open.ctrl = true;
        expect("phrases-wants", session.wantsKey(open) ? "y" : "n", "y");
        session.processKey(open);
        typeKeys(session, "re"); // (typed ahead: for the list)
        auto asked = backend.submitted.back();
        expect("phrases-asked", asked.kind == RequestKind::Phrases ? "y" : "n", "y");
        auto result = resultFor(asked, {"{?名前}様、ありがとうございます。", "{date:月}の日報", "A社の担当"},
                                {"おれい", "にっぽう", "たんとう"});
        if (old) {
            result = resultFor(asked, {"？"});
            result.kind = RequestKind::Conversion;
        }
        session.onResult(result);
        auto state = [&] {
            std::string out = host.view.aux + "|";
            for (const auto &c : host.view.candidates) out += c.text + "=" + c.comment + ",";
            return out;
        };
        if (old) {
            expect("phrases-old", state() + host.notified, "|定型文の一覧を出せません（変換サーバーが古い版です）");
            continue;
        }
        expect("phrases-typed-ahead", state(), "定型文: re|〔名前〕様、ありがとうございます。=おれい,");
        session.processKey(Key::special(S::BackSpace));
        session.processKey(Key::special(S::BackSpace));
        expect("phrases-list", state(), "定型文（文字を打つと絞り込み）|〔名前〕様、ありがとうございます。=おれい,"
                                        "12月16日の日報=にっぽう,A社の担当=たんとう,");
        typeKeys(session, "ni");
        expect("phrases-found", state(), "定型文: ni|12月16日の日報=にっぽう,");
        session.processKey(Key::special(S::Return));
        expect("phrases-in", host.committed + host.view.preeditText(), "12月16日の日報");
        // One with a blank is filled in first.
        host.committed.clear();
        session.processKey(open);
        auto again = resultFor(backend.submitted.back(), {"{?名前}様"}, {"おれい"});
        session.onResult(again);
        session.processKey(Key::character('1'));
        typeKeys(session, "ka");
        session.processKey(Key::special(S::Return));
        session.processKey(Key::special(S::Return));
        expect("phrases-filled", host.committed, "か様");
        session.processKey(open);
        auto none = resultFor(backend.submitted.back(), {});
        session.onResult(none);
        expect("phrases-none", host.view.aux + (host.notified.find("定型文がありません") == 0 ? "y" : "n"), "y");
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
                   "網膜炎\t網膜炎\t0\n記者\t新聞や雑誌の記者\t0\n長い\tあいうえおかきくけこさしすせそ\t0\n";
        }
        {
            aster::Meanings meanings; // unmapped before the file is removed
            expect("meanings-load", meanings.load(path.string()) ? "y" : "n", "y");
            expect("meanings-english", meanings.describe("Beautiful"),
                   "《形》美しい / 《形》みごとな");
            expect("meanings-japanese", meanings.describe("記者"), "新聞や雑誌の記者");
            expect("meanings-same", meanings.describe("網膜炎"), "");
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
            // The notes come first for words of Japanese origin; next to a candidate, for all.
            const std::string notes = std::string(ASTER_SOURCE_DIR) + "/data/usage-notes.tsv";
            expect("meanings-notes-load", meanings.loadNotes(notes) ? "y" : "n", "y");
            expect("meanings-notes", meanings.describe("替える"), "別のものと入れかえる");
            expect("meanings-notes-compound", meanings.describe("記者"), "記事を書く人");
            expect("meanings-notes-compare", meanings.compare("製作"), "道具や機械などを作ること");
            expect("meanings-notes-none", meanings.compare("長い机"), "");
            {
                // Sorted, each word once, and short enough to stand next to a candidate.
                std::ifstream in(notes, std::ios::binary);
                std::string line, before, wrong;
                while (std::getline(in, line)) {
                    const std::string word = line.substr(0, line.find('\t'));
                    const size_t end = line.rfind('\t');
                    if (word <= before || end <= word.size() + 1 || end == std::string::npos ||
                        aster::toU32(line.substr(word.size() + 1, end - word.size() - 1)).size() > 16) {
                        wrong += word + " ";
                    }
                    before = word;
                }
                expect("meanings-notes-file", wrong, "");
            }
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
        {
            // Kept as numbers in a file, which is made anew for another text, or if it is damaged.
            namespace fs = std::filesystem;
            const fs::path dir = fs::temp_directory_path() / "aster-test-connection";
            fs::remove_all(dir);
            fs::create_directories(dir);
            const auto text = dir / "c.txt", names = dir / "p.txt", cache = dir / "cache" / "c.bin";
            auto write = [](const fs::path &to, const std::string &what) { std::ofstream(to, std::ios::binary) << what; };
            auto read = [&](const fs::path &to) {
                aster::Connection one;
                const bool loaded = one.load(aster::toU8Path(text), aster::toU8Path(names), aster::toU8Path(to));
                return std::string(loaded ? "y" : "n") + (one.mapped() ? "m" : "-") + std::to_string(one.cost(1, 4)) +
                       "," + std::to_string(one.posId("名詞,数,*,*,*,*,*"));
            };
            write(text, connectionText);
            write(names, pos);
            expect("connection-cache-none", read({}), "y-3000,4");
            expect("connection-cache-made", read(cache), "ym3000,4");
            expect("connection-cache-used", read(cache), "ym3000,4");
            std::string bytes = aster::fileContents(cache).value_or("");
            bytes[bytes.size() - 1] ^= 1;
            write(cache, bytes);
            expect("connection-cache-damaged", read(cache), "ym3000,4");
            write(cache, bytes.substr(0, 70));
            expect("connection-cache-cut", read(cache), "ym3000,4");
            std::string other = connectionText;
            other.replace(other.find("3000", other.find("3000") + 1), 4, "21000");
            write(text, other);
            expect("connection-cache-other", read(cache), "ym21000,4");
            expect("connection-cache-nowhere", read(text / "x.bin"), "y-21000,4");
            expect("connection-cache-left", std::to_string(std::distance(fs::directory_iterator(dir / "cache"), fs::directory_iterator())), "1");
            fs::remove_all(dir);
        }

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
                // What is looked at only around the slip costs what the whole costs.
                std::string wrong;
                for (const std::string keys :
                     {"kurmade", "kurumdae", "krumade", "kurumadde", "kuruamde", "jurumade", "kurumad",
                      "kisyadekuru", "kisyadekuur", "kisyadewkuru", "kiyadekuru", "kosyadekuru"}) {
                    const auto best = aster::bestTypoFix(keys, lattice);
                    const auto found = aster::likelyFixes(keys, lattice, nullptr, 1, -1000000);
                    if (best.has_value() == found.empty() ||
                        (best && (best->cost != found[0].cost || best->typedCost != found[0].typedCost))) {
                        wrong += keys + (best ? "=" + aster::toU8(best->reading) : "") + " ";
                    }
                }
                expect("typo-around", wrong, "");
                // The model knows which of them is typed.
                std::string heard;
                auto scores = [&heard](const std::vector<std::string> &readings, bool whole) {
                    std::vector<float> out;
                    for (const auto &reading : readings) {
                        out.push_back(reading == "くるまで" ? 20.0f : reading == readings[0] ? 0.0f : 1.0f);
                    }
                    heard = readings[0] + (whole ? " all" : " more");
                    return out;
                };
                auto corrected = [&](aster::TypedKeys keys, bool more = false) {
                    if (more) {
                        keys.complete = keys.keys.size();
                    }
                    heard.clear();
                    const auto reading = aster::correctTypo(keys, dictionary, lattice, nullptr, {}, scores);
                    return (reading ? aster::toU8(*reading) : "-") + " " + heard;
                };
                expect("typo-model", corrected("kurmade") + "|" + corrected("kurumade"),
                       "くるまで くrまで all|- ");
                expect("typo-model-more", corrected("kurmade", true) + "|" + corrected("kurumde", true),
                       "くるまで くrまで more|- "); // (the end may go on)
                expect("typo-model-laughs", corrected("kurumadew") + "|" + corrected("kurmadewww"), "- |- ");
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
        expect("keyshift-few", opt32(aster::correctKeyShift("erp")), "(none)"); // (a name: ERP)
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
        // As the settings have it, and back.
        std::string settings, wrong;
        for (const auto &key : aster::parseKeyBindings("ctrl+J Ctrl+, Alt+; Enter esc pageup Shift+ISO_Left_Tab a # henkan_mode Win+F7")) {
            settings += aster::settingOf(key) + " ";
        }
        expect("key-setting", settings, "Control+Shift+j Control+comma Alt+semicolon Return Escape Page_Up Shift+Tab "
                                        "a numbersign Henkan Super+F7 ");
        for (const auto &info : aster::keyActions()) {
            for (const auto &key : aster::parseKeyBindings(info.defaults)) {
                if (aster::parseKeyBinding(aster::settingOf(key)) != key) {
                    wrong += std::string(info.name) + " ";
                }
            }
        }
        expect("key-setting-back", wrong, "");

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
        expect("shortcode-one-char", candidateTexts(host.view), "👍,"); // (used just now)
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

void addWordTests() {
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
    {
        // Settings switched with a key: at any time, and what is typed is shown anew.
        struct Host : FakeHost {
            aster::SessionConfig *config = nullptr;
            void switchSettings(const aster::Switched &what) override { what.apply(*config); }
        } host;
        aster::SessionConfig own = config;
        own.enablePrediction = false;
        own.keymap.set(aster::KeyAction::ToggleLive, {{Key::Sym::Char, 'l', false, true}});
        own.keymap.set(aster::KeyAction::TogglePunctuation, {{Key::Sym::Char, 'k', false, true}});
        host.config = &own;
        FakeBackend backend;
        aster::Session session(backend, host, own);
        Key live = Key::character('l'), marks = Key::character('k');
        live.ctrl = marks.ctrl = true;
        expect("toggle-wants", session.wantsKey(live) && session.wantsKey(marks) ? "y" : "n", "y");
        session.processKey(live);
        expect("toggle-idle", host.notified + (own.liveConversion ? " y" : " n"), "ライブ変換: オン y");
        session.processKey(live);
        typeKeys(session, "kyou,");
        const size_t asked = backend.submitted.size();
        session.processKey(live);
        expect("toggle-asks", backend.submitted.size() > asked ? "y" : "n", "y");
        auto result = resultFor(backend.submitted.back(), {"今日、"});
        session.onResult(result);
        expect("toggle-live", host.view.preeditText(), "今日、");
        session.processKey(marks);
        auto again = resultFor(backend.submitted.back(), {"今日、"});
        session.onResult(again);
        expect("toggle-marks", host.view.preeditText() + host.notified, "今日，句読点: ，．");
        session.processKey(live);
        expect("toggle-off", host.view.preeditText() + host.notified, "きょう，ライブ変換: オフ");
        session.processKey(marks);
        session.processKey(Key::special(Key::Sym::Return));
        expect("toggle-committed", host.committed, "きょう、");
        // In the middle of a conversion: what was typed is shown in that way after it, though the
        // names in it were looked for already.
        host.committed.clear();
        auto answers = [&] {
            for (size_t seen = 0; seen != backend.submitted.size();) {
                seen = backend.submitted.size();
                const bool converts = backend.submitted.back().kind == aster::RequestKind::Conversion;
                auto next = resultFor(backend.submitted.back(), converts ? std::vector<std::string>{"江＠ん"} : std::vector<std::string>{});
                session.onResult(next);
            }
        };
        typeKeys(session, "e@ns\\");
        answers();
        session.processKey(Key::special(S::Space));
        answers();
        session.processKey(live);
        session.processKey(Key::special(S::BackSpace));
        answers();
        expect("toggle-converting", host.view.preeditText(), "江＠ん");
        session.processKey(live);
        session.abandon();
        std::string codes;
        for (unsigned code = 0; code < 16; ++code) {
            const auto what = aster::Switched::from(code);
            codes += aster::Switched::from(what.code()) == what ? "y" : "n";
        }
        expect("toggle-codes", codes, "yyyyyyyyyyyyyyyy");
    }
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

    {
        // What was written in a window that keeps no history is the context there, and nowhere
        // else; nothing of it is learned.
        aster::SessionConfig plain;
        plain.enablePrediction = false;
        FakeBackend asked;
        FakeHost other;
        aster::Session own(asked, other, plain);
        auto contextOf = [&](const std::string &keys, const std::string &text) {
            typeKeys(own, keys);
            own.processKey(Key::special(S::Space));
            const std::string context = asked.submitted.back().condition.leftContext;
            auto made = resultFor(asked.submitted.back(), {text});
            own.onResult(made);
            own.processKey(Key::special(S::Return));
            return context;
        };
        contextOf("inu", "犬");
        expect("private-before", contextOf("neko", "猫"), "犬");
        other.noLearning = true;
        const size_t learned = asked.recorded.size();
        expect("private-within", contextOf("himitsu", "秘密"), "犬猫");
        expect("private-within-next", contextOf("sono2", "その2"), "犬猫秘密");
        expect("private-not-learned", std::to_string(asked.recorded.size() - learned), "0");
        other.noLearning = false;
        expect("private-elsewhere", contextOf("tori", "鳥"), "");
        expect("private-elsewhere-next", contextOf("uma", "馬"), "鳥");
    }

    auto profile = [](const char *program) {
        return aster::profileFor("foot, Visual Studio Code.exe = 山田/技術; thunderbird=営業 部;x=",
                                 program).value_or("(none)");
    };
    expect("profile-for", profile("/usr/bin/foot") + "," + profile("C:\\a\\Visual Studio Code.exe") +
                              "," + profile("org.mozilla.Thunderbird") + "," + profile("X") + "," +
                              profile("firefox"),
           "山田/技術,山田/技術,営業 部,,(none)");
}

// The emoji that were put in before come first.
void emojiUseTests() {
    namespace fs = std::filesystem;
    using aster::Key;
    using S = aster::Key::Sym;
    using A = aster::KeyAction;
    auto list = [](const std::vector<std::string> &emoji) {
        std::string out;
        for (const auto &one : emoji) out += one + ",";
        return out;
    };
    const fs::path path = fs::temp_directory_path() / "aster-test-emoji-used.tsv";
    fs::remove_all(path);
    {
        aster::EmojiUse used;
        used.assign("# comment\n👍\t3\r\n\n😄\n🎉\t9999999999\n👎\t0\n\t5\n");
        expect("emoji-used-read", list(used.latest()) + "|" + list(used.favorites()), "👍,🎉,👎,|👍,🎉,👎,");
        used.note("👎");
        used.note("👎");
        used.note("");
        used.note("a\tb");
        expect("emoji-used-note", list(used.latest()) + "|" + list(used.favorites()), "👎,👍,🎉,|👎,👍,🎉,");
        used.forget("👍");
        expect("emoji-used-forget", list(used.latest()), "👎,🎉,");
        // One of long ago does not stay first for ever.
        aster::EmojiUse much;
        for (int i = 0; i < 1000; ++i) much.note("👍");
        for (int i = 0; i < 40; ++i) much.note("🎉");
        expect("emoji-used-new", list(much.favorites()), "🎉,👍,");
        for (int i = 0; i < 300; ++i) much.note("x" + std::to_string(i));
        expect("emoji-used-most", std::to_string(much.latest().size()), "100");

        aster::EmojiUse one, other;
        one.setPath(path.string());
        other.setPath(path.string());
        one.note("👍");
        other.note("🎉");
        one.note("👍");
        other.refresh();
        expect("emoji-used-shared", list(other.latest()), "👍,🎉,");
        other.forget("👍");
        one.refresh();
        expect("emoji-used-forgotten", list(one.latest()), "🎉,");
        fs::remove(path);
        one.refresh();
        expect("emoji-used-gone", list(one.latest()), "");
    }

    aster::Shortcodes codes;
    codes.assign("smile\t😄\n+1\t👍\nthumbsup\t👍\n👍:skin-tone-2\t👍🏻\nthumbsup_tone1\t👍🏻\n");
    expect("shortcodes-code-of",
           codes.codeOf("👍") + "," + codes.codeOf("👍", "TH") + "," + codes.codeOf("👍", "x") + "," +
               codes.codeOf("👍🏻") + "," + codes.codeOf("🎉"),
           "+1,thumbsup,,thumbsup_tone1,");

    aster::SessionConfig config;
    config.enablePrediction = false;
    config.numPredictions = 2;
    FakeBackend backend;
    FakeHost host;
    host.shortcodes.assign("thunder\t⚡\nthumbsup\t👍\nthumbsdown\t👎\nthumb\t🖒\ntada\t🎉\n+1\t👍\n"
                           "👍:skin-tone-2\t👍🏻\n");
    aster::Session session(backend, host, config);
    auto shown = [&](const std::string &keys) {
        typeKeys(session, keys);
        const std::string out = candidateTexts(host.view);
        session.processKey(Key::special(S::Escape));
        return out;
    };
    auto commit = [&](const std::string &keys) {
        typeKeys(session, keys);
        session.processKey(Key::special(S::Return));
    };
    expect("emoji-first-none", shown(":") + "|" + shown(":t") + "|" + shown(":thu"), "||⚡,👍,");
    commit(":thumbsdown:");
    expect("emoji-first-one", shown(":") + "|" + shown(":t") + "|" + shown(":thu"), "👎,|👎,|👎,⚡,");
    // Chosen from the list, one deleted again, and one in another skin tone.
    typeKeys(session, "a:tad");
    session.processKey(Key::special(S::Tab));
    session.processKey(Key::special(S::Return));
    session.processKey(Key::special(S::Return));
    commit(":thunder:");
    typeKeys(session, ":+1:");
    session.processKey(Key::special(S::BackSpace));
    commit("a");
    expect("emoji-first-chosen", list(host.emojiUsed.latest()), "⚡,🎉,👎,");
    commit(":+1::skin-tone-2:");
    expect("emoji-first-toned", list(host.emojiUsed.latest()), "👍🏻,⚡,🎉,👎,");
    // What is typed exactly stays first.
    expect("emoji-first-exact", shown(":thumb"), "🖒,👎,");
    // What was dropped was not used.
    typeKeys(session, ":+1:");
    session.processKey(Key::special(S::Escape));
    expect("emoji-first-dropped", list(host.emojiUsed.latest()), "👍🏻,⚡,🎉,👎,");
    // The list of a lone ":" is as long as a page of candidates, and what is not wanted goes.
    typeKeys(session, ":");
    expect("emoji-recent-page", candidateTexts(host.view) + std::to_string(host.view.pageSize), "👍🏻,⚡,🎉,👎,9");
    expect("emoji-recent-code", host.view.candidates[0].comment + host.view.candidates[1].comment, ":thunder:");
    session.processKey(Key::special(S::Tab));
    session.processKey(Key::special(S::Tab));
    Key forget = Key::special(S::Delete);
    forget.ctrl = true;
    session.processKey(forget);
    expect("emoji-recent-forget", candidateTexts(host.view) + std::to_string(host.view.selected), "👍🏻,🎉,👎,1");
    session.processKey(Key::special(S::Return));
    session.processKey(Key::special(S::Return));
    expect("emoji-recent-put", host.committed.substr(host.committed.size() - 4), "🎉");
    typeKeys(session, ":");
    session.processKey(Key::special(S::Tab));
    for (int i = 0; i < 5; ++i) session.processKey(forget);
    expect("emoji-recent-all-forgotten", candidateTexts(host.view) + host.view.preeditText(), ":");
    session.processKey(Key::special(S::Escape));
    // One chosen for its reading counts as well, also for a segment.
    host.extras["ねこ"] = {{aster::Extra::Kind::Emoji, "🐈", ""}, {aster::Extra::Kind::Symbol, "ネコ印", "印"}};
    typeKeys(session, "neko");
    session.processKey(Key::special(S::Space));
    auto answer = resultFor(backend.submitted.back(), {"猫"});
    session.onResult(answer);
    session.processKey(Key::special(S::Space));
    expect("emoji-reading", host.view.preeditText(), "🐈");
    session.processKey(Key::special(S::Return));
    expect("emoji-reading-noted", list(host.emojiUsed.latest()), "🐈,");
    // Nothing is kept, or shown, where nothing is learned.
    host.isSensitive = true;
    commit(":tada:");
    expect("emoji-sensitive", list(host.emojiUsed.latest()) + shown(":"), "🐈,");
    host.isSensitive = false;
    host.paused = true;
    commit(":tada:");
    expect("emoji-paused", list(host.emojiUsed.latest()) + shown(":"), "🐈,");
    host.paused = false;
    // A key for the list is not needed: the default (Ctrl+Delete) is that of the learned words.
    expect("emoji-forget-key", aster::nameOf(config.keymap.keys(A::Forget)[0]), "Ctrl+Delete");
}

// Words that are often remembered wrongly.
void slipTests() {
    using aster::Key;
    using S = aster::Key::Sym;
    using K = aster::RequestKind;
    aster::Slips slips;
    slips.assign("# comment\nしゅみれーしょん\tしみゅれーしょん\tシミュレーション\tab\r\nうるおぼえ\tうろおぼえ\tうろ覚え\n"
                 "ゆういつ\tゆいいつ\t唯一\nまとをえ\tまとをい\t的を射|的をい\tb\nあ\t\tx\nい\n");
    auto find = [&](const std::u32string &reading) {
        const auto found = slips.find(reading);
        return found ? aster::toU8(found->reading) + (found->whole ? "!" : "") + " " : std::string("- ");
    };
    expect("slip-size", std::to_string(slips.size()), "4");
    expect("slip-found", find(U"しゅみれーしょん") + find(U"りゅうたいしゅみれーしょんげーむ") + find(U"うるおぼえ") +
                             find(U"うるおぼえなので") + find(U"かれはうるおぼえだ") + find(U"まとをえたいけん"),
           "しみゅれーしょん りゅうたいしみゅれーしょんげーむ うろおぼえ! うろおぼえなので かれはうろおぼえだ まとをいたいけん ");
    // Not in the middle of other words.
    expect("slip-other", find(U"りゆういつも") + find(U"ゆういつき") + find(U"つまとをえた") + find(U"きょう") + find(U""),
           "- - - - - ");
    {
        // The data: every entry can be found, and leads to something else.
        aster::Slips data;
        const std::string path = std::string(ASTER_SOURCE_DIR) + "/data/corrections.tsv";
        expect("slip-data", data.load(path) && data.size() > 150 ? "y" : "n", "y");
        std::ifstream in(path);
        std::string line, wrong;
        while (std::getline(in, line)) {
            if (line.empty() || line[0] == '#') continue;
            const auto reading = aster::toU32(line.substr(0, line.find('\t')));
            const auto found = data.find(reading);
            const auto again = found ? data.find(found->reading) : std::nullopt;
            wrong += !found || found->reading == reading || again ? aster::toU8(reading) + "," : "";
        }
        expect("slip-data-entries", wrong, "");
    }

    aster::SessionConfig config;
    config.enablePrediction = false;
    FakeBackend backend;
    FakeHost host;
    host.slips = slips;
    aster::Session session(backend, host, config);
    auto convert = [&](const std::string &keys, std::vector<std::string> answer) {
        session.processKey(Key::special(S::Escape));
        session.processKey(Key::special(S::Escape));
        typeKeys(session, keys);
        session.processKey(Key::special(S::Space));
        answerNoEnglish(session, backend);
        auto result = resultFor(backend.submitted.back(), std::move(answer));
        session.onResult(result);
    };
    auto answer = [&](std::vector<std::string> texts) {
        auto result = resultFor(backend.submitted.back(), std::move(texts));
        session.onResult(result);
    };
    convert("shumire-shonnga", {"シュミレーションが"});
    expect("slip-asked", aster::toU8(backend.submitted.back().kana), "しみゅれーしょんが");
    answer({"染みレーションが", "シミュレーションが"});
    expect("slip-offered", host.view.candidates[0].text + "," + host.view.candidates[1].text,
           "シュミレーションが,シミュレーションが");
    expect("slip-comment", host.view.candidates[1].comment, "もしかして: しみゅれーしょんが");
    // It is learned as it should be read.
    session.processKey(Key::special(S::Space));
    session.processKey(Key::special(S::Return));
    expect("slip-learned", backend.recorded.empty() ? "" : backend.recorded.back().first + "=" +
                                                                backend.recorded.back().second,
           "しみゅれーしょんが=シミュレーションが");
    // The answer does not have it: a whole word is written nevertheless, a part is not.
    convert("uruoboe", {"うる覚え"});
    answer({"ウロ覚え"});
    expect("slip-whole", host.view.candidates[1].text, "うろ覚え");
    convert("matowoetaikenn", {"的を得た意見"});
    answer({"的を居た意見"});
    expect("slip-not-there", backend.submitted.back().kind == K::Correction ? "typo" : "-", "typo");
    // It is right already, or it was chosen before.
    convert("shumire-shonn", {"シミュレーション"});
    answer({"シミュレーション"});
    expect("slip-right", host.view.candidates[1].comment, "");
    session.processKey(Key::special(S::Escape));
    session.processKey(Key::special(S::Escape));
    typeKeys(session, "uruoboe");
    session.processKey(Key::special(S::Space));
    auto learned = resultFor(backend.submitted.back(), {"うる覚え"}, {"うる覚え"});
    session.onResult(learned);
    expect("slip-chosen", aster::toU8(backend.submitted.back().kana), "うるおぼえ");
    // A key that is pressed meanwhile goes first.
    convert("uruoboe", {"うる覚え"});
    session.processKey(Key::special(S::Return));
    answer({"うろ覚え"});
    expect("slip-late", host.committed.substr(host.committed.size() - 12) + std::to_string(host.view.candidates.size()),
           "うる覚え0");
    config.correctTypos = false;
    convert("uruoboe", {"うる覚え"});
    expect("slip-off", aster::toU8(backend.submitted.back().kana), "うるおぼえ");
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
        typeKeys(*c.session, "Git");
        c.press(S::Space);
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
    // Where the application deletes within a sentence only: more than that goes with BackSpaces.
    for (const bool slow : {false, true}) {
        const std::string name = slow ? "-slow" : "";
        Case c;
        c.host.bySentence = true;
        c.host.slow = slow;
        c.start();
        auto arrive = [&] {
            if (slow) {
                c.host.underway = false;
                c.session->keyArrived();
            }
        };
        c.write("kyouha.", {"今日は。"});
        c.write("iitenki", {"良い天気"});
        c.press(undo);
        expect("sentence-within" + name, c.state() + std::to_string(c.host.backspaces), "今日は。|良い天気0");
        c.press(undo);
        arrive();
        expect("sentence-beyond" + name, c.asked() + " " + c.host.committed + std::to_string(c.host.backspaces),
               "きょうは。いいてんき 4");
        c.answer({"今日は。いい天気😀。"});
        c.press(S::Return);
        expect("sentence-wants" + name, c.session->wantsKey(undo) ? "y" : "n", "y");
        c.press(undo);
        expect("sentence-emoji" + name, c.state() + (c.host.notified.empty() ? "" : " told"),
               "今日は。いい天気😀。| told");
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
            // The caret goes where the phrase has it. All of it is taken back.
            for (const std::string how : {"caret", "end", "changed", "short", "conversion"}) {
                struct Host : FakeHost {
                    bool places = true;
                    bool placesCaret(const std::string &) const override { return places; }
                    void commitAround(const std::string &left, const std::string &right) override {
                        committed += left;
                        after = right + after;
                    }
                    void deleteAround(const std::string &left, const std::string &right) override {
                        committed.resize(committed.size() - left.size());
                        after.erase(0, right.size());
                    }
                    std::string state() const { return committed + "|" + after; }
                } host;
                host.tells = true;
                host.committed = "前";
                host.after = "後";
                host.places = how != "end";
                FakeBackend backend;
                aster::Session session(backend, host, typing);
                typeKeys(session, "tegami");
                if (how == "conversion") {
                    session.processKey(Key::special(S::Space));
                }
                auto result = resultFor(backend.submitted.back(), {"拝啓、{cursor}様{br}敬具"});
                session.onResult(result);
                if (live || how == "conversion") {
                    session.processKey(Key::special(S::Return));
                } else {
                    session.selectCandidate(0);
                }
                const std::string what = "caret-" + how + name;
                expect(what, host.state(), how == "end" ? "前拝啓、様\n敬具|後" : "前拝啓、|様\n敬具後");
                if (how == "changed") {
                    host.after = "殿" + host.after;
                } else if (how == "short") {
                    host.after = "様"; // (all that it tells)
                }
                const bool wants = session.wantsKey(undo);
                expect(what + "-wants", wants ? "y" : "n", how == "changed" ? "n" : "y");
                if (how == "changed") {
                    continue;
                }
                session.processKey(undo);
                expect(what + "-undone", host.state(),
                       how == "short" ? "前拝啓、|様" : "前|後");
                if (how == "conversion") { // (and the same again)
                    session.processKey(Key::special(S::Return));
                    expect(what + "-again", host.state(), "前拝啓、|様\n敬具後");
                }
            }
        }
    }
}

// Small things that depended on what had been shown on the way.
void shownOnTheWayTests() {
    using aster::Key;
    using S = aster::Key::Sym;
    Key undo = Key::special(S::BackSpace);
    undo.ctrl = true;
    {
        // A phrase with a date that was only offered: what was chosen instead is a word as any
        // other, also once it is taken back.
        aster::SessionConfig config;
        FakeBackend backend;
        FakeHost host;
        host.tells = true;
        aster::Session session(backend, host, config);
        typeKeys(session, "aa");
        auto offered = resultFor(backend.submitted.back(), {"{date}です", "嗚呼"});
        session.onResult(offered);
        session.processKey(Key::special(S::Space));
        answerNoEnglish(session, backend);
        auto converted = resultFor(backend.submitted.back(), {"嗚呼"});
        session.onResult(converted);
        session.processKey(Key::special(S::Return));
        session.processKey(undo);
        session.processKey(Key::special(S::Return));
        typeKeys(session, "a");
        session.processKey(Key::special(S::Return));
        session.processKey(undo);
        session.processKey(undo); // (with the one before it)
        auto again = resultFor(backend.submitted.back(), {"ああ亜", "亜"});
        session.onResult(again);
        session.processKey(Key::special(S::Down));
        backend.recorded.clear();
        session.processKey(Key::special(S::Return));
        expect("phrase-only-offered", host.committed + (backend.recorded.empty() ? "" : backend.recorded[0].second),
               "嗚呼あ嗚呼あ");
    }
    {
        // A word that was just registered is what the live conversion shows from then on.
        aster::SessionConfig config;
        config.enablePrediction = config.correctTypos = false;
        config.liveConversion = true;
        FakeBackend backend;
        FakeHost host;
        aster::Session session(backend, host, config);
        typeKeys(session, "ao");
        auto live = resultFor(backend.submitted.back(), {"青"});
        session.onResult(live);
        session.processKey(Key::special(S::F7));
        Key add = Key::character('d', true);
        add.ctrl = true;
        session.processKey(add);
        const size_t asked = backend.submitted.size();
        session.processKey(Key::special(S::BackSpace));
        expect("registered-live", (backend.submitted.size() > asked ? "asked " : "") +
                                      (backend.added.empty() ? "" : backend.added[0].second), "asked アオ");
    }
    {
        // With a space around English, the text is the same again after it was taken back.
        aster::SessionConfig config;
        config.enablePrediction = false;
        config.spaceAroundAlnum = true;
        FakeBackend backend;
        FakeHost host;
        host.tells = true;
        aster::Session session(backend, host, config);
        typeKeys(session, "ain.cp");
        for (size_t n = 0; n != backend.submitted.size();) {
            n = backend.submitted.size();
            auto found = resultFor(backend.submitted.back(), {"in.cp"}, {"in.cp"});
            found.kana = U"あin.cp";
            found.length = 6;
            session.onResult(found);
        }
        expect("space-shown", host.view.preeditText(), "あ in.cp");
        session.processKey(Key::special(S::Return));
        session.processKey(undo);
        expect("space-taken-back", host.committed + "|" + host.view.preeditText(), "|あ in.cp");
        session.processKey(Key::special(S::Return));
        expect("space-again", host.committed, "あ in.cp");
    }
}

// The field of the settings windows to try them in: nothing is kept there.
void trialTests() {
    using aster::Key;
    using S = aster::Key::Sym;
    Key list = Key::character(';'), add = Key::character('D'), paste = Key::character('p');
    list.alt = paste.alt = true;
    add.ctrl = add.shift = true;
    FakeBackend backend;
    aster::Trial trial(backend, {}, [] {});
    aster::SessionConfig config;
    config.enablePrediction = false;
    config.keymap.set(aster::KeyAction::PasteAs, {*aster::parseKeyBinding("Alt+p")});
    trial.setConfig(config);
    auto type = [&](const std::string &text) {
        for (const char c : text) trial.press(Key::character(c));
    };
    type("ka");
    trial.press(Key::special(S::Space));
    trial.onResult(resultFor(backend.submitted.back(), {"蚊", "香"}));
    trial.press(add);
    const std::string &aux = trial.view().aux;
    expect("trial-adds-nothing", aux.substr(std::min(aux.size(), aux.rfind(' ') + 1)) + "|" +
                                     std::to_string(backend.added.size()),
           "試し打ちの欄では登録できません|0");
    trial.press(Key::special(S::Return));
    trial.press(add);
    expect("trial-adds-nothing-after", aster::toU8(trial.left()) + "|" + trial.told(),
           "蚊|試し打ちの欄では登録できません");
    // Only what has an effect is offered, and it has: until the settings are read again.
    trial.clear();
    trial.press(paste);
    expect("trial-pastes-nothing", trial.told(), "試し打ちの欄では貼り付けられません");
    trial.press(list);
    std::string offered;
    for (const auto &one : trial.view().candidates) offered += one.text + ",";
    expect("trial-operations", offered, "ライブ変換をオンにする,句読点を ，． にする,カタカナで入力する,半角カナで入力する,");
    trial.press(Key::special(S::Return));
    expect("trial-switched", trial.told(), "ライブ変換: オン");
    type("kiku");
    expect("trial-switched-asks", backend.submitted.back().kind == aster::RequestKind::Conversion ? "y" : "n", "y");
    trial.setConfig(config);
    const size_t asked = backend.submitted.size();
    type("kiku");
    expect("trial-settings-again", std::to_string(backend.submitted.size() - asked), "0");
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
// The table of the settings that the windows show.
void settingTests() {
    const std::string docs = aster::fileContents(ASTER_SOURCE_DIR "/docs/settings.md").value_or("");
    std::string untold, first, twice;
    std::set<std::string> keys;
    for (const auto &field : aster::settingFields()) {
        if (docs.find("`" + std::string(field.key) + "`") == std::string::npos) {
            untold += std::string(field.key) + " ";
        }
        if (!keys.insert(field.key).second) {
            twice += std::string(field.key) + " ";
        }
        const auto choices = aster::choicesOf(field);
        if (!choices.empty() && std::string(choices[0].value) != field.fallback) {
            first += std::string(field.key) + " ";
        }
    }
    expect("settings-in-docs", untold, "");
    expect("settings-once", twice, "");
    expect("settings-default-first", first, "");
    expect("settings-label", aster::settingLabel("LiveConversion"), "ライブ変換（入力しながら変換する）");
    expect("settings-no-label", aster::settingLabel("Hoge"), "");
    auto wrong = [](const char *key, const char *value) {
        return aster::settingProblem(*aster::settingField(key), value).empty() ? "" : "wrong";
    };
    expect("settings-right",
           std::string(wrong("PageSize", "10")) + wrong("PageSize", "") + wrong("ThumbLeftKey", "space") +
               wrong("AssistantUrl", "http://localhost:11434") + wrong("AssistantModel", "qwen3.6") +
               wrong("AppSettings", "foot = LiveConversion=false") + wrong("Profile", "x"), "");
    expect("settings-wrong",
           std::string(wrong("PageSize", "11")) + wrong("PageSize", "1x") + wrong("ThumbLeftKey", "Hoge") +
               wrong("AssistantUrl", "http://example.com") + wrong("AssistantModel", "x:cloud") +
               wrong("AppSettings", "foot = Hoge=1"), "wrongwrongwrongwrongwrongwrong");
}

// How it is typed: the keys, those that took something away, and the time but for pauses.
void paceTests() {
    using aster::Key;
    using S = aster::Key::Sym;
    struct Case {
        FakeBackend backend;
        FakeHost host;
        aster::SessionConfig config;
        std::unique_ptr<aster::Session> session;
        uint32_t time = 1000;
        Case() {
            config.enablePrediction = false;
            session = std::make_unique<aster::Session>(backend, host, config);
        }
        // Each `after` so many milliseconds.
        bool press(Key key, uint32_t after = 100) {
            key.time = time += after;
            return session->processKey(key);
        }
        void type(const std::string &keys) {
            for (const char c : keys) press(Key::character(c));
        }
        std::string told() { return aster::paceText(std::exchange(backend.pace, {})); }
    };
    {
        Case c;
        c.type("akax");
        c.press(Key::special(S::BackSpace));
        c.press(Key::special(S::Return), 500);
        expect("pace", c.told() + " " + c.host.committed, "2 900 6 1 あか"); // (the first key has no time)
        // A pause is not counted, and what follows belongs to the next commit.
        c.press(Key::character('a'), 5000);
        c.press(Key::character('i'), 3000);
        c.press(Key::special(S::Return));
        expect("pace-pause", c.told(), "2 3100 3 0");
        // Keys that go to the application are none of it, nor the time around them.
        expect("pace-passes", c.press(Key::special(S::Return)) || c.press(Key::special(S::BackSpace)) ||
                                      c.press(Key::special(S::Left)) ? "y" : "n", "n");
        c.type("a");
        c.press(Key::special(S::Return));
        expect("pace-passed", c.told(), "1 100 2 0");
        Key shift = Key::special(S::Other);
        shift.modifier = true;
        c.type("a");
        c.press(shift);
        c.press(Key::special(S::Return));
        expect("pace-modifier", c.told(), "1 300 2 0");
        // What was given up was work, too.
        c.type("aiu");
        c.press(Key::special(S::Escape));
        c.type("e");
        c.press(Key::special(S::Return));
        expect("pace-given-up", c.told(), "1 600 6 0");
        // Typed ahead, a key counts once.
        c.type("ka");
        c.press(Key::special(S::Space));
        const auto request = c.backend.submitted.back();
        c.press(Key::special(S::Return));
        auto result = resultFor(request, {"蚊"});
        c.session->onResult(result);
        expect("pace-ahead", c.told() + " " + c.host.committed, "1 400 4 0 あかあいああえ蚊");
        // Elsewhere, it begins anew.
        c.type("a");
        c.session->forgetCommit();
        c.type("a");
        c.press(Key::special(S::Return));
        expect("pace-elsewhere", c.told(), "2 200 3 0");
        c.host.isSensitive = true;
        c.type("secret");
        c.press(Key::special(S::Return));
        expect("pace-secret", c.told(), "0 0 0 0");
    }
}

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
            // (Alt+; has the list of what else can be done.)
            expect(std::string("left-none ") + text, i.wants(key), key.alt ? "y" : "n");
            i.session.processKey(key);
            expect(std::string("left-none-asked ") + text, i.asked(), "-");
        }
        Left i(config, "東京");
        i.host.isSensitive = true;
        expect("left-password" + name, i.wants(key), "n");
        i.host.isSensitive = false;
        i.host.selected = "二\n行"; // (something is selected, but nothing to change)
        expect("left-selected" + name, i.wants(key), key.alt ? "y" : "n");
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
        // Fields for something that is not Japanese start off, and it is on again after them.
        using aster::FieldKind;
        std::string kinds;
        for (const auto kind : {FieldKind::Other, FieldKind::Email, FieldKind::Phone,
                                FieldKind::Number, FieldKind::Url}) {
            kinds += aster::startsOffIn("email, tel, number", kind) ? "y" : "n";
            kinds += aster::startsOffIn("url", kind) ? "y" : "n";
            kinds += aster::startsOffIn("", kind) ? "y" : "n";
        }
        expect("field-kinds", kinds, "nnn" "ynn" "ynn" "ynn" "nyn");
        aster::FieldSwitch fields;
        auto enter = [&fields](const std::vector<std::pair<bool, bool>> &all) {
            std::string out;
            for (const auto &[startsOff, on] : all) {
                const auto turn = fields.enter(startsOff, on);
                out += !turn ? "-" : *turn ? "on" : "off";
            }
            return out;
        };
        expect("field-off", enter({{false, true}, {true, true}, {true, false}, {false, false}}), "-off-on");
        expect("field-user-on", enter({{true, true}, {true, true}, {false, true}}), "off--");
        expect("field-was-off", enter({{true, false}, {false, false}, {false, true}}), "---");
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
            // Where there are several ways, a model says which: each place by itself.
            std::string asked;
            auto chosen = [&](std::u32string_view text, const std::u32string &liked, float by) {
                const auto words = aster::chooseWords(
                    text, {&dictionary, &connection, nullptr, nullptr},
                    [&](const std::vector<std::u32string> &readings) {
                        std::vector<float> scores;
                        asked.clear();
                        for (const auto &reading : readings) {
                            asked += aster::toU8(reading) + " ";
                            scores.push_back(reading.find(liked) != reading.npos ? by : 0.0f);
                        }
                        return scores;
                    });
                return words ? aster::toU8(aster::readingOfWords(*words).value_or(U"?")) : "-";
            };
            expect("reading-chosen", chosen(U"歴史の上", U"かみ", 9), "れきしのかみ");
            expect("reading-chosen-asked", asked, "れきしのうえ れきしのかみ ");
            expect("reading-not-sure", chosen(U"歴史の上", U"かみ", 1), "れきしのうえ");
            expect("reading-places", chosen(U"上の上", U"かみの", 9), "かみのうえ");
            asked.clear();
            expect("reading-one-way", chosen(U"歴史の者", U"x", 9), "れきしのもの");
            expect("reading-one-way-asked", asked, "");
            expect("reading-not-read", chosen(U"歴史鬱", U"x", 9), "?");
            const auto unscored = aster::chooseWords(
                U"歴史の上", {&dictionary, &connection, nullptr, nullptr},
                [](const std::vector<std::u32string> &readings) {
                    return std::vector<float>(readings.size(),
                                              -std::numeric_limits<float>::infinity());
                });
            expect("reading-unscored", aster::toU8(aster::readingOfWords(*unscored).value()),
                   "れきしのうえ");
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
        expect("recent-no-key", listed(c.host.recent), "ひみつ,"); // (it is among the operations)
        c.host.recent.remove("ひみつ");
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
    {
        // What was written in several commits, as one: the second in the list, as the last commit is
        // put in by Enter and 1. What was typed between them is in it, too.
        Case c(config);
        auto passages = [&] {
            std::string out;
            for (const auto &text : c.host.recent.passages()) out += text + ";";
            return out;
        };
        auto typed = [&](const Key &key) { // that the application gets
            if (!c.key(key)) {
                key.sym == S::BackSpace ? c.host.committed.erase(c.host.committed.size() - 1)
                                        : c.host.committed += key.sym == S::Return ? "\n" : key.sym == S::Space ? " " : std::string(1, static_cast<char>(key.ch));
            }
        };
        c.commit("honjitsuno", "本日の");
        c.commit("kaigi", "会議");
        expect("passage-short", passages(), "");
        c.commit("ha15jikara", "は15時からです。");
        expect("passage", passages(), "本日の会議は15時からです。;");
        typed(Key::special(S::Return));
        c.commit("yoroshiku", "よろしく");
        // One that is taken back goes from it, and so does what BackSpace takes.
        c.key(undo);
        expect("passage-undone", passages(), "本日の会議は15時からです。\n;");
        c.key(Key::special(S::Return));
        expect("passage-undone-again", passages(), "本日の会議は15時からです。\nよろしく;");
        typed(Key::special(S::Space));
        typed(Key::special(S::BackSpace));
        c.key(Key::special(S::BackSpace));
        expect("passage-backspace", passages(), "本日の会議は15時からです。\nよろし;");
        c.commit("ku", "く");
        c.key(open);
        expect("passage-list", c.lines() + "|" + c.host.view.candidates.at(1).comment, "*よろしく/本日の会議は15時からです。⏎よろしく/は15時からです。/会議/本日の|文章、18 文字、2 行");
        c.key(Key::special(S::Escape));
        // Elsewhere, another one: after the caret moved, and in another field. That of a message that
        // was sent ends, too.
        c.key(Key::special(S::Left));
        c.commit("tsugino", "次の予定をお知らせします");
        c.commit("bunshou", "文章");
        expect("passage-moved", passages(), "次の予定をお知らせします文章;本日の会議は15時からです。\nよろしく;");
        c.session.forgetCommit();
        c.commit("betsuno", "別の欄に書いた長い文章");
        c.commit("desu", "です");
        typed(Key::special(S::Return));
        c.host.committed.clear(); // (sent)
        c.commit("sonotsugi", "その次に送った長い文章");
        c.commit("desu", "ですよ");
        expect("passage-sent", passages(),
               "その次に送った長い文章ですよ;別の欄に書いた長い文章です;次の予定をお知らせします文章;本日の会議は15時からです。\nよろしく;");
        c.key(open);
        expect("passage-order", c.lines().substr(0, std::string("*ですよ/その次に送った長い文章ですよ/その").size()), "*ですよ/その次に送った長い文章ですよ/その");
        c.key(Key::character('2'));
        expect("passage-put", c.host.committed, "その次に送った長い文章ですよその次に送った長い文章ですよ");
        expect("passage-put-once", passages().substr(0, passages().find(';')), "その次に送った長い文章ですよ");
        c.key(open);
        for (int i = 0; i < 20 && !c.host.view.candidates.at(static_cast<size_t>(c.host.view.selected)).text.starts_with("別の欄に書いた長い文章です"); ++i) {
            c.key(Key::special(S::Down));
        }
        c.key(forget);
        expect("passage-forgotten", std::to_string(passages().find("別の欄")), std::to_string(std::string::npos));
        c.key(Key::special(S::Escape));
        // Only so many, and not for ever longer.
        aster::RecentCommits recent;
        uint64_t id = 0;
        for (int i = 0; i < 700; ++i) id = recent.write(id, "これは長い文章の一部です。");
        std::string sizes;
        for (const auto &text : recent.passages()) sizes += text.size() <= 12000 ? "y" : "n";
        expect("passage-long", sizes, "yyy");
        for (int i = 0; i < 30; ++i) recent.write(recent.write(0, "これは長い文章"), "の一部です。" + std::to_string(i));
        expect("passage-most", std::to_string(recent.passages().size()) + recent.passages()[0], "10これは長い文章の一部です。29");
    }
    {
        // In a terminal a line break would run what is there: Enter ends the text, and one with more
        // lines goes in as one.
        Case c(config);
        c.host.isTerminal = true;
        c.commit("honjitsuno", "本日の会議は15時");
        c.commit("karadesu", "からです。");
        c.key(Key::special(S::Return));
        c.commit("tsugi", "次のコマンドの説明");
        c.commit("desu", "です。");
        std::string all;
        for (const auto &text : c.host.recent.passages()) all += text + ";";
        expect("passage-terminal", all, "次のコマンドの説明です。;本日の会議は15時からです。;");
        c.host.recent.add("一行目\n二行目");
        c.host.committed.clear();
        c.key(open);
        c.key(Key::special(S::Return));
        expect("recent-terminal-lines", c.host.committed, "一行目二行目");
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
