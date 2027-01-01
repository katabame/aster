#include "textslips.h"

#include "kana.h"
#include "lattice.h"
#include "letters.h"
#include "utf8.h"

#include <algorithm>
#include <cmath>
#include <optional>
#include <string>

namespace aster {

namespace {

constexpr size_t kNone = static_cast<size_t>(-1);

bool isHiragana(char32_t c) { return (c >= U'ぁ' && c <= U'ゔ') || c == U'ー'; }
bool isSmallLetter(char32_t c) { return c >= U'a' && c <= U'z'; }

bool isOld(char32_t c) { return c == U'ゐ' || c == U'ゑ'; } // (なゐ: nothing is known of those)

constexpr std::pair<char32_t, std::u32string_view> kNeverPairs[] = {
    {U'が', U"をはにでへも"}, {U'を', U"がはにでへの"}, {U'は', U"がをにでへのも"},
    {U'に', U"をが"},         {U'へ', U"をにが"},       {U'で', U"をがに"},
    {U'も', U"をがに"}};

// A slip is told of if it is so much likelier (more, if it may be nearly anything: another kana),
// its words cost so much less, and both together (in thousands) are so much. Measured on
// sentences of Wikipedia and Tatoeba.
constexpr float kLeastLikelier = 5.5f, kLeastOther = 8.0f, kLeast = 8.0f, kLeastUsual = 7.0f;
constexpr int kLeastCheaper = 1000, kMostCheaper = 6000;

// A change of the sentence: text[begin, begin + length) is to be `instead`, and the same in the
// reading at `reading`.
struct Edit {
    size_t begin = 0;
    size_t length = 0;
    std::u32string instead;
    size_t reading = 0;
    const char *reason = "";
    float less = 0.0f; // how much less often that happens than the others (logarithm)
};

} // namespace

std::vector<TextSlip> textSlips(std::u32string_view sentence, const std::vector<ReadWord> &words,
                                const ReadingData &data, const TypedPlaces &places,
                                const TypedScores &scores, bool all) {
    // Which character of the reading is which kana of the text.
    std::u32string reading;
    std::vector<size_t> textAt;
    for (const auto &word : words) {
        const auto text = sentence.substr(word.begin, word.end - word.begin);
        const std::u32string plain = katakanaToHiragana(text);
        const size_t first = reading.size();
        reading += word.reading;
        textAt.resize(reading.size(), kNone);
        for (size_t i = 0; i < plain.size() && i < word.reading.size() && plain[i] == word.reading[i]; ++i) {
            textAt[first + i] = word.begin + i;
        }
        for (size_t i = 0; i < plain.size() && i < word.reading.size() &&
                           plain[plain.size() - 1 - i] == word.reading[word.reading.size() - 1 - i];
             ++i) {
            textAt[reading.size() - 1 - i] = word.end - 1 - i;
        }
    }
    auto isKana = [&](size_t r) { // (hiragana of the text)
        return r < textAt.size() && textAt[r] != kNone && isHiragana(sentence[textAt[r]]);
    };
    // (A letter between kana: しまsた.)
    auto isLeftOver = [&](size_t r) {
        return r < textAt.size() && textAt[r] != kNone && isSmallLetter(sentence[textAt[r]]) &&
               r > 0 && isKana(r - 1) && isKana(r + 1);
    };
    const auto found = places(toU8(reading));
    if (found.size() != reading.size() + 1) {
        return {};
    }
    // (Behind a kana something may have been left out, whatever follows.)
    std::vector<bool> begins(reading.size() + 1, false);
    for (size_t r = 0; const auto &word : words) {
        begins[r] = true;
        r += word.reading.size();
    }
    // Two particles that never follow each other: one of them was to go (設定がを変更).
    std::vector<bool> pairs(reading.size() + 1, false);
    for (size_t i = 1, r = words.empty() ? 0 : words[0].reading.size(); i < words.size();
         r += words[i++].reading.size()) {
        const auto isParticle = [&](const ReadWord &word) {
            return word.end == word.begin + 1 && data.connection && word.lid >= 0 &&
                   data.connection->posName(word.lid).starts_with("助詞");
        };
        pairs[r] = isParticle(words[i - 1]) && isParticle(words[i]) &&
                   std::any_of(std::begin(kNeverPairs), std::end(kNeverPairs), [&](const auto &pair) {
                       return pair.first == sentence[words[i - 1].begin] &&
                              pair.second.find(sentence[words[i].begin]) != std::u32string_view::npos;
                   });
    }
    auto isOdd = [&](size_t r) {
        const auto &here = found[r];
        // (The kana behind Latin letters and digits may be anything: UTF-8 か UTF-16.)
        const size_t at = r < textAt.size() ? textAt[r] : kNone;
        const auto isLatin = [&](size_t place) {
            return place < sentence.size() && sentence[place] < 0x80;
        };
        if (here.others.empty() || !(isKana(r) || (isKana(r - 1) && begins[r])) ||
            isOld(reading[r]) || isOld(reading[r - 1]) ||
            (at != kNone && (isLatin(at) || isLatin(at + 1) || (at > 0 && isLatin(at - 1))))) {
            return false;
        }
        if (pairs[r]) {
            return true;
        }
        // (Twice the same, or わ for は, is odd enough on its own.)
        const bool likely =
            isKana(r) && (reading[r] == reading[r - 1] || reading[r] == U'わ' || reading[r] == U'お' ||
                          reading[r] == U'え');
        const float odd = likely ? 3.5f : 5.5f, than = likely ? 2.5f : 4.0f;
        return here.logProb <= -odd && here.others.front().second - here.logProb >= than;
    };
    // What may be meant where something is odd.
    auto editsAt = [&](size_t r) {
        std::vector<Edit> edits;
        auto add = [&](size_t from, size_t length, std::u32string instead, const char *reason,
                       float less = 0.0f) {
            // (Only where the kana are next to each other in the text as well.)
            for (size_t i = from; i < from + length; ++i) {
                if (!(isKana(i) || isLeftOver(i)) || (i > from && textAt[i] != textAt[i - 1] + 1)) {
                    return;
                }
            }
            const bool here = from < textAt.size() && textAt[from] != kNone;
            if (!here && (from == 0 || !isKana(from - 1))) {
                return;
            }
            const size_t at = here ? textAt[from] : textAt[from - 1] + 1;
            edits.push_back({at, length, std::move(instead), from, reason, less});
        };
        if (isLeftOver(r)) {
            static constexpr std::pair<char32_t, std::u32string_view> kRows[] = {
                {U'k', U"かきくけこ"}, {U's', U"さしすせそ"}, {U't', U"たちつてとっ"},
                {U'n', U"なにぬねのん"}, {U'h', U"はひふへほ"}, {U'm', U"まみむめも"},
                {U'y', U"やゆよ"}, {U'r', U"らりるれろ"}, {U'w', U"わを"}, {U'g', U"がぎぐげご"},
                {U'z', U"ざじずぜぞ"}, {U'd', U"だぢづでど"}, {U'b', U"ばびぶべぼ"},
                {U'p', U"ぱぴぷぺぽ"}, {U'j', U"じ"}, {U'f', U"ふ"}};
            add(r, 1, {}, "打ち残し");
            for (const auto &[letter, row] : kRows) {
                for (const char32_t kana : letter == sentence[textAt[r]] ? row : std::u32string_view()) {
                    add(r, 1, {kana}, "打ち残し");
                }
            }
            return edits;
        }
        // (Another kana is the last thing to think of: it may be nearly any.)
        // (And without a particle or an ending it may still be a sentence, but another one.)
        constexpr float kOther = 2.5f, kTwice = -2.5f, kOnce = 3.0f, kSound = -7.0f;
        const auto &here = found[r];
        for (const size_t at : {r, r - 1}) {
            const bool twice = pairs[r] || (at > 0 && reading[at] == reading[at - 1]) ||
                               (at + 1 < reading.size() && reading[at] == reading[at + 1]);
            add(at, 1, {}, "余分な字", twice ? kTwice : kOnce);
        }
        for (const auto &[kana, odds] : here.others) {
            if (odds - here.logProb >= 2.0f) {
                add(r, 0, {kana}, "脱字");
                add(r, 1, {kana}, "打ち間違い", kOther);
            }
        }
        const auto &before = found[r - 1];
        for (size_t i = 0; i < std::min<size_t>(before.others.size(), 4); ++i) {
            if (before.others[i].first != reading[r - 1]) {
                add(r - 1, 1, {before.others[i].first}, "打ち間違い", kOther);
            }
        }
        if (reading[r] != reading[r - 1]) {
            add(r - 1, 2, {reading[r], reading[r - 1]}, "打ち間違い", kOther);
        }
        static constexpr std::pair<char32_t, char32_t> kSame[] = {
            {U'わ', U'は'}, {U'お', U'を'}, {U'え', U'へ'}, {U'ず', U'づ'}, {U'づ', U'ず'},
            {U'じ', U'ぢ'}, {U'ぢ', U'じ'}, {U'を', U'お'}, {U'は', U'わ'}, {U'へ', U'え'}};
        for (const auto &[wrong, right] : kSame) {
            for (const size_t at : {r, r - 1}) {
                if (reading[at] == wrong) {
                    add(at, 1, {right}, "かなの誤り", at == r || isOdd(at) ? kSound : 0.0f);
                }
            }
        }
        return edits;
    };
    // Where something is odd, the oddest first. (Nothing else is looked at: each costs time.)
    constexpr size_t kMostPlaces = 3;
    std::vector<size_t> odd;
    for (size_t r = 1; r < reading.size(); ++r) {
        if (isLeftOver(r) || isOdd(r)) {
            odd.push_back(r);
        }
    }
    std::stable_sort(odd.begin(), odd.end(), [&](size_t x, size_t y) {
        return isLeftOver(x) != isLeftOver(y) ? isLeftOver(x) : found[x].logProb < found[y].logProb;
    });
    odd.resize(std::min(odd.size(), kMostPlaces));
    struct Found {
        Edit edit;
        float likelier;
    };
    std::vector<Found> best;
    for (const size_t r : odd) {
        const auto edits = editsAt(r);
        if (edits.empty()) {
            continue;
        }
        // What follows tells which one is right: a few kana are enough.
        constexpr size_t kBehind = 8;
        const size_t end = std::min(reading.size(), r + kBehind);
        const bool whole = end == reading.size();
        std::vector<std::string> readings = {toU8(std::u32string_view(reading).substr(0, end))};
        for (const auto &edit : edits) {
            std::u32string other = reading.substr(0, end);
            readings.push_back(toU8(other.replace(edit.reading, edit.length, edit.instead)));
        }
        const auto likely = scores(readings, whole);
        if (likely.size() != readings.size()) {
            continue;
        }
        size_t most = 0;
        for (size_t i = 1; i < edits.size(); ++i) {
            most = likely[i + 1] - edits[i].less > likely[most + 1] - edits[most].less ? i : most;
        }
        best.push_back({edits[most], likely[most + 1] - likely[0]});
    }
    std::stable_sort(best.begin(), best.end(),
                     [](const Found &x, const Found &y) { return x.likelier > y.likelier; });
    std::vector<TextSlip> out;
    std::optional<int> before;
    for (const auto &[edit, likelier] : best) {
        const float sure = likelier - std::max(edit.less, 0.0f);
        if ((sure < (edit.less > 0.0f ? kLeastOther : kLeastLikelier) && !all) ||
            std::any_of(out.begin(), out.end(), [&, &edit = edit](const TextSlip &other) {
                return edit.begin < other.word.begin + other.word.length + 1 &&
                       other.word.begin < edit.begin + edit.length + 1;
            })) {
            continue;
        }
        std::u32string text(sentence);
        text.replace(edit.begin, edit.length, edit.instead);
        if (!before) {
            const auto ways = findWays(sentence, data, 1);
            before = ways.empty() ? 0 : ways.front().cost;
        }
        const auto ways = findWays(text, data, 1);
        // With some of the kana around it, so that one sees what is meant.
        size_t begin = edit.begin, end = edit.begin + edit.length;
        for (size_t more = 0; more < 3 && begin > 0 && sentence[begin - 1] != U'ー' &&
                              isHiragana(sentence[begin - 1]);
             ++more) {
            --begin;
        }
        for (size_t more = 0; more < 3 && end < sentence.size() && isHiragana(sentence[end]); ++more) {
            ++end;
        }
        TextSlip slip;
        slip.word = {begin, end - begin,
                     std::u32string(sentence.substr(begin, edit.begin - begin)) + edit.instead +
                         std::u32string(sentence.substr(edit.begin + edit.length,
                                                        end - edit.begin - edit.length)),
                     edit.reason};
        slip.likelier = likelier;
        slip.cheaper = ways.empty() ? 0 : *before - ways.front().cost;
        slip.less = edit.less;
        const bool leftOver = edit.less == 0.0f && isSmallLetter(sentence[edit.begin]);
        if (slip.word.instead.empty()) {
            continue; // (nothing would be there to see)
        }
        if (all || (slip.cheaper >= (leftOver ? 0 : kLeastCheaper) &&
                    sure + static_cast<float>(std::min(slip.cheaper, kMostCheaper)) / 1000.0f >=
                        (leftOver || edit.less < 0.0f ? kLeastUsual : kLeast))) {
            out.push_back(std::move(slip));
        }
    }
    return out;
}

} // namespace aster
