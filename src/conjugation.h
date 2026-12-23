// How verbs are conjugated, as it is written: for the letters by which
// data/synonyms.tsv tells them.
#pragma once

#include <optional>
#include <string_view>
#include <vector>

namespace aster {

// Every kind of verb: 1 見る, k 書く, q 行く, g 泳ぐ, s 話す, t 打つ, n 死ぬ, b 飛ぶ,
// m 読む, r 取る, l いらっしゃる, w 買う, u 問う, C くる, S 検討する, a 愛する, d 達する,
// e 反する, Z 信ずる. (来る is written as a 1.) K G X T B M R W are as k g s t b m r w,
// but what would be their potential is another verb: 叶う, 叶える.
constexpr std::string_view kVerbTypes = "1kqgstnbmrlwuCSadeZKGXTBMRW";

// What a verb has behind the part of it that never changes, by what comes next.
enum class VerbForm {
    Base,         // nothing: 書く
    Continuative, // ます, たい, ながら: 書き
    Past,         // た, て (or だ, で): 書い
    Negative,     // ない: 書か
    Zu,           // ず, ぬ: 書か, 検討せ
    Passive,      // what follows 見 of 見る: 書かれ
    Causative,    // the same: 書かせ
    Potential,    // the same: 書け, 検討でき
    Conditional,  // ば: 書け
    Volitional,   // nothing: 書こう
    Should,       // べき: 書く, 検討す
};
constexpr size_t kVerbForms = 11;

// nullopt: there is no such verb, or it has no such form.
std::optional<std::u32string_view> verbEnding(char type, VerbForm form);
// What is written for it, too: 応ぜ(ず), 有さ(ない).
std::vector<std::u32string_view> otherVerbEndings(char type, VerbForm form);

// Whether だ and で follow it, not た and て (読んだ).
bool isVoiced(char type);

} // namespace aster
