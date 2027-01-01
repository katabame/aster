#include "grammar.h"

#include "dictionary.h"
#include "furigana.h"
#include "lattice.h"
#include "letters.h"
#include "notation.h"
#include "restyle.h"
#include "sentences.h"
#include "utf8.h"

#include <algorithm>
#include <cstdlib>
#include <optional>
#include <string>
#include <utility>

namespace aster {

namespace {

// Of verbs of respect, which are not to be made more so: what is before れる, and what comes in
// its place with た, て, ま(す), な(い), and the base.
struct Respect {
    std::u32string_view stem; // おっしゃら
    std::u32string_view base, past, te, polite, negative;
};
constexpr Respect kRespects[] = {
    {U"おっしゃら", U"おっしゃる", U"おっしゃっ", U"おっしゃっ", U"おっしゃい", U"おっしゃら"},
    {U"仰ら", U"仰る", U"仰っ", U"仰っ", U"仰い", U"仰ら"},
    {U"いらっしゃら", U"いらっしゃる", U"いらっしゃっ", U"いらっしゃっ", U"いらっしゃい",
     U"いらっしゃら"},
    {U"なさら", U"なさる", U"なさっ", U"なさっ", U"なさい", U"なさら"},
    {U"召し上がら", U"召し上がる", U"召し上がっ", U"召し上がっ", U"召し上がり", U"召し上がら"},
    {U"下さら", U"下さる", U"下さっ", U"下さっ", U"下さい", U"下さら"},
    {U"くださら", U"くださる", U"くださっ", U"くださっ", U"ください", U"くださら"},
};
// Only after お… or ご… and に.
constexpr Respect kBecome = {U"なら", U"なる", U"なっ", U"なっ", U"なり", U"なら"};

// た after れ: おっしゃられた is おっしゃった. (What follows れ stays.)
std::optional<std::u32string> without(const Respect &verb, std::u32string_view after) {
    if (after.starts_with(U"る")) { // (the る is taken, too)
        return std::u32string(verb.base);
    }
    const char32_t next = after.empty() ? 0 : after[0];
    switch (next) {
    case U'た': return std::u32string(verb.past);
    case U'て': return std::u32string(verb.te);
    case U'ま': return std::u32string(verb.polite);
    case U'な': return std::u32string(verb.negative);
    default: return std::nullopt;
    }
}

// Forms that are potential already (行ける), and nothing else: 続ける is a verb of its own. With
// another れ (行けれる) they are so twice.
constexpr std::u32string_view kPotential[] = {
    U"行け", U"書け", U"読め", U"飲め", U"会え", U"歩け", U"泳げ", U"話せ", U"使え", U"歌え",
    U"買え", U"言え", U"乗れ", U"帰れ", U"作れ", U"走れ", U"座れ", U"眠れ", U"登れ", U"弾け",
    U"聞け", U"働け", U"描け", U"遊べ", U"学べ", U"選べ", U"呼べ", U"運べ", U"休め", U"楽しめ",
    U"頼め", U"打て", U"勝て", U"待て", U"持て", U"もらえ", U"貰え", U"払え", U"笑え", U"戦え",
    U"送れ", U"撮れ", U"取れ", U"売れ", U"押せ", U"出せ", U"直せ", U"探せ", U"返せ", U"渡せ",
    U"消せ", U"貸せ", U"残せ", U"過ごせ", U"動かせ", U"回せ", U"思い出せ", U"でき", U"出来"};

bool isLetterOfWord(char32_t c) { return hasKanji({&c, 1}) || (c >= U'ァ' && c <= U'ヶ') || c == U'ー'; }

} // namespace

std::vector<Homophone> grammarOf(std::u32string_view sentence, const ReadingData &data) {
    const auto words = data.dictionary ? findWords(sentence, data) : std::nullopt;
    return words ? grammarOf(sentence, *words, data) : std::vector<Homophone>();
}

std::vector<Homophone> grammarOf(std::u32string_view sentence, const std::vector<ReadWord> &words,
                                 const ReadingData &data) {
    std::vector<Homophone> out;
    if (!data.dictionary || !data.connection || !data.connection->loaded()) {
        return out;
    }
    std::vector<Pos> pos;
    for (const auto &word : words) {
        pos.push_back(word.lid >= 0 ? posOf(*data.connection, word.lid) : Pos());
    }
    auto text = [&](size_t i) {
        return sentence.substr(words[i].begin, words[i].end - words[i].begin);
    };
    auto isParticle = [&](size_t i) { return pos[i].kind == "助詞"; };
    // Whether the dictionary has the word as a verb of such a type.
    auto isVerb = [&](std::u32string_view reading, std::u32string_view word, const char *type) {
        for (const auto &entry : data.dictionary->lookup(toU8(reading), 1000)) {
            if (entry.word == toU8(word)) {
                const Pos p = posOf(*data.connection, std::atoi(entry.extra.data()));
                if (p.kind == "動詞" && p.type.starts_with(type)) {
                    return true;
                }
            }
        }
        return false;
    };
    for (size_t i = 0; i < words.size(); ++i) {
        const auto here = text(i);
        const std::u32string_view rest = sentence.substr(words[i].begin);
        // 食べ|れる. (行け|れる is another mistake: 行ける is a verb of its own.)
        if (i > 0 && pos[i].kind == "動詞" && pos[i].sub == "接尾" && here.starts_with(U"れ") &&
            pos[i - 1].kind == "動詞" && pos[i - 1].type == "一段" && words[i - 1].known) {
            static constexpr std::u32string_view kE = U"えけせてねへめれげぜでべぺ",
                                                 kU = U"うくすつぬふむるぐずづぶぷ";
            std::u32string verb(text(i - 1)), reading = words[i - 1].reading;
            const size_t row = verb.empty() ? kE.npos : kE.find(verb.back());
            if (row != kE.npos && reading.ends_with(verb.back())) {
                verb.back() = reading.back() = kU[row];
            }
            const bool twice = std::find(std::begin(kPotential), std::end(kPotential), text(i - 1)) !=
                               std::end(kPotential);
            if (!twice && (row == kE.npos || !isVerb(reading, verb, "五段"))) {
                out.push_back({words[i].begin, words[i].end - words[i].begin,
                               U"ら" + std::u32string(here), "ら抜き"});
                continue;
            }
            // 行け|れる. (行けれ|ば is 行ける.)
            if (twice && !(i + 1 < words.size() && here == U"れ" && text(i + 1) == U"ば")) {
                out.push_back({words[i - 1].begin, words[i].end - words[i - 1].begin,
                               std::u32string(text(i - 1)) + std::u32string(here.substr(1)),
                               "れ足す言葉"});
                continue;
            }
        }
        // 読ま|させ|て, 聞かさ|せ|て: 読ませて. (動かさ|せて is 動かす.)
        if (i > 0 && pos[i].kind == "動詞" && pos[i].sub == "接尾" && pos[i - 1].kind == "動詞" &&
            pos[i - 1].type.starts_with("五段") && pos[i - 1].form == "未然形") {
            static constexpr std::u32string_view kA = U"かがただなばまらわ", kU = U"くぐつづぬぶむるう";
            std::u32string verb(text(i - 1)), reading = words[i - 1].reading;
            const bool apart = here.starts_with(U"させ");
            const bool joined = here.starts_with(U"せ") && verb.ends_with(U"さ") && reading.ends_with(U"さ");
            if (joined) {
                // (A verb of its own, if it is a common one.)
                constexpr int kCommon = 5400;
                verb.back() = reading.back() = U'す';
                const auto known = data.dictionary->lookup(toU8(reading), 1000);
                if (std::any_of(known.begin(), known.end(), [&](const auto &entry) {
                        return entry.word == toU8(verb) && entry.cost < kCommon;
                    })) {
                    continue;
                }
                verb.pop_back();
                reading.pop_back();
            }
            const size_t row = verb.empty() ? kA.npos : kA.find(verb.back());
            if ((apart || joined) && row != kA.npos && reading.ends_with(verb.back())) {
                std::u32string base = verb, read = reading;
                base.back() = read.back() = kU[row];
                if (isVerb(read, base, "五段")) {
                    out.push_back({words[i - 1].begin, words[i].end - words[i - 1].begin,
                                   verb + std::u32string(here.substr(apart ? 1 : 0)), "さ入れ言葉"});
                    continue;
                }
            }
        }
        // 来れる, 見れる: the dictionary has them as verbs. (見れば is of 見る.)
        if (pos[i].kind == "動詞" && pos[i].type == "一段" && pos[i].form != "仮定形") {
            static constexpr std::u32string_view kStems[] = {U"来", U"見", U"出", U"着", U"寝",
                                                             U"起き", U"食べ", U"決め", U"覚え",
                                                             U"考え", U"信じ", U"借り", U"降り"};
            const auto stem = std::find_if(std::begin(kStems), std::end(kStems), [&](const auto s) {
                return here.starts_with(s) && here.substr(s.size()).starts_with(U"れ");
            });
            if (stem != std::end(kStems)) {
                out.push_back({words[i].begin, here.size(),
                               std::u32string(*stem) + U"ら" + std::u32string(here.substr(stem->size())),
                               "ら抜き"});
                continue;
            }
        }
        // おっしゃら|れる, お帰りになら|れる.
        const Respect *respect = nullptr;
        for (const auto &one : kRespects) {
            respect = rest.starts_with(one.stem) ? &one : respect;
        }
        if (!respect && rest.starts_with(kBecome.stem) && i > 1 && text(i - 1) == U"に" &&
            pos[i].kind == "動詞") {
            const size_t end = words[i - 1].begin;
            size_t begin = end;
            while (begin > 0 && (isLetterOfWord(sentence[begin - 1]) ||
                                 (sentence[begin - 1] >= U'ぁ' && sentence[begin - 1] <= U'ゖ')) &&
                   end - begin < 6) {
                --begin;
            }
            const auto noun = sentence.substr(begin, end - begin);
            const size_t polite = noun.find_first_of(U"おご御");
            if (polite != noun.npos && polite + 1 < noun.size() && hasKanji(noun.substr(polite + 1))) {
                // (子どもになられる has none, and お in the middle of a word is no beginning.)
                const bool starts = std::any_of(words.begin(), words.begin() + static_cast<std::ptrdiff_t>(i),
                                                [&](const ReadWord &w) { return w.begin == begin + polite; });
                respect = starts ? &kBecome : nullptr;
            }
        }
        if (respect && rest.substr(respect->stem.size()).starts_with(U"れ")) {
            const auto after = rest.substr(respect->stem.size() + 1);
            if (const auto instead = without(*respect, after)) {
                out.push_back({words[i].begin,
                               respect->stem.size() + 1 + (after.starts_with(U"る") ? 1 : 0), *instead,
                               "二重敬語"});
                continue;
            }
        }
        // をを, がが.
        static constexpr std::u32string_view kParticles = U"をがはにのでへも";
        if (i > 0 && here.size() == 1 && kParticles.find(here[0]) != kParticles.npos &&
            text(i - 1) == here && isParticle(i) && isParticle(i - 1) &&
            // (ははは is laughter, and nobody writes a particle after nothing.)
            words[i - 1].begin > 0 && isLetterOfWord(sentence[words[i - 1].begin - 1]) &&
            (i + 1 == words.size() || text(i + 1) != here)) {
            out.push_back({words[i - 1].begin, 2, std::u32string(here), "助詞の重なり"});
            continue;
        }
        // 資料を資料を, 確認確認: as many words again. (一つ一つ and 少し少し are meant so.)
        for (size_t count = 1; count <= 4 && i + 2 * count <= words.size(); ++count) {
            const size_t begin = words[i].begin, middle = words[i + count].begin,
                         end = words[i + 2 * count - 1].end;
            const auto once = sentence.substr(begin, middle - begin);
            if (once.size() < 2 || once != sentence.substr(middle, end - middle)) {
                continue;
            }
            const bool noun = pos[i].kind == "名詞" && pos[i].sub != "数" &&
                              !text(i).starts_with(U"一") && text(i).size() >= 2 &&
                              std::all_of(text(i).begin(), text(i).end(), [](char32_t c) {
                                  return hasKanji({&c, 1});
                              });
            // (東京都東京都 may be in a name. Then something follows that is no particle.)
            const bool closed = count > 1 ? isParticle(i + count - 1)
                                          : i + 2 < words.size() && isParticle(i + 2) &&
                                                (i == 0 || isParticle(i - 1));
            if (noun && closed) {
                out.push_back({begin, end - begin, std::u32string(once), "語の繰り返し"});
                i += 2 * count - 1;
                break;
            }
        }
    }
    return out;
}

std::vector<Homophone> mixedOf(std::u32string_view text, const Notation *notation,
                               const ReadingData &data) {
    std::vector<Homophone> out;
    if (!data.dictionary || !data.connection || !data.connection->loaded()) {
        return out;
    }
    if (const auto restyled = restyle(text, data)) {
        // (One of two may be meant so.)
        const size_t few = restyled->places.size() + restyled->left;
        if (few > 0 && restyled->sentences >= 3 * few) {
            for (const auto &place : restyled->places) {
                out.push_back({place.begin, place.length, place.instead, "文体の混在"});
            }
        }
    }
    const auto words = notation ? findWords(text, data) : std::nullopt;
    if (words) {
        const SegmentData segments{data.dictionary, data.connection, nullptr, data.user};
        for (const auto &group : notation->groups()) {
            struct Use {
                const ReadWord *word;
                size_t form;
            };
            std::vector<Use> uses;
            std::vector<size_t> times(group.forms.size());
            std::vector<Notation> only;
            for (size_t f = 0; f < group.forms.size(); ++f) {
                only.push_back(Notation::preferring(group, f));
            }
            auto as = [&](const ReadWord &word, size_t form) {
                return only[form].applyToWord(toU8(text.substr(word.begin, word.end - word.begin)),
                                              toU8(word.reading), word.lid, word.rid,
                                              text.substr(0, word.begin), text.substr(word.end),
                                              segments);
            };
            for (const auto &word : *words) {
                if (!word.known || word.lid < 0) {
                    continue;
                }
                const std::string written = toU8(text.substr(word.begin, word.end - word.begin));
                std::optional<size_t> form;
                size_t others = 0;
                for (size_t f = 0; f < group.forms.size(); ++f) {
                    if (as(word, f) != written) {
                        ++others;
                    } else if (!form) {
                        form = f;
                    }
                }
                if (form && others > 0) {
                    uses.push_back({&word, *form});
                    ++times[*form];
                }
            }
            if (std::count_if(times.begin(), times.end(), [](size_t n) { return n > 0; }) < 2) {
                continue;
            }
            // As the user prefers it, as most are, or as the first is.
            size_t wanted = uses.front().form;
            for (size_t f = 0; f < times.size(); ++f) {
                wanted = times[f] > times[wanted] ? f : wanted;
            }
            wanted = group.preferred.value_or(wanted);
            for (const auto &use : uses) {
                if (use.form != wanted) {
                    out.push_back({use.word->begin, use.word->end - use.word->begin,
                                   toU32(as(*use.word, wanted)), "表記の混在"});
                }
            }
        }
    }
    std::sort(out.begin(), out.end(),
              [](const Homophone &a, const Homophone &b) { return a.begin < b.begin; });
    return out;
}

} // namespace aster
