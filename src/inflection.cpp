#include "inflection.h"

#include "kana.h"
#include "userdictionary.h"
#include "utf8.h"

#include <string_view>

namespace aster {

namespace {

struct Form {
    const char *name;         // of the conjugation, in id.def
    const char32_t *ending;   // in place of the dictionary form's
};

struct Class {
    const char *pos;
    const char *example;
    const char *feature;      // in id.def, before the conjugation's name
    const char32_t *ending;   // of the dictionary form
    std::vector<Form> forms;
};

constexpr const char *kGodan = "動詞,自立,*,*,五段動詞,";
constexpr const char *kIchidan = "動詞,自立,*,*,一段,";

// The five rows of a 五段 verb, and what its past is made of (って, いて, んで).
std::vector<Form> godan(const char32_t *a, const char32_t *i, const char32_t *u, const char32_t *e,
                        const char32_t *o, const char32_t *past, const char32_t *contracted) {
    std::vector<Form> forms = {{"未然形", a},   {"連用形", i}, {"基本形", u},
                               {"仮定形", e},   {"命令ｅ", e}, {"未然ウ接続", o}};
    if (*past) {
        forms.push_back({"連用タ接続", past});
    }
    if (*contracted) {
        forms.push_back({"仮定縮約１", contracted}); // 書きゃ
    }
    return forms;
}

const std::vector<Class> &classes() {
    static const std::vector<Class> all = [] {
        std::vector<Class> c = {
            {"動詞ワ行五段", "買う", "動詞,自立,*,*,五段・ワ行促音便,", U"う",
             godan(U"わ", U"い", U"う", U"え", U"お", U"っ", U"")},
            {"動詞カ行五段", "書く", kGodan, U"く",
             godan(U"か", U"き", U"く", U"け", U"こ", U"い", U"きゃ")},
            {"動詞サ行五段", "話す", kGodan, U"す",
             godan(U"さ", U"し", U"す", U"せ", U"そ", U"", U"しゃ")},
            {"動詞タ行五段", "打つ", kGodan, U"つ",
             godan(U"た", U"ち", U"つ", U"て", U"と", U"っ", U"ちゃ")},
            {"動詞ナ行五段", "死ぬ", kGodan, U"ぬ",
             godan(U"な", U"に", U"ぬ", U"ね", U"の", U"ん", U"にゃ")},
            {"動詞マ行五段", "読む", kGodan, U"む",
             godan(U"ま", U"み", U"む", U"め", U"も", U"ん", U"みゃ")},
            {"動詞ラ行五段", "ググる", kGodan, U"る",
             godan(U"ら", U"り", U"る", U"れ", U"ろ", U"っ", U"りゃ")},
            {"動詞ガ行五段", "泳ぐ", kGodan, U"ぐ",
             godan(U"が", U"ぎ", U"ぐ", U"げ", U"ご", U"い", U"ぎゃ")},
            {"動詞バ行五段", "飛ぶ", kGodan, U"ぶ",
             godan(U"ば", U"び", U"ぶ", U"べ", U"ぼ", U"ん", U"びゃ")},
            {"動詞ハ行四段", "思ふ", kGodan, U"ふ",
             godan(U"は", U"ひ", U"ふ", U"へ", U"ほ", U"", U"")},
            {"動詞一段", "見る", kIchidan, U"る",
             {{"未然形", U""}, {"連用形", U""}, {"基本形", U"る"}, {"仮定形", U"れ"},
              {"命令ｒｏ", U"ろ"}, {"命令ｙｏ", U"よ"}, {"未然ウ接続", U"よ"},
              {"仮定縮約１", U"りゃ"}, {"体言接続特殊", U"ん"}}},
            {"動詞カ変", "持って来る", "動詞,自立,*,*,カ変・来ル,", U"くる",
             {{"未然形", U"こ"}, {"連用形", U"き"}, {"基本形", U"くる"}, {"仮定形", U"くれ"},
              {"命令ｉ", U"こい"}, {"未然ウ接続", U"こよ"}, {"仮定縮約１", U"くりゃ"},
              {"体言接続特殊", U"くん"}}},
            {"動詞サ変", "愛する", "動詞,自立,*,*,サ変,", U"する",
             {{"未然形", U"し"}, {"連用形", U"し"}, {"基本形", U"する"}, {"仮定形", U"すれ"},
              {"未然レル接続", U"さ"}, {"命令ｒｏ", U"しろ"}, {"命令ｙｏ", U"せよ"},
              {"未然ウ接続", U"しよ"}, {"仮定縮約１", U"すりゃ"}}},
            {"動詞ザ変", "信ずる", "動詞,自立,*,*,サ変,", U"ずる",
             {{"未然形", U"じ"}, {"連用形", U"じ"}, {"基本形", U"ずる"}, {"仮定形", U"ずれ"},
              {"未然レル接続", U"ぜ"}, {"命令ｒｏ", U"じろ"}, {"命令ｙｏ", U"ぜよ"},
              {"未然ウ接続", U"じよ"}, {"仮定縮約１", U"ずりゃ"}}},
            {"動詞ラ変", "有り", "動詞,自立,*,*,ラ変,", U"り",
             {{"未然形", U"ら"}, {"連用形", U"り"}, {"基本形", U"り"}, {"仮定形", U"れ"},
              {"命令ｅ", U"れ"}, {"体言接続", U"る"}}},
            {"形容詞", "エモい", "形容詞,自立,*,*,形容詞・アウオ段,", U"い",
             {{"基本形", U"い"}, {"連用テ接続", U"く"}, {"連用タ接続", U"かっ"},
              {"仮定形", U"けれ"}, {"未然ウ接続", U"かろ"}, {"未然ヌ接続", U"から"},
              {"体言接続", U"き"}, {"仮定縮約１", U"けりゃ"}, {"仮定縮約２", U"きゃ"},
              {"ガル接続", U""}}},
        };
        for (auto &one : c) {
            if (std::string_view(one.pos) == "動詞ラ行五段") {
                one.forms.push_back({"未然特殊", U"ん"});     // わかんない
                one.forms.push_back({"体言接続特殊", U"ん"}); // やんの
            }
        }
        return c;
    }();
    return all;
}

bool endsWith(std::u32string_view text, std::u32string_view ending) {
    return text.size() >= ending.size() && text.substr(text.size() - ending.size()) == ending;
}

} // namespace

const std::vector<InflectingPos> &inflectingPos() {
    static const std::vector<InflectingPos> all = [] {
        std::vector<InflectingPos> out;
        for (const auto &c : classes()) {
            out.push_back({c.pos, c.example});
        }
        return out;
    }();
    return all;
}

std::vector<UserWord> inflect(const UserWord &word) {
    for (const auto &c : classes()) {
        if (word.pos != c.pos) {
            continue;
        }
        std::u32string reading = toU32(word.reading);
        std::u32string text = toU32(word.text);
        const std::u32string_view ending = c.ending;
        if (reading.size() <= ending.size() && word.pos != "動詞カ変") {
            return {};
        }
        if (!endsWith(reading, ending)) {
            return {};
        }
        reading.erase(reading.size() - ending.size());
        // 来 is read as く, こ and き: only what follows it changes.
        std::u32string kept;
        bool katakana = false;
        if (word.pos == "動詞カ変" && endsWith(text, U"来る")) {
            text.erase(text.size() - 2);
            kept = U"来";
        } else if (endsWith(katakanaToHiragana(text), ending)) {
            katakana = !endsWith(text, ending);
            text.erase(text.size() - ending.size());
        } else {
            return {};
        }
        std::vector<UserWord> out;
        for (const auto &form : c.forms) {
            const std::u32string_view end = form.ending;
            std::u32string written(kept.empty() ? end : end.substr(1));
            if (katakana) {
                written = hiraganaToKatakana(written);
            }
            UserWord one;
            one.reading = toU8(reading + std::u32string(end));
            one.text = toU8(text + kept + written);
            one.pos = std::string(c.feature) + form.name + ",*";
            if (!one.reading.empty() && !one.text.empty()) {
                out.push_back(std::move(one));
            }
        }
        return out;
    }
    return {};
}

} // namespace aster
