#include "rephrase.h"

#include "conjugation.h"
#include "kana.h"
#include "utf8.h"

#include <algorithm>
#include <iterator>
#include <utility>

namespace aster {

namespace {

template <size_t N>
bool startsWithAny(std::u32string_view text, const std::u32string_view (&starts)[N]) {
    return std::any_of(std::begin(starts), std::end(starts),
                       [&](const auto start) { return text.starts_with(start); });
}

bool isHiragana(std::u32string_view text) {
    return std::all_of(text.begin(), text.end(), [](char32_t c) { return c >= U'ぁ' && c <= U'ゖ'; });
}

// What may stand behind a word in the selection. All of it is looked for: 上がる
// is not 上 and がる, nor 楽しかった 楽 and しか.
constexpr std::u32string_view kBehind[] = {
    U"は", U"が", U"を", U"に", U"の", U"で", U"と", U"も", U"や", U"へ", U"か", U"だ", U"な",
    U"から", U"まで", U"より", U"だけ", U"しか", U"ほど", U"など", U"なら", U"とか", U"こそ",
    U"さえ", U"くらい", U"ぐらい", U"ばかり", U"には", U"とは", U"では", U"にも",
    U"でも", U"とも", U"への", U"での", U"との", U"からの", U"までの", U"だけの", U"などの",
    U"なの", U"のは", U"のが", U"のを", U"のも", U"のに", U"ので", U"なのは", U"なのが",
    U"なのを", U"なのも", U"なのに", U"なので", U"なのか", U"だが", U"だと", U"だから", U"だけど",
    U"だった", U"だろう", U"です", U"ですが", U"でした", U"でしょう", U"である", U"であり",
    U"であった", U"ではない", U"ではなく", U"じゃない", U"について", U"における", U"によって",
    U"により", U"による", U"によると", U"にとって", U"として", U"という"};

// する in its forms, and what else follows only words that go with it (検討
// される, ご検討ください): any hiragana may come after.
constexpr std::u32string_view kSuru[] = {
    U"する", U"すれ", U"すべ", U"した", U"して", U"しま", U"しな", U"しよ", U"しろ", U"しつつ",
    U"しう", U"し得", U"せよ", U"せず", U"され", U"させ", U"でき", U"出来", U"いたし", U"いたす",
    U"致", U"なさ", U"くださ", U"下さ", U"いただ", U"頂"};

// The forms of adjectives (美しく, 美しかった), after which any hiragana may come.
constexpr std::u32string_view kAdjective[] = {U"く", U"かっ", U"けれ", U"さ", U"そう", U"すぎ"};

// Whether な after a word makes an adjective of it (重要な点), not another word
// (問題なら, 問題ない).
bool isNa(std::u32string_view next) {
    constexpr std::u32string_view kOthers[] = {U"など", U"なら", U"ない", U"なく", U"なし",
                                               U"なか", U"なけ", U"なり", U"なん", U"なさ"};
    return next.starts_with(U'な') && !startsWithAny(next, kOthers);
}

// What 困難な ends with where 難しい stands, before `next`.
std::u32string_view naBefore(std::u32string_view next) {
    // 難しい時, 難しいところ, 難しいようだ, 難しいわけ
    constexpr std::u32string_view kNouns[] = {U"とき", U"とこ", U"よう", U"わけ"};
    // 難しいです, 難しいだろう, 難しいらしい, 難しいなら, 難しいか
    constexpr std::u32string_view kBare[] = {U"です", U"でし", U"だろ", U"らし", U"なら",
                                             U"みた", U"っぽ", U"か",   U"？",   U"?"};
    // 難しいから, 難しいが, 難しいと思う, 難しい。
    constexpr std::u32string_view kPlain[] = {
        U"から", U"が",  U"けど", U"けれ", U"し", U"と", U"よ",  U"ね",   U"な", U"わ",
        U"ぞ",   U"そう", U"って", U"。",   U"．", U".",  U"…",   U"・・", U"！", U"!",
        U"」",   U"』",  U"）",   U")",    U"\n", U"\r"};
    if (startsWithAny(next, kNouns)) {
        return U"な";
    }
    if (next.empty() || (startsWithAny(next, kPlain) && !next.starts_with(U"なら"))) {
        return U"だ";
    }
    return startsWithAny(next, kBare) ? U"" : U"な";
}

// The words for `word` that end so, without that ending.
std::vector<std::u32string> without(std::u32string_view ending, std::u32string_view word,
                                    const SynonymsOf &synonyms) {
    std::vector<std::u32string> found;
    for (const auto &other : synonyms(toU8(word) + toU8(ending))) {
        std::u32string text = toU32(other.word);
        if (text.size() > ending.size() && text.ends_with(ending)) {
            text.resize(text.size() - ending.size());
            found.push_back(std::move(text));
        }
    }
    return found;
}

// Verbs.

constexpr size_t kFollowing = 12; // characters after the text that are looked at

// Whether what is before these characters ends a sentence, or goes with a noun or
// a particle behind it (考えた, 考える: こと, とき, ので, だろう).
bool isPlain(std::u32string_view next) {
    constexpr std::u32string_view kNext[] = {
        U"の",   U"ん",   U"に",   U"は",   U"が",   U"を",   U"も",   U"と",   U"か",
        U"し",   U"よ",   U"ね",   U"な",   U"わ",   U"ぞ",   U"ぜ",   U"さ",   U"で",
        U"や",   U"へ",   U"だ",   U"こと", U"ころ", U"ため", U"たび", U"つも", U"つど",
        U"ほ",   U"くら", U"ぐら", U"ばか", U"ばっ", U"まで", U"まえ", U"まま", U"みた",
        U"らし", U"うち", U"うえ", U"あと", U"あい", U"けど", U"けれど", U"って", U"っけ",
        U"っぽ", U"どお", U"そう"};
    // (考えるな, but not 考えるない)
    constexpr std::u32string_view kNot[] = {U"ない", U"なく", U"なかっ", U"なけ"};
    return next.empty() || !isHiragana(next.substr(0, 1)) ||
           (startsWithAny(next, kNext) && !startsWithAny(next, kNot));
}

// What goes with 書き: 書きます, 書きたい, 書きながら.
bool isAuxiliary(std::u32string_view next) {
    constexpr std::u32string_view kNext[] = {
        U"ます",   U"まし",   U"ませ",   U"たい",   U"たく",   U"たかっ", U"たかろ", U"たければ",
        U"たけりゃ", U"たがる", U"たがり", U"たがっ", U"たがら", U"たさ",   U"たげ",   U"たそう",
        U"ながら", U"つつ",   U"そう",   U"すぎ",   U"過ぎ",   U"がち",   U"なさい", U"なさる",
        U"なさっ", U"なさら", U"たまえ", U"給え",   U"はじめ", U"始め",   U"つづけ", U"続け",
        U"おわる", U"おわっ", U"おわり", U"終わ",   U"終え",   U"かねる", U"かねた", U"かねて",
        U"かねな", U"かねま", U"かねず", U"かねれ", U"うる",   U"得る",   U"得な",   U"得ま",
        U"得た",   U"たて"};
    // (直線 and 切れ切れ are other words)
    constexpr std::u32string_view kAdjectives[] = {U"やす", U"易", U"にく", U"難", U"づら", U"辛", U"がた"};
    constexpr std::u32string_view kNao[] = {U"なお", U"直"}, kKire[] = {U"きれ", U"切れ"};
    auto goesOn = [&](const auto &starts, std::u32string_view behind) {
        return std::any_of(std::begin(starts), std::end(starts), [&](const auto start) {
            return next.starts_with(start) && next.size() > start.size() &&
                   behind.find(next[start.size()]) != std::u32string_view::npos;
        });
    };
    // (書きたてる)
    return (startsWithAny(next, kNext) && !next.starts_with(U"たてる")) ||
           goesOn(kAdjectives, U"いくかけさそ") || goesOn(kNao, U"すしさせそ") ||
           goesOn(kKire, U"なまるずたてば");
}

// What begins with た or て, or with だ or で after some verbs, given as after the
// others: た, たら, ても, ている, ちゃう, とく.
bool isPast(std::u32string_view next) {
    // (たい, たく, たければ, たがる, たそう: isAuxiliary())
    constexpr std::u32string_view kPast[] = {U"ら", U"り", U"ろう", U"ろ"};
    constexpr std::u32string_view kShort[] = {U"ちゃう", U"ちゃっ", U"ちゃい", U"ちゃえ", U"ちゃわ",
                                              U"ちゃお", U"ちまう", U"ちまっ", U"ちまい", U"といた",
                                              U"といて", U"ときま", U"ときた", U"とけば", U"とこう"};
    if (next.starts_with(U'た')) {
        const std::u32string_view behind = next.substr(1);
        return startsWithAny(behind, kPast) ||
               (isPlain(behind) && !isAuxiliary(next) && !behind.starts_with(U'さ'));
    }
    if (next.starts_with(U"とく")) {
        const std::u32string_view behind = next.substr(2);
        return !behind.starts_with(U'に') && isPlain(behind);
    }
    return next.starts_with(U'て') || next == U"ちゃ" || startsWithAny(next, kShort);
}

// 書かない, 書かなかった.
bool isNegative(std::u32string_view next) {
    constexpr std::u32string_view kNext[] = {U"ない",   U"なく",     U"なかっ", U"なかろ", U"なけれ",
                                             U"なけりゃ", U"なきゃ", U"なさそ", U"なさす", U"ねえ",
                                             U"ねぇ"};
    return startsWithAny(next, kNext);
}

// 書かず, 書かぬ, 書かねば, 書かざる.
bool isZu(std::u32string_view next) {
    constexpr std::u32string_view kNext[] = {U"ねば", U"ざる", U"ざれ", U"ざり"};
    constexpr std::u32string_view kBehindZu[] = {U"に", U"と", U"は", U"も", U"し", U"で", U"の", U"じ"};
    constexpr std::u32string_view kBehindNu[] = {U"は", U"が", U"を", U"も", U"と", U"よう", U"まま",
                                                 U"ほど", U"うち", U"の", U"な"};
    const std::u32string_view behind = next.substr(std::min<size_t>(next.size(), 1));
    const bool ends = behind.empty() || !isHiragana(behind.substr(0, 1));
    return startsWithAny(next, kNext) ||
           (next.starts_with(U'ず') && (ends || startsWithAny(behind, kBehindZu))) ||
           (next.starts_with(U'ぬ') && (ends || startsWithAny(behind, kBehindNu))); // (考えぬく)
}

// Whether the characters can follow a verb in the form. `sure`: nothing else than
// a verb would be before them (考え、 may be a noun, too).
bool follows(std::u32string_view next, char type, VerbForm form, std::u32string_view ending,
             bool &sure) {
    sure = true;
    const bool ends = next.empty() || !isHiragana(next.substr(0, 1));
    const bool comma = next.starts_with(U'、') || next.starts_with(U'，');
    // What follows 見 of 見る, too. (開発され and 開かれ、 are verbs, 経て is not 経てる.)
    auto one = [&](std::u32string_view next) {
        return (type == 'S' ? ends : comma && form != VerbForm::Potential) ||
               next.starts_with(U'る') || next.starts_with(U"れば") || isAuxiliary(next) ||
               isPast(next) || isNegative(next) || isZu(next);
    };
    switch (form) {
    case VerbForm::Base: return !next.starts_with(U"べ") && isPlain(next);
    case VerbForm::Continuative:
        if (next.starts_with(U"たそう")) { // (見たそうだ: is it たい?)
            return verbEnding(type, VerbForm::Past) != ending;
        }
        if (type == 'l') { // いらっしゃいます, いらっしゃりたい
            return isAuxiliary(next) && (ending == U"い") == next.starts_with(U'ま');
        }
        if (isAuxiliary(next)) {
            return true;
        }
        // 開発し公開する; 考え、 and 買いに行く may be nouns.
        sure = type == 'S' && ends;
        return sure || comma || next.starts_with(U"に行") || next.starts_with(U"に来");
    case VerbForm::Past: {
        std::u32string unvoiced(next);
        if (isVoiced(type) && !next.empty()) {
            constexpr std::u32string_view kVoiced = U"だでじど", kUnvoiced = U"たてちと";
            const size_t at = kVoiced.find(next[0]);
            if (at == std::u32string_view::npos) {
                return false;
            }
            unvoiced[0] = kUnvoiced[at];
            if (unvoiced.starts_with(U"たそう")) { // 読んだそうだ
                return true;
            }
        }
        if (unvoiced.starts_with(U"たそう")) {
            return verbEnding(type, VerbForm::Continuative) != ending;
        }
        return isPast(unvoiced);
    }
    case VerbForm::Negative: return isNegative(next);
    case VerbForm::Zu: return isZu(next);
    case VerbForm::Passive:
    case VerbForm::Potential:
        // 考えられる is both: 考えられない is what cannot be thought.
        if (verbEnding(type, VerbForm::Passive) == verbEnding(type, VerbForm::Potential) &&
            (isNegative(next) || isZu(next) || next.starts_with(U"ませ")) !=
                (form == VerbForm::Potential)) {
            return false;
        }
        return one(next);
    case VerbForm::Causative:
        sure = !comma; // (知らせ、)
        return next.starts_with(U"られ") || one(next);
    case VerbForm::Conditional: return next.starts_with(U'ば');
    case VerbForm::Volitional: {
        constexpr std::u32string_view kNext[] = {U"と", U"か", U"よ", U"ね", U"ぜ", U"ぞ", U"っ", U"じ"};
        constexpr std::u32string_view kMore[] = {U"が", U"も", U"に"};
        return ends || startsWithAny(next, kNext) ||
               // (考えようがない: 考え and よう)
               (!ending.ends_with(U"よう") && startsWithAny(next, kMore));
    }
    case VerbForm::Should: return next.starts_with(U"べ");
    }
    return false;
}

// Verbs that are not said in every form: neither あらない nor あっている.
bool isSaid(std::u32string_view verb, VerbForm form, std::u32string_view next) {
    auto is = [&](std::initializer_list<std::u32string_view> verbs) {
        return std::find(verbs.begin(), verbs.end(), verb) != verbs.end();
    };
    const bool passive = form == VerbForm::Passive, can = form == VerbForm::Potential;
    const bool goesOn = form == VerbForm::Past && next.size() > 1 &&
                        (next[0] == U'て' || next[0] == U'で') &&
                        (next[1] == U'い' || next[1] == U'る' || next[1] == U'お' || next[1] == U'た');
    if (is({U"ある", U"有る", U"在る"})) {
        return !passive && !can && !goesOn && form != VerbForm::Negative && form != VerbForm::Causative;
    }
    if (is({U"いる", U"居る"})) { // (い、 is おり、)
        return !goesOn && !(form == VerbForm::Continuative && !isAuxiliary(next));
    }
    if (is({U"ござる", U"御座る"})) { // ございます
        return form == VerbForm::Base || (form == VerbForm::Continuative && next.starts_with(U'ま'));
    }
    if (is({U"できる", U"出来る"})) {
        return !passive && !can && form != VerbForm::Causative && form != VerbForm::Volitional &&
               !(form == VerbForm::Continuative &&
                 (next.starts_with(U'た') || next.starts_with(U"なさ")));
    }
    if (is({U"わかる", U"分かる", U"分る", U"解る", U"判る", U"見える", U"みえる", U"聞こえる", U"要る",
            U"くれる", U"呉れる", U"似合う", U"違う", U"異なる"})) {
        return !passive && !can;
    }
    if (form == VerbForm::Causative && verb.size() > 2 && verb.ends_with(U"合う")) {
        return false; // 掛け合わせる is another verb
    }
    // (みたい: 見たい is not written so)
    return !(verb == U"みる" && form == VerbForm::Continuative && next.starts_with(U'た'));
}

// The text as a verb in one of its forms.
struct VerbAt {
    size_t stem = 0; // characters of it that never change
    size_t end = 0;  // where it ends
    VerbForm form = VerbForm::Base;
    bool sure = true;
    std::vector<Synonym> others;

    // With the た or て behind it, which may have to change as well.
    size_t changes() const { return end + (form == VerbForm::Past ? 1 : 0); }
    bool inVoice() const {
        return form == VerbForm::Passive || form == VerbForm::Causative || form == VerbForm::Potential;
    }
};

// Every verb that the text may begin with. Its ending, and what follows it, may
// be behind the text.
std::vector<VerbAt> verbsIn(std::u32string_view text, std::u32string_view all,
                            const SynonymsOf &synonyms) {
    std::vector<VerbAt> found;
    for (size_t stem = text.size(); stem > 0; --stem) {
        const std::u32string_view rest = all.substr(stem);
        for (const char type : kVerbTypes) {
            std::vector<Synonym> others;
            const std::u32string verb =
                std::u32string(all.substr(0, stem)) + std::u32string(*verbEnding(type, VerbForm::Base));
            for (size_t i = 0; i < kVerbForms; ++i) {
                const VerbForm form = static_cast<VerbForm>(i);
                std::vector<std::u32string_view> endings = otherVerbEndings(type, form);
                if (const auto ending = verbEnding(type, form)) {
                    endings.insert(endings.begin(), *ending);
                }
                for (const std::u32string_view ending : endings) {
                    if (!rest.starts_with(ending)) {
                        continue;
                    }
                    const std::u32string_view next = rest.substr(ending.size());
                    VerbAt at;
                    // (A verb that is all of the text is one, whatever follows.)
                    if (!(form == VerbForm::Base && stem + ending.size() == text.size() &&
                          !next.starts_with(U"べ")) &&
                        !follows(next, type, form, ending, at.sure)) {
                        continue;
                    }
                    if (others.empty()) {
                        for (Synonym &other : synonyms(toU8(verb))) {
                            if (other.verbs.size() == 2 && other.verbs[0] == type) {
                                others.push_back(std::move(other));
                            }
                        }
                    }
                    if (others.empty() || !isSaid(verb, form, next)) {
                        continue;
                    }
                    at.stem = stem;
                    at.end = stem + ending.size();
                    at.form = form;
                    at.others = others;
                    found.push_back(std::move(at));
                }
            }
        }
    }
    // The longest: 見直した is of 見直す, not of 見る. Of those, what is a verb of its
    // own: 生まれた is of 生まれる, not of 生む.
    auto length = [](const VerbAt &at) { return 2 * at.end + (at.inVoice() ? 0 : 1); };
    size_t longest = 0;
    for (const VerbAt &at : found) {
        longest = std::max(longest, length(at));
    }
    std::erase_if(found, [&](const VerbAt &at) { return length(at) != longest; });
    return found;
}

// The other verb in the form of the one that is there, with the た or て behind it.
std::optional<std::u32string> conjugated(const Synonym &other, VerbForm form,
                                         std::u32string_view next) {
    const char type = other.verbs[1];
    const std::u32string verb = toU32(other.word);
    const auto base = verbEnding(type, VerbForm::Base);
    auto ending = verbEnding(type, form);
    if (!base || !ending || !std::u32string_view(verb).ends_with(*base) || !isSaid(verb, form, next)) {
        return std::nullopt;
    }
    if (type == 'l' && form == VerbForm::Continuative && !next.starts_with(U'ま')) {
        ending = U"り";
    }
    std::u32string said = verb.substr(0, verb.size() - base->size()) + std::u32string(*ending);
    if (form == VerbForm::Past) {
        constexpr std::u32string_view kVoiced = U"だでじど", kUnvoiced = U"たてちと";
        const size_t at = std::min(kVoiced.find(next[0]), kUnvoiced.find(next[0]));
        said += (isVoiced(type) ? kVoiced : kUnvoiced)[at];
    }
    return said;
}

// Whether what the text has behind the verb is only what goes with it.
bool staysBehind(const VerbAt &at, std::u32string_view text) {
    std::u32string_view behind = text.substr(std::min(at.changes(), text.size()));
    // 考え続ける, 買いに行く; 考えて下さい
    constexpr std::u32string_view kBehindIt = U"過易難辛給始続終直切得", kBehindTe = U"下頂来行見置居欲良無貰呉参";
    if (at.form == VerbForm::Continuative && (behind.starts_with(U"に行") || behind.starts_with(U"に来"))) {
        behind.remove_prefix(2);
    } else if (!behind.empty() && ((at.form == VerbForm::Continuative &&
                                    kBehindIt.find(behind[0]) != std::u32string_view::npos) ||
                                   (at.form == VerbForm::Past &&
                                    kBehindTe.find(behind[0]) != std::u32string_view::npos))) {
        behind.remove_prefix(1);
    }
    return isHiragana(behind);
}

// Other words for the text, each once.
class Rephrasings {
public:
    explicit Rephrasings(std::u32string_view text) : text_(toU8(text)) {}

    bool add(const std::u32string &written, const std::string &word) {
        std::string text = toU8(written);
        const bool added = text != text_ && std::none_of(found_.begin(), found_.end(), [&](const auto &o) {
            return o.text == text;
        });
        if (added) {
            found_.push_back({std::move(text), word});
        }
        return added;
    }
    // `ending` belongs to the word there, `behind` stays from the text.
    bool add(std::u32string_view word, std::u32string_view ending, std::u32string_view behind) {
        return add(std::u32string(word) + std::u32string(ending) + std::u32string(behind), toU8(word));
    }
    bool empty() const { return found_.empty(); }
    std::vector<Rephrasing> &found() { return found_; }

private:
    std::string text_;
    std::vector<Rephrasing> found_;
};

// Of verbs, in the form that is there. Two verbs take turns.
void addVerbs(const std::vector<VerbAt> &verbs, std::u32string_view text, std::u32string_view all,
              Rephrasings &out) {
    bool more = true;
    for (size_t place = 0; more; ++place) {
        more = false;
        for (const VerbAt &at : verbs) {
            if (place >= at.others.size()) {
                continue;
            }
            more = true;
            const Synonym &other = at.others[place];
            // What of it is behind the text has to be the same.
            const size_t inside = std::min(at.changes(), text.size());
            const std::u32string_view outside = all.substr(inside, at.changes() - inside);
            auto said = conjugated(other, at.form, all.substr(at.end));
            if (!said && at.form == VerbForm::Base) {
                said = toU32(other.word); // (its other forms are not known)
            }
            if (said && said->size() > outside.size() && said->ends_with(outside)) {
                said->resize(said->size() - outside.size());
                out.add(*said + std::u32string(text.substr(inside)), other.word);
            }
        }
    }
}

// Of nouns, adjectives and adverbs, and of what is not found as a verb.
void addOthers(std::u32string_view text, std::u32string_view all, const SynonymsOf &synonyms,
               Rephrasings &out) {
    // The longest word it begins with.
    for (size_t length = text.size(); length > 0 && out.empty(); --length) {
        const std::u32string_view word = text.substr(0, length), behind = text.substr(length);
        const std::u32string_view next = std::u32string_view(all).substr(length);
        if (!isHiragana(behind)) {
            break;
        }
        if (startsWithAny(next, kSuru)) { // 検討した
            for (const auto &other : without(U"する", word, synonyms)) {
                out.add(other, {}, behind);
            }
        }
        if (out.empty() && !behind.empty() && startsWithAny(behind, kAdjective) &&
            !isHiragana(word)) { // 美しく
            for (std::u32string other : without(U"い", word, synonyms)) {
                if (!other.ends_with(U'い') && out.add(other, {}, behind)) { // (いい has no other forms)
                    out.found().back().word += "い";
                }
            }
        }
        // (ま is in まだ, too.)
        const bool known = behind.empty() ||
                           (std::find(std::begin(kBehind), std::end(kBehind), behind) !=
                                std::end(kBehind) &&
                            (length > 1 || !isHiragana(word)));
        if (!known || !out.empty()) {
            continue;
        }
        if (isNa(next)) { // 重要 before な
            for (const auto &other : without(U"な", word, synonyms)) {
                out.add(other, {}, behind);
            }
        }
        if (!out.empty()) {
            break;
        }
        for (const auto &synonym : synonyms(toU8(word))) {
            const std::u32string other = toU32(synonym.word);
            const std::u32string_view stem = std::u32string_view(other).substr(0, other.size() - 1);
            const bool na = other.size() > 1 && other.ends_with(U'な');
            if (na && word.ends_with(U'い')) { // 難しい: 困難な, 困難だ, 困難
                out.add(stem, naBefore(next), behind);
            } else if (na && word.ends_with(U'な')) {
                out.add(stem, U"な", behind);
            } else {
                out.add(other, {}, behind);
            }
        }
    }
}

} // namespace

std::vector<Rephrasing> rephrase(std::u32string_view text, std::u32string_view after,
                                 const SynonymsOf &synonyms) {
    // (なるほど and なるべく, which have no words there, are not of なる)
    if (text.empty() || text.size() > kMaxRephrased || text == U"なるほど" || text == U"なるべく") {
        return {};
    }
    Rephrasings out(text);
    const std::u32string all = std::u32string(text) + std::u32string(after.substr(0, kFollowing));
    std::vector<VerbAt> verbs = verbsIn(text, all, synonyms);
    std::erase_if(verbs, [&](const VerbAt &at) { return !staysBehind(at, text); });
    if (text.starts_with(U"立て続け") || // (続けざまに)
        std::any_of(verbs.begin(), verbs.end(), [&](const VerbAt &at) {
            return at.form == VerbForm::Base && at.end == text.size(); // as in a dictionary
        })) {
        verbs.clear();
    }
    // What may be a word of its own: 改めて, 引越し. (かけがえのない and 知ったかぶり are only
    // that, and 見直し is not 見る with 直し.)
    std::vector<Synonym> own = synonyms(toU8(text));
    std::erase_if(own, [](const Synonym &other) { return !other.verbs.empty(); });
    const bool both = !own.empty() && std::any_of(verbs.begin(), verbs.end(), [&](const VerbAt &at) {
        return text.size() > at.end && text.size() >= at.changes();
    });
    if (both) {
        std::erase_if(verbs, [&](const VerbAt &at) {
            return at.form != VerbForm::Past || at.changes() != text.size() ||
                   isHiragana(text.substr(0, at.stem));
        });
    }
    // Rather a noun: 好き、 is not of 好く, nor 引越し。 of 引越する.
    const bool noun =
        !synonyms(toU8(text) + "な").empty() ||
        (!both && !own.empty() && std::any_of(verbs.begin(), verbs.end(), [&](const VerbAt &at) {
            return at.form == VerbForm::Continuative && at.end == text.size() &&
                   at.others.front().verbs[0] == 'S';
        }));
    Rephrasings others(text);
    if (both || noun ||
        std::none_of(verbs.begin(), verbs.end(), [](const VerbAt &at) { return at.sure; })) {
        addOthers(text, all, synonyms, others);
    }
    // Those of both are on the first page.
    const size_t count = others.found().size(), first = noun ? count : both ? std::min<size_t>(4, count) : 0;
    auto add = [&](size_t from, size_t to) {
        for (size_t i = from; i < to; ++i) {
            out.add(toU32(others.found()[i].text), others.found()[i].word);
        }
    };
    add(0, first);
    addVerbs(verbs, text, all, out);
    add(first, count);
    return std::move(out.found());
}

std::vector<std::string> dictionaryForms(std::u32string_view text,
                                         const std::function<bool(const std::string &)> &known) {
    std::vector<std::string> found;
    if (text.empty() || text.size() > kMaxRephrased) {
        return found;
    }
    auto add = [&](std::u32string word) {
        const std::string text8 = toU8(word);
        if (word != U"行る" && // (やる, hardly ever written so: 行った)
            std::find(found.begin(), found.end(), text8) == found.end() && known(text8)) {
            found.push_back(text8);
        }
    };
    add(std::u32string(text));
    // The more of it that is in the word, the better: 見直した is of 見直す, not of 見る. What is
    // written in hiragana alone would be too many words.
    for (size_t stem = text.size() - 1; stem > 0 && found.empty(); --stem) {
        const std::u32string_view kept = text.substr(0, stem), rest = text.substr(stem);
        if (!isHiragana(rest) || isHiragana(kept)) {
            continue;
        }
        for (const char type : kVerbTypes) {
            for (size_t i = 0; i < kVerbForms; ++i) {
                const VerbForm form = static_cast<VerbForm>(i);
                std::vector<std::u32string_view> endings = otherVerbEndings(type, form);
                if (const auto ending = verbEnding(type, form)) {
                    endings.push_back(*ending);
                }
                for (const std::u32string_view ending : endings) {
                    bool sure = true;
                    const std::u32string_view next =
                        rest.starts_with(ending) ? rest.substr(ending.size()) : std::u32string_view();
                    if (rest.starts_with(ending) &&
                        (next.empty() ? !ending.empty() && form != VerbForm::Past
                                      : follows(next, type, form, ending, sure))) {
                        add(std::u32string(kept) + std::u32string(*verbEnding(type, VerbForm::Base)));
                    }
                }
            }
        }
        for (const std::u32string_view ending :
             {U"く", U"かっ", U"けれ", U"さ", U"そう", U"すぎ", U"くない"}) {
            if (rest.starts_with(ending)) {
                add(std::u32string(kept) + U"い");
            }
        }
    }
    for (size_t length = text.size() - 1; length > 0 && found.empty(); --length) {
        if (isHiragana(text.substr(length)) && !isHiragana(text.substr(0, length))) {
            add(std::u32string(text.substr(0, length))); // 重要な, 会議を
        }
    }
    return found;
}

} // namespace aster
