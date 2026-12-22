#include "restyle.h"

#include "dictionary.h"
#include "lattice.h"
#include "segments.h"
#include "utf8.h"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <functional>
#include <limits>
#include <map>
#include <vector>

namespace aster {

namespace {

// Of the parts of speech in Mozc's id.def.
struct Pos {
    std::string kind;   // 動詞, 助動詞, ...
    std::string sub;    // 自立, 非自立, ...
    std::string detail; // 副詞可能, 助数詞, ...
    std::string type;   // how it inflects (活用型)
    std::string form;   // the form it is in (活用形)
};

Pos posOf(const Connection &connection, int id) {
    Pos pos;
    if (id < 0) {
        return pos;
    }
    const std::string &name = connection.posName(id);
    std::string *fields[] = {&pos.kind, &pos.sub, &pos.detail, nullptr, &pos.type, &pos.form};
    size_t field = 0;
    for (const char c : name) {
        if (c == ',') {
            if (++field >= std::size(fields)) {
                break;
            }
        } else if (fields[field]) {
            *fields[field] += c;
        }
    }
    return pos;
}

struct Word {
    std::u32string text;
    std::u32string reading;
    Pos pos;
    bool known = false;
    size_t begin = 0; // in the whole text
};

enum Form { kBase, kContinuative, kPast, kIrrealis, kVolitional, kForms };
constexpr const char *kFormNames[kForms] = {"基本形", "連用形", "連用タ接続", "未然形",
                                            "未然ウ接続"};

// How the verbs of some types end in each form.
struct Row {
    std::vector<std::string_view> types;
    std::array<std::u32string_view, kForms> endings;
    bool voiced = false;            // its past takes だ (読んだ)
    bool pastIsContinuative = false; // it has no 連用タ接続 of its own (見た)
};

// 達する, 有する, 信ずる, 気にする: verbs of their own. What they are before ます is
// in the dictionary as 未然形 only, or as that of another verb (達す, 信じる).
constexpr const char *kSuruVerb = "サ変";

const std::vector<Row> &rows() {
    // (五段動詞 is any of several rows: the dictionary tells which.)
    static const std::vector<Row> all = {
        {{"五段・カ行イ音便", "五段動詞"}, {U"く", U"き", U"い", U"か", U"こ"}},
        {{"五段・カ行促音便", "五段・カ行促音便ユク"}, {U"く", U"き", U"っ", U"か", U"こ"}},
        {{"五段・ガ行", "五段動詞"}, {U"ぐ", U"ぎ", U"い", U"が", U"ご"}, true},
        {{"五段・サ行", "五段動詞"}, {U"す", U"し", U"し", U"さ", U"そ"}, false, true},
        {{"五段・タ行", "五段動詞"}, {U"つ", U"ち", U"っ", U"た", U"と"}},
        {{"五段・ナ行", "五段動詞"}, {U"ぬ", U"に", U"ん", U"な", U"の"}, true},
        {{"五段・バ行", "五段動詞"}, {U"ぶ", U"び", U"ん", U"ば", U"ぼ"}, true},
        {{"五段・マ行", "五段動詞"}, {U"む", U"み", U"ん", U"ま", U"も"}, true},
        {{"五段・ラ行", "五段・ラ行アル", "五段動詞"}, {U"る", U"り", U"っ", U"ら", U"ろ"}},
        {{"五段・ラ行特殊"}, {U"る", U"い", U"っ", U"ら", U"ろ"}},
        {{"五段・ワ行促音便", "五段動詞"}, {U"う", U"い", U"っ", U"わ", U"お"}},
        {{"五段・ワ行ウ音便"}, {U"う", U"い", U"う", U"わ", U"お"}},
        {{"一段", "一段・クレル"}, {U"る", U"", U"", U"", U"よ"}, false, true},
        {{"カ変・来ル", "カ変・クル"}, {U"くる", U"き", U"き", U"こ", U"こよ"}, false, true},
        {{"サ変・スル"}, {U"する", U"し", U"し", U"し", U"しよ"}, false, true},
        {{kSuruVerb}, {U"する", U"し", U"し", U"し", U"しよ"}, false, true},
        {{kSuruVerb}, {U"ずる", U"じ", U"じ", U"じ", U"じよ"}, false, true},
    };
    return all;
}

bool endsWith(std::u32string_view text, std::u32string_view end) {
    return text.size() >= end.size() && text.substr(text.size() - end.size()) == end;
}

struct Conjugated {
    std::u32string text;
    bool voiced = false;
    int cost = 0; // of the word in this form
};

// Of two verbs, one is written much more than the other.
constexpr int kMuchMore = 1000;

// The cost of a word, if the dictionary has it as such a part of speech.
template <typename Is>
std::optional<int> costOf(const std::u32string &reading, const std::u32string &text,
                          const ReadingData &data, Is is) {
    std::optional<int> cost;
    const std::string wanted = toU8(text);
    for (const auto &entry : data.dictionary->lookup(toU8(reading), 500)) {
        if (entry.word == wanted && (!cost || entry.cost < *cost) &&
            is(posOf(*data.connection, std::atoi(entry.extra.c_str())))) {
            cost = entry.cost;
        }
    }
    return cost;
}

// The same of a verb in this form (of this type, or of any).
std::optional<int> verbCost(const std::u32string &reading, const std::u32string &text,
                            std::string_view form, std::string_view type,
                            const ReadingData &data) {
    return costOf(reading, text, data, [&](const Pos &pos) {
        return pos.kind == "動詞" && pos.sub == "自立" && pos.form == form &&
               (type.empty() || pos.type == type);
    });
}

// Written in hiragana only, a verb of kSuruVerb may be another (こする, かする).
bool isKanaOnly(std::u32string_view text) {
    return std::all_of(text.begin(), text.end(), [](char32_t c) { return c >= 0x3041 && c <= 0x309F; });
}

// A verb in another form, if the dictionary has it so.
std::optional<Conjugated> conjugateAs(const Word &word, Form from, Form to,
                                      const ReadingData &data) {
    std::optional<Conjugated> best;
    int bestBase = 0; // the cost of its dictionary form
    for (const Row &row : rows()) {
        if (std::find(row.types.begin(), row.types.end(), word.pos.type) == row.types.end()) {
            continue;
        }
        auto form = [&row](Form f) { return row.pastIsContinuative && f == kPast ? kContinuative : f; };
        const std::u32string_view before = row.endings[form(from)], after = row.endings[form(to)];
        if (!endsWith(word.reading, before)) {
            continue;
        }
        const std::u32string reading =
            word.reading.substr(0, word.reading.size() - before.size()) + std::u32string(after);
        std::u32string text;
        if (endsWith(word.text, before)) {
            text = word.text.substr(0, word.text.size() - before.size()) + std::u32string(after);
        } else if (row.types.front() == "カ変・来ル") {
            // 来る, 来: only what follows 来 changes.
            constexpr std::u32string_view kKanji[kForms] = {U"る", U"", U"", U"", U"よ"};
            const std::u32string_view kanjiBefore = kKanji[form(from)];
            if (!endsWith(word.text, std::u32string(U"来") + std::u32string(kanjiBefore))) {
                continue;
            }
            text = word.text.substr(0, word.text.size() - kanjiBefore.size()) +
                   std::u32string(kKanji[form(to)]);
        } else {
            continue;
        }
        const bool suru = word.pos.type == kSuruVerb;
        if (text.empty() || reading.empty() || (suru && isKanaOnly(text))) {
            continue;
        }
        const std::string wanted = toU8(text);
        for (const auto &entry : data.dictionary->lookup(toU8(reading), 500)) {
            if (entry.word != wanted) {
                continue;
            }
            const Pos pos = posOf(*data.connection, std::atoi(entry.extra.c_str()));
            if (pos.kind == "動詞" &&
                ((pos.type == word.pos.type && pos.form == kFormNames[form(to)]) ||
                 (suru && form(to) == kContinuative &&
                  (pos.form == kFormNames[kContinuative] ||
                   (pos.type == kSuruVerb && pos.form == kFormNames[kIrrealis]))))) {
                const Conjugated found{text, row.voiced, entry.cost};
                if (word.pos.type != "五段動詞") {
                    return found;
                }
                // わかった is of わかる and of わかつ, よんだ of よむ and of よぶ: only what
                // is written much more, and never less, is taken.
                auto stem = [&](const std::u32string &of) { return of.substr(0, of.size() - after.size()); };
                const int base = verbCost(stem(reading) + std::u32string(row.endings[kBase]),
                                          stem(text) + std::u32string(row.endings[kBase]),
                                          kFormNames[kBase], word.pos.type, data)
                                     .value_or(std::numeric_limits<int>::max() / 2);
                if (!best) {
                    best = found;
                    bestBase = base;
                    break;
                }
                const bool less = found.cost < best->cost;
                const int cost = less ? best->cost - found.cost : found.cost - best->cost;
                const int baseCost = less ? bestBase - base : base - bestBase;
                if (baseCost < 0 || std::max(cost, baseCost) < kMuchMore) {
                    return std::nullopt;
                }
                if (less) {
                    best = found;
                    bestBase = base;
                }
                break;
            }
        }
    }
    return best;
}

// The same, if it is known how the verb inflects: おき(ました) may be 起き or
// 置き. (Before ます the form says less than before what follows a verb in its
// dictionary form: ている is of 居る.)
std::optional<Conjugated> conjugate(const Word &word, Form from, Form to,
                                    const ReadingData &data) {
    if (!word.known || word.pos.kind != "動詞") {
        return std::nullopt;
    }
    auto conjugated = conjugateAs(word, from, to, data);
    if (from == kContinuative && endsWith(word.reading, U"し") && word.reading.size() > 1) {
        // 達し is of 達する and of 達す: the one that is written more (達する, 訳す;
        // 害しよう, 愛そう; but 達しない, and 属さない).
        Word suru = word;
        suru.pos.type = kSuruVerb;
        const auto as = conjugateAs(suru, from, to, data);
        const char32_t before = word.reading[word.reading.size() - 2];
        if (as && (!conjugated || before == U'っ' || before == U'ん' ||
                   (to == kBase && as->cost + kMuchMore <= conjugated->cost) ||
                   (to == kVolitional && as->cost < conjugated->cost))) {
            return as;
        }
    }
    if (!conjugated || from != kContinuative) {
        return conjugated;
    }
    const std::string written = toU8(word.text);
    // (〜てく and 〜でく, short for 〜ていく: written, 〜てきます is of 来る, and
    // できます of できる.)
    const bool shortened = !endsWith(word.reading, U"いき");
    for (const auto &entry : data.dictionary->lookup(toU8(word.reading), 500)) {
        const Pos pos = posOf(*data.connection, std::atoi(entry.extra.c_str()));
        if (entry.word != written || pos.kind != "動詞" || pos.form != word.pos.form ||
            pos.type == word.pos.type || (word.pos.sub == "非自立" && pos.sub != "非自立") ||
            (pos.sub == "接尾") != (word.pos.sub == "接尾") || // (書かす: not of 使用します)
            (shortened && pos.sub == "非自立" && pos.type == "五段・カ行促音便")) {
            continue;
        }
        Word other = word;
        other.pos = pos;
        const auto instead = conjugateAs(other, from, to, data);
        if (instead && instead->text != conjugated->text) {
            return std::nullopt;
        }
    }
    return conjugated;
}

// The words that tell how a sentence ends are not more (書き ませ ん でし た, and
// one before them).
constexpr size_t kLongestEnding = 5;

// How a sentence ends: the words from `first` on, and those in the other style.
struct Ending {
    TextStyle style;
    size_t first = 0;
    std::optional<std::u32string> other; // nullopt: it cannot be written so
};

// `suruVerbs`: whether a verb may be one with し, as far as it was looked up (that
// goes through the whole dictionary).
std::optional<Ending> endingAt(const std::vector<Word> &words, size_t last,
                               std::map<std::u32string, bool> &suruVerbs,
                               const ReadingData &data) {
    using S = TextStyle;
    auto has = [&](size_t back) { return last >= back; };
    auto w = [&](size_t back) -> const Word & { return words[last - back]; };
    auto is = [&](size_t back, std::u32string_view text) {
        return has(back) && w(back).text == text;
    };
    auto kind = [&](size_t back, std::string_view kind) {
        return has(back) && w(back).pos.kind == kind;
    };
    auto aux = [&](size_t back, std::string_view type, std::string_view form) {
        return kind(back, "助動詞") && w(back).pos.type == type && w(back).pos.form == form;
    };
    auto verb = [&](size_t back, Form form) {
        if (!kind(back, "動詞") || !w(back).known) {
            return false;
        }
        const Word &word = w(back);
        // (書いてった: only so.)
        if (word.pos.sub == "非自立" && word.pos.type == "五段・カ行促音便" && word.text.size() == 1 &&
            !(has(back + 1) && (endsWith(w(back + 1).text, U"て") || endsWith(w(back + 1).text, U"で")))) {
            return false;
        }
        if (word.pos.form == kFormNames[form]) {
            return true;
        }
        if ((form == kPast || form == kContinuative) && word.pos.type == kSuruVerb &&
            word.pos.form == kFormNames[kIrrealis]) {
            return true;
        }
        // (見た: 見 is 連用形.)
        return form == kPast && word.pos.form == kFormNames[kContinuative] &&
               std::any_of(rows().begin(), rows().end(), [&](const Row &row) {
                   return row.pastIsContinuative &&
                          std::find(row.types.begin(), row.types.end(), word.pos.type) !=
                              row.types.end();
               });
    };
    // Ends like an adjective's (高い, 書きたい, 書かない, 高かった): です is added.
    // (いい may have been taken for that of いいます.)
    auto adjectival = [&](size_t back) {
        return is(back, U"いい") ||
               (kind(back, "形容詞") && w(back).pos.form == kFormNames[kBase] &&
                endsWith(w(back).text, U"い")) ||
               aux(back, "特殊・タイ", "基本形") || aux(back, "特殊・ナイ", "基本形") ||
               aux(back, "形容詞・イ段", "基本形");
    };
    // 噴出し may be 噴出(ふんしゅつ)し as well as 噴出し(ふきだし): which is
    // not known. (目指し is 目指す: 目指(もくし)する is hardly written.)
    auto mayBeSuru = [&](const Word &word) {
        const std::u32string_view text = word.text;
        if (word.pos.type.rfind("サ変", 0) == 0 || !endsWith(text, U"し") || text.size() < 3) {
            return false;
        }
        auto kanji = [](char32_t c) { return c >= 0x4E00 && c <= 0x9FFF; };
        if (!kanji(text[text.size() - 2]) || !kanji(text[text.size() - 3])) {
            return false;
        }
        if (const auto known = suruVerbs.find(word.text); known != suruVerbs.end()) {
            return known->second;
        }
        bool &may = suruVerbs[word.text];
        const std::u32string before(text.substr(0, text.size() - 1));
        const auto noun = findWords(before, data);
        if (!noun || noun->size() != 1) {
            return may = !noun;
        }
        const auto cost = costOf(noun->front().reading, before, data,
                                 [](const Pos &pos) { return pos.sub == "サ変接続"; });
        const auto verb = verbCost(word.reading, word.text, word.pos.form, "", data);
        return may = cost && (!verb || *cost < *verb + kMuchMore);
    };
    auto ending = [&](S style, size_t back, std::optional<std::u32string> other) {
        return Ending{style, last - back, std::move(other)};
    };
    // The verb w(back), in `from`, in another form and with `tail` after it.
    auto verbAs = [&](size_t back, Form from, Form to,
                      std::u32string_view tail) -> std::optional<std::u32string> {
        if (w(back).pos.type == "五段・ラ行特殊") {
            return std::nullopt; // (ございます, なさいます: not to be made plain)
        }
        if (from == kContinuative && to != kContinuative && mayBeSuru(w(back))) {
            return std::nullopt;
        }
        // ならします may be of 鳴らす (正当化します is not of 正当化す), and ひろう of 拾う.
        const Word &word = w(back);
        if (from == kContinuative && word.text == U"し" && has(back + 1) && !kind(back + 1, "助詞") &&
            w(back + 1).pos.sub != "サ変接続" && w(back + 1).text != U"化" &&
            verbCost(w(back + 1).reading + U"し", w(back + 1).text + U"し", kFormNames[kContinuative], "", data)) {
            return std::nullopt;
        }
        if (from == kVolitional) {
            const auto other =
                verbCost(word.reading + U"う", word.text + U"う", kFormNames[kBase], "", data);
            const auto base = conjugateAs(word, from, kBase, data);
            if (other && (!base || *other < base->cost + kMuchMore)) {
                return std::nullopt;
            }
        }
        const auto conjugated = conjugate(w(back), from, to, data);
        if (!conjugated) {
            return std::nullopt;
        }
        return conjugated->text + std::u32string(tail);
    };
    // What is before ました of a past form that is read in two ways, of two verbs:
    // told by the word before it (を行った: おこなった; て行った: いった), or not at
    // all ("": that is not known). nullopt: it is of one verb.
    auto readTwice = [&](size_t back) -> std::optional<std::u32string_view> {
        const std::u32string_view text = w(back).text;
        if (text != U"行っ" && text != U"通っ" && text != U"覆っ") {
            return std::nullopt;
        }
        const bool object = is(back + 1, U"を") && kind(back + 1, "助詞");
        if (text == U"覆っ") { // おおう, くつがえる
            return object ? U"覆い" : U"";
        }
        // (に after a time, 1990年に, or an adjective, 正式に, says when or how.)
        const bool place =
            is(back + 1, U"へ") ||
            (is(back + 1, U"に") && has(back + 2) &&
             (kind(back + 2, "動詞") ||
              (w(back + 1).pos.sub == "格助詞" && w(back + 2).pos.sub != "副詞可能" &&
               w(back + 2).pos.detail != "副詞可能" && w(back + 2).pos.detail != "助数詞")));
        if (text == U"通っ") { // とおる, かよう
            return object ? U"通り" : place ? U"通い" : U"";
        }
        const bool verb = kind(back + 1, "動詞") || // (消え行った)
                          (has(back + 1) && w(back + 1).pos.sub == "接続助詞" &&
                           (is(back + 1, U"て") || is(back + 1, U"で")));
        return object ? U"行い" : place || verb ? U"行き" : U"";
    };
    // A verb in the negative (ない, なかった; ある has none: ない alone).
    auto negative = [&](size_t back, std::u32string_view tail) -> std::optional<std::u32string> {
        if (w(back).pos.type == "五段・ラ行アル" || w(back).reading == U"あり") {
            return std::u32string(tail);
        }
        return verbAs(back, kContinuative, kIrrealis, tail);
    };
    const bool past = aux(0, "特殊・タ", "基本形");

    // です・ます
    if (is(0, U"た") && aux(1, "特殊・デス", "連用形") && is(2, U"ん") &&
        aux(3, "特殊・マス", "未然形") && verb(4, kContinuative)) { // 書きませんでした
        return ending(S::Polite, 4, negative(4, U"なかった"));
    }
    if (is(0, U"ん") && aux(1, "特殊・マス", "未然形") && verb(2, kContinuative)) { // 書きません
        return ending(S::Polite, 2, negative(2, U"ない"));
    }
    if (is(0, U"た") && aux(1, "特殊・マス", "連用形") && verb(2, kContinuative)) { // 書きました
        auto conjugated = w(2).pos.type == "五段・ラ行特殊" || mayBeSuru(w(2))
                              ? std::nullopt
                              : conjugate(w(2), kContinuative, kPast, data);
        return ending(S::Polite, 2,
                      conjugated ? std::optional(conjugated->text +
                                                 (conjugated->voiced ? U"だ" : U"た"))
                                 : std::nullopt);
    }
    if (is(0, U"う") && aux(1, "特殊・マス", "未然ウ接続") && verb(2, kContinuative)) { // 書きましょう
        return ending(S::Polite, 2, verbAs(2, kContinuative, kVolitional, U"う"));
    }
    if (kind(0, "助動詞") && w(0).pos.type == "特殊・マス" && is(0, U"ましょう") &&
        verb(1, kContinuative)) { // (a word of its own)
        return ending(S::Polite, 1, verbAs(1, kContinuative, kVolitional, U"う"));
    }
    if (aux(0, "特殊・マス", "基本形") && is(0, U"ます") && verb(1, kContinuative)) { // 書きます
        return ending(S::Polite, 1, verbAs(1, kContinuative, kBase, U""));
    }
    if (is(0, U"た") && aux(1, "特殊・デス", "連用形") && is(1, U"でし") && has(2)) { // 本でした
        const bool noun = !adjectival(2) && !kind(2, "動詞") && !kind(2, "助動詞") &&
                          !kind(2, "感動詞"); // (すみませんでした)
        return ending(S::Polite, 1, noun ? std::optional<std::u32string>(U"だった") : std::nullopt);
    }
    if (kind(0, "助動詞") && w(0).pos.type == "特殊・デス" && is(0, U"でしょう") && has(1)) {
        return ending(S::Polite, 0, U"だろう"); // 本でしょう
    }
    if (is(0, U"う") && aux(1, "特殊・デス", "未然形") && is(1, U"でしょ") && has(2)) {
        return ending(S::Polite, 1, U"だろう");
    }
    if (aux(0, "特殊・デス", "基本形") && is(0, U"です") && has(1)) { // 本です, 高いです
        if ((kind(1, "動詞") || kind(1, "助動詞")) && !adjectival(1) && !aux(1, "特殊・タ", "基本形")) {
            return ending(S::Polite, 0, std::nullopt); // (書くです)
        }
        return ending(S::Polite, 0,
                      adjectival(1) || aux(1, "特殊・タ", "基本形") ? U"" : U"だ");
    }

    // だ・である
    if (past && is(0, U"た") && aux(1, "特殊・ナイ", "連用タ接続") && verb(2, kIrrealis)) { // 書かなかった
        return ending(S::Plain, 2, verbAs(2, kIrrealis, kContinuative, U"ませんでした"));
    }
    // (ない after a particle, or an adjective: 本ではない, 時間がない, 高くない.)
    auto none = [&](size_t back) {
        return (kind(back + 1, "助詞") || is(back + 1, U"じゃ") ||
                (kind(back + 1, "形容詞") && w(back + 1).pos.form == "連用テ接続")) &&
               (kind(back, "形容詞") || (kind(back, "助動詞") && w(back).pos.type == "特殊・ナイ"));
    };
    if (past && is(0, U"た") && is(1, U"なかっ") && none(1)) { // 本ではなかった
        return ending(S::Plain, 1, U"ありませんでした");
    }
    if (past && is(0, U"た") && aux(1, "特殊・ダ", "連用タ接続")) { // 本だった
        return ending(S::Plain, 1, U"でした");
    }
    if (past && is(0, U"た") && is(1, U"あっ") && aux(2, "特殊・ダ", "連用形")) { // 本であった
        return ending(S::Plain, 2, U"でした");
    }
    if (past && verb(1, kPast)) { // 書いた, 読んだ
        if (const auto before = readTwice(1)) {
            return ending(S::Plain, 1,
                          before->empty() ? std::nullopt
                                          : std::optional(std::u32string(*before) + U"ました"));
        }
        auto other = verbAs(1, kPast, kContinuative, U"ました");
        const auto of = conjugate(w(1), kPast, kContinuative, data);
        if (of && of->voiced != is(0, U"だ")) {
            other.reset(); // (ついだ: not of つく)
        }
        return ending(S::Plain, 1, std::move(other));
    }
    if (past && is(0, U"た") &&
        ((kind(1, "形容詞") && w(1).pos.form == kFormNames[kPast]) ||
         aux(1, "特殊・タイ", "連用タ接続") || aux(1, "形容詞・イ段", "連用タ接続"))) {
        return ending(S::Plain, 0, U"たです"); // 高かった
    }
    if (aux(0, "特殊・ナイ", "基本形") && verb(1, kIrrealis)) { // 書かない
        return ending(S::Plain, 1, verbAs(1, kIrrealis, kContinuative, U"ません"));
    }
    if (is(0, U"ない") && none(0)) {
        return ending(S::Plain, 0, U"ありません"); // 本ではない, 時間がない
    }
    if (is(0, U"という") && kind(0, "助詞")) { // 〜をプログラマという
        return ending(S::Plain, 0, U"といいます");
    }
    if (is(0, U"う") && verb(1, kVolitional)) { // 書こう
        return ending(S::Plain, 1, verbAs(1, kVolitional, kContinuative, U"ましょう"));
    }
    if (is(0, U"う") && aux(1, "特殊・ダ", "未然形")) { // 本だろう
        return ending(S::Plain, 1, U"でしょう");
    }
    if (is(0, U"う") && is(1, U"あろ") && aux(2, "特殊・ダ", "連用形")) { // 本であろう
        return ending(S::Plain, 2, U"でしょう");
    }
    if (is(0, U"ある") && aux(1, "特殊・ダ", "連用形") && has(2)) { // 本である
        return ending(S::Plain, 1, U"です");
    }
    if (aux(0, "特殊・ダ", "基本形") && is(0, U"だ") && has(1)) { // 本だ
        return ending(S::Plain, 0, U"です");
    }
    if (verb(0, kBase)) { // 書く
        return ending(S::Plain, 0, verbAs(0, kBase, kContinuative, U"ます"));
    }
    if (adjectival(0)) { // 高い
        return ending(S::Plain, 0, w(0).text + U"です");
    }
    return std::nullopt;
}

// The last words of a sentence that ends with found[last]. `apart`: those that are
// several (時間がかかる, とても嬉しい, 変だ: the dictionary has many) as what they
// are made of.
std::vector<Word> lastWords(const std::vector<ReadWord> &found, size_t last,
                            std::u32string_view text, bool apart, const ReadingData &data) {
    const SegmentData parts{data.dictionary, data.connection, nullptr, data.user};
    std::vector<Word> words;
    std::function<void(const ReadWord &)> add = [&](const ReadWord &word) {
        const std::u32string_view written = text.substr(word.begin, word.end - word.begin);
        if (apart && word.known && word.lid != word.rid) {
            const auto of = partsOf(written, word.reading, word.lid, word.rid, parts);
            for (const auto &part : of) {
                add({word.begin + part.textBegin, word.begin + part.textEnd,
                     word.reading.substr(part.begin, part.end - part.begin), part.lid, part.rid,
                     part.known});
            }
            if (!of.empty()) {
                return;
            }
        }
        // (What a word is at its right end counts, for what follows it.)
        words.push_back({std::u32string(written), word.reading, posOf(*data.connection, word.rid),
                         word.known, word.begin});
    };
    for (size_t i = last - std::min(last, kLongestEnding); i <= last; ++i) {
        add(found[i]);
    }
    return words;
}

bool opens(char32_t c) { return std::u32string_view(U"「『（(【［[〈《“‘").find(c) != std::u32string_view::npos; }
bool closes(char32_t c) { return std::u32string_view(U"」』）)】］]〉》”’").find(c) != std::u32string_view::npos; }
bool endsSentence(char32_t c) {
    return std::u32string_view(U"。．！？!?\r\n").find(c) != std::u32string_view::npos;
}

} // namespace

std::optional<Restyled> restyle(std::u32string_view text, const ReadingData &data) {
    if (!data.dictionary || !data.connection || !data.connection->loaded() || text.empty()) {
        return std::nullopt;
    }
    const auto found = findWords(text, data);
    if (!found) {
        return std::nullopt;
    }
    std::vector<int> endingAtChar(text.size() + 1, -1); // the word that ends there
    for (size_t i = 0; i < found->size(); ++i) {
        endingAtChar[(*found)[i].end] = static_cast<int>(i);
    }
    // The ends of the sentences, out of brackets (what is quoted stays).
    struct Place {
        size_t begin; // of the ending
        size_t end;
        Ending ending;
    };
    std::vector<Place> endings;
    std::map<std::u32string, bool> suruVerbs;
    int depth = 0;
    for (size_t i = 0; i <= text.size(); ++i) {
        const char32_t c = i < text.size() ? text[i] : U'\n';
        if (opens(c)) {
            ++depth;
        } else if (closes(c)) {
            depth = std::max(depth - 1, 0);
        } else if (size_t at = i; depth == 0 && endsSentence(c)) {
            // (Spaces before a line break, or the end, are not the sentence's.)
            while ((c == U'\n' || c == U'\r') && at > 0 && (text[at - 1] == U' ' || text[at - 1] == U'　')) {
                --at;
            }
            if (at == 0 || endsSentence(text[at - 1]) || endingAtChar[at] < 0) {
                continue;
            }
            const size_t last = static_cast<size_t>(endingAtChar[at]);
            for (const bool apart : {true, false}) {
                const auto words = lastWords(*found, last, text, apart, data);
                if (auto ending = endingAt(words, words.size() - 1, suruVerbs, data)) {
                    endings.push_back({words[ending->first].begin, at, std::move(*ending)});
                    break;
                }
            }
        }
    }
    if (endings.empty()) {
        return std::nullopt;
    }
    const auto polite = std::count_if(endings.begin(), endings.end(), [](const auto &e) {
        return e.ending.style == TextStyle::Polite;
    });
    const auto plain = static_cast<long>(endings.size()) - polite;
    Restyled out;
    if (polite == 0) {
        out.style = TextStyle::Polite; // all of it in the other
    } else if (plain == 0) {
        out.style = TextStyle::Plain;
    } else {
        out.style = polite >= plain ? TextStyle::Polite : TextStyle::Plain; // as most are
    }
    out.text = text;
    for (auto e = endings.rbegin(); e != endings.rend(); ++e) {
        const auto &[begin, end, ending] = *e;
        if (ending.style == out.style) {
            continue;
        }
        if (!ending.other) {
            ++out.left;
            continue;
        }
        out.text.replace(begin, end - begin, *ending.other);
        ++out.changed;
    }
    return out;
}

} // namespace aster
