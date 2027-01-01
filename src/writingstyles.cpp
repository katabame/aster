#include "writingstyles.h"

#include "kana.h"
#include "settingfields.h"
#include "utf8.h"

#include <algorithm>
#include <iterator>
#include <string_view>

namespace aster {

namespace {

using LongVowel = OwnNotation::LongVowel;

struct Style {
    WritingStyle shown;
    // Names of forms in notation.tsv.
    std::vector<std::string_view> words;
    LongVowel longVowel;
    std::vector<std::pair<const char *, const char *>> settings;
};

const std::vector<Style> &styles() {
    static const std::vector<Style> all = {
        // 「公用文作成の考え方」(文化審議会建議, 2022) and what it goes by: 常用漢字表 and
        // 「公用文における漢字使用等について」 (2010). Adverbs are in kanji (更に, 既に, 全く),
        // and so are 及び and 又は; what only helps another word is in kana.
        {{"公用文", "「公用文作成の考え方」（2022 年）に合わせます。"},
         {"ください", "できる", "いただく", "いたす", "こと", "とき", "もの", "ため", "ところ", "わけ",
          "はず", "ほど", "まで", "ない", "もらう", "分かる", "子供", "友達", "皆さん", "全て", "更に",
          "既に", "全く", "また", "又は", "及び", "なお", "ただし", "ありがとう"},
         LongVowel::Written,
         {{"Punctuation", "、。"},
          {"NumberStyle", "arabic"},
          {"AlnumWidth", "half"},
          {"SpaceAroundAlnum", "false"},
          {"HalfWidthSymbols", "false"}}},
        // 「JTF 日本語標準スタイルガイド」 and what is usual in manuals.
        {{"技術文書", "JTF 日本語標準スタイルガイドのように、補助的な語をかなに、数字を半角にします。"},
         {"ください", "できる", "いただく", "いたす", "こと", "とき", "もの", "ため", "ところ", "わけ",
          "はず", "ほど", "まで", "ない", "すべて", "さらに", "すでに", "ぜひ", "まったく", "また",
          "または", "および", "なお", "ただし"},
         LongVowel::Written,
         {{"Punctuation", "、。"},
          {"NumberStyle", "arabic"},
          {"AlnumWidth", "half"},
          {"SpaceAroundAlnum", "false"},
          {"HalfWidthSymbols", "false"}}},
        {{"小説", "縦書きの文章のように、数を漢数字に、英数字を全角にします。ふりがなは《》で付けます。"},
         {"ない", "また", "なお"},
         LongVowel::Any,
         {{"Punctuation", "、。"},
          {"NumberStyle", "kanji"},
          {"AlnumWidth", "full"},
          {"SpaceAroundAlnum", "false"},
          {"HalfWidthSymbols", "false"},
          {"FuriganaStyle", "aozora"}}},
        {{"決めない（はじめの設定に戻す）", "表記の好みを消して、変換の結果をそのまま使います。"},
         {},
         LongVowel::Any,
         {{"Punctuation", "、。"},
          {"NumberStyle", "keep"},
          {"AlnumWidth", "keep"},
          {"SpaceAroundAlnum", "false"},
          {"HalfWidthSymbols", "false"},
          {"FuriganaStyle", "paren"}}},
    };
    return all;
}

const char *nameOf(LongVowel wanted) {
    return wanted == LongVowel::Written   ? "付ける（サーバー）"
           : wanted == LongVowel::Omitted ? "付けない（サーバ）"
                                          : "（決めない）";
}

std::string nameOf(const Notation::Group &group, const std::optional<size_t> &form) {
    return form ? group.forms[*form].name : "（決めない）";
}

StyleChange wordChange(const Notation &notation, size_t group, std::optional<size_t> form) {
    const auto &one = notation.groups()[group];
    StyleChange change;
    change.group = group;
    change.form = form;
    for (const auto &other : one.forms) {
        change.name += (change.name.empty() ? "" : " / ") + other.name;
    }
    change.now = nameOf(one, one.preferred);
    change.then = nameOf(one, form);
    return change;
}

StyleChange longVowelChange(const OwnNotation &own, LongVowel wanted) {
    StyleChange change;
    change.longVowel = wanted;
    change.name = "カタカナ語の終わりの「ー」";
    change.now = nameOf(own.longVowel());
    change.then = nameOf(wanted);
    return change;
}

// How a value is called (半角にそろえる).
std::string nameOfValue(const SettingField &field, const std::string &value) {
    if (field.kind == SettingKind::Check) {
        return value == "true" ? "オン" : "オフ";
    }
    for (const auto &choice : choicesOf(field)) {
        if (value == choice.value) {
            return choice.name;
        }
    }
    return value;
}

// nullopt: it is so already.
std::optional<StyleChange> settingChange(const std::string &key, const std::string &value,
                                         const SettingValue &setting) {
    const SettingField *field = settingField(key);
    if (!field) {
        return std::nullopt;
    }
    std::string now = setting(key);
    std::transform(now.begin(), now.end(), now.begin(),
                   [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c + 0x20) : c; });
    now = now.empty() ? field->fallback : now;
    if (now == value) {
        return std::nullopt;
    }
    StyleChange change;
    change.setting = key;
    change.value = value;
    change.name = field->label;
    change.now = nameOfValue(*field, now);
    change.then = nameOfValue(*field, value);
    return change;
}

} // namespace

const std::vector<WritingStyle> &writingStyles() {
    static const std::vector<WritingStyle> all = [] {
        std::vector<WritingStyle> out;
        for (const auto &style : styles()) {
            out.push_back(style.shown);
        }
        return out;
    }();
    return all;
}

std::vector<StyleChange> changesForStyle(size_t index, const SettingValue &setting,
                                         const Notation &notation, const OwnNotation &own) {
    std::vector<StyleChange> out;
    if (index >= styles().size()) {
        return out;
    }
    const Style &style = styles()[index];
    for (const auto &[key, value] : style.settings) {
        if (auto change = settingChange(key, value, setting)) {
            out.push_back(std::move(*change));
        }
    }
    if (own.longVowel() != style.longVowel &&
        (style.longVowel != LongVowel::Any || style.words.empty())) {
        out.push_back(longVowelChange(own, style.longVowel));
    }
    for (size_t g = 0; g < notation.groups().size(); ++g) {
        const auto &group = notation.groups()[g];
        std::optional<size_t> wanted;
        for (size_t f = 0; f < group.forms.size(); ++f) {
            if (std::find(style.words.begin(), style.words.end(), group.forms[f].name) !=
                style.words.end()) {
                wanted = f;
            }
        }
        // (A word that the style does not tell of stays as it is, but for the one of none.)
        if (group.preferred != wanted && (wanted || style.words.empty())) {
            out.push_back(wordChange(notation, g, wanted));
        }
    }
    return out;
}

std::vector<StyleChange> changesByTexts(const std::vector<WrittenText> &written,
                                        const SettingValue &setting, const Notation &notation,
                                        const OwnNotation &own, const SegmentData &data) {
    // (One text that is chosen again and again says little of the others.)
    constexpr size_t kMostTimes = 5, kLeast = 3;
    struct Uses {
        std::map<size_t, size_t> times; // by the form
        // Nearly all of them are of one form.
        std::optional<size_t> usual(size_t &most, size_t &all) const {
            std::optional<size_t> best;
            most = all = 0;
            for (const auto &[form, count] : times) {
                all += count;
                if (count > most) {
                    most = count;
                    best = form;
                }
            }
            return most >= kLeast && 5 * most >= 4 * all ? best : std::nullopt;
        }
    };
    std::vector<Uses> words(notation.groups().size());
    Uses numbers, ends;
    std::vector<std::vector<Notation>> only(notation.groups().size());
    for (size_t g = 0; g < only.size(); ++g) {
        for (size_t f = 0; f < notation.groups()[g].forms.size(); ++f) {
            only[g].push_back(Notation::preferring(notation.groups()[g], f));
        }
    }
    OwnNotation with, without;
    with.setLongVowel(LongVowel::Written);
    without.setLongVowel(LongVowel::Omitted);
    for (const auto &one : written) {
        const size_t times = std::clamp<size_t>(one.times, 1, kMostTimes);
        const std::u32string text = toU32(one.text), reading = katakanaToHiragana(toU32(one.reading));
        // サーバー, or サーバ.
        const bool mayEnd = with.apply(text) != text, mayNot = without.apply(text) != text;
        if (mayEnd != mayNot) {
            ends.times[mayEnd ? 1 : 0] += times;
        }
        for (size_t at = 0; at < text.size();) {
            const auto number = countedNumberAt(text, at);
            if (!number) {
                ++at;
                continue;
            }
            const auto counted = std::u32string_view(text).substr(at, number->length);
            // (一人 is no number that could be written 1人.)
            if (isReadAs(reading, counted, *number, false) &&
                (number->arabic || inStyle(counted, *number, NumberStyle::Arabic) != counted)) {
                numbers.times[number->arabic ? 0 : 1] += times;
            }
            at += number->length;
        }
        std::vector<AlignedWord> parts;
        bool aligned = false;
        for (size_t g = 0; g < only.size(); ++g) {
            const auto &group = notation.groups()[g];
            if (one.reading.find(group.reading) == std::string::npos ||
                std::none_of(group.forms.begin(), group.forms.end(), [&](const auto &form) {
                    return one.text.find(form.stem) != std::string::npos;
                })) {
                continue;
            }
            if (!std::exchange(aligned, true)) {
                parts = alignWords(text, reading, data);
            }
            for (const auto &part : parts) {
                if (!part.known || part.user) {
                    continue;
                }
                const std::u32string_view whole = text;
                const std::string word = toU8(whole.substr(part.textBegin, part.textEnd - part.textBegin));
                const std::string read = toU8(std::u32string_view(reading).substr(part.begin, part.end - part.begin));
                std::optional<size_t> form;
                size_t others = 0;
                for (size_t f = 0; f < only[g].size(); ++f) {
                    if (only[g][f].applyToWord(word, read, part.lid, part.rid, whole.substr(0, part.textBegin),
                                               whole.substr(part.textEnd), data) != word) {
                        ++others;
                    } else if (!form) {
                        form = f;
                    }
                }
                if (form && others > 0) {
                    words[g].times[*form] += times;
                }
            }
        }
    }
    std::vector<StyleChange> out;
    size_t most = 0, all = 0;
    auto add = [&](StyleChange change) {
        change.why = std::to_string(all) + " 回のうち " + std::to_string(most) + " 回";
        out.push_back(std::move(change));
    };
    if (const auto style = numbers.usual(most, all)) {
        if (auto change = settingChange("NumberStyle", *style == 0 ? "arabic" : "kanji", setting)) {
            add(std::move(*change));
        }
    }
    if (const auto end = ends.usual(most, all)) {
        if (const LongVowel wanted = *end == 0 ? LongVowel::Written : LongVowel::Omitted;
            own.longVowel() != wanted) {
            add(longVowelChange(own, wanted));
        }
    }
    for (size_t g = 0; g < words.size(); ++g) {
        if (const auto form = words[g].usual(most, all); form && notation.groups()[g].preferred != form) {
            add(wordChange(notation, g, form));
        }
    }
    return out;
}

StyleResult withStyleChanges(const std::vector<StyleChange> &changes, Notation notation,
                             OwnNotation own) {
    StyleResult result;
    for (const auto &change : changes) {
        if (change.group) {
            const std::string names = notation.settingWith(*change.group, change.form);
            notation.prefer(names);
            result.settings["Notation"] = names;
        } else if (change.longVowel) {
            own.setLongVowel(*change.longVowel);
            result.own = own;
        } else if (!change.setting.empty()) {
            result.settings[change.setting] = change.value;
        }
    }
    return result;
}

} // namespace aster
