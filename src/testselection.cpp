// Unit tests: what changes text that is there already.
#include "numberstyle.h"
#include "tests.h"

#include "grammar.h"
#include "honorific.h"
#include "pastetext.h"
#include "sentences.h"
#include "translator.h"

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
             {"ひらがな", "再変換 カタカナ 半角カナ 文体をそろえる（です・ます / だ・である） 敬語にする ほかの操作…"},
             {"ABC", "全角英数 ほかの操作…"},
             {"kyouha", "再変換 全角英数 ほかの操作…"},
             {"東京だ。", "再変換 ひらがな カタカナ 半角カナ ふりがな 文体をそろえる（です・ます / だ・である） 調べる 敬語にする ほかの操作…"},
             {"", "クリップボードから整えて貼り付ける 学習を止める ライブ変換をオンにする 句読点を ，． にする Aster の設定を開く "
               "手書きで漢字を探す カーソルの左の文章を見直す 定型文から入れる… カタカナで入力する 半角カナで入力する"},
             {"二\n行", "クリップボードから整えて貼り付ける 学習を止める ライブ変換をオンにする 句読点を ，． にする Aster の設定を開く "
               "手書きで漢字を探す 定型文から入れる… カタカナで入力する 半角カナで入力する"}}) {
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
        // How long it is, where not all of it is seen; and the sum of numbers.
        Case c(config, "ひらがなだけで書いた、少し長い文章。");
        c.session.processKey(edit);
        expect("selection-length", c.host.view.aux, "選択した文字列を: ひらがなだけで書いた、少…（18 文字）");
        Case lines(config, "一行目か\n\n三行目か\u3099");
        lines.session.processKey(edit);
        expect("selection-length-lines", lines.host.view.aux, "選択した文字列を: 一行目か⏎⏎三行目か\u3099（8 文字、3 行）");
        Case pair(config, "二\n行");
        pair.session.processKey(edit);
        expect("selection-length-operations", pair.host.view.aux, "操作（文字を打つと絞り込み）  選択: 2 文字、2 行");
        Case longer(config, std::string(1500, 'a'));
        longer.session.processKey(edit);
        expect("selection-length-longer", longer.host.view.aux.substr(longer.host.view.aux.find("選択: ")), "選択: 1000 文字以上");
        Case sum(config, "1,200円\n3,400円\n");
        sum.session.processKey(edit);
        expect("selection-sum", sum.menu() + "|" + sum.host.view.candidates[0].comment, "合計と平均 ほかの操作…|4,600円");
        sum.session.processKey(Key::special(S::Return));
        expect("selection-sums", sum.host.view.aux + "|" + sum.host.view.candidates[1].text + sum.host.view.candidates[1].comment,
               "選択した数の合計と平均|2,300円平均");
        sum.session.processKey(Key::character('3'));
        expect("selection-sum-added", sum.state(), "前。1,200円\n3,400円\n合計 4,600円\n|");
        sum.session.processKey(undo);
        expect("selection-sum-undone", sum.state(), "前。1,200円\n3,400円\n|");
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
    // Another way to write a date or a number.
    {
        Case c(config, "2026/12/27");
        c.session.processKey(edit);
        expect("rewrite-listed", c.menu(), "全角英数 書き方を変える ほかの操作…");
        expect("rewrite-shown", c.host.view.candidates.at(1).comment, "2026年12月27日");
        c.session.processKey(Key::character('2'));
        expect("rewrite-aux", c.host.view.aux, "「2026/12/27」の書き方");
        expect("rewrite-list", c.menu(),
               "2026年12月27日 2026年12月27日（日） 2026-12-27 12月27日（日） 令和8年12月27日 12月27日");
        c.session.processKey(Key::special(S::Escape)); // (to the first list, and back)
        expect("rewrite-back", c.menu() + " " + std::to_string(c.host.view.selected),
               "全角英数 書き方を変える ほかの操作… 1");
        c.session.processKey(Key::special(S::Return));
        c.session.processKey(Key::character('5'));
        expect("rewrite-done", c.state(), "前。令和8年12月27日|");
        c.session.processKey(undo);
        expect("rewrite-undone", c.state(), "前。2026/12/27|");
    }
    // What a word means. Nothing is changed.
    {
        Case c(config, "考えた");
        c.host.meanings = {{"考える", "頭を働かせる"}, {"考", "x"}};
        expect("look-up-wants", c.choose("調べる", edit) ? "y" : "n", "y");
        expect("look-up-asked", c.asked(), "reading 考えた");
        expect("look-up-waits", c.host.view.aux + " " + c.menu(), "「考えた」（…） 頭を働かせる");
        expect("look-up-word", c.host.view.candidates[0].comment, "考える");
        c.answer({"かんがえた"});
        expect("look-up-read", c.host.view.aux, "「考えた」（かんがえた）");
        c.session.processKey(Key::special(S::Escape));
        expect("look-up-back", c.menu().substr(0, 9), "再変換");
        c.session.processKey(Key::special(S::Return)); // (it is still the one that is chosen)
        expect("look-up-again", c.menu(), "頭を働かせる");
        c.session.processKey(Key::special(S::Return));
        expect("look-up-closed", c.state() + " " + c.menu(), "前。|考えた ");
        // The answer comes when it is closed, or not at all.
        c.answer({"かんがえた"});
        expect("look-up-late", c.state() + " " + c.menu(), "前。|考えた ");
        Case d(config, "網膜");
        d.choose("調べる", edit);
        d.answer({});
        expect("look-up-unknown", d.host.view.aux + " " + d.menu(), "「網膜」 意味は辞書にありません");
        // English is not read.
        Case e(config, "retina");
        e.host.meanings = {{"retina", "網膜"}};
        const size_t asked = e.backend.submitted.size();
        e.choose("調べる", edit);
        expect("look-up-english", e.host.view.aux + " " + e.menu(), "「retina」 網膜");
        expect("look-up-english-asks", std::to_string(e.backend.submitted.size() - asked), "0");
        Case f(config, "かな");
        f.host.isSensitive = true;
        expect("look-up-sensitive", f.session.wantsKey(edit) ? "y" : "n", "n");
    }
    {
        aster::SessionConfig own = config;
        own.keymap.set(aster::KeyAction::LookUp, {*aster::parseKeyBinding("Alt+l")});
        own.keymap.set(aster::KeyAction::Rewrite, {*aster::parseKeyBinding("Alt+r")});
        Key look = Key::character('l'), rewrite = Key::character('r');
        look.alt = rewrite.alt = true;
        Case c(own, "千二百円");
        expect("rewrite-own-key", c.session.wantsKey(rewrite) ? "y" : "n", "y");
        c.session.processKey(rewrite);
        expect("rewrite-own-list", c.menu(), "1,200円 1200円 一二〇〇円");
        c.session.processKey(Key::special(S::Escape));
        expect("rewrite-own-closed", c.menu(), "");
        c.session.processKey(look);
        expect("look-up-own-key", c.menu(), "意味は辞書にありません");
        Case d(own, "です");
        expect("look-up-not-wanted", std::string(d.session.wantsKey(look) ? "y" : "n") +
                                         (d.session.wantsKey(rewrite) ? "y" : "n"), "nn");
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
            d.session.processKey(edit);
            expect("restyle-length " + std::to_string(length),
                   d.menu().find("文体") != std::string::npos ? "y" : "n",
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
               "文体をそろえる（です・ます / だ・である） 表記をそろえる（設定のとおりに） 敬語にする ほかの操作…");
        const auto &last = c.host.view.candidates.at(1);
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
            e.session.processKey(edit);
            expect("respell-length " + std::to_string(length),
                   e.menu().find("表記") != std::string::npos ? "y" : "n",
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
                typeKeys(e.session, "ka"); // (nothing is selected that this would replace)
                e.answer({});
                expect("settle-left-typed", e.state(), "東京||か");
                e.session.abandon();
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
        size_t place() const { // of 言い換え in the list
            const auto &list = host.view.candidates;
            return static_cast<size_t>(std::find_if(list.begin(), list.end(), [](const auto &one) {
                                           return one.text == "言い換え";
                                       }) - list.begin()) % std::max<size_t>(list.size(), 1);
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
        const size_t count = c.place() + 1;
        expect("rephrase-listed", c.host.view.candidates[c.place()].text + " " +
                                      c.host.view.candidates[c.place()].comment,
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
        expect("rephrase-listed-some", c.host.view.candidates[c.place()].comment, "用いる、使用する…");
        c.session.processKey(edit);
        c.host.synonyms = words;
        c.session.processKey(edit);
        c.session.selectCandidate(static_cast<int>(c.place()));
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
        c.session.selectCandidate(static_cast<int>(c.place()));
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
        c.digit(c.place() + 1);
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
                const bool given = i < 4 || commands[i].name == "要点から文章にする";
                out += (i > 0 ? "|" : "") + commands[i].name + (given ? "" : "=" + commands[i].instruction);
            }
            return out;
        };
        const std::string always = "誤字を直す|丁寧にする|短くする|英語にする";
        const std::string last = "|要点から文章にする"; // (behind the user's own)
        expect("assistant-commands", names(""), always + last);
        expect("assistant-commands-own", names(" 敬語 = 取引先への敬語にする。;; 関西弁にする ;=x; y= ; z＝a=b；w"),
               always + "|敬語=取引先への敬語にする。|関西弁にする=関西弁にする|z=a=b|w=w" + last);
        expect("assistant-commands-many",
               std::to_string(aster::assistantCommands("a;b;c;d;e;f;g;h").size()), "10");
    }
    {
        // Where it is to write something of its own, it is told so, and what it has of the text again
        // goes.
        using Values = std::vector<std::pair<std::string, std::string>>;
        for (const auto &[texts, want] : std::vector<std::pair<std::pair<std::string, std::string>, std::string>>{
                 {{"機能は次のとおりです。\n- 分類\n- ", "- 日付ごとの整理"}, "日付ごとの整理"},
                 {{"昨日は雨だったので、", "昨日は雨だったので、家にいた。"}, "家にいた。"},
                 {{"昨日は雨だったので、", "家にいた。"}, "家にいた。"},
                 {{"Today I will", "write it."}, " write it."},
                 {{"ここで", "で"}, "で"}}) {
            expect("assistant-goes-on " + texts.second, aster::continuationOf(texts.first, texts.second), want);
        }
        auto sent = [](const char *instruction, const std::string &text) {
            const auto request = aster::json::parse(aster::assistantRequest("m", instruction, text, false));
            return (*request)["messages"].at(0)["content"].string() + "\n" +
                   (*request)["messages"].at(1)["content"].string();
        };
        auto has = [](const std::string &text, const char *part) { return text.find(part) != std::string::npos ? "y" : "n"; };
        const std::string more = sent(aster::kGoOn, "昨日は雨だったので、");
        expect("assistant-sent-more", std::string(has(more, "文章を書く手伝い")) + has(more, "続く文章") +
                                          has(more, "<書いている文章>\n昨日は雨だったので、\n"), "yyy");
        for (const auto &[text, parts] : Values{{"いつにしますか\uEE01木曜", "ynnny"}, {"いつにしますか", "nynnn"},
                                                {"おめでとう！", "nnynn"}, {"Could you come?", "nynyn"}}) {
            const std::string reply = sent(aster::kReply, text);
            expect("assistant-sent-reply " + text,
                   std::string(has(reply, "要点を全部")) + has(reply, "まだ決まっていません") + has(reply, "お祝いです") +
                       has(reply, "not in Japanese") + has(reply, "<要点>\n木曜\n</要点>"), parts);
        }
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
        aster::AssistantOptions options;
        options.url = server.address();
        options.model = "m";
        backend.setAssistant(options);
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
            do {
                key(Key::special(S::Up));
            } while (host.view.selected > 0 &&
                     host.view.candidates[static_cast<size_t>(host.view.selected)].text !=
                         "LLM で書き換える");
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
        const size_t count = c.host.view.candidates.size() - 3; // (調べる and others are behind it)
        expect("assist-listed", c.host.view.candidates[count - 1].text, "LLM で書き換える");
        const std::string first = c.lines();
        c.key(Key::special(S::Up));
        c.key(Key::special(S::Up));
        c.key(Key::special(S::Up));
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
        expect("menu-eleven", shown(), "14/10 再変換");
        const Key down = Key::special(S::PageDown), up = Key::special(S::PageUp);
        expect("menu-page-wants", session.wantsKey(down) && session.wantsKey(up) ? "y" : "n", "y");
        session.processKey(down);
        expect("menu-page", shown(), "14/10 LLM で書き換える");
        session.processKey(down);
        expect("menu-page-last", shown(), "14/10 ほかの操作…");
        session.processKey(Key::character('5')); // (there is no fifteenth)
        expect("menu-page-none", shown(), "14/10 ほかの操作…");
        session.processKey(up);
        expect("menu-page-first", shown(), "14/10 再変換");
        session.processKey(up);
        expect("menu-page-stays", shown(), "14/10 再変換");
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
        // What comes after the text left of the caret.
        aster::SessionConfig own = config;
        own.keymap.set(aster::KeyAction::GoOn, {*aster::parseKeyBinding("Alt+g")});
        own.keymap.set(aster::KeyAction::Reply, {*aster::parseKeyBinding("Alt+r")});
        Key more = Key::character('g'), reply = Key::character('r');
        more.alt = reply.alt = true;
        Case c(own, "");
        c.host.committed = "昨日は雨だったので、";
        expect("write-more-wants", c.session.wantsKey(more) ? "y" : "n", "y");
        c.key(more);
        expect("write-more-asked", c.asked() + c.host.view.aux,
               std::string(aster::kGoOn) + "|昨日は雨だったので、LLM が続きを書いています…  Esc でやめる");
        c.answer({"家にいた。"});
        expect("write-more-shown", c.lines() + c.host.view.aux + c.state(),
               "家にいた。続き: Enter で入れる  Esc でやめる昨日は雨だったので、|");
        c.key(Key::special(S::Return));
        expect("write-more", c.state() + c.host.telling, "昨日は雨だったので、家にいた。|続きを入れました（Ctrl+BackSpace で消せます）");
        Key undo = Key::special(S::BackSpace);
        undo.ctrl = true;
        c.key(undo);
        expect("write-more-undone", c.state(), "昨日は雨だったので、|");
        c.key(more);
        c.host.committed += "x"; // (changed meanwhile)
        c.answer({"家にいた。"});
        expect("write-more-changed", c.state() + c.lines(), "昨日は雨だったので、x|");
        c.host.committed.clear();
        expect("write-more-nothing", c.session.wantsKey(more) ? "y" : "n", "n");
        // An answer to what was copied; what is selected are its points.
        c.host.clip = "いつにしますか？\n";
        expect("write-reply-wants", c.session.wantsKey(reply) ? "y" : "n", "y");
        c.key(reply);
        expect("write-reply-asked", c.asked(), std::string(aster::kReply) + "|いつにしますか？");
        c.answer({"確認します。"});
        expect("write-reply-shown", c.lines() + c.host.view.aux + c.host.view.description,
               "確認します。返信: Enter で入れる  Esc でやめる受け取った文章: いつにしますか？");
        c.key(Key::special(S::Return));
        expect("write-reply", c.state() + c.host.telling, "確認します。|返信を入れました（Ctrl+BackSpace で消せます）");
        c.host.selected = "木曜";
        c.key(reply);
        expect("write-reply-points", c.asked(), std::string(aster::kReply) + "|いつにしますか？|木曜");
        c.answer({"木曜でお願いします。"});
        c.key(Key::special(S::Return));
        expect("write-reply-replaced", c.state(), "確認します。木曜でお願いします。|");
        c.host.clip.clear();
        c.key(reply);
        expect("write-reply-nothing", c.host.notified + c.host.view.aux, "返信する文章を、先にコピーしてください");
        // While something is converted, that are the points.
        c.host.clip = "いつにしますか？";
        typeKeys(c.session, "mokuyou");
        c.key(Key::special(S::Space));
        c.answer({"木曜"});
        Key edit = Key::character(';');
        edit.alt = true;
        c.key(edit);
        for (int i = 0; i < 20 && c.lines().find("コピーした") == std::string::npos; ++i) {
            c.key(Key::special(S::Up)); // (the last one has the others)
            c.key(Key::special(S::Return));
        }
        typeKeys(c.session, "hensin");
        expect("write-reply-listed", c.lines(), "コピーした文章への返信を LLM に書かせる（これを要点に）");
        c.key(Key::special(S::Return));
        expect("write-reply-converting", c.asked(), std::string(aster::kReply) + "|いつにしますか？|木曜");
        c.answer({"木曜でお願いします。"});
        c.key(Key::special(S::Return));
        expect("write-reply-candidate", c.host.view.preeditText(), "木曜でお願いします。");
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
            expect("assist-not-listed", c.lines().find("LLM で") == std::string::npos ? "y" : "n", "y");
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
            session.processKey(Key::special(S::Up)); // (over ほかの操作, 敬語 and 調べる)
            session.processKey(Key::special(S::Up));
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
        expect("proof-mixed", c.asked(), "|" + text + "\uEE01mixed");
        c.answer({"以内"}, {"0 2"}); // (an old server, that takes it for a sentence)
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
        c.answer({}, {});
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
            expect("proof-none-told", c.host.notified, "直した方がよさそうな所は見つかりませんでした");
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
        for (const char *other : {"", "abc"}) {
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
    {
        // With why, and what is not the same everywhere, which comes last.
        Case c(config, "ここで食べれるのだ。確認して下さい。送ってください。");
        c.session.processKey(fix);
        c.answer({"られる"}, {"5 2 ら抜き"});
        expect("proof-reason", c.host.view.aux, "見直し 1（ら抜き）: ここで食べ【れる】のだ。確認して下…");
        c.answer({}, {});
        c.answer({}, {});
        c.answer({"下さい", "れれ"}, {"21 4 表記の混在", "6 1 文体の混在"}); // (one is there already)
        c.session.processKey(Key::special(S::Return));
        expect("proof-reason-mixed", c.host.view.aux.substr(0, 40), std::string("見直し 2/2（表記の混在）: …。送って").substr(0, 40));
        c.session.processKey(Key::special(S::Return));
        expect("proof-reason-done", c.host.committed, "前の文。ここで食べられるのだ。確認して下さい。送って下さい。");
    }
    {
        // What is left of the caret, right after a commit.
        Case c(config, "");
        auto commit = [&](const std::string &keys, const std::string &written) {
            typeKeys(c.session, keys);
            c.session.processKey(Key::special(S::Space));
            c.answer({written}, {});
            c.session.processKey(Key::special(S::Return));
        };
        c.host.committed = "前の行\n以外と簡単だ。";
        expect("proof-left-not-now", c.session.wantsKey(fix) ? "y" : "n", "n");
        commit("soudesu", "そうです");
        expect("proof-left-wants", c.session.wantsKey(fix) ? "y" : "n", "y");
        c.session.processKey(fix);
        expect("proof-left-asked", c.asked(), "|以外と簡単だ。");
        c.answer({"意外"}, {"0 2"});
        expect("proof-left-shown", c.host.view.aux, "見直し 1/1: 【以外】と簡単だ。そうで…");
        c.session.processKey(Key::special(S::Return));
        expect("proof-left-done", c.host.committed + "|" + c.host.telling.substr(0, 1),
               "前の行\n意外と簡単だ。そうです|1");
        Key undo = Key::special(S::BackSpace);
        undo.ctrl = true;
        c.session.processKey(undo);
        expect("proof-left-undo", c.host.committed, "前の行\n以外と簡単だ。そうです");
        // The text changed meanwhile: it is left alone.
        commit("ne", "ね");
        c.session.processKey(fix);
        c.host.committed += "x";
        c.answer({"意外"}, {"0 2"});
        expect("proof-left-changed", c.host.committed + (c.session.offering() ? " offering" : ""),
               "前の行\n以外と簡単だ。そうですねx");
        // Nothing in it that could be wrong: it ends at once.
        for (const bool selected : {false, true}) {
            c.host.committed = "前の行\n";
            c.host.selected.clear();
            commit("hai", "はい");
            c.host.selected = selected ? "はい" : "";
            c.host.telling.clear();
            const size_t asked = c.backend.submitted.size();
            expect("proof-short-wants", c.session.wantsKey(fix) ? "y" : "n", "y");
            c.session.processKey(fix);
            expect("proof-short",
                   std::to_string(c.backend.submitted.size() - asked) + "|" + c.host.view.aux +
                       "|" + c.host.telling + (c.session.offering() ? "|offering" : ""),
                   "0||直した方がよさそうな所は見つかりませんでした");
        }
    }
    for (const bool slow : {false, true}) {
        // In a terminal, which tells nothing: what was committed in its line, and only what
        // changes goes.
        Case c(config, "");
        c.host.tells = false;
        c.host.isTerminal = true;
        c.host.slow = slow;
        c.host.committed.clear();
        auto commit = [&](const std::string &keys, const std::string &written) {
            typeKeys(c.session, keys);
            c.session.processKey(Key::special(S::Space));
            c.answer({written}, {});
            c.session.processKey(Key::special(S::Return));
        };
        auto arrive = [&] {
            if (std::exchange(c.host.underway, false)) {
                c.session.keyArrived();
            }
        };
        commit("kyouha", "今日は");
        commit("igaitokanntann", "以外と簡単");
        commit("desu", "です。");
        expect("proof-terminal-wants", c.session.wantsKey(fix) ? "y" : "n", "y");
        c.session.processKey(fix);
        expect("proof-terminal-asked", c.asked(), "|今日は以外と簡単です。");
        c.answer({"意外"}, {"3 2"});
        c.session.processKey(Key::special(S::Return));
        arrive();
        expect("proof-terminal-done", c.host.committed + "|" + std::to_string(c.host.backspaces),
               "今日は意外と簡単です。|8");
        Key undo = Key::special(S::BackSpace);
        undo.ctrl = true;
        c.session.processKey(undo);
        arrive();
        expect("proof-terminal-undo", c.host.committed, "今日は以外と簡単です。");
        // Once another key went there, nothing is known of it any more.
        commit("ne", "ね");
        c.session.processKey(Key::special(S::Left));
        expect("proof-terminal-moved", c.session.wantsKey(fix) ? "y" : "n", "n");
        commit("hai", "はい😀");
        expect("proof-terminal-wide", c.session.wantsKey(fix) ? "y" : "n", "n");
    }
    {
        // Before Return sends a message.
        Case c(config, "");
        c.host.committed.clear();
        c.host.checks = true;
        auto commit = [&](const std::string &keys, const std::string &written) {
            typeKeys(c.session, keys);
            c.session.processKey(Key::special(S::Space));
            c.answer({written}, {});
            c.session.processKey(Key::special(S::Return));
        };
        const Key enter = Key::special(S::Return);
        commit("igaitokanntann", "以外と簡単");
        expect("send-asked", c.asked(), "|以外と簡単");
        expect("send-not-known", c.session.wantsKey(enter) ? "y" : "n", "n");
        c.answer({"意外", "られる"}, {"0 2", "3 2 ら抜き"});
        expect("send-quiet", c.host.view.aux, "");
        Key shifted = enter;
        shifted.shift = true;
        expect("send-wants", std::string(c.session.wantsKey(enter) ? "y" : "n") +
                                 (c.session.wantsKey(shifted) ? "y" : "n"), "yn");
        expect("send-stops", c.session.processKey(enter) ? "y" : "n", "y");
        expect("send-told", c.host.view.aux, "送る前に: 以外 → 意外（Ctrl+Shift+H で直す、Enter で送る）");
        expect("send-goes", std::string(c.session.wantsKey(enter) ? "y" : "n") +
                                (c.session.processKey(enter) ? "y" : "n"), "nn");
        expect("send-gone", c.host.view.aux, "");
        // Put right.
        c.host.committed.clear();
        commit("hai", "はい。");
        commit("igaitokanntann", "以外に簡単");
        c.answer({"意外"}, {"0 2"});
        c.session.processKey(enter);
        c.session.processKey(fix);
        expect("send-fixed", c.host.committed + "|" + c.host.view.aux, "はい。意外に簡単|");
        expect("send-fixed-goes", c.session.wantsKey(enter) ? "y" : "n", "n");
        // Something else was typed: it goes, and is not told of again.
        c.host.committed.clear();
        commit("igai", "以外の簡単");
        c.answer({"意外"}, {"0 2"});
        c.session.processKey(enter);
        typeKeys(c.session, "a");
        expect("send-typing", c.host.view.aux, "");
        c.session.processKey(Key::special(S::Escape));
        expect("send-once", c.session.wantsKey(enter) ? "y" : "n", "n");
        // What many say when they talk stops nothing, but a kana that was left out does.
        c.host.committed.clear();
        commit("itiban", "一番最初です");
        c.answer({"最初"}, {"0 4 意味の重なり"});
        expect("send-talk", c.session.wantsKey(enter) ? "y" : "n", "n");
        c.host.committed.clear();
        commit("gozamasu", "ありがとうござます");
        c.answer({"うございます"}, {"4 5 脱字"});
        expect("send-slip", c.session.wantsKey(enter) ? "y" : "n", "y");
        c.session.processKey(enter);
        c.session.processKey(Key::special(S::Escape));
        // In a terminal as well.
        c.host.committed.clear();
        c.host.isTerminal = true;
        commit("igai", "以外で簡単");
        expect("send-terminal-asked", c.asked(), "|以外で簡単");
        c.answer({"意外"}, {"0 2"});
        expect("send-terminal", c.session.wantsKey(enter) ? "y" : "n", "y");
        c.session.processKey(enter);
        c.session.processKey(fix);
        expect("send-terminal-fixed", c.host.committed + "|" + c.host.view.aux, "意外で簡単|");
        c.host.isTerminal = false;
        // Elsewhere nothing is asked.
        c.host.checks = false;
        c.host.committed.clear();
        commit("igai", "以外な簡単");
        expect("send-off", c.asked(), "no");
    }
    {
        // The rules, with a small dictionary.
        namespace fs = std::filesystem;
        const fs::path dir = fs::temp_directory_path() / "aster-test-grammar";
        fs::create_directories(dir);
        const std::string path = aster::toU8Path(dir / "dictionary.tsv");
        const char *pos[] = {"名詞,一般,*,*,*,*,*", "助詞,格助詞,一般,*,*,*,を",
                             "動詞,自立,*,*,一段,未然形,*", "動詞,接尾,*,*,一段,基本形,れる",
                             "動詞,自立,*,*,五段・ラ行,未然形,なる", "動詞,自立,*,*,五段・カ行イ音便,基本形,*",
                             "動詞,自立,*,*,一段,基本形,*", "動詞,自立,*,*,一段,仮定形,*",
                             "動詞,非自立,*,*,五段・ラ行特殊,命令ｉ,くださる", "助詞,接続助詞,*,*,*,*,て",
                             "動詞,自立,*,*,五段動詞,未然形,*", "動詞,接尾,*,*,一段,連用形,させる",
                             "動詞,接尾,*,*,一段,連用形,せる", "動詞,自立,*,*,五段・サ行,基本形,*"};
        std::string names, costs = std::to_string(std::size(pos) + 1) + "\n";
        for (size_t i = 0; i < std::size(pos); ++i) {
            names += std::to_string(i + 1) + " " + pos[i] + "\n";
        }
        for (size_t i = 0; i < (std::size(pos) + 1) * (std::size(pos) + 1); ++i) {
            costs += "0\n";
        }
        std::istringstream words(
            "いく\t行く\t100\t6\t6\nいけ\t行け\t100\t3\t3\nおかえり\tお帰り\t100\t1\t1\n"
               "おっしゃら\tおっしゃら\t100\t5\t5\nかくにん\t確認\t100\t1\t1\nが\tが\t10\t2\t2\n"
               "きて\t来て\t100\t10\t10\nください\tください\t100\t9\t9\nください\t下さい\t100\t9\t9\n"
               "しゃちょう\t社長\t100\t1\t1\nたべ\t食べ\t100\t3\t3\nなら\tなら\t100\t5\t5\nに\tに\t10\t2\t2\n"
               "ひとつ\t一つ\t100\t1\t1\nみれ\t見れ\t100\t8\t8\nみれる\t見れる\t100\t7\t7\n"
               "れる\tれる\t100\t4\t4\nを\tを\t10\t2\t2\n"
               "うごか\t動か\t100\t11\t11\nうごかさ\t動かさ\t50\t11\t11\nうごかす\t動かす\t100\t14\t14\n"
               "うごく\t動く\t100\t6\t6\nきか\t聞か\t100\t11\t11\nきかさ\t聞かさ\t50\t11\t11\n"
               "きく\t聞く\t100\t6\t6\nさせ\tさせ\t100\t12\t12\nせ\tせ\t100\t13\t13\n"
               "て\tて\t10\t10\t10\nよま\t読ま\t100\t11\t11\nよむ\t読む\t100\t6\t6\n"
               "ございます\tございます\t100\t1\t1\nました\tました\t100\t1\t1\nは\tは\t10\t2\t2\n");
        std::vector<std::string> lines; // (by reading, as they have to be)
        for (std::string line; std::getline(words, line);) {
            lines.push_back(line);
        }
        std::stable_sort(lines.begin(), lines.end(), [](const auto &x, const auto &y) {
            return x.substr(0, x.find('\t')) < y.substr(0, y.find('\t'));
        });
        {
            std::ofstream file(dir / "dictionary.tsv", std::ios::binary);
            for (const auto &line : lines) {
                file << line << "\n";
            }
        }
        {
            aster::Dictionary dictionary;
            dictionary.load(path);
            aster::Connection connection;
            connection.assign(costs, names);
            aster::Notation notation;
            notation.load(ASTER_SOURCE_DIR "/data/notation.tsv");
            const aster::ReadingData data{&dictionary, &connection, nullptr, nullptr};
            auto told = [](const std::vector<aster::Homophone> &found) {
                std::string all;
                for (const auto &one : found) {
                    all += std::to_string(one.begin) + "+" + std::to_string(one.length) +
                           aster::toU8(one.instead) + "(" + one.reason + ")";
                }
                return all;
            };
            for (const auto &[text, want] :
                 {std::pair{U"食べれる", "2+2られる(ら抜き)"}, {U"見れる", "0+3見られる(ら抜き)"},
                  {U"見れが", ""}, {U"行けれる", "0+4行ける(れ足す言葉)"},
                  {U"読まさせて", "0+4読ませ(さ入れ言葉)"}, {U"聞かさせて", "0+4聞かせ(さ入れ言葉)"},
                  {U"動かさせて", ""}, {U"おっしゃられる", "0+7おっしゃる(二重敬語)"},
                  {U"お帰りになられる", "4+4なる(二重敬語)"}, {U"社長になられる", ""},
                  {U"確認をを", "2+2を(助詞の重なり)"}, {U"確認を確認を", "0+6確認を(語の繰り返し)"},
                  {U"一つを一つを", ""}, {U"社長が確認を", ""}}) {
                expect("grammar " + aster::toU8(text), told(aster::grammarOf(text, data)), want);
            }
            // Slips of the fingers in kana, with a model that knows one sentence.
            auto slipsOf = [&](const std::u32string &text, const std::u32string &meant) {
                const auto words = aster::findWords(text, data);
                const auto places = [&](const std::string &reading) {
                    const std::u32string typed = aster::toU32(reading);
                    const size_t same = static_cast<size_t>(
                        std::mismatch(typed.begin(), typed.end(), meant.begin(), meant.end()).first -
                        typed.begin());
                    std::vector<aster::TypedPlace> out(typed.size() + 1, {-0.5f, {{U'あ', -4.0f}}});
                    if (same < typed.size()) {
                        out[same] = {-9.0f,
                                     {{same < meant.size() ? meant[same] : U'ん', -0.5f}, {U'ぬ', -5.0f}}};
                    }
                    return out;
                };
                const auto scores = [&](const std::vector<std::string> &readings, bool) {
                    std::vector<float> out;
                    for (const auto &reading : readings) {
                        out.push_back(meant.starts_with(aster::toU32(reading)) ? -10.0f : -25.0f);
                    }
                    return out;
                };
                std::vector<aster::Homophone> found;
                for (const auto &slip : aster::textSlips(text, *words, data, places, scores)) {
                    found.push_back(slip.word);
                }
                return told(found);
            };
            expect("slips-missing", slipsOf(U"ござます", U"ございます"), "0+4ございます(脱字)");
            expect("slips-extra", slipsOf(U"確認ましたた", U"かくにんました"), "2+4ました(余分な字)");
            expect("slips-letter", slipsOf(U"確認まsた", U"かくにんました"), "2+3ました(打ち残し)");
            expect("slips-sound", slipsOf(U"社長わ確認", U"しゃちょうはかくにん"), "2+1は(かなの誤り)");
            expect("slips-none", slipsOf(U"確認ました", U"かくにんました"), "");

            const std::u32string two = U"来て下さい来てください来てください";
            expect("grammar-mixed", told(aster::mixedOf(two, &notation, data)), "2+3ください(表記の混在)");
            notation.prefer("下さい");
            expect("grammar-mixed-preferred", told(aster::mixedOf(two, &notation, data)),
                   "7+4下さい(表記の混在)13+4下さい(表記の混在)");
            expect("grammar-mixed-one", told(aster::mixedOf(U"来てください", &notation, data)), "");
        }
        fs::remove_all(dir);
        // Phrases that are often written wrongly.
        for (const auto &[text, want] : std::initializer_list<std::pair<std::u32string, std::string>>{
                 {U"後で後悔する", "0+4後悔(意味の重なり)"}, {U"最後で後悔する", ""},
                 {U"的を得た", "0+3的を射(慣用句の誤り)"}, {U"目的を得た", ""}, {U"的を得意とする", ""},
                 {U"約10分ほど待つ", "0+6約10分(意味の重なり)"}, {U"約10分待つ", ""},
                 {U"約３割程度", "0+5約３割(意味の重なり)"},
                 {U"第2回目の会", "0+4第2回(意味の重なり)"}, {U"第三番目の会", "0+4三番目(意味の重なり)"},
                 {U"各部屋ごとに", "0+3部屋(意味の重なり)"}, {U"各自ごとに", ""},
                 {U"永遠と続く", "0+3延々と(慣用句の誤り)"}, {U"永遠とは", ""},
                 {U"少しづつ", "2+2ずつ(かなの誤り)"}, {U"小づつみ", ""},
                 {U"使いずらい", "2+2づら(かなの誤り)"}, {U"下にずらし", ""},
                 {U"義務ずける", "1+3務づけ(かなの誤り)"}, {U"必ずけんかをする", ""},
                 {U"そのとうり。", "2+3とおり(かなの誤り)"}, {U"そのとうりょう", ""},
                 {U"予定どうりに", "2+3どおり(かなの誤り)"},
                 {U"とゆうこと", "0+3という(かなの誤り)"}, {U"もっとゆうこと", ""},
                 {U"いちを確認", "0+3一応(かなの誤り)"}, {U"アボガドロ定数", ""},
                 {U"絶対絶命だ", "0+4絶体絶命(漢字の誤り)"}, {U"世界感染", ""},
                 {U"それは違くて", "3+3違って(話し言葉)"}}) {
            std::string all;
            for (const auto &one : aster::misusesOf(text)) {
                all += std::to_string(one.begin) + "+" + std::to_string(one.length) +
                       aster::toU8(one.instead) + "(" + one.reason + ")";
            }
            expect("misuse " + aster::toU8(text), all, want);
        }
        // (What is too short to be looked at, and what is not.)
        std::string sentences;
        const std::u32string text = U"はい。こんにちわ。ええと。こんばんわ！行く。";
        for (const auto &[begin, end] : aster::sentencesOf(text)) {
            sentences += aster::toU8(text.substr(begin, end - begin)) + "|";
        }
        expect("sentences-short", sentences, "こんにちわ。|こんばんわ！|行く。|");
        expect("grammar-nothing", std::to_string(aster::grammarOf(U"食べれる", {}).size() +
                                                 aster::mixedOf(U"食べる。", nullptr, {}).size()), "0");
    }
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

// Texts that are there already, as the settings have them.
void respellTests() {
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

void notationDataTests() {
    aster::Notation notation;
    {
        // What is read letter by letter, and the names that are written so.
        for (const auto &[reading, letters] :
             {std::pair{U"えーぴーあい", "API"}, {U"えいちてぃーえむえる", "HTML"}, {U"えっくす", ""},
              {U"だぶりゅーだぶりゅーだぶりゅー", "WWW"}, {U"えいごえー", ""}, {U"しーでぃー", "CD"}}) {
            expect("letters " + aster::toU8(reading), aster::lettersRead(reading), letters);
        }
        std::string wrong;
        std::set<std::string> seen;
        std::istringstream in(
            aster::fileContents(ASTER_SOURCE_DIR "/data/latin-names.tsv").value_or(std::string()));
        for (std::string line; std::getline(in, line);) {
            const size_t tab = line.find('\t');
            if (line.empty() || line[0] == '#') {
                continue;
            }
            const std::u32string reading = aster::toU32(line.substr(0, tab));
            const bool kana = std::all_of(reading.begin(), reading.end(), [](char32_t c) {
                return (c >= U'ぁ' && c <= U'ゖ') || c == U'ー';
            });
            if (tab == std::string::npos || reading.size() < 3 || !kana ||
                line.find('\t', tab + 1) != std::string::npos || !seen.insert(line.substr(0, tab)).second) {
                wrong += line + "|";
            }
        }
        expect("latin-data", wrong + (seen.size() > 80 ? "" : "few"), "");
    }
    {
        // Numbers with what they count.
        using aster::NumberStyle;
        auto as = [](std::u32string_view text, aster::OwnNotation::Words words, NumberStyle style,
                     bool written = false) {
            size_t changed = 0;
            const auto out = aster::inNumberStyle(text, words, style, &changed, written);
            std::string places;
            for (const auto &w : words) {
                places += "|" + aster::toU8(out.substr(w.begin, w.end - w.begin));
            }
            return places + " " + std::to_string(changed);
        };
        const auto arabic = NumberStyle::Arabic, kanji = NumberStyle::Kanji;
        for (const auto &[written, reading, digits] :
             {std::tuple{U"三人", U"さんにん", "3人"},       {U"二十分", U"にじゅっぷん", "20分"},
              {U"十分", U"じゅうぶん", "十分"},             {U"十分", U"じっぷん", "10分"},
              {U"一人", U"ひとり", "一人"},                 {U"三日", U"みっか", "3日"},
              {U"二十日", U"はつか", "20日"},               {U"一度", U"いちど", "一度"},
              {U"一万二千五百円", U"いちまんにせんごひゃくえん", "1万2500円"},
              {U"二〇二六年", U"にせんにじゅうろくねん", "2026年"},
              {U"千九百八十年", U"せんきゅうひゃくはちじゅうねん", "1980年"},
              {U"三千万円", U"さんぜんまんえん", "3000万円"}, {U"二三人", U"にさんにん", "二三人"},
              {U"数十人", U"すうじゅうにん", "数十人"},     {U"四十九日", U"しじゅうくにち", "四十九日"},
              {U"令和八年", U"れいわはちねん", "令和8年"},   {U"六本木", U"ろっぽんぎ", "六本木"},
              {U"三人目", U"さんにんめ", "3人目"},           {U"二十歳", U"はたち", "二十歳"}}) {
            expect("number " + aster::toU8(written),
                   as(written, {{0, std::u32string_view(written).size(), reading}}, arabic),
                   std::string("|") + digits + (digits == aster::toU8(written) ? " 0" : " 1"));
        }
        expect("number-kanji", as(U"3人", {{0, 2, U"さんにん"}}, kanji), "|三人 1");
        expect("number-kanji-year",
               as(U"2026年", {{0, 5, U"にせんにじゅうろくねん"}}, kanji), "|二〇二六年 1");
        expect("number-kanji-many",
               as(U"1億2千人", {{0, 5, U"いちおくにせんにん"}}, kanji) +
                   as(U"1,000円", {{0, 6, U"せんえん"}}, kanji) +
                   as(U"10000000円", {{0, 9, U"いっせんまんえん"}}, kanji),
               "|1億2千人 0|千円 1|一千万円 1");
        // What was typed in digits stays, unless it is a text that is there.
        const aster::OwnNotation::Words typed = {{0, 1, U"3"}, {1, 2, U"にん"}};
        expect("number-typed", as(U"3人", typed, kanji) + as(U"3人", typed, kanji, true),
               "|3|人 0|三人 1");
        expect("number-words",
               as(U"約二十分の間に", {{0, 1, U"やく"}, {1, 4, U"にじゅっぷん"}, {4, 5, U"の"},
                                       {5, 7, U"まに"}}, arabic),
               "|約|20分|の|間に 1");
        std::vector<std::string> candidates = {"8時間", "7時間", "七時間", "しちじかん", "市地時間"};
        aster::dropOtherNumbers(candidates, U"しちじかん");
        auto joined = [](const std::vector<std::string> &texts) {
            std::string all;
            for (const auto &text : texts) {
                all += (all.empty() ? "" : " ") + text;
            }
            return all;
        };
        expect("number-others", joined(candidates), "7時間 七時間 しちじかん 市地時間");
        candidates = {"8時間", "しちじかん"};
        aster::dropOtherNumbers(candidates, U"しちじかん");
        expect("number-others-only", joined(candidates), "8時間 しちじかん");
    }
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

// Alt+; while something is converted: what may be made of the candidate that is chosen.
void candidateChangesTests() {
    using aster::Key;
    using aster::RequestKind;
    using S = Key::Sym;
    struct Case {
        aster::SessionConfig config;
        FakeBackend backend;
        FakeHost host;
        std::unique_ptr<aster::Session> session;
        explicit Case(const std::function<void(Case &)> &prepare = {}) {
            config.enablePrediction = config.enableEmoji = config.useContext = false;
            config.correctTypos = config.enableRomaji = config.enableTranslations = false;
            host.tells = true;
            host.committed = "前。";
            host.synonyms = {{"検討する", {"考慮する SS"}}, {"検討", {"考慮", "吟味"}}, {"本", {"書物", "図書"}}};
            if (prepare) prepare(*this);
            session = std::make_unique<aster::Session>(backend, host, config);
        }
        void type(const std::string &keys) {
            for (const char ch : keys) session->processKey(Key::character(ch));
        }
        void press(S sym) { session->processKey(Key::special(sym)); }
        void edit() {
            Key key = Key::character(';');
            key.alt = true;
            session->processKey(key);
        }
        void answer(std::vector<std::string> candidates, std::vector<std::string> learned = {}) {
            auto result = resultFor(backend.submitted.back(), std::move(candidates), std::move(learned));
            session->onResult(result);
        }
        void convert(const std::string &keys, std::vector<std::string> candidates) {
            type(keys);
            press(S::Space);
            answer(std::move(candidates));
        }
        std::string state() const {
            std::string out = host.committed + "|";
            for (const auto &s : host.view.preedit) out += s.highlighted ? "[" + s.text + "]" : s.text + "/";
            return out + " ";
        }
        std::string list() const {
            std::string out;
            for (const auto &c : host.view.candidates) out += c.text.substr(0, c.text.find("（")) + ",";
            return out;
        }
        void choose(const std::string &name) {
            for (size_t i = 0; i < host.view.candidates.size(); ++i) {
                if (host.view.candidates[i].text.starts_with(name)) {
                    session->selectCandidate(static_cast<int>(i));
                    return;
                }
            }
            expect("candidate-changes " + name, list(), name);
        }
        std::string recorded() {
            std::string out;
            for (const auto &[reading, text] : backend.recorded) out += reading + "=" + text + ";";
            backend.recorded.clear();
            return out;
        }
    };
    {
        Case c;
        c.convert("hon", {"本", "翻"});
        c.edit();
        expect("candidate-menu", c.state() + c.list() + c.host.view.aux, "前。|[本] ふりがな,言い換え,調べる,ほかの操作…,変換中の「本」を");
        c.type("a"); // (nothing is typed)
        c.press(S::Escape);
        expect("candidate-menu-closed", c.state() + c.host.view.candidates.at(1).text, "前。|[本] 翻");
        c.edit();
        c.choose("言い換え");
        expect("candidate-words", c.state() + c.list(), "前。|[本] 書物,図書,");
        c.press(S::Down);
        c.press(S::Return);
        expect("candidate-changed", c.state() + c.host.view.candidates.at(0).text +
                                        c.host.view.candidates.at(0).comment + c.host.view.candidates.at(1).text,
               "前。|[図書] 図書書き換え本");
        c.press(S::Down); // what it was is next
        expect("candidate-before", c.state(), "前。|[本] ");
        c.press(S::Up);
        c.press(S::Return);
        expect("candidate-commit", c.state() + c.recorded(), "前。図書| ");
        Key undo = Key::special(S::BackSpace);
        undo.ctrl = true;
        c.session->processKey(undo);
        expect("candidate-undone", c.state(), "前。|[図書] ");
        // Another list for what it is now; a key that moves on closes it.
        c.edit();
        expect("candidate-again", c.host.view.aux, "変換中の「図書」を");
        c.press(S::Right);
        expect("candidate-moves-on", c.state(), "前。|ほん/ "); // (as from a date: it has no segments)
    }
    {
        // One kanji of it, as of a word that is easier to type: from the list, by a key of its
        // own, and of a segment.
        Case c;
        c.convert("kisshou", {"吉祥", "吉章"});
        c.edit();
        expect("candidate-one", c.list() + c.host.view.candidates.at(1).comment, "ふりがな,調べる,1 字だけ入れる,ほかの操作…,読みと意味");
        expect("candidate-one-told", c.host.view.candidates.at(2).comment, "吉、祥");
        c.choose("1 字だけ");
        expect("candidate-one-list", c.state() + c.list() + c.host.view.aux, "前。|[吉祥] 吉,祥,「吉祥」のうち 1 字だけ");
        c.press(S::Escape); // (to the list before)
        expect("candidate-one-back", c.list() + std::to_string(c.host.view.selected), "ふりがな,調べる,1 字だけ入れる,ほかの操作…,2");
        c.press(S::Return);
        c.type("2");
        expect("candidate-one-chosen", c.state() + c.host.view.candidates.at(1).text, "前。|[祥] 吉祥");
        c.press(S::Return);
        expect("candidate-one-commit", c.state() + c.recorded(), "前。祥| ");
        c.config.keymap.set(aster::KeyAction::OneCharacter, aster::parseKeyBindings("Alt+r"));
        Key own = Key::character('r');
        own.alt = true;
        c.convert("tsujisan", {"辻\U000E0100さん", "つじさん"});
        c.session->processKey(own);
        expect("candidate-one-variant", c.list(), "辻\U000E0100,");
        c.press(S::Return);
        expect("candidate-one-key", c.state(), "前。祥|[辻\U000E0100] ");
        c.press(S::Escape);
        c.press(S::Escape);
        c.convert("kana", {"仮名", "かな"});
        c.press(S::Down);
        c.session->processKey(own);
        expect("candidate-one-none", c.state() + c.host.notified, "前。祥|[かな] この候補から取れる漢字はありません");
        c.press(S::Escape);
        c.press(S::Escape);
        c.convert("honwokentoushita", {"本を検討した"});
        c.press(S::Right);
        c.answer({"本を", "検討した"}, {"ほんを", "けんとうした"});
        c.answer({"本を"});
        c.press(S::Right);
        c.answer({"検討した", "健闘した"});
        c.session->processKey(own);
        c.choose("討");
        c.press(S::Return);
        expect("candidate-one-segment", c.state(), "前。祥本を討| ");
    }
    {
        // One segment: what comes after it tells what kind of word it is.
        Case c;
        c.convert("honwokentoushita", {"本を検討した"});
        c.press(S::Right);
        c.answer({"本を", "検討した"}, {"ほんを", "けんとうした"});
        c.answer({"本を"});
        c.press(S::Right);
        c.answer({"検討した", "健闘した"});
        c.edit();
        c.choose("言い換え");
        c.choose("考慮した");
        expect("candidate-segment", c.state(), "前。|本を/[考慮した] ");
        c.press(S::Left);
        c.answer({"本を", "翻を"});
        c.press(S::Right);
        c.answer({"検討した", "健闘した"});
        expect("candidate-segment-stays", c.state(), "前。|本を/[考慮した] ");
        c.press(S::Return);
        expect("candidate-segment-commit", c.state() + c.recorded(), "前。本を考慮した| ");
    }
    {
        // What the backend is asked for: the style of a sentence.
        Case c;
        c.convert("honwoyomimasu", {"本を読みます"});
        c.edit();
        c.choose("文体");
        c.type("a"); // (waits, and is typed after it)
        expect("candidate-restyle-asked", std::to_string(static_cast<int>(c.backend.submitted.back().kind)),
               std::to_string(static_cast<int>(RequestKind::Restyle)));
        c.answer({"本を読む"}, {"plain", "1", "0"});
        expect("candidate-restyled", c.state(), "前。本を読む|あ/ ");
        c.press(S::Escape);
        c.convert("honwoyomimasu", {"本を読みます"});
        c.edit();
        c.choose("文体");
        c.press(S::Escape); // (only that is stopped)
        expect("candidate-restyle-stopped", c.state() + (c.session->busy() ? "busy" : ""), "前。本を読む|[本を読みます] ");
        c.edit();
        c.choose("文体");
        c.answer({});
        expect("candidate-restyle-none", c.state() + c.host.view.aux.substr(c.host.view.aux.find("です")),
               "前。本を読む|[本を読みます] です・ます や だ・である で終わる文が見つかりません");
        expect("candidate-restyle-told", c.host.notified, "");
        // (What is typed ahead is not lost.)
        c.edit();
        c.choose("文体");
        c.type("a");
        c.answer({});
        expect("candidate-restyle-ahead", c.state(), "前。本を読む本を読みます|あ/ ");
    }
    {
        // A language model.
        Case c([](Case &made) { made.config.assistantCommands = {{"直す", "Fix."}, {"長く", "More."}}; });
        c.convert("honwoyomu", {"本を読む"});
        c.edit();
        c.choose("LLM");
        c.choose("長く");
        expect("candidate-assist-waits", c.state() + c.host.view.aux.substr(0, std::string("LLM が").size()), "前。|[本を読む] LLM が");
        c.answer({"本を\n読みます。"});
        expect("candidate-assist", c.state() + c.list(), "前。|[本を読む] 本を,読みます。,");
        c.press(S::Return);
        expect("candidate-assisted", c.state(), "前。|[本を⏎読みます。] ");
        c.press(S::Return);
        expect("candidate-assisted-commit", c.state() + c.recorded(), "前。本を\n読みます。| ");
        c.convert("honwoyomu", {"本を読む"});
        c.edit();
        c.choose("LLM");
        c.choose("直す");
        c.answer({"本を読む"});
        expect("candidate-assist-same", c.state() + (c.host.view.aux.find("変わるところはありません") != std::string::npos ? "told" : c.host.view.aux),
               "前。本を\n読みます。|[本を読む] told");
        c.edit();
        c.choose("LLM");
        c.choose("直す");
        c.press(S::Escape);
        expect("candidate-assist-stopped", c.state() + c.host.view.candidates.at(0).text, "前。本を\n読みます。|[本を読む] 本を読む");
        // The field is left meanwhile: what is seen goes in.
        c.edit();
        c.choose("LLM");
        c.choose("直す");
        c.host.committed.clear();
        c.session->reset();
        c.answer({"別の文"});
        expect("candidate-assist-left", c.state(), "本を読む| ");
    }
    {
        // While it is typed: once it is converted. And right after a commit, twice, also in a
        // terminal, which tells of nothing.
        for (const bool terminal : {false, true}) {
            Case c([&](Case &made) {
                made.host.isTerminal = terminal;
                made.host.tells = !terminal;
                made.host.committed.clear();
            });
            c.type("hon");
            c.edit();
            c.answer({"本"});
            expect("candidate-typed", c.state() + c.host.view.aux, "|[本] 変換中の「本」を");
            c.press(S::Escape);
            c.press(S::Return);
            c.recorded();
            c.edit();
            expect("candidate-taken-back", c.state(), "|[本] ");
            c.edit();
            c.choose("言い換え");
            c.choose("書物");
            c.press(S::Return);
            expect("candidate-put-again", c.state(), "書物| ");
        }
    }
    {
        // A number stays in the width that it was chosen in.
        Case c([](Case &made) { made.config.alnumWidth = aster::SessionConfig::AlnumWidth::Full; });
        c.convert("1234", {"1234"});
        c.edit();
        c.choose("書き方");
        c.choose("1,234");
        expect("candidate-width", c.state(), "前。|[1,234] ");
        // Its meaning, and how it is read.
        Case d([](Case &made) { made.host.meanings["本"] = "ほんのいみ"; });
        d.convert("hon", {"本"});
        d.edit();
        d.choose("調べる");
        d.answer({"ほん"});
        expect("candidate-look-up", d.state() + d.list() + d.host.view.aux, "前。|[本] ほんのいみ,「本」（ほん）");
        d.press(S::Return);
        d.press(S::Return);
        expect("candidate-looked-up", d.state() + d.recorded(), "前。本| ほん=本;");
    }
    // Of one segment: a key that is pressed meanwhile is for what comes, and Escape leaves the
    // segment as it is. (Only the other candidates of a segment are not waited for.)
    for (const std::string what : {"英語", "ほかの言語", "文体", "敬語"}) {
        for (const S sym : {S::Return, S::Escape, S::Left}) {
            Case c([](Case &made) {
                made.host.translates = made.host.languages = true;
            });
            c.convert("kyouhahareda", {"今日は晴れだ"});
            c.press(S::Left);
            c.answer({"今日は", "晴れだ"}, {"きょうは", "はれだ"});
            c.answer({"晴れだ"});
            c.edit();
            c.choose(what);
            if (what == "ほかの言語") {
                c.choose("英語");
            }
            const auto request = c.backend.submitted.back();
            c.press(sym);
            const std::string name = "candidate-segment-" + what + (sym == S::Return ? "-enter" : sym == S::Left ? "-left" : "-escape");
            expect(name + "-waits", c.state() + (c.session->busy() ? "y" : "n"),
                   sym == S::Escape ? "前。|今日は/[晴れだ] n" : "前。|今日は/[晴れだ] y");
            auto result = what == "文体"   ? resultFor(request, {"晴れです"}, {"polite", "1", "0"})
                          : what == "敬語" ? resultFor(request, {"晴れです"}, {"ていねい"})
                                           : resultFor(request, {"It is sunny"});
            c.session->onResult(result);
            if (what == "敬語" && sym == S::Return) {
                c.press(S::Return); // (that one chose it from the list)
            }
            const std::string made = what == "文体" || what == "敬語" ? "晴れです" : "It is sunny";
            // (Another way to say it is chosen from a list: ← closes that, and chooses none.)
            expect(name, c.state(),
                   sym == S::Return   ? "前。今日は" + made + "| "
                   : sym == S::Escape ? "前。|今日は/[晴れだ] "
                                      : "前。|[今日は]" + (what == "敬語" ? "晴れだ" : made) + "/ ");
        }
    }
    {
        // There is nothing to make of it: what else can be done.
        Case c;
        c.convert("ka", {"カ"});
        c.edit();
        expect("candidate-nothing", c.state() + c.list(),
               "前。|[カ] この候補をユーザー辞書に登録,この候補を今後出さない,学習を止める,ライブ変換をオンにする,句読点を ，． にする,Aster の設定を開く,");
        c.press(S::Escape);
        expect("candidate-nothing-closed", c.host.view.candidates.at(0).text, "カ");
    }
}

// The list of what else can be done, the last entry of the others.
void operationsTests() {
    using aster::Key;
    using aster::KeyAction;
    using S = Key::Sym;
    struct Case {
        aster::SessionConfig config;
        FakeBackend backend;
        FakeHost host;
        std::unique_ptr<aster::Session> session;
        explicit Case(const std::function<void(Case &)> &prepare = {}) {
            config.enablePrediction = config.enableEmoji = config.useContext = config.correctTypos = false;
            host.tells = true;
            host.committed = "前。";
            if (prepare) prepare(*this);
            session = std::make_unique<aster::Session>(backend, host, config);
        }
        void type(const std::string &keys) {
            for (const char ch : keys) session->processKey(Key::character(ch));
        }
        void press(S sym) { session->processKey(Key::special(sym)); }
        static Key edit() {
            Key key = Key::character(';');
            key.alt = true;
            return key;
        }
        void open() { session->processKey(edit()); }
        std::string wants(const Key &key) { return session->wantsKey(key) ? "y" : "n"; }
        std::string list() const {
            std::string out;
            for (const auto &c : host.view.candidates) out += c.text + (c.comment.empty() ? "" : "=" + c.comment) + ",";
            return out;
        }
        void answer(std::vector<std::string> candidates, std::vector<std::string> learned = {}) {
            auto result = resultFor(backend.submitted.back(), std::move(candidates), std::move(learned));
            session->onResult(result);
        }
    };
    {
        // Where there is nothing to change it opens at once. What is typed looks for one, by its
        // name or in English.
        Case c([](Case &made) { made.config.keymap.set(KeyAction::PauseLearning, {*aster::parseKeyBinding("Control+q")}); });
        c.open();
        expect("operations", c.list() + c.host.view.aux,
               "クリップボードから整えて貼り付ける,学習を止める=Ctrl+Q,ライブ変換をオンにする,句読点を ，． にする,Aster の設定を開く,"
               "手書きで漢字を探す,カーソルの左の文章を見直す=Ctrl+Shift+H,定型文から入れる…,カタカナで入力する,半角カナで入力する,操作（文字を打つと絞り込み）");
        c.type("k");
        expect("operations-letter", std::to_string(c.host.view.candidates.size()) + c.host.view.aux, "10操作: k");
        c.type("uT");
        expect("operations-typed", c.list() + c.host.view.aux,
               "クリップボードから整えて貼り付ける,句読点を ，． にする,操作: kut");
        c.type("o");
        expect("operations-found", c.list() + c.host.view.aux, "句読点を ，． にする,操作: kuto");
        c.type("a"); // (くとあ fits none)
        expect("operations-unfit", c.host.view.aux, "操作: kuto");
        c.press(S::BackSpace);
        c.press(S::BackSpace);
        expect("operations-erased", c.host.view.aux + std::to_string(c.host.view.candidates.size()), "操作: ku2");
        c.press(S::BackSpace);
        c.press(S::BackSpace);
        c.type("live");
        expect("operations-english", c.list(), "ライブ変換をオンにする,");
        c.press(S::Return);
        expect("operations-done", c.host.notified + c.list(), "ライブ変換: オン");
        expect("operations-typed-nothing", c.host.committed, "前。");
        c.open();
        c.type("setting");
        c.host.opensSettings = true;
        c.press(S::Return);
        expect("operations-settings", std::to_string(c.host.settingsOpened) + c.host.telling, "1");
        c.host.opensSettings = false;
        c.open();
        c.type("5");
        expect("operations-no-settings", c.host.notified, "設定画面を開けません");
        // Escape and the key itself close it; an arrow does and moves the caret.
        c.open();
        c.type("go");
        c.press(S::Escape);
        expect("operations-escape", c.list(), "");
        c.open();
        c.open();
        expect("operations-again", c.list(), "");
        c.open();
        expect("operations-arrow", c.wants(Key::special(S::Left)), "n");
        c.session->keyPassed(Key::special(S::Left));
        expect("operations-closed", c.list(), "");
    }
    {
        // Behind what can be made of a selected text, and back.
        Case c([](Case &made) { made.host.selected = "ABC"; });
        c.open();
        c.type("2");
        expect("operations-behind", c.list().substr(0, std::string("クリップボード").size()), "クリップボード");
        c.type("gaku");
        c.press(S::BackSpace);
        c.press(S::Escape);
        expect("operations-back", c.list() + std::to_string(c.host.view.selected), "全角英数=ＡＢＣ,ほかの操作…,1");
        c.press(S::Return);
        c.type("2");
        expect("operations-paused", std::string(c.host.paused ? "y" : "n") + c.host.selected, "yABC");
        c.host.selected.clear();
        c.open();
        expect("operations-resume", c.host.view.candidates.at(1).text, "学習を再開する");
    }
    {
        // What was committed lately.
        Case c;
        c.type("asa");
        c.press(S::Return);
        c.type("yoru");
        c.press(S::Return);
        c.host.committed = "。";
        c.open();
        c.type("saikin");
        expect("operations-recent", c.list(), "最近の確定から入れる,");
        c.press(S::Return);
        expect("operations-recent-list", c.list(), "よる,あさ,");
        c.open(); // (the key closes this as well)
        expect("operations-recent-closed", c.list(), "");
        c.open();
        c.type("1");
        c.type("2");
        expect("operations-recent-done", c.host.committed, "。あさ");
    }
    {
        // While converting: of the candidate that is chosen.
        Case c([](Case &made) { made.config.enableTranslations = made.config.enableRomaji = false; });
        c.type("hon");
        c.press(S::Space);
        c.answer({"本", "翻"}, {"本"});
        c.open();
        const size_t last = c.host.view.candidates.size() - 1;
        c.session->selectCandidate(static_cast<int>(last));
        expect("operations-candidate", c.list() + c.host.view.preeditText(),
               "この候補をユーザー辞書に登録=Ctrl+Shift+D,この候補の学習を消す=Ctrl+Delete,この候補を今後出さない=Ctrl+Shift+Delete,"
               "学習を止める,ライブ変換をオンにする,句読点を ，． にする,Aster の設定を開く,本");
        c.type("2");
        expect("operations-forgotten", std::to_string(c.backend.forgotten.size()) + c.host.view.preeditText(), "1本");
        c.open();
        c.session->selectCandidate(static_cast<int>(last));
        c.type("touroku");
        c.press(S::Return);
        expect("operations-registered", c.backend.added.empty() ? "" : c.backend.added.back().second, "本");
        c.press(S::Return);
        expect("operations-then", c.host.committed, "前。本");
        // By its own key.
        auto config = c.config;
        Key own = Key::character('o');
        own.ctrl = true;
        config.keymap.set(KeyAction::Operations, {*aster::parseKeyBinding("Control+o")});
        config.keymap.set(KeyAction::OpenSettings, {*aster::parseKeyBinding("Control+l")});
        aster::Session other(c.backend, c.host, config);
        expect("operations-own-key", other.wantsKey(own) ? "y" : "n", "y");
        other.processKey(own);
        expect("operations-own-key-list", std::to_string(c.host.view.candidates.size() > 3), "1");
        other.processKey(own);
        expect("operations-own-key-closed", c.list(), "");
        Key settings = Key::character('l');
        settings.ctrl = true;
        c.host.opensSettings = true;
        other.processKey(settings);
        expect("operations-settings-key", std::to_string(c.host.settingsOpened), "1");
    }
    {
        // The key is the application's where it tells nothing (Emacs has one of its own), and for
        // a password; a terminal tells nothing either.
        for (const auto &[tells, terminal, password, wants] :
             std::vector<std::tuple<bool, bool, bool, std::string>>{
                 {true, false, false, "y"}, {false, false, false, "n"}, {false, true, false, "y"}, {true, false, true, "n"}}) {
            Case c([&](Case &made) {
                made.host.tells = tells;
                made.host.isTerminal = terminal;
                made.host.isSensitive = password;
            });
            expect("operations-wants " + std::to_string(tells) + std::to_string(terminal) + std::to_string(password),
                   c.wants(Case::edit()), wants);
        }
        Case excel([](Case &made) { made.host.app = "C:\\Office\\EXCEL.EXE"; });
        expect("operations-excel", excel.wants(Case::edit()), "n");
    }
    {
        // With a kana keyboard what is typed is kana.
        Case c([](Case &made) { made.config.kanaInput = true; });
        c.open();
        Key ku = Key::character('h');
        ku.code = 35; // く
        c.session->processKey(ku);
        expect("operations-kana", c.host.view.aux + c.list(), "操作: くクリップボードから整えて貼り付ける,句読点を ，． にする,");
    }
}

// What is on the clipboard, put in in one way or another.
void pasteTests() {
    using aster::Key;
    using aster::KeyAction;
    using S = Key::Sym;
    auto plain = [](const std::u32string &text) { return aster::toU8(aster::plainPaste(text)); };
    expect("paste-plain", plain(U"\uFEFF一\r\n二\r三\n\u001B[31m赤\u0007\u202E。\t終\n\n"), "一\n二\n三\n[31m赤。\t終");
    auto join = [](const std::u32string &text, bool paragraphs = false) {
        return aster::toU8(aster::joinLines(text, paragraphs));
    };
    expect("paste-join", join(U"改行の多い\n文章です。\n\n　次の段落 \nも one\ntwo,\nthree日本\nabc\n"),
           "改行の多い文章です。次の段落も one two, three日本abc");
    expect("paste-paragraphs", join(U"改行の多い\n文章です。\n\n　次の段落\nです。\n・一つ\n目\n・二つ目\n- three\n4\n1. five\n10時に\n始まる\n", true),
           "改行の多い文章です。\n　次の段落です。\n・一つ目\n・二つ目\n- three 4\n1. five 10時に始まる");
    expect("paste-join-cells", join(U"名前\t点数\n田中\t80\n山田\t95\n"), "名前 点数 田中 80 山田 95");
    expect("paste-join-none", join(U"") + join(U"\n \n") + join(U"\n\n", true) + join(U"一行"), "一行");
    expect("paste-quote", aster::toU8(aster::quoteLines(U"一\n\n二")), "> 一\n>\n> 二");
    auto u8 = [](const std::u32string &text) { return aster::toU8(text); };
    expect("paste-table", u8(aster::markdownTable(U"品名\t数\t値段\nりんご|青\t3\t1,200\n\"二行の\nセル\"\t\t-5%")),
           "| 品名 | 数 | 値段 |\n|---|---|---:|\n| りんご\\|青 | 3 | 1,200 |\n| 二行の<br>セル |  | -5% |");
    expect("paste-table-none", u8(aster::markdownTable(U"一行\tだけ") + aster::markdownTable(U"表\tの\nようで違う") +
                                  aster::markdownTable(U"ふつうの\n文章")), "");
    for (const auto &[before, after] : std::vector<std::pair<std::u32string, std::string>>{
             {U"見て https://example.com/a?utm_source=x&id=3&fbclid=abc#top です", "見て https://example.com/a?id=3#top です"},
             {U"https://youtu.be/abc?si=zzz&t=30", "https://youtu.be/abc?t=30"},
             {U"https://example.com/?si=zzz&t=30&s=1", ""},
             {U"https://x.com/a/status/1?s=20&t=abc", "https://x.com/a/status/1"},
             {U"https://fax.com/a?s=20", ""},
             {U"https://www.amazon.co.jp/%E6%9C%AC/dp/B012345678/ref=sr_1_1?keywords=a", "https://www.amazon.co.jp/dp/B012345678"},
             {U"https://www.amazon.co.jp/s?k=本", ""},
             {U"https://example.com/a#:~:text=%E8%AA%9E", "https://example.com/a"},
             {U"二つ https://a.jp/?gclid=1 と https://b.jp/", "二つ https://a.jp/ と https://b.jp/"},
             {U"utm_source=x", ""}}) {
        expect("paste-tracking " + u8(before), u8(aster::withoutTracking(before)), after);
    }
    for (const auto &[before, after] : std::vector<std::pair<std::u32string, std::string>>{
             {U"https://ja.wikipedia.org/wiki/%E6%97%A5%E6%9C%AC%E8%AA%9E?a=%2F%20", "https://ja.wikipedia.org/wiki/日本語?a=%2F%20"},
             {U"https://a.jp/%93%FA%96%7B", ""}, // (Shift_JIS)
             {U"https://a.jp/%E3%80%80%E3%80%8C", ""}, // (　「: they would end it)
             {U"https://a.jp/%E3%81", ""}, {U"100%E3%81%82", ""}}) {
        expect("paste-readable " + u8(before), u8(aster::readableAddresses(before)), after);
    }
    expect("paste-code", u8(aster::codeBlock(U"if (a) {\n  b();\n}")), "```\nif (a) {\n  b();\n}\n```");
    expect("paste-code-none", u8(aster::codeBlock(U"ふつうの文章です。\n二行目です。") + aster::codeBlock(U"a();")), "");
    expect("paste-bullets", u8(aster::bulletList(U"牛乳\n・卵\n\n* パン\n-1度")), "- 牛乳\n- 卵\n- パン\n- -1度");
    expect("paste-bullets-none", u8(aster::bulletList(U"- 一\n- 二") + aster::bulletList(U"一つだけ") +
                                    aster::bulletList(U"切れた\n文です。")), "");

    struct Case {
        aster::SessionConfig config;
        FakeBackend backend;
        FakeHost host;
        std::unique_ptr<aster::Session> session;
        explicit Case(const std::string &clip, const std::function<void(Case &)> &prepare = {}) {
            config.enablePrediction = config.enableEmoji = config.useContext = config.correctTypos = false;
            config.keymap.set(KeyAction::PasteAs, {*aster::parseKeyBinding("Control+q")});
            host.tells = true;
            host.committed = "前。";
            host.clip = clip;
            if (prepare) prepare(*this);
            session = std::make_unique<aster::Session>(backend, host, config);
        }
        void key(char ch, bool ctrl = false) {
            Key key = Key::character(ch);
            key.ctrl = ctrl;
            session->processKey(key);
        }
        void open() { key('q', true); }
        void press(S sym, bool ctrl = false) {
            Key key = Key::special(sym);
            key.ctrl = ctrl;
            session->processKey(key);
        }
        std::string list() const {
            std::string out;
            for (const auto &c : host.view.candidates) out += c.text + (c.comment.empty() ? "" : "=" + c.comment) + ",";
            return out;
        }
        void answer(std::vector<std::string> candidates, std::vector<std::string> learned = {}) {
            auto result = resultFor(backend.submitted.back(), std::move(candidates), std::move(learned));
            session->onResult(result);
        }
    };
    {
        Case c("二行の\r\n文章です。\r\n");
        expect("paste-not-read", std::to_string(c.host.clipRead), "0");
        c.open();
        expect("paste-list", c.list() + c.host.view.aux,
               "文字だけを貼り付ける=二行の⏎文章です。,改行を取る=二行の文章です。,引用にする=> 二行の⏎> 文章です。,"
               "文体をそろえる（です・ます / だ・である）,敬語にする（尊敬語、謙譲語）,貼り付け: 二行の⏎文章です。");
        c.key('x'); // (nothing is typed)
        c.key('2');
        expect("paste-joined", c.host.committed + c.list(), "前。二行の文章です。");
        c.press(S::BackSpace, true);
        expect("paste-undone", c.host.committed, "前。");
        c.open();
        c.press(S::Down);
        c.press(S::Down);
        c.press(S::Return);
        expect("paste-quoted", c.host.committed, "前。> 二行の\n> 文章です。");
        expect("paste-not-recent", std::to_string(c.host.recent.texts().size()), "0");
        c.open();
        c.press(S::Escape);
        c.open();
        c.open(); // (the key opens it anew)
        expect("paste-again", std::to_string(c.host.view.candidates.size()), "5");
        c.press(S::Escape);
        expect("paste-closed", c.list() + c.host.committed, "前。> 二行の\n> 文章です。");
    }
    {
        // In another style, or by a language model.
        Case c("二行の\n文章です。", [](Case &made) { made.config.assistantCommands = {{"直す", "Fix."}}; });
        c.open();
        c.key('4');
        expect("paste-restyle-asked", aster::toU8(c.backend.submitted.back().kana), "二行の\n文章です。");
        c.key('a'); // (typed after it)
        c.answer({"二行の\n文章だ。"}, {"plain", "1", "0"});
        expect("paste-restyled", c.host.committed + c.host.view.preeditText(), "前。二行の\n文章だ。あ");
        c.press(S::Escape);
        c.open();
        c.key('4');
        c.answer({}, {});
        expect("paste-restyle-none", c.host.committed + "/" + c.host.notified,
               "前。二行の\n文章だ。/です・ます や だ・である で終わる文が見つかりません");
        c.open();
        c.key('6');
        expect("paste-assist", c.list() + c.host.view.aux, "直す,LLM で書き換える: 二行の⏎文章です。");
        c.press(S::Escape);
        expect("paste-assist-back", std::to_string(c.host.view.candidates.size()) + std::to_string(c.host.view.selected), "65");
        c.press(S::Return);
        c.press(S::Return);
        c.answer({"直した文"});
        expect("paste-assist-shown", c.list(), "直した文,");
        c.host.committed.clear();
        c.press(S::Return);
        expect("paste-assisted", c.host.committed, "直した文");
    }
    {
        // As the settings have it. Where they have nothing against it, as it is.
        Case c("これは，１つ目．");
        c.open();
        c.key('3');
        expect("paste-respelled", c.host.committed, "前。これは、１つ目。");
        Case d("これは、１つ目。", [](Case &made) { made.config.notation = true; });
        d.open();
        d.key('3');
        d.answer({"これは、１つ目。"}, {"0"});
        expect("paste-respell-none", d.host.committed + d.host.notified, "前。これは、１つ目。設定と違う表記はないので、そのまま貼り付けました");
    }
    {
        // A line break would be Enter in a terminal, and Escape more than that.
        Case c("rm a\n\u001B[1mrm b\n", [](Case &made) {
            made.host.isTerminal = true;
            made.host.tells = false;
        });
        c.open();
        expect("paste-terminal", c.list(), "文字だけを貼り付ける=rm a [1mrm b,");
        c.key('1');
        expect("paste-terminal-done", c.host.committed, "前。rm a [1mrm b");
    }
    {
        // What only some texts are offered, after the others.
        auto names = [](const Case &c, size_t last) {
            std::string out;
            const auto &all = c.host.view.candidates;
            for (size_t i = all.size() - std::min(last, all.size()); i < all.size(); ++i) {
                out += all[i].text + ",";
            }
            return out;
        };
        Case table("品\t数\nりんご\t3");
        table.open();
        expect("paste-offers-table", names(table, 2), "敬語にする（尊敬語、謙譲語）,Markdown の表にする,");
        Case address("https://example.com/%E8%AA%9E?utm_source=x");
        address.open();
        expect("paste-offers-address", names(address, 9),
               "文字だけを貼り付ける,引用にする,URL から追跡用の印を取る,URL の %E3… を日本語に戻す,");
        address.key('4');
        expect("paste-address", address.host.committed, "前。https://example.com/語");
    }
    {
        // Nothing there, too much of it, and a password.
        Case c("\n");
        c.open();
        expect("paste-nothing", c.host.notified + c.list(), "クリップボードに文字がありません");
        c.host.clip = std::string(aster::kMaxSelection + 1, 'a');
        c.open();
        expect("paste-long", c.host.notified + c.list(), "長すぎるので、整えられません（1000 文字まで）");
        c.host.isSensitive = true;
        Key key = Key::character('q');
        key.ctrl = true;
        expect("paste-password", c.session->wantsKey(key) ? "y" : "n", "n");
        // From the list of operations.
        Case d("あ");
        Key edit = Key::character(';');
        edit.alt = true;
        d.session->processKey(edit);
        for (const char ch : std::string("paste")) d.key(ch);
        expect("paste-operation-reads", std::to_string(d.host.clipRead), "0");
        d.press(S::Return);
        d.press(S::Return);
        expect("paste-operation", d.host.committed + std::to_string(d.host.clipRead), "前。あ1");
    }
}

// A text said out of respect (敬語).
void honorificTests() {
    namespace fs = std::filesystem;
    // Alone, and with a mark behind: that needs no dictionary.
    auto word = [](const std::u32string &text) {
        std::string out;
        for (const auto &one : aster::honorificsOfWord(text)) {
            out += aster::toU8(one.text) + std::to_string(static_cast<int>(one.kind)) + " ";
        }
        return out;
    };
    expect("honorific-word", word(U"会社") + "|" + word(U"今日") + "|" + word(U"父") + "|" + word(U"雲"),
           "御社0 貴社0 弊社1 当社1 |本日2 |お父様0 ご尊父様0 |");
    std::string marked;
    for (const auto &one : aster::honorifics(U"わかりました。", {})) marked += aster::toU8(one.text);
    expect("honorific-word-marked", marked, "承知いたしました。かしこまりました。");

    // As much of the dictionary as these sentences need.
    const fs::path dir = fs::temp_directory_path() / "aster-test-honorific";
    fs::create_directories(dir);
    std::vector<std::string> pos = {"BOS/EOS,*,*,*,*,*,*"};
    auto id = [&](const std::string &name) {
        const auto there = std::find(pos.begin(), pos.end(), name);
        if (there != pos.end()) return static_cast<size_t>(there - pos.begin());
        pos.push_back(name);
        return pos.size() - 1;
    };
    std::vector<std::string> lines;
    auto add = [&](const std::string &reading, const std::string &text, const std::string &name) {
        const std::string number = std::to_string(id(name));
        lines.push_back(reading + "\t" + text + "\t100\t" + number + "\t" + number);
    };
    const std::string noun = "名詞,一般,*,*,*,*,*", suru = "名詞,サ変接続,*,*,*,*,*", verb = "動詞,自立,*,*,",
                      aux = "助動詞,*,*,*,", tied = "動詞,非自立,*,*,";
    for (const auto &[reading, text, name] : std::vector<std::tuple<std::string, std::string, std::string>>{
             {"しりょう", "資料", noun}, {"やまだ", "山田", noun}, {"れんらく", "連絡", suru}, {"しつもん", "質問", suru},
             {"じこ", "事故", noun}, {"はっせい", "発生", suru}, {"を", "を", "助詞,格助詞,一般,*,*,*,を"},
             {"が", "が", "助詞,格助詞,一般,*,*,*,が"}, {"に", "に", "助詞,格助詞,一般,*,*,*,に"},
             {"と", "と", "助詞,格助詞,引用,*,*,*,と"}, {"て", "て", "助詞,接続助詞,*,*,*,*,て"},
             {"で", "で", "助詞,接続助詞,*,*,*,*,で"}, {"か", "か", "助詞,副助詞／並立助詞／終助詞,*,*,*,*,か"},
             {"み", "見", verb + "一段,連用形,*"}, {"みる", "見る", verb + "一段,基本形,*"}, {"み", "見", verb + "一段,未然形,*"},
             {"いき", "行き", verb + "五段・カ行促音便,連用形,行く"}, {"いっ", "行っ", verb + "五段・カ行促音便,連用タ接続,行く"},
             {"おこなっ", "行っ", verb + "五段動詞,連用タ接続,*"}, {"おくり", "送り", verb + "五段動詞,連用形,*"},
             {"おくっ", "送っ", verb + "五段動詞,連用タ接続,*"}, {"おくれ", "送れ", verb + "一段,連用形,*"},
             {"よん", "読ん", verb + "五段動詞,連用タ接続,*"}, {"なおし", "直し", verb + "五段動詞,連用形,*"},
             {"かき", "書き", verb + "五段動詞,連用形,*"}, {"まっ", "待っ", verb + "五段動詞,連用タ接続,*"},
             {"いい", "言い", verb + "五段動詞,連用形,*"}, {"しっ", "知っ", verb + "五段動詞,連用タ接続,*"},
             {"し", "し", verb + "サ変・スル,連用形,する"}, {"する", "する", verb + "サ変・スル,基本形,する"},
             {"あり", "あり", verb + "五段・ラ行アル,連用形,ある"}, {"い", "い", tied + "一段,連用形,いる"},
             {"いる", "いる", tied + "一段,基本形,いる"}, {"ください", "ください", tied + "五段・ラ行特殊,命令ｉ,くださる"},
             {"もらえ", "もらえ", tied + "一段,連用形,もらえる"}, {"くれ", "くれ", tied + "一段・クレル,連用形,くれる"},
             {"たい", "たい", aux + "特殊・タイ,基本形,たい"},
             {"ます", "ます", aux + "特殊・マス,基本形,ます"}, {"まし", "まし", aux + "特殊・マス,連用形,ます"},
             {"ませ", "ませ", aux + "特殊・マス,未然形,ます"}, {"ん", "ん", aux + "不変化型,基本形,ん"},
             {"た", "た", aux + "特殊・タ,基本形,た"}, {"だ", "だ", aux + "特殊・タ,基本形,だ"},
             {"ない", "ない", aux + "特殊・ナイ,基本形,ない"}, {"です", "です", aux + "特殊・デス,基本形,です"},
             {"きょう", "今日", "名詞,副詞可能,*,*,*,*,*"}, {"。", "。", "記号,句点,*,*,*,*,。"}, {"、", "、", "記号,読点,*,*,*,*,、"}}) {
        add(reading, text, name);
    }
    std::sort(lines.begin(), lines.end(), [](const std::string &a, const std::string &b) {
        return a.substr(0, a.find('\t')) < b.substr(0, b.find('\t'));
    });
    std::ofstream words(dir / "dictionary.tsv", std::ios::binary);
    for (const auto &line : lines) words << line << "\n";
    words.close();
    std::string posText, connectionText = std::to_string(pos.size()) + "\n";
    for (size_t i = 0; i < pos.size(); ++i) {
        posText += std::to_string(i) + " " + pos[i] + "\n";
        for (size_t j = 0; j < pos.size(); ++j) connectionText += "0\n";
    }
    aster::Dictionary dictionary;
    dictionary.load(aster::toU8Path(dir / "dictionary.tsv"));
    aster::Connection connection;
    connection.assign(connectionText, posText);
    const aster::ReadingData data{&dictionary, &connection, nullptr, nullptr};
    auto said = [&](const std::u32string &text, size_t most = 3) {
        std::string out;
        size_t count = 0;
        for (const auto &one : aster::honorifics(text, data)) {
            if (count++ < most) out += (out.empty() ? "" : " ") + std::to_string(static_cast<int>(one.kind)) + aster::toU8(one.text);
        }
        return out;
    };
    for (const auto &[text, want] : std::vector<std::pair<std::u32string, std::string>>{
             {U"資料を見ました。", "0資料をご覧になりました。 1資料を拝見いたしました。 1資料を拝見しました。"},
             {U"資料を見ません", "0資料をご覧になりません 1資料を拝見いたしません 1資料を拝見しません"},
             {U"資料を見た。", "0資料をご覧になった。 1資料を拝見した。"}, // (いたした is not said)
             {U"見たい", "0ご覧になりたい 1拝見したい"},
             {U"見てください", "0ご覧ください"},
             {U"待っています。", "0お待ちになっています。 0待っていらっしゃいます。 1お待ちいたしております。"},
             {U"待ってます", "0お待ちになっています 0待っていらっしゃいます 1お待ちいたしております"},
             {U"読んでいる", "0お読みになっている 0読んでいらっしゃる 1拝読している"},
             {U"山田に行った", "0山田にいらっしゃった 0山田においでになった 0山田に行かれた"},
             {U"質問を行った", "0質問をなさった 0質問を行われた"},
             {U"行った", ""}, // (いった or おこなった)
             {U"連絡します", "0連絡なさいます 0連絡されます 1ご連絡いたします"},
             {U"連絡してください", "0ご連絡ください 0連絡なさってください"},
             {U"発生しました", "1発生いたしました"},
             {U"山田と言います。", "0山田とおっしゃいます。 1山田と申します。 1山田と申し上げます。"},
             {U"知っていますか", "0ご存じですか"},
             {U"知っています", "0ご存じです 1存じております"},
             {U"送ってもらえますか", "1お送りいただけますか 1送っていただけますか"},
             {U"送ってくれました", "0お送りくださいました 0送ってくださいました"},
             {U"送れません", "0お送りになれません 1お送りできません"},
             {U"質問があります。", "2質問がございます。"},
             {U"山田です。", "2山田でございます。"},
             {U"今日、送ります。", "0本日、お送りになります。 1本日、お送りいたします。 1本日、お送りします。"},
             // One text of each kind for several sentences.
             {U"資料を見ました。連絡します。", "0資料をご覧になりました。連絡なさいます。 1資料を拝見いたしました。ご連絡いたします。"},
             // Not the second half of another verb, nor what is quoted or not known.
             {U"書き直します", ""}, {U"「見ます」", ""}, {U"事故", ""}}) {
        expect("honorific " + aster::toU8(text), said(text), want);
    }

    // In the list: of a selected text, and of a candidate.
    using aster::Key;
    using S = Key::Sym;
    for (const bool candidate : {false, true}) {
        const std::string name = candidate ? " candidate" : "";
        aster::SessionConfig config;
        config.enablePrediction = config.enableEmoji = config.useContext = config.correctTypos = false;
        FakeBackend backend;
        FakeHost host;
        host.tells = true;
        host.committed = "前。";
        aster::Session session(backend, host, config);
        auto answer = [&](std::vector<std::string> candidates, std::vector<std::string> learned = {}) {
            auto result = resultFor(backend.submitted.back(), std::move(candidates), std::move(learned));
            session.onResult(result);
        };
        if (candidate) {
            for (const char ch : std::string("mimasu")) session.processKey(Key::character(ch));
            session.processKey(Key::special(S::Space));
            answer({"見ます"});
        } else {
            host.selected = "見ます";
        }
        auto choose = [&] {
            Key edit = Key::character(';');
            edit.alt = true;
            session.processKey(edit);
            for (size_t i = 0; i < host.view.candidates.size(); ++i) {
                if (host.view.candidates[i].text == "敬語にする") {
                    session.selectCandidate(static_cast<int>(i));
                    return;
                }
            }
        };
        choose();
        expect("honorific-asked" + name, aster::toU8(backend.submitted.back().kana) + (session.busy() ? " busy" : ""), "見ます busy");
        session.processKey(Key::character('2')); // (typed ahead)
        answer({"ご覧になります", "拝見します"}, {"尊敬語", "謙譲語"});
        expect("honorific-chosen" + name, host.committed + host.view.preeditText(), "前。拝見します");
        if (candidate) {
            session.processKey(Key::special(S::Down));
        } else {
            host.selected = "見ます";
        }
        choose();
        answer({"ご覧になります", "拝見します"}, {"尊敬語", "謙譲語"});
        expect("honorific-list" + name, candidateTexts(host.view) + host.view.candidates.at(1).comment + host.view.aux,
               "ご覧になります,拝見します,謙譲語「見ます」の敬語");
        session.processKey(Key::special(S::Escape)); // (back to what else there is)
        expect("honorific-back" + name, host.view.candidates.at(static_cast<size_t>(host.view.selected)).text, "敬語にする");
        session.processKey(Key::special(S::Return));
        session.processKey(Key::special(S::Escape)); // (while it is asked)
        expect("honorific-escape" + name, (session.busy() ? "busy " : "") + host.view.candidates.at(static_cast<size_t>(host.view.selected)).text, "敬語にする");
        session.processKey(Key::special(S::Return));
        answer({});
        const std::string told = candidate ? host.view.aux : host.notified;
        expect("honorific-none" + name, told.find("見つかりません") != std::string::npos ? "told" : told, "told");
    }
}

// The program that translates, as translatorTests() starts it: what it says depends on the text.
int fakeTranslator() {
    int count = 0;
    while (const auto next = aster::nextToTranslate()) {
        const std::string text = next->text;
        ++count;
        if (text == "ends") {
            return 1;
        }
        if (text == "slow") {
            std::this_thread::sleep_for(std::chrono::seconds(20));
        }
        if (!aster::answerTranslation(text != "fails", text == "fails" ? "not this one"
                                                                     : text + "=" + next->language + std::to_string(count))) {
            return 1;
        }
        if (text == "last") {
            return 0;
        }
    }
    return 0;
}

// Text in English, from the model that does nothing else.
void translatorTests(const std::string &self) {
    using aster::Key;
    using aster::RequestKind;
    using S = Key::Sym;
    using Clock = std::chrono::steady_clock;
    // What is translated of a text, and what stays.
    auto parts = [](const std::string &text, const char *language = "") {
        std::string out;
        for (const auto &part : aster::partsToTranslate(text, language)) {
            out += part.translated ? "[" + part.text + "]" : part.text;
        }
        return out;
    };
    expect("translate-lines", parts("・会議は3時\n\n  - 場所 \r\nmain.cpp\nEnd"),
           "・[会議は3時]\n\n  - [場所] \r\nmain.cpp\nEnd");
    expect("translate-sentences", parts("短い文。次の文。"), "[短い文。次の文。]");
    std::string sentence, all, cut;
    for (int i = 0; i < 9; ++i) sentence += "これは長い文です、";
    sentence += "ね？！";
    for (int i = 0; i < 5; ++i) all += sentence; // (84 characters each)
    expect("translate-long", parts(all),
           "[" + sentence + sentence + "] [" + sentence + sentence + "] [" + sentence + "]");
    for (int i = 0; i < 40; ++i) cut += "切れ目のない";
    expect("translate-english", parts("- See main.cpp.\n\n12:30\n> Fine"), "- [See main.cpp.]\n\n12:30\n> [Fine]");
    std::string english;
    for (int i = 0; i < 40; ++i) english += "It is 3.5 or so. ";
    const std::string split = parts(english + "End.");
    expect("translate-english-long", std::to_string(std::count(split.begin(), split.end(), '[')) + split.substr(0, 20) +
                                         (split.find(".[") == std::string::npos ? "" : " apart"),
           "2[It is 3.5 or so. It");
    expect("translate-typed-japanese", aster::typedJapanese("はい。 `null` を\n返します。", "Yes. It returns null") + "|" +
                                           aster::typedJapanese("`x` です。", "It is `x`."),
           "はい。null を返します|`x` です。");
    // Into other languages, or out of them: whatever has letters, with spaces where they have some.
    expect("translate-others", parts("・会議は3時\nOK です\nmain.cpp\n12:30", "ko"),
           "・[会議は3時]\n[OK です]\n[main.cpp]\n12:30");
    expect("translate-from-others", parts("- 안녕하세요.\n12:30\nПривет!", "ja"), "- [안녕하세요.]\n12:30\n[Привет!]");
    expect("translate-long-others", parts(all, "zh-hans") == "[" + sentence + sentence + "][" + sentence + sentence + "][" + sentence + "]" &&
                                            parts(all, "fr") == parts(all, "en") ? "y" : parts(all, "zh-hans"), "y");
    expect("translate-languages", *aster::languageAsked(aster::kToEnglish) + "," +
                                      *aster::languageAsked(std::string(aster::kToLanguage) + "ko") + "," +
                                      aster::languageAsked("直す").value_or("none"), ",ko,none");
    expect("translate-models", std::string(aster::knowsLanguages("/x/plamo-3-translate-2b.gguf") ? "y" : "n") +
                                   (aster::knowsLanguages("C:\\plamo-x\\cat-translate-0.8b.gguf") ? "y" : "n") +
                                   (aster::knowsLanguages("") ? "y" : "n"), "ynn");
    expect("translate-uncut", parts(cut + "。後の文。"), "[" + cut + "。] [後の文。]");
    expect("translate-typed", aster::typedEnglish("\"I\u2019m sure.\"\n\n\"It\u2019s thread\u2011safe.\"", "確かです。"),
           "I'm sure. It's thread-safe.");
    expect("translate-quoted", aster::typedEnglish("\"Hello,\" he said.", "「やあ」と言った。"), "\"Hello,\" he said.");

    // The program: it stays for the next text, and another takes its place if it is gone.
    {
        aster::Translation translation;
        const std::vector<std::string> command = {self, aster::kTranslatorOption, "model", "0"};
        auto ask = [&](const std::string &text, const std::vector<std::string> &with) {
            translation.allow();
            const auto answer = translation.ask(with, text);
            return answer.text + (answer.error.empty() ? "" : "!" + answer.error) + (translation.running() ? "" : " (none)");
        };
        expect("translator-first", ask("a", command), "a=1");
        expect("translator-kept", ask("日本", command), "日本=2");
        expect("translator-fails", ask("fails", command), "!not this one");
        expect("translator-goes-on", ask("b", command), "b=4");
        translation.allow();
        expect("translator-language", translation.ask(command, "c", "zh-hans").text, "c=zh-hans5");
        expect("translator-long", std::to_string(ask(std::string(300000, 'x'), command).size()), "300002");
        expect("translator-last", ask("last", command), "last=7");
        expect("translator-gone", ask("c", command), "c=1");
        const std::string died = "!翻訳するプログラムが途中で終わりました（メモリが足りないのかもしれません） (none)";
        expect("translator-ends", ask("ends", command), died);
        expect("translator-again", ask("d", command), "d=1");
        std::vector<std::string> other = command;
        other.back() = "4";
        expect("translator-other", ask("e", other), "e=1");
        translation.end();
        expect("translator-ended", translation.running() ? "y" : "n", "n");
        expect("translator-missing", ask("f", {self + "-is-not-there", "x"}), "!翻訳するプログラムを起動できません (none)");
        // Stopped from another thread, soon.
        translation.allow();
        const auto began = Clock::now();
        std::thread stops([&] {
            std::this_thread::sleep_for(std::chrono::milliseconds(200));
            translation.cancel();
        });
        const auto answer = translation.ask(command, "slow");
        stops.join();
        expect("translator-cancelled", answer.text + answer.error + (Clock::now() - began < std::chrono::seconds(8) ? "" : " late"), "");
        expect("translator-not-allowed", translation.ask(command, "g").text, "");
        expect("translator-allowed", ask("h", command), "h=1");
    }
    // By way of the backend: not in the way of a language model, and gone after a while.
    {
        std::mutex mutex;
        std::condition_variable changed;
        std::vector<std::string> answers;
        aster::LocalBackend backend(
            [&](aster::ConversionResult r) {
                std::string told = r.kind == RequestKind::Assist ? "" : "other ";
                for (const auto *list : {&r.candidates, &r.learned}) {
                    for (const auto &text : *list) told += text + ",";
                }
                std::lock_guard lock(mutex);
                answers.push_back(std::to_string(r.id) + ":" + told);
                changed.notify_all();
            },
            [](const std::string &) {});
        auto ask = [&](uint64_t id, const std::string &instruction, const std::string &text) {
            aster::ConversionRequest request;
            request.id = id;
            request.kind = RequestKind::Assist;
            if (!text.empty()) request.kana = aster::toU32(instruction) + aster::kSegmentsSeparator + aster::toU32(text);
            request.length = request.kana.size();
            backend.submit(request);
        };
        auto wait = [&](size_t count) {
            std::unique_lock lock(mutex);
            changed.wait_for(lock, std::chrono::seconds(20), [&] { return answers.size() >= count; });
            return answers.size() >= count ? answers[count - 1] : "nothing";
        };
        ask(1, aster::kToEnglish, "x");
        expect("translator-backend-none", wait(1), "1:翻訳のモデルがありません。Aster の設定画面で取得してください,");
        aster::AssistantOptions options;
        options.translator = {self, aster::kTranslatorOption, "model", "0"};
        options.kept = std::chrono::milliseconds(300);
        backend.setAssistant(options);
        ask(2, aster::kToEnglish, "x");
        expect("translator-backend", wait(2), "2:x=1,");
        ask(3, std::string(aster::kToLanguage) + "ko", "y");
        expect("translator-backend-kept", wait(3), "3:y=ko2,");
        std::this_thread::sleep_for(std::chrono::milliseconds(1500));
        ask(4, aster::kToEnglish, "z");
        expect("translator-backend-ended", wait(4), "4:z=1,");
        ask(5, aster::kToEnglish, "slow");
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
        ask(6, {}, {}); // (nobody waits for it any more)
        ask(7, aster::kToEnglish, "w");
        expect("translator-backend-stopped", wait(5), "7:w=1,");
        ask(8, "直す", "x"); // (a language model is another matter)
        expect("translator-backend-assistant", wait(6).substr(0, 2), "8:");
    }

    // From the keys.
    struct Case {
        aster::SessionConfig config;
        FakeBackend backend;
        FakeHost host;
        std::unique_ptr<aster::Session> session;
        explicit Case(const std::function<void(Case &)> &prepare = {}) {
            config.enablePrediction = config.enableEmoji = config.useContext = false;
            config.correctTypos = config.enableRomaji = config.enableTranslations = false;
            config.keymap.set(aster::KeyAction::Translate, {*aster::parseKeyBinding("Alt+e")});
            host.tells = host.translates = true;
            host.committed = "前。";
            if (prepare) prepare(*this);
            session = std::make_unique<aster::Session>(backend, host, config);
        }
        void type(const std::string &keys) {
            for (const char ch : keys) session->processKey(Key::character(ch));
        }
        void press(S sym, bool ctrl = false) {
            Key key = Key::special(sym);
            key.ctrl = ctrl;
            session->processKey(key);
        }
        void alt(char ch) {
            Key key = Key::character(ch);
            key.alt = true;
            session->processKey(key);
        }
        void answer(std::vector<std::string> candidates, std::vector<std::string> learned = {}) {
            auto result = resultFor(backend.submitted.back(), std::move(candidates), std::move(learned));
            session->onResult(result);
        }
        std::string asked() const { // (of the translator)
            const auto &last = backend.submitted.back();
            const std::string text = aster::toU8(last.kana), start = std::string(aster::kToEnglish) + "\uEE01";
            return last.kind != RequestKind::Assist ? "another" : text.starts_with(start) ? text.substr(start.size()) : text;
        }
        std::string state() const {
            std::string out = host.committed + "|";
            for (const auto &s : host.view.preedit) out += s.highlighted ? "[" + s.text + "]" : s.text + "/";
            return out;
        }
        std::string list() const { // (without the kana, which come last)
            std::string out;
            for (const auto &c : host.view.candidates) {
                if (c.text.starts_with("ほん")) break;
                out += c.text + ",";
            }
            return out;
        }
        void choose(const std::string &name) {
            for (size_t i = 0; i < host.view.candidates.size(); ++i) {
                if (host.view.candidates[i].text.starts_with(name)) {
                    session->selectCandidate(static_cast<int>(i));
                    return;
                }
            }
            expect("translate-choose " + name, list(), name);
        }
    };
    {
        // What is converted, with a key: it takes the place at once, and Enter commits it.
        Case c;
        c.type("honwoyomu");
        c.press(S::Space);
        c.answer({"本を読む", "翻を読む"});
        c.alt('e');
        expect("translate-asked", c.asked() + c.state() + c.host.view.aux, "本を読む前。|[本を読む]英語にしています…  Esc でやめる");
        c.answer({"I read a book."});
        expect("translate-candidate", c.state() + c.list() + c.host.view.candidates.at(0).comment,
               "前。|[I read a book.]I read a book.,本を読む,翻を読む,英語");
        c.press(S::Down);
        expect("translate-back", c.state(), "前。|[本を読む]");
        c.press(S::Up);
        c.press(S::Return);
        expect("translate-commit", c.state() + std::to_string(c.backend.recorded.size()), "前。I read a book.|0");
        c.press(S::BackSpace, true);
        expect("translate-undone", c.state(), "前。|[I read a book.]");
    }
    {
        // Into other languages: from the lists, where there is a model that knows them. The one
        // that was chosen last is the one that is chosen first.
        Case c([](Case &made) {
            made.host.languages = true;
            made.config.keymap.set(aster::KeyAction::TranslateTo, {*aster::parseKeyBinding("Alt+r")});
        });
        auto to = [&] {
            const std::string text = aster::toU8(c.backend.submitted.back().kana);
            const size_t colon = text.find(": "), end = text.find("\uEE01");
            return colon == std::string::npos ? "none" : text.substr(colon + 2, end - colon - 2) + ":" + text.substr(end + 3);
        };
        c.type("honwoyomu");
        c.press(S::Space);
        c.answer({"本を読む", "翻を読む"});
        c.alt(';');
        c.choose("ほかの言語にする");
        expect("translate-to-list", std::to_string(c.host.view.candidates.size()) + c.host.view.candidates.at(3).text + c.host.view.aux,
               "15韓国語「本を読む」をどの言語にするか  [1/2]");
        c.press(S::Escape);
        expect("translate-to-back", c.host.view.aux, "変換中の「本を読む」を");
        c.press(S::Return);
        c.choose("韓国語");
        expect("translate-to-asked", to() + c.host.view.aux, "ko:本を読む韓国語にしています…  Esc でやめる");
        c.answer({"책을 읽는다"});
        expect("translate-to", c.state() + c.host.view.candidates.at(0).comment, "前。|[책을 읽는다]韓国語");
        c.press(S::Return);
        expect("translate-to-commit", c.state() + std::to_string(c.backend.recorded.size()), "前。책을 읽는다|0");
        c.host.selected = "こんにちは\n元気?";
        c.alt('r');
        expect("translate-to-again", std::to_string(c.host.view.selected) + c.host.view.aux,
               "3「こんにちは⏎元気?」をどの言語にするか  [1/2]");
        c.press(S::Return);
        expect("translate-to-selected", to(), "ko:こんにちは\n元気?");
        c.answer({"안녕하세요\n잘 지내?"});
        expect("translate-to-shown", c.host.view.candidates.at(0).text + c.host.view.candidates.at(1).text, "안녕하세요잘 지내?");
        c.press(S::Escape);
        // (A text in such a language: into Japanese.)
        c.host.selected = "안녕하세요";
        c.alt('r');
        c.choose("日本語");
        expect("translate-to-japanese", to(), "ja:안녕하세요");
        c.press(S::Escape);
        // With the other model there is no such thing.
        c.host.languages = false;
        Key own = Key::character('r');
        own.alt = true;
        expect("translate-to-unknown", c.session->wantsKey(own) ? "y" : "n", "n");
        c.host.selected.clear();
        c.type("hon");
        c.press(S::Space);
        c.answer({"本"});
        c.alt('r');
        expect("translate-to-told", c.host.notified, "ほかの言語にするには、PLaMo 3 Translate が要ります。Aster の設定画面で取得してください");
        c.alt(';');
        expect("translate-to-not-offered", c.list().find("ほかの言語") == std::string::npos ? "y" : "n", "y");
    }
    for (const bool terminal : {false, true}) {
        // With nothing selected, what is left of the caret. In a terminal it is put in in one line.
        Case c([&](Case &made) {
            made.host.isTerminal = terminal;
            made.host.tells = !terminal;
            made.config.keymap.set(aster::KeyAction::Operations, {*aster::parseKeyBinding("Control+o")});
        });
        const std::string name = terminal ? "-terminal" : "";
        auto wants = [&] {
            Key key = Key::character('e');
            key.alt = true;
            return std::string(c.session->wantsKey(key) ? "y" : "n");
        };
        expect("translate-left-wants" + name, wants(), terminal ? "n" : "y");
        c.type("honwoyomu");
        c.press(S::Space);
        c.answer({"本を読む"});
        c.press(S::Return);
        expect("translate-left-wants-now" + name, wants(), "y");
        c.alt('e');
        expect("translate-left-asked" + name, c.asked() + c.host.view.aux,
               (terminal ? "本を読む" : "前。本を読む") + std::string("英語にしています…  Esc でやめる"));
        c.answer({"I read\na book."});
        expect("translate-left-shown" + name, c.list(), "I read,a book.,");
        c.press(S::Return);
        expect("translate-left" + name, c.state() + "|" + c.host.telling,
               terminal ? "前。I read a book.||英語にしました（Ctrl+BackSpace で戻せます）"
                        : "I read\na book.||英語にしました（Ctrl+BackSpace で戻せます）");
        c.press(S::BackSpace, true);
        expect("translate-left-undone" + name, c.state(), "前。本を読む|");
        // From the list of operations; and what else may be made of it.
        c.type("desu");
        c.press(S::Return);
        Key list = Key::character('o');
        list.ctrl = true;
        c.session->processKey(list);
        c.type("eigo");
        expect("translate-left-operation" + name, c.list(), "カーソルの左の文章を英語にする,");
        c.press(S::Return);
        expect("translate-left-operation-asked" + name, c.asked(), terminal ? "本を読むです" : "前。本を読むです");
        c.press(S::Escape);
        c.session->processKey(list);
        c.type("kakika");
        expect("change-left-operation" + name, c.list(), "カーソルの左の文章を書き換える…,");
        c.press(S::Return);
        expect("change-left" + name, c.host.view.aux + "|" + c.list(),
               std::string("カーソルの左の文章を: ") + (terminal ? "" : "前。") +
                   "本を読むです|ふりがな,文体をそろえる（です・ます / だ・である）,調べる,敬語にする,英語にする,");
        c.choose("文体");
        expect("change-left-asked" + name, aster::toU8(c.backend.submitted.back().kana),
               terminal ? "本を読むです" : "前。本を読むです");
        c.answer({terminal ? "本を読みます" : "前。本を読みます"}, {"polite", "1", "0"});
        expect("change-left-done" + name, c.host.committed + std::to_string(c.host.backspaces),
               terminal ? "前。本を読みます" + std::to_string(c.host.backspaces) : "前。本を読みます0");
    }
    {
        // Before it is converted, with keys typed ahead: they are for what comes.
        Case c;
        c.type("honwoyomu");
        c.alt('e');
        c.press(S::Return);
        c.type("a");
        c.answer({"本を読む"});
        expect("translate-typed-asked", c.asked() + c.state(), "本を読む前。|[本を読む]");
        c.answer({"I read a book."});
        expect("translate-typed", c.state(), "前。I read a book.|あ/");
    }
    {
        // Escape stops it, and only it; so does what goes wrong.
        Case c;
        c.type("honwoyomu");
        c.press(S::Space);
        c.answer({"本を読む"});
        c.alt('e');
        const auto late = c.backend.submitted.back();
        c.press(S::Escape);
        expect("translate-stopped", c.state() + c.list() + (c.session->busy() ? "busy" : "") +
                                        std::to_string(c.backend.submitted.back().kana.size()),
               "前。|[本を読む]本を読む,0");
        auto result = resultFor(late, {"I read a book."});
        c.session->onResult(result);
        expect("translate-late", c.state() + c.list(), "前。|[本を読む]本を読む,");
        c.alt('e');
        c.type("a");
        c.answer({}, {"うまく訳せませんでした"});
        expect("translate-fails", c.state(), "前。本を読む|あ/");
        c.press(S::Escape);
        c.type("honwoyomu");
        c.press(S::Space);
        c.answer({"本を読む"});
        c.alt('e');
        c.answer({}, {"うまく訳せませんでした"});
        expect("translate-told", c.state() + c.host.view.aux.substr(c.host.view.aux.find("うまく")), "前。本を読む|[本を読む]うまく訳せませんでした");
        // The field is left: what is seen goes in.
        c.alt('e');
        c.session->reset();
        expect("translate-left", c.state(), "前。本を読む本を読む|");
        c.host.translates = false;
        c.type("a");
        c.alt('e');
        expect("translate-no-model", c.state() + c.host.notified, "前。本を読む本を読む|あ/翻訳のモデルがありません。Aster の設定画面で取得してください");
    }
    {
        // All segments, as they are now; from the list, the one that is chosen.
        Case c;
        c.type("honwoyomu");
        c.press(S::Space);
        c.answer({"本を読む"});
        c.press(S::Right);
        c.answer({"本を", "読む"}, {"ほんを", "よむ"});
        c.answer({"本を", "翻を"});
        c.press(S::Down);
        expect("translate-segments", c.state(), "前。|[翻を]読む/");
        c.alt('e');
        expect("translate-segments-asked", c.asked() + c.state(), "翻を読む前。|[翻を読む]");
        c.answer({"I read it."});
        expect("translate-segments-done", c.state() + c.list(), "前。|[I read it.]I read it.,翻を読む,本を読む,");
    }
    {
        // A selected text: what comes is shown first, with what it is.
        Case c;
        c.host.selected = "本を読む。";
        c.alt(';');
        c.choose("英語にする");
        expect("translate-selected-asked", c.asked() + c.host.view.aux, "本を読む。英語にしています…  Esc でやめる");
        c.answer({"I read a book."});
        expect("translate-selected", c.state() + c.list() + c.host.view.aux + c.host.view.description,
               "前。|I read a book.,英語にする: Enter で置き換え  Esc でやめる元の文章: 本を読む。");
        c.press(S::Return);
        expect("translate-replaced", c.host.committed + c.host.selected + c.host.notified,
               "前。I read a book.英語にしました（Ctrl+BackSpace で戻せます）");
        // With the key; not where there is nothing Japanese, or no model.
        c.host.selected = "本";
        c.alt('e');
        expect("translate-selected-key", c.asked(), "本");
        c.press(S::Escape);
        Key key = Key::character('e');
        key.alt = true;
        c.host.selected = "book";
        const bool english = c.session->wantsKey(key);
        c.host.selected = "本";
        const bool japanese = c.session->wantsKey(key);
        c.host.translates = false;
        expect("translate-wants", std::string(english ? "y" : "n") + (japanese ? "y" : "n") + (c.session->wantsKey(key) ? "y" : "n"), "nyn");
        c.alt(';');
        expect("translate-not-listed", c.list().find("英語") == std::string::npos ? "y" : "n", "y");
    }
    {
        // English becomes Japanese: a text of it, not a word.
        Case c;
        c.host.selected = "I read a book.";
        c.alt(';');
        c.choose("日本語にする");
        expect("translate-back-asked", c.asked() + c.host.view.aux, "I read a book.日本語にしています…  Esc でやめる");
        c.answer({"本を読みました。"});
        c.press(S::Return);
        expect("translate-back", c.host.committed + c.host.notified,
               "前。本を読みました。日本語にしました（Ctrl+BackSpace で戻せます）");
        Key key = Key::character('e');
        key.alt = true;
        std::string wants;
        for (const char *text : {"book", "a book", "book ", "3 4", "12"}) {
            c.host.selected = text;
            wants += c.session->wantsKey(key) ? "y" : "n";
        }
        expect("translate-back-wants", wants, "nynnn");
    }
    {
        // From the clipboard, put in once it is seen.
        Case c([](Case &made) { made.config.keymap.set(aster::KeyAction::PasteAs, {*aster::parseKeyBinding("Alt+v")}); });
        c.host.clip = "本を読む。";
        c.alt('v');
        c.choose("英語にする");
        c.answer({"I read a book."});
        c.press(S::Return);
        expect("translate-pasted", c.state(), "前。I read a book.|");
    }
}

