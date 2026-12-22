#include "rephrase.h"

#include "kana.h"
#include "utf8.h"

#include <algorithm>
#include <iterator>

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
        std::u32string text = toU32(other);
        if (text.size() > ending.size() && text.ends_with(ending)) {
            text.resize(text.size() - ending.size());
            found.push_back(std::move(text));
        }
    }
    return found;
}

} // namespace

std::vector<Rephrasing> rephrase(std::u32string_view text, std::u32string_view after,
                                 const SynonymsOf &synonyms) {
    std::vector<Rephrasing> out;
    if (text.empty() || text.size() > kMaxRephrased) {
        return out;
    }
    const std::u32string all = std::u32string(text) + std::u32string(after);
    // `ending` belongs to the word there, `behind` stays from the text.
    auto add = [&](std::u32string_view word, std::u32string_view ending,
                   std::u32string_view behind) {
        const std::string written = toU8(word) + toU8(ending) + toU8(behind);
        const bool added =
            written != toU8(text) &&
            std::none_of(out.begin(), out.end(), [&](const auto &o) { return o.text == written; });
        if (added) {
            out.push_back({written, toU8(word)});
        }
        return added;
    };
    // The longest word it begins with.
    for (size_t length = text.size(); length > 0 && out.empty(); --length) {
        const std::u32string_view word = text.substr(0, length), behind = text.substr(length);
        const std::u32string_view next = std::u32string_view(all).substr(length);
        if (!isHiragana(behind)) {
            break;
        }
        if (startsWithAny(next, kSuru)) { // 検討した
            for (const auto &other : without(U"する", word, synonyms)) {
                add(other, {}, behind);
            }
        }
        if (out.empty() && !behind.empty() && startsWithAny(behind, kAdjective) &&
            !isHiragana(word)) { // 美しく
            for (std::u32string other : without(U"い", word, synonyms)) {
                if (!other.ends_with(U'い') && add(other, {}, behind)) { // (いい has no other forms)
                    out.back().word += "い";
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
                add(other, {}, behind);
            }
        }
        if (!out.empty()) {
            break;
        }
        for (const auto &synonym : synonyms(toU8(word))) {
            const std::u32string other = toU32(synonym);
            const std::u32string_view stem = std::u32string_view(other).substr(0, other.size() - 1);
            const bool na = other.size() > 1 && other.ends_with(U'な');
            if (na && word.ends_with(U'い')) { // 難しい: 困難な, 困難だ, 困難
                add(stem, naBefore(next), behind);
            } else if (na && word.ends_with(U'な')) {
                add(stem, U"な", behind);
            } else {
                add(other, {}, behind);
            }
        }
    }
    return out;
}

} // namespace aster
