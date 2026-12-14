// Minimal unit tests for the parts that do not need the model.
#include "composer.h"
#include "kana.h"
#include "utf8.h"
#include "zenz.h"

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

    if (failures == 0) std::cout << "all tests passed\n";
    return failures == 0 ? 0 : 1;
}
