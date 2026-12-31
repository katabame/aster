#include "honorific.h"

#include "conjugation.h"
#include "honorificdata.h"
#include "lattice.h"
#include "sentences.h"
#include "utf8.h"

#include <algorithm>
#include <iterator>
#include <map>
#include <optional>
#include <utility>

namespace aster {

namespace {

using Kind = Honorific::Kind;

// Another verb for one: ご覧になる.
struct Other {
    std::u32string base; // as in a dictionary
    char type = 0;       // kVerbTypes
    bool polite = false; // said with ます only
    bool passive = false; // 読まれる: with ている it is what was done to something
};

struct Verb {
    std::u32string base, reading;
    char type = 0;
    std::vector<Other> respectful, humble;
    std::u32string asked; // what ください follows: お書き (empty: nothing)
};

struct Noun {
    std::u32string prefix; // ご, お or nothing
    bool humble = false;   // ご連絡する
    bool asked = false;    // ご連絡ください
};

std::vector<std::u32string> split(std::u32string_view text, char32_t by) {
    std::vector<std::u32string> parts(1);
    for (const char32_t c : text) {
        if (c == by) {
            parts.emplace_back();
        } else {
            parts.back() += c;
        }
    }
    return parts;
}

// The lines of a table, in fields.
std::vector<std::vector<std::u32string>> linesOf(std::string_view table) {
    std::vector<std::vector<std::u32string>> lines;
    for (const auto &line : split(toU32(std::string(table)), U'\n')) {
        if (!line.empty()) {
            lines.push_back(split(line, U' '));
        }
    }
    return lines;
}

// The part of a verb that never changes.
std::u32string stemOf(const std::u32string &base, char type) {
    return base.substr(0, base.size() - verbEnding(type, VerbForm::Base)->size());
}

std::optional<std::u32string> inForm(const Other &verb, VerbForm form) {
    const auto ending = verbEnding(verb.type, form);
    return ending ? std::optional(stemOf(verb.base, verb.type) + std::u32string(*ending)) : std::nullopt;
}

// The part of お書きになる that ください follows.
std::u32string askedOf(const Verb &verb) {
    if (verb.base == U"食べる" || verb.base == U"飲む") {
        return U"お召し上がり";
    }
    if (verb.reading == U"いく" || verb.reading == U"ゆく" || verb.reading == U"しぬ" ||
        verb.reading == U"なくなる") {
        return {};
    }
    constexpr std::u32string_view kBecomes = U"になる";
    for (const Other &other : verb.respectful) {
        if (other.base.ends_with(kBecomes) && other.base != U"おいでになる" && other.base != U"お出になる") {
            return other.base.substr(0, other.base.size() - kBecomes.size());
        }
    }
    return {};
}

const std::vector<Verb> &verbs() {
    static const std::vector<Verb> all = [] {
        std::vector<Verb> out;
        for (const auto &line : linesOf(kHonorificVerbs)) {
            Verb verb{line[0], line[1], static_cast<char>(line[2][0]), {}, {}, {}};
            const std::u32string stem = stemOf(verb.base, verb.type);
            const std::u32string continuative = stem + std::u32string(*verbEnding(verb.type, VerbForm::Continuative));
            const Other passive{stem + std::u32string(*verbEnding(verb.type, VerbForm::Passive)) + U"る", '1',
                                false, true};
            for (const bool humble : {false, true}) {
                auto &others = humble ? verb.humble : verb.respectful;
                for (const auto &part : split(line[humble ? 4 : 3], U'|')) {
                    if (part == U"+" && humble) {
                        others.push_back({U"お" + continuative + U"いたす", 's', true});
                        others.push_back({U"お" + continuative + U"する", 'S'});
                    } else if (part == U"+") {
                        others.push_back({U"お" + continuative + U"になる", 'r'});
                        others.push_back(passive);
                    } else if (part == U"=") {
                        others.push_back({U"お" + continuative + U"になる", 'r'});
                    } else if (part == U"れ") {
                        others.push_back(passive);
                    } else if (part == U"~") {
                        others.push_back({stem + std::u32string(*verbEnding(verb.type, VerbForm::Causative)) +
                                              U"ていただく", 'k'});
                    } else if (part != U"-") {
                        const size_t colon = part.find(U':');
                        const bool polite = part[colon - 1] == U'!';
                        const std::u32string base = part.substr(0, colon - (polite ? 1 : 0));
                        const bool isPassive = !humble && base == passive.base;
                        others.push_back({base, static_cast<char>(part[colon + 1]), polite, isPassive});
                        // 拝見いたします is said more than 拝見します.
                        if (humble && base.ends_with(U"する")) {
                            others.insert(others.end() - 1, {base.substr(0, base.size() - 2) + U"いたす", 's', true});
                        }
                    }
                }
            }
            verb.asked = askedOf(verb);
            out.push_back(std::move(verb));
        }
        return out;
    }();
    return all;
}

const std::map<std::u32string, Noun> &nouns() {
    static const std::map<std::u32string, Noun> all = [] {
        std::map<std::u32string, Noun> out;
        for (const auto &line : linesOf(kHonorificNouns)) {
            out[line[0]] = {line[1] == U"-" ? U"" : line[1], line[2].find(U'h') != std::u32string::npos,
                            line[2].find(U'y') != std::u32string::npos};
        }
        return out;
    }();
    return all;
}

// What takes the place of text[begin, end).
struct Change {
    size_t begin = 0;
    size_t end = 0;
    std::u32string text;
};

// What can be said at the end of a sentence, the most usual first.
struct Changes {
    std::vector<Change> respectful, humble, formal;
    bool empty() const { return respectful.empty() && humble.empty() && formal.empty(); }
};

// Reads the end of one sentence.
class Predicate {
public:
    Predicate(const std::vector<SentenceWord> &words, std::u32string_view text, size_t end)
        : w_(words), text_(text), end_(end) {}

    Changes changes();

private:
    bool has(size_t i) const { return i < w_.size(); }
    bool is(size_t i, std::u32string_view text) const { return has(i) && w_[i].text == text; }
    bool kind(size_t i, std::string_view kind) const { return has(i) && w_[i].pos.kind == kind; }
    bool beginsWith(size_t i, std::u32string_view text) const {
        return has(i) && w_[i].text.starts_with(text);
    }
    // The text from a word on.
    std::u32string from(size_t i) const {
        return std::u32string(text_.substr(has(i) ? w_[i].begin : end_, end_ - (has(i) ? w_[i].begin : end_)));
    }
    bool isMasu(size_t i) const { // ます, まし(た), ませ(ん), ましょ(う)
        return kind(i, "助動詞") && w_[i].text.starts_with(U"ま") && w_[i].pos.type == "特殊・マス";
    }
    std::optional<size_t> findVerb() const;
    std::optional<VerbForm> formOf(size_t i) const;
    const Verb *verbAt(size_t i, VerbForm form) const;
    void afterVerb(size_t i, VerbForm form, const Verb &verb);
    void withTe(const Verb *verb, const std::u32string &te, size_t aux);
    void withNoun(size_t i, VerbForm form);
    bool special(size_t i, VerbForm form);
    void canDo(size_t i, VerbForm form);
    void withoutVerb();

    // `said` from first_ on, and then what is there from the word `next` on.
    void add(std::vector<Change> &to, const std::u32string &said, size_t next) {
        Change change{w_[first_].begin, end_, said + from(next)};
        if (change.text != text_.substr(change.begin, change.end - change.begin) &&
            std::none_of(to.begin(), to.end(), [&](const Change &there) { return there.text == change.text; })) {
            to.push_back(std::move(change));
        }
    }

    const std::vector<SentenceWord> &w_;
    std::u32string_view text_;
    size_t end_;
    size_t first_ = 0; // the word that what is changed begins with
    Changes out_;
};

// The verb that the sentence ends with, whatever goes with it behind. nullopt: something else
// does, or it is in the passive and the like.
std::optional<size_t> Predicate::findVerb() const {
    for (size_t i = w_.size(); i-- > 0;) {
        const Pos &pos = w_[i].pos;
        if (pos.kind == "動詞" && pos.sub == "自立") {
            return i;
        }
        const bool goesOn =
            pos.kind == "助動詞" || (pos.kind == "動詞" && pos.sub == "非自立") ||
            (pos.kind == "助詞" && (pos.sub == "終助詞" || pos.sub == "接続助詞" ||
                                    pos.sub == "副助詞／並立助詞／終助詞")) ||
            (pos.kind == "名詞" && pos.sub == "非自立" && (w_[i].text == U"の" || w_[i].text == U"ん")) ||
            (pos.kind == "形容詞" && pos.sub == "非自立" && w_[i].text.starts_with(U"な"));
        if (!goesOn) {
            return std::nullopt;
        }
    }
    return std::nullopt;
}

// The form that the verb is in, by what follows it.
std::optional<VerbForm> Predicate::formOf(size_t i) const {
    const std::string &form = w_[i].pos.form;
    const std::u32string next = has(i + 1) ? w_[i + 1].text : U"";
    auto begins = [&](std::initializer_list<const char32_t *> all) {
        return std::any_of(all.begin(), all.end(),
                           [&](const char32_t *one) { return next.starts_with(one); });
    };
    if (form == "基本形") {
        return begins({U"べ"}) ? std::nullopt : std::optional(VerbForm::Base);
    }
    if (form == "仮定形" && next == U"ば") {
        return VerbForm::Conditional;
    }
    if (form == "未然ウ接続" && next == U"う") {
        return VerbForm::Volitional;
    }
    // (見 is either of these.)
    const bool either = w_[i].pos.type == "一段" && (form == "未然形" || form == "連用形");
    if ((form == "未然形" || either) && begins({U"ない", U"なかっ", U"なく", U"なけれ"})) {
        return VerbForm::Negative;
    }
    if ((form == "連用形" || either) && (isMasu(i + 1) || begins({U"たい", U"たく", U"たかっ", U"たけれ"}))) {
        return VerbForm::Continuative;
    }
    if ((form == "連用タ接続" || form == "連用形" || either) && begins({U"た", U"て", U"だ", U"で"})) {
        return VerbForm::Past;
    }
    return std::nullopt;
}

const Verb *Predicate::verbAt(size_t i, VerbForm form) const {
    const SentenceWord &word = w_[i];
    // 行った is of 行く and of 行う, いった of 行く and of 言う, 通った of 通う and of 通る: what is
    // before it tells.
    if (word.text == U"行っ" || word.text == U"いっ" || word.text == U"通っ") {
        const std::u32string before = i > 0 ? w_[i - 1].text : U"";
        const bool comes = is(i + 1, U"て") && kind(i + 2, "動詞") && w_[i + 2].pos.type.starts_with("カ変");
        const bool goes = before == U"に" || before == U"へ" || before == U"て" || comes;
        const std::u32string_view base = word.text == U"通っ" ? (before == U"を" ? U"通る"
                                                                 : before == U"に" || before == U"へ"
                                                                     ? U"通う"
                                                                     : U"")
                                         : goes                                    ? U"行く"
                                         : word.text == U"行っ" && before == U"を" ? U"行う"
                                         : word.text == U"いっ" && before == U"と" ? U"いう"
                                                                                   : U"";
        const auto &all = verbs();
        const auto found =
            std::find_if(all.begin(), all.end(), [&](const Verb &verb) { return verb.base == base; });
        return found == all.end() ? nullptr : &*found;
    }
    // (う of 行こう is a word of its own.)
    const std::u32string tail = form == VerbForm::Volitional ? U"う" : U"";
    for (const Verb &verb : verbs()) {
        const auto ending = verbEnding(verb.type, form);
        if (!ending || stemOf(verb.base, verb.type) + std::u32string(*ending) != word.text + tail) {
            continue;
        }
        // (来 is read き, こ and く.)
        if (verb.base == U"来る" ||
            stemOf(verb.reading, verb.type) + std::u32string(*ending) == word.reading + tail) {
            return &verb;
        }
    }
    return nullptr;
}

// い of います and so on: いらっしゃる, おる and others in the same form.
std::optional<VerbForm> auxForm(const SentenceWord &aux) {
    const std::string &form = aux.pos.form;
    return form == "基本形"       ? std::optional(VerbForm::Base)
           : form == "連用形"     ? std::optional(VerbForm::Continuative)
           : form == "連用タ接続" ? std::optional(VerbForm::Past)
           : form == "未然形"     ? std::optional(VerbForm::Negative)
                                  : std::nullopt;
}

// て and what follows it. `te`: the verb with て, `aux` the word behind that.
void Predicate::withTe(const Verb *verb, const std::u32string &te, size_t aux) {
    const bool shortened = kind(aux, "助詞") && isMasu(aux + 1); // (待ってます)
    if (!kind(aux, "動詞") && !shortened) {
        return;
    }
    const SentenceWord &word = w_[aux];
    const bool polite = isMasu(aux + 1), past = beginsWith(aux + 1, U"た") || beginsWith(aux + 1, U"て");
    const auto form = shortened || (polite && word.pos.type == "一段") ? std::optional(VerbForm::Continuative)
                      : past                                          ? std::optional(VerbForm::Past)
                                                                      : auxForm(word);
    // Humble of what one does already: ご連絡しています.
    const bool humbled = verb && verb->respectful.empty();
    auto with = [&](std::vector<Change> &to, const Other &other, VerbForm in) {
        if (const auto said = inForm(other, in)) {
            add(to, te + *said, aux + 1);
        }
    };
    // In its place: ご覧になって, お待ちして.
    auto instead = [&](std::vector<Change> &to, const std::vector<Other> &others,
                       const std::u32string &behind, bool ofIru) {
        for (const Other &other : others) {
            const auto said = inForm(other, VerbForm::Past);
            if (said && !(other.passive && ofIru) && !(other.polite && !(ofIru && polite))) {
                add(to, *said + U"て" + behind, aux + 1);
            }
        }
    };
    const bool iru = word.text == U"い" || word.text == U"いる" || word.text == U"て" || word.text == U"てる" ||
                     word.text == U"で" || word.text == U"でる";
    if (word.text.starts_with(U"ください") || word.text.starts_with(U"下さい")) {
        if (verb && !verb->asked.empty()) {
            add(out_.respectful, verb->asked + U"ください", aux + 1);
        }
        if (verb && !verb->respectful.empty() && verb->respectful.front().type == 'l') {
            add(out_.respectful, *inForm(verb->respectful.front(), VerbForm::Past) + U"てください", aux + 1);
        }
        return;
    }
    if (!form) {
        return;
    }
    if (iru) {
        const std::u32string there = *form == VerbForm::Base ? U"いる" : U"い";
        if (verb) {
            instead(out_.respectful, verb->respectful, there, true);
        }
        if (verb && !humbled) {
            with(out_.respectful, {U"いらっしゃる", 'l'}, *form);
        }
        if (w_.back().text == U"か") { // (何をしていますか: nobody asks that of oneself)
            return;
        }
        if (verb) {
            instead(out_.humble, verb->humble, polite ? U"おり" : there, true);
        }
        if (polite) {
            with(out_.humble, {U"おる", 'r'}, *form);
        }
        return;
    }
    if (!verb) {
        return;
    }
    if (word.text.starts_with(U"くれ")) {
        const Other kudasaru{U"くださる", 'l'};
        if (const auto said = inForm(kudasaru, *form); said && !verb->asked.empty()) {
            add(out_.respectful, verb->asked + *said, aux + 1);
        }
        with(out_.respectful, kudasaru, *form);
        return;
    }
    if (word.reading.starts_with(U"もら")) {
        const Other itadaku = word.pos.type == "一段" ? Other{U"いただける", '1'} // (もらえますか)
                                                      : Other{U"いただく", 'k'};
        if (const auto said = inForm(itadaku, *form); said && !verb->asked.empty()) {
            add(out_.humble, verb->asked + *said, aux + 1);
        }
        with(out_.humble, itadaku, *form);
        return;
    }
    const bool comes = word.pos.type.starts_with("カ変"), goes = word.reading.starts_with(U"い") || word.reading.starts_with(U"ゆ");
    if (comes || (goes && word.pos.type.starts_with("五段・カ行"))) {
        if (verb->base == U"持つ") { // 持って行きます
            for (const Other &other : verb->humble) {
                if (const auto said = inForm(other, *form); said && (!other.polite || polite)) {
                    add(out_.humble, *said, aux + 1);
                }
            }
        }
        if (polite) {
            with(out_.humble, {U"参る", 'r'}, *form);
        }
        return;
    }
    if (word.reading.starts_with(U"お") || word.reading.starts_with(U"しま") || word.reading.starts_with(U"み")) {
        instead(out_.respectful, verb->respectful, word.text, false); // ておく, てしまう, てみる
        instead(out_.humble, verb->humble, word.text, false);
    }
}

void Predicate::afterVerb(size_t i, VerbForm form, const Verb &verb) {
    if (form == VerbForm::Past) {
        const std::u32string next = has(i + 1) ? w_[i + 1].text : U"";
        const bool voiced = isVoiced(verb.type);
        // て, or it is in the word behind: 待ってる, 待ってます.
        if (next == U"て" || next == U"で" || next == U"てる" || next == U"でる") {
            const bool shortened = w_[i + 1].pos.kind == "動詞" || isMasu(i + 2);
            std::u32string te = w_[i].text + (voiced ? U"で" : U"て");
            if (first_ < i) {
                te.insert(0, w_[first_].text);
            }
            withTe(&verb, te, shortened ? i + 1 : i + 2);
            return;
        }
        if (next != U"た" && next != U"だ") { // (たら, たり)
            return;
        }
        for (const bool humble : {false, true}) {
            for (const Other &other : humble ? verb.humble : verb.respectful) {
                if (const auto said = inForm(other, form); said && !other.polite) {
                    add(humble ? out_.humble : out_.respectful, *said + U"た", i + 2);
                }
            }
        }
        return;
    }
    const bool polite = isMasu(i + 1);
    const bool proposes = form == VerbForm::Volitional ||
                          (polite && w_[i + 1].text.starts_with(U"ましょ")); // (行きましょう)
    const size_t next = form == VerbForm::Volitional ? i + 2 : i + 1;
    const bool asked = form == VerbForm::Negative && // 見ないでください
                       std::any_of(w_.begin() + static_cast<std::ptrdiff_t>(i), w_.end(), [](const SentenceWord &word) {
                           return word.text.starts_with(U"ください") || word.text.starts_with(U"下さい");
                       });
    // (見ましたか: nobody asks that of oneself.)
    const bool of = !(polite && beginsWith(i + 1, U"まし") && is(i + 2, U"た") && w_.back().text == U"か");
    for (const bool humble : {false, true}) {
        for (const Other &other : humble ? verb.humble : verb.respectful) {
            auto said = inForm(other, form);
            if (said && other.type == 'l' && form == VerbForm::Continuative && !polite) {
                said->back() = U'り'; // (いらっしゃりたい; いらっしゃい only before ます)
            }
            if (said && (!other.polite || polite) && (humble || !proposes) && (of || !humble) &&
                !(asked && (humble || other.passive)) &&
                !(other.passive && form == VerbForm::Continuative && !polite) && // (書かれたい)
                !(other.base == U"存じる" && w_.back().text == U"か")) {
                add(humble ? out_.humble : out_.respectful, *said, next);
            }
        }
    }
}

// する, with a noun before it (or を and the like).
void Predicate::withNoun(size_t i, VerbForm form) {
    const Verb &suru = *std::find_if(verbs().begin(), verbs().end(),
                                     [](const Verb &verb) { return verb.base == U"する"; });
    const bool noun = i > 0 && (kind(i - 1, "名詞") || kind(i - 1, "動詞"));
    if (!noun) {
        if (is(i - 1, U"が")) { // (匂いがする: nobody does)
            return;
        }
        afterVerb(i, form, suru);
        return;
    }
    const std::u32string &name = w_[i - 1].text;
    const bool prefixed = (i > 1 && kind(i - 2, "接頭詞") && (is(i - 2, U"お") || is(i - 2, U"ご") || is(i - 2, U"御"))) ||
                          (name.size() > 1 && (name.front() == U'お' || name.front() == U'ご' || name.front() == U'御'));
    const auto found = nouns().find(name);
    const bool known = found != nouns().end() && !prefixed;
    if (kind(i - 1, "動詞") && !prefixed) {
        return;
    }
    Verb verb;
    verb.base = name + U"する";
    verb.type = 'S';
    if (known) {
        const std::u32string honored = found->second.prefix + name;
        verb.respectful = {{name + U"なさる", 'l'}, {name + U"される", '1', false, true}};
        if (found->second.humble) {
            verb.humble = {{honored + U"いたす", 's', true}, {honored + U"する", 'S'}};
        }
        verb.asked = found->second.asked ? honored : U"";
    }
    if (name == U"了解" || name == U"了承") {
        verb.humble.push_back({U"承知いたす", 's', true});
    }
    verb.humble.push_back({name + U"いたす", 's', true}); // (of any: 到着いたします, お願いいたします)
    first_ = i - 1;
    afterVerb(i, form, verb);
}

// Verbs of which others are said only in some forms.
bool Predicate::special(size_t i, VerbForm form) {
    const std::u32string &reading = w_[i].reading;
    const bool asks = !w_.empty() && w_.back().text == U"か";
    // What follows ませ: ん, then maybe でし and た.
    const bool none = form == VerbForm::Continuative && is(i + 1, U"ませ") && is(i + 2, U"ん");
    if (w_[i].text.starts_with(U"知") && w_[i].pos.type.starts_with("五段")) { // 知る
        if (form == VerbForm::Past && (is(i + 1, U"て") || is(i + 1, U"てる"))) {
            const bool shortened = w_[i + 1].pos.kind == "動詞";
            const size_t aux = shortened ? i + 1 : i + 2;
            const bool iru = shortened || is(aux, U"い") || is(aux, U"いる");
            const bool now = is(aux + 1, U"ます");
            if (iru && isMasu(aux + 1) && (now || is(aux + 1, U"まし"))) {
                add(out_.respectful, now ? U"ご存じです" : U"ご存じでし", aux + 2);
                if (!asks) {
                    add(out_.humble, now ? U"存じております" : U"存じておりまし", aux + 2);
                }
            } else if (iru && (is(aux, U"いる") || is(aux, U"てる")) && !has(aux + 1)) {
                add(out_.respectful, U"ご存じだ", aux + 1);
            }
        } else if (none && !is(i + 3, U"でし")) {
            add(out_.respectful, U"ご存じありません", i + 3);
            if (!asks) {
                add(out_.humble, U"存じません", i + 3);
            }
        } else if (form == VerbForm::Negative && is(i + 1, U"ない")) {
            add(out_.respectful, U"ご存じない", i + 2);
        }
        return true;
    }
    if (reading == U"わかり") {
        if (form == VerbForm::Continuative && is(i + 1, U"まし") && is(i + 2, U"た") && !asks) {
            if (is(i - 1, U"が")) { // (内容がわかりました: 内容を承知いたしました)
                first_ = i - 1;
                add(out_.humble, U"を承知いたしました", i + 3);
                first_ = i;
                return false;
            }
            add(out_.humble, U"承知いたしました", i + 3);
            add(out_.humble, U"かしこまりました", i + 3);
        } else if (none && !asks && !is(i + 3, U"でし")) {
            add(out_.humble, w_[i].text.substr(0, w_[i].text.size() - 1) + U"りかねます", i + 3);
        }
        return false;
    }
    const bool of = is(i - 1, U"が") || is(i - 1, U"も"); // something
    if (reading.starts_with(U"でき") && of && !is(i - 2, U"こと")) {
        return true; // (島ができる: nobody can that)
    }
    if (w_[i].text.starts_with(U"出") && reading.size() < 3 && reading.starts_with(U"で") && of) {
        return true; // (結果が出る)
    }
    if (reading.starts_with(U"でき") && !of) {
        const bool what = i > 0 && kind(i - 1, "名詞"); // 対応できます
        if (none && !asks && !is(i + 3, U"でし")) {
            add(out_.humble, w_[i].text + U"かねます", i + 3);
            add(out_.humble, U"いたしかねます", i + 3);
        } else if (const auto noun = what ? nouns().find(w_[i - 1].text) : nouns().end();
                   noun != nouns().end() && noun->second.asked && asks && isMasu(i + 1) &&
                   !(i > 1 && kind(i - 2, "接頭詞"))) {
            first_ = i - 1; // ご対応いただけますか
            add(out_.humble, noun->second.prefix + w_[i - 1].text + U"いただけ", i + 1);
        }
        return what;
    }
    if (reading == U"あり" && w_[i].text != U"在り" && isMasu(i + 1)) { // ある
        add(out_.formal, U"ござい", i + 1);
        return true;
    }
    return false;
}

// 山田です, いいですか, ないです.
void Predicate::withoutVerb() {
    size_t last = w_.size();
    while (last > 0 && kind(last - 1, "助詞") && w_[last - 1].pos.sub != "接続助詞") {
        --last;
    }
    const bool asks = last < w_.size() && w_.back().text == U"か";
    if (last > 0 && is(last - 1, U"ありがとう")) {
        first_ = last - 1;
        add(out_.formal, U"ありがとうございます", last);
        return;
    }
    if (last < 2 || !kind(last - 1, "助動詞")) {
        return;
    }
    const size_t copula = last - 1;
    const SentenceWord &before = w_[copula - 1];
    first_ = copula - 1;
    if (is(copula, U"です") && (before.pos.kind == "形容詞" || before.text == U"ない")) {
        if ((before.text == U"いい" || before.text == U"良い" || before.text == U"よい") && asks) {
            add(out_.formal, U"よろしいでしょう", copula + 1);
        } else if (before.text == U"ない" && (copula == 1 || kind(copula - 2, "助詞")) && !asks) {
            add(out_.formal, U"ございません", copula + 1);
        }
        return;
    }
    if (is(copula, U"です") && before.text == U"どう") {
        add(out_.formal, asks ? U"いかがでしょう" : U"いかがです", copula + 1);
        return;
    }
    const std::string &sub = before.pos.sub;
    const bool noun = before.pos.kind == "名詞" && before.known &&
                      (sub == "一般" || sub == "固有名詞" || sub == "サ変接続" || sub == "代名詞" ||
                       sub == "数" || sub == "接尾" || sub == "副詞可能") &&
                      !(before.pos.detail == "助動詞語幹" || before.pos.detail == "形容動詞語幹" ||
                        before.pos.detail == "特殊");
    if (noun && is(copula, U"です")) {
        first_ = copula;
        add(out_.formal, asks ? U"でしょう" : U"でございます", copula + 1);
    }
}

Changes Predicate::changes() {
    const auto i = findVerb();
    if (!i) {
        withoutVerb();
        return std::move(out_);
    }
    first_ = *i;
    const auto form = formOf(*i);
    if (!form || special(*i, *form)) {
        return std::move(out_);
    }
    if (w_[*i].pos.type.starts_with("サ変・スル")) {
        withNoun(*i, *form);
        return std::move(out_);
    }
    // The second part of another verb (書き直す), or of a noun (手渡す), is no verb of its own.
    if (*i > 0) {
        const SentenceWord &before = w_[*i - 1];
        const bool when = before.pos.detail == "副詞可能" || before.pos.sub == "副詞可能" ||
                          before.pos.detail == "助数詞" || before.pos.sub == "数";
        if ((before.pos.kind == "動詞" && before.pos.form == "連用形") || before.pos.kind == "接頭詞" ||
            (before.pos.kind == "名詞" && !when && before.text.size() < 2)) {
            return std::move(out_);
        }
    }
    if (const Verb *verb = verbAt(*i, *form)) {
        afterVerb(*i, *form, *verb);
    } else {
        canDo(*i, *form);
    }
    return std::move(out_);
}

// 書けます, 会えない: of a verb of the table (one in られる may as well be in the passive).
void Predicate::canDo(size_t i, VerbForm form) {
    if (w_[i].pos.type != "一段" || form == VerbForm::Volitional || form == VerbForm::Conditional) {
        return;
    }
    // (分かれる, 立てる, 売れる are others: they divide, set up, sell well.)
    constexpr std::u32string_view kOthers[] = {U"分かる", U"わかる", U"立つ", U"着く", U"取る",
                                               U"切る",   U"売る",   U"困る", U"驚く"};
    const std::u32string ru = form == VerbForm::Base ? U"る" : U"";
    for (const Verb &verb : verbs()) {
        if (std::find(std::begin(kOthers), std::end(kOthers), verb.base) != std::end(kOthers)) {
            continue;
        }
        const auto can = verbEnding(verb.type, VerbForm::Potential);
        if (verb.type == '1' || verb.type == 'S' || verb.type == 'C' || !can ||
            stemOf(verb.base, verb.type) + std::u32string(*can) + ru != w_[i].text) {
            continue;
        }
        for (const bool humble : {false, true}) {
            for (const Other &other : humble ? verb.humble : verb.respectful) {
                const auto said = other.passive || other.polite ? std::nullopt
                                                                : inForm(other, VerbForm::Potential);
                if (said) {
                    add(humble ? out_.humble : out_.respectful, *said + ru, i + 1);
                }
            }
        }
        return;
    }
}

// Words that are said otherwise wherever they are.
std::vector<Change> wordChanges(std::u32string_view text, const std::vector<ReadWord> &found, bool humble) {
    static const auto all = linesOf(kFormalWords);
    std::vector<Change> out;
    for (size_t i = 0; i < found.size(); ++i) {
        const ReadWord &word = found[i];
        const std::u32string_view written = text.substr(word.begin, word.end - word.begin);
        const std::u32string_view after = text.substr(word.end);
        if (written == U"ちょっと" && (after.starts_with(U"待") || after.starts_with(U"お待"))) {
            out.push_back({word.begin, word.end, U"少々"});
            continue;
        }
        if (written == U"今日" && (after.starts_with(U"では") || after.starts_with(U"におい") ||
                                   after.starts_with(U"的"))) { // (nowadays)
            continue;
        }
        if (written == U"ごめんなさい") {
            out.push_back({word.begin, word.end, U"申し訳ございません"});
            continue;
        }
        for (const auto &line : all) {
            if (written == line[0] && word.reading == line[1] && !(humble && line[0] == U"誰")) {
                out.push_back({word.begin, word.end, line[2]});
            }
        }
    }
    return out;
}

std::u32string changed(std::u32string_view text, std::vector<Change> changes) {
    std::sort(changes.begin(), changes.end(),
              [](const Change &a, const Change &b) { return a.begin < b.begin; });
    std::u32string out;
    size_t at = 0;
    for (const Change &change : changes) {
        if (change.begin < at) { // (one is within the other)
            continue;
        }
        out += text.substr(at, change.begin - at);
        out += change.text;
        at = change.end;
    }
    return out + std::u32string(text.substr(at));
}

} // namespace

const char *kindName(Honorific::Kind kind) {
    return kind == Kind::Respectful ? "尊敬語（相手のこと）"
           : kind == Kind::Humble   ? "謙譲語（自分のこと）"
                                    : "丁寧語";
}

std::vector<Honorific> honorificsOfWord(std::u32string_view word) {
    std::vector<Honorific> out;
    auto add = [&](const std::u32string &all, Kind kind) {
        for (const auto &one : split(all, U'|')) {
            if (one != U"-" && one != word) {
                out.push_back({one, kind});
            }
        }
    };
    static const auto words = linesOf(kHonorificWords), alone = linesOf(kFormalAlone),
                      formal = linesOf(kFormalWords);
    for (const auto &line : words) {
        if (line[0] == word) {
            add(line[1], Kind::Respectful);
            add(line[2], Kind::Humble);
        }
    }
    for (const auto &line : alone) {
        if (line[0] == word) {
            add(line[1], Kind::Formal);
        }
    }
    for (const auto &line : formal) {
        if (line[0] == word) {
            add(line[2], Kind::Formal);
        }
    }
    return out;
}

std::vector<Honorific> honorifics(std::u32string_view text, const ReadingData &data) {
    std::vector<Honorific> out = honorificsOfWord(text);
    if (out.empty() && !text.empty() && std::u32string_view(U"。！!").find(text.back()) != std::u32string_view::npos) {
        out = honorificsOfWord(text.substr(0, text.size() - 1));
        for (Honorific &one : out) {
            one.text += U'。';
        }
    }
    if (!out.empty() || text.empty() || !data.dictionary || !data.connection ||
        !data.connection->loaded()) {
        return out;
    }
    const auto found = findWords(text, data);
    if (!found) {
        return out;
    }
    constexpr size_t kWords = 12; // of a sentence, from its end
    std::vector<Changes> ends;
    forEachSentence(text, *found, [&](size_t end, size_t last) {
        auto words = lastWords(*found, last, kWords, text, true, data);
        // 知らせる is a verb of its own, not 知る and せる. (行けません is a word of the dictionary.)
        for (size_t i = 0; i < words.size(); ++i) {
            if (words[i].text == U"行けません") {
                const SentenceWord all = words[i];
                words[i].text = U"行け";
                words[i].reading = U"いけ";
                words.insert(words.begin() + static_cast<std::ptrdiff_t>(i) + 1,
                             {{U"ませ", U"ませ", {"助動詞", "", "", "特殊・マス", "未然形"}, true, all.begin + 2},
                              {U"ん", U"ん", {"助動詞", "", "", "不変化型", "基本形"}, true, all.begin + 4}});
            }
        }
        for (size_t i = 0; i + 1 < words.size(); ++i) {
            if (words[i].text == U"知ら" && words[i + 1].text.starts_with(U"せ") &&
                words[i + 1].pos.sub == "接尾") {
                words[i].text += words[i + 1].text;
                words[i].reading += words[i + 1].reading;
                words[i].pos.type = "一段";
                words[i].pos.form = words[i + 1].pos.form;
                words.erase(words.begin() + static_cast<std::ptrdiff_t>(i) + 1);
            }
        }
        // (Of this sentence only.)
        Changes changes = Predicate(words, text, end).changes();
        if (!changes.empty()) {
            ends.push_back(std::move(changes));
        }
    });
    auto add = [&](std::vector<Change> changes, Kind kind) {
        for (Change &change : wordChanges(text, *found, kind == Kind::Humble)) {
            changes.push_back(std::move(change));
        }
        std::u32string said = changed(text, std::move(changes));
        if (said != text && std::none_of(out.begin(), out.end(), [&](const Honorific &there) {
                return there.text == said;
            })) {
            out.push_back({std::move(said), kind});
        }
    };
    if (ends.size() == 1) {
        for (const Change &change : ends[0].respectful) {
            add({change}, Kind::Respectful);
        }
        for (const Change &change : ends[0].humble) {
            add({change}, Kind::Humble);
        }
        for (const Change &change : ends[0].formal) {
            add({change}, Kind::Formal);
        }
    } else {
        for (const Kind kind : {Kind::Respectful, Kind::Humble}) {
            std::vector<Change> changes;
            bool any = false;
            for (const Changes &end : ends) {
                const auto &of = kind == Kind::Humble ? end.humble : end.respectful;
                any = any || !of.empty();
                if (!of.empty() || !end.formal.empty()) {
                    changes.push_back(of.empty() ? end.formal.front() : of.front());
                }
            }
            if (any) {
                add(std::move(changes), kind);
            }
        }
    }
    if (out.empty()) {
        std::vector<Change> changes;
        for (const Changes &end : ends) {
            if (!end.formal.empty()) {
                changes.push_back(end.formal.front());
            }
        }
        add(std::move(changes), Kind::Formal);
    }
    return out;
}

} // namespace aster
