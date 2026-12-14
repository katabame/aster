// Minimal unit tests for the parts that do not need the model.
#include "composer.h"
#include "dictionary.h"
#include "history.h"
#include "kana.h"
#include "utf8.h"
#include "zenz.h"

#include <filesystem>
#include <fstream>
#include <iostream>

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

int main() {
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

    expect("kata", aster::toU8(aster::hiraganaToKatakana(U"きょうはいいてんき")), "キョウハイイテンキ");
    expect("half", aster::toU8(aster::toHalfWidth(U"がっこう")), "ｶﾞｯｺｳ");

    aster::ZenzCondition cond;
    cond.leftContext = "今日は";
    cond.profile = "開発者";
    expect("prompt", aster::Zenz::buildPrompt("てんき", cond),
           "\xEE\xB8\x83開発者\xEE\xB8\x82今日は\xEE\xB8\x80テンキ\xEE\xB8\x81");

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
    expect("align-english-prefix", align(U"App", U"Appleの", false), "yes");
    expect("align-space", align(U"New　York", U"New York", true), "yes");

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
        const std::string path = std::filesystem::temp_directory_path() / "aster-history-test.tsv";
        h.save(path);
        aster::UserHistory loaded;
        loaded.load(path);
        expect("load", loaded.lookup("はし").front() + loaded.lookup("あ").front(), "橋亜");
        std::filesystem::remove(path);
    }

    {
        const std::string path = std::filesystem::temp_directory_path() / "aster-dict-test.tsv";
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
