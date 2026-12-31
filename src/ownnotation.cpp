#include "ownnotation.h"

#include "furigana.h"
#include "kana.h"
#include "utf8.h"

#include <algorithm>
#include <array>
#include <iterator>
#include <span>
#include <string_view>

namespace aster {

namespace {

constexpr size_t kLongest = 40; // characters of a text
constexpr const char *kWritten = "＊ー", *kOmitted = "＊";

// Words from English that are written with and without the long vowel at their end. (By the
// dictionary alone that cannot be told: ドラマ and ドラマー, マント and マントー.)
constexpr const char32_t *kLongVowels[] = {
    U"アクセラレーター", U"アクチュエーター", U"アダプター", U"アドミニストレーター",
    U"アナライザー", U"アンインストーラー", U"イテレーター", U"インジケーター", U"インストーラー",
    U"インタープリター", U"インバーター", U"エディター", U"エミュレーター", U"エンコーダー",
    U"オシレーター", U"カテゴリー", U"キャパシター", U"コネクター", U"コプロセッサー",
    U"コンストラクター", U"コンデンサー", U"コントローラー", U"コンバーター", U"コンパイラー",
    U"コンピューター", U"サーバー", U"シミュレーター", U"ジェネレーター", U"スキャナー",
    U"スケジューラー", U"セレクター", U"センサー", U"デコーダー", U"デコンパイラー",
    U"デストラクター", U"デバッガー", U"トランジスター", U"トランスレーター", U"ハンドラー",
    U"バッファー", U"バリデーター", U"パーサー", U"パラメーター", U"フィルター", U"フォルダー",
    U"フォーマッター", U"フッター", U"ブラウザー", U"プリンター", U"プログラマー", U"プロセッサー",
    U"プロッター", U"プロバイダー", U"ヘッダー", U"ポインター", U"メモリー", U"ユーザー",
    U"ライブラリー", U"リカバリー", U"ルーター", U"レイヤー", U"レギュレーター", U"レンダラー",
    U"ローダー",
};
// Those that hardly anyone writes without it outside of manuals (自動車メーカ, 図書館のカウンタ): it is
// only added.
constexpr const char32_t *kOnlyWritten[] = {
    U"イコライザー", U"エクスプローラー", U"エスカレーター", U"エレベーター", U"オブザーバー",
    U"オペレーター", U"カウンター", U"カレンダー", U"クラスター", U"サプライヤー", U"シャッター",
    U"スピーカー", U"スペーサー", U"タイマー", U"チャプター", U"ディレクター", U"デザイナー",
    U"デベロッパー", U"トランシーバー", U"トランスミッター", U"ドライバー", U"ナビゲーター",
    U"バイブレーター", U"バッテリー", U"ヒーター", U"ファクトリー", U"ブロードキャスター",
    U"プレーヤー", U"プレイヤー", U"プロジェクター", U"ヘルパー", U"マスター", U"マネージャー",
    U"メーカー", U"モーター", U"モニター", U"ラジエーター", U"リスナー", U"リピーター",
    U"レシーバー",
};
// And with it: it is only left out.
constexpr const char32_t *kOnlyOmitted[] = {
    U"キャプチャー", U"クエリー", U"セキュリティー", U"ディレクトリー", U"プロパティー",
    U"ユーティリティー", U"リポジトリー",
};
// Others that end like one of them.
constexpr std::u32string_view kOtherWords[] = {U"スプリンター", U"スレイヤー", U"フレイヤー", U"リレイヤー",
                                               U"プレイヤー",   U"スプレイヤー", U"センサーバー"};
// What stands before them, of one or two letters. (ハマスタ and フレイヤ are no マスタ and レイヤ.)
constexpr std::u32string_view kPrefixes[] = {
    U"アン", U"イン", U"エア", U"オフ", U"オン", U"カー", U"ガス", U"キー", U"コア", U"ゴム", U"サブ", U"セル",
    U"ドア", U"バー", U"バス", U"ピン", U"フル", U"プリ", U"プレ", U"プロ", U"マイ", U"ミニ", U"リア"};

enum class Kind { Katakana, Hiragana, Kanji, Other };
Kind kindOf(char32_t c) {
    return (c >= U'ァ' && c <= U'ヺ') || c == U'ー' ? Kind::Katakana
           : c >= U'ぁ' && c <= U'ゖ'                ? Kind::Hiragana
           : hasKanji(std::u32string_view(&c, 1))    ? Kind::Kanji
                                                     : Kind::Other;
}

bool isHiragana(std::u32string_view text) {
    return std::all_of(text.begin(), text.end(), [](char32_t c) { return kindOf(c) == Kind::Hiragana; });
}

// Of a verb or an adjective and another way to write it, what stays however it ends: 行な and 行
// of 行なう and 行う.
std::optional<std::pair<std::u32string, std::u32string>> stemsOf(const std::u32string &other,
                                                                 const std::u32string &preferred) {
    constexpr std::u32string_view kEnds = U"うくぐすつぬぶむるい";
    if (other.size() < 2 || preferred.size() < 2 || other.back() != preferred.back() ||
        kEnds.find(other.back()) == std::u32string_view::npos ||
        std::none_of(other.begin(), other.end(), [](char32_t c) { return kindOf(c) == Kind::Kanji; })) {
        return std::nullopt;
    }
    return std::pair(other.substr(0, other.size() - 1), preferred.substr(0, preferred.size() - 1));
}

std::vector<std::string> split(std::string_view text, std::u32string_view separators) {
    std::vector<std::string> out;
    std::u32string part;
    for (const char32_t c : toU32(std::string(text)) + separators.front()) {
        if (separators.find(c) == std::u32string_view::npos) {
            part += c;
            continue;
        }
        const size_t begin = part.find_first_not_of(U" 　");
        if (begin != std::u32string::npos) {
            out.push_back(toU8(part.substr(begin, part.find_last_not_of(U" 　") - begin + 1)));
        }
        part.clear();
    }
    return out;
}

bool usable(const std::string &text) {
    return !text.empty() && text.front() != '#' && toU32(text).size() <= kLongest &&
           std::none_of(text.begin(), text.end(), [](char c) { return static_cast<unsigned char>(c) < 0x20; });
}

} // namespace

void OwnNotation::assign(std::string_view text) {
    *this = OwnNotation();
    if (text.starts_with("\xEF\xBB\xBF")) { // (Notepad)
        text.remove_prefix(3);
    }
    while (!text.empty()) {
        std::string_view line = text.substr(0, text.find('\n'));
        text.remove_prefix(std::min(text.size(), line.size() + 1));
        if (!line.empty() && line.back() == '\r') {
            line.remove_suffix(1);
        }
        if (line.empty() || line.front() == '#') {
            comments_.emplace_back(line);
            continue;
        }
        const auto fields = split(line, U"\t");
        if (fields.size() == 2 && fields[0] == kWritten && fields[1] == kOmitted) {
            longVowel_ = LongVowel::Written;
        } else if (fields.size() == 2 && fields[0] == kOmitted && fields[1] == kWritten) {
            longVowel_ = LongVowel::Omitted;
        } else if (fields.size() > 1 && std::all_of(fields.begin(), fields.end(), usable)) {
            Pair pair{fields[0], {fields.begin() + 1, fields.end()}};
            std::erase(pair.others, pair.preferred);
            if (!pair.others.empty()) {
                pairs_.push_back(std::move(pair));
            }
        }
    }
}

std::optional<OwnNotation> OwnNotation::load(const std::string &path) {
    OwnNotation own;
    std::error_code ec;
    if (path.empty() || !std::filesystem::exists(pathFromUtf8(path), ec)) {
        return own;
    }
    const auto text = fileContents(pathFromUtf8(path));
    if (!text) {
        return std::nullopt;
    }
    own.assign(*text);
    return own;
}

std::string OwnNotation::text() const {
    std::string out;
    for (const auto &line : comments_) {
        out += line + "\n";
    }
    if (longVowel_ != LongVowel::Any) {
        const bool written = longVowel_ == LongVowel::Written;
        out += std::string(written ? kWritten : kOmitted) + "\t" + (written ? kOmitted : kWritten) + "\n";
    }
    for (const Pair &pair : pairs_) {
        out += pair.preferred;
        for (const auto &other : pair.others) {
            out += "\t" + other;
        }
        out += "\n";
    }
    return out;
}

OwnNotation::Problem OwnNotation::set(std::optional<size_t> index, const std::string &preferred,
                                      const std::string &others) {
    const auto wanted = split(preferred, U"\t");
    Pair pair{wanted.size() == 1 ? wanted[0] : std::string(), split(others, U",、，/／\t")};
    if (wanted.empty() || pair.others.empty()) {
        return Problem::Empty;
    }
    if (!usable(pair.preferred) || !std::all_of(pair.others.begin(), pair.others.end(), usable) ||
        pair.preferred == kWritten || pair.preferred == kOmitted) {
        return Problem::Text;
    }
    if (std::count(pair.others.begin(), pair.others.end(), pair.preferred) > 0) {
        return Problem::Same;
    }
    for (size_t i = 0; i < pairs_.size(); ++i) {
        const Pair &there = pairs_[i];
        auto has = [&there](const std::string &text) {
            return std::count(there.others.begin(), there.others.end(), text) > 0;
        };
        // (Nor may one of them be what another one takes the place of: it would not end.)
        if (i != index && (has(pair.preferred) || std::any_of(pair.others.begin(), pair.others.end(), has) ||
                           std::count(pair.others.begin(), pair.others.end(), there.preferred) > 0)) {
            return Problem::Taken;
        }
    }
    if (index && *index < pairs_.size()) {
        pairs_[*index] = std::move(pair);
    } else {
        pairs_.push_back(std::move(pair));
    }
    return Problem::None;
}

void OwnNotation::remove(size_t index) {
    if (index < pairs_.size()) {
        pairs_.erase(pairs_.begin() + static_cast<std::ptrdiff_t>(index));
    }
}

std::u32string OwnNotation::apply(std::u32string_view text, const Words &words,
                                  size_t *changed) const {
    if (empty() || text.empty()) {
        return std::u32string(text);
    }
    // Where words may begin and end.
    std::vector<bool> cut(text.size() + 1, words.empty());
    cut.front() = cut.back() = true;
    for (const auto &word : words) {
        cut[std::min(word.begin, text.size())] = cut[std::min(word.end, text.size())] = true;
    }
    for (size_t i = 1; i < text.size(); ++i) {
        const Kind before = kindOf(text[i - 1]), after = kindOf(text[i]);
        const bool katakana = before == Kind::Katakana && after == Kind::Katakana;
        if (words.empty()) {
            cut[i] = before != after;
        } else if ((before == Kind::Katakana) != (after == Kind::Katakana)) {
            cut[i] = true;
        } else if (katakana && text[i] == U'ー') {
            cut[i] = false; // (サーバー is not サーバ and something)
        }
    }
    struct Rule {
        std::u32string from, to;
        bool stem = false;
    };
    std::vector<Rule> rules;
    for (const Pair &pair : pairs_) {
        const std::u32string to = toU32(pair.preferred);
        for (const auto &other : pair.others) {
            const std::u32string from = toU32(other);
            rules.push_back({from, to});
            if (auto stems = stemsOf(from, to)) {
                rules.push_back({std::move(stems->first), std::move(stems->second), true});
            }
        }
    }
    if (longVowel_ != LongVowel::Any) {
        auto add = [&](std::span<const char32_t *const> words) {
            for (const std::u32string word : words) {
                const std::u32string without = word.substr(0, word.size() - 1);
                rules.push_back(longVowel_ == LongVowel::Written ? Rule{without, word} : Rule{word, without});
            }
        };
        add(kLongVowels);
        add(longVowel_ == LongVowel::Written ? std::span<const char32_t *const>(kOnlyWritten)
                                             : std::span<const char32_t *const>(kOnlyOmitted));
    }
    std::stable_sort(rules.begin(), rules.end(),
                     [](const Rule &a, const Rule &b) { return a.from.size() > b.from.size(); });
    // 行った may be of 行う and of 行く: 行なった is only written for おこなった.
    auto isReadSo = [&](size_t at, const Rule &rule) {
        const auto word =
            std::find_if(words.begin(), words.end(), [at](const Word &w) { return w.begin == at; });
        const size_t end = at + rule.from.size();
        return rule.to.size() <= rule.from.size() ||
               (word != words.end() && !word->reading.empty() && word->end >= end &&
                alignsWithReading(rule.to + std::u32string(text.substr(end, word->end - end)),
                                  word->reading, true));
    };
    std::u32string out;
    size_t count = 0;
    for (size_t at = 0; at < text.size();) {
        const Rule *found = nullptr;
        // (A word of katakana may be the end of a longer one: ファイルサーバ.)
        size_t before = at;
        while (before > 0 && !cut[before] && kindOf(text[before - 1]) == Kind::Katakana) {
            --before;
        }
        const auto prefix = text.substr(before, at - before);
        const bool inKatakana =
            kindOf(text[at]) == Kind::Katakana && text[at] != U'ー' &&
            (prefix.size() > 2 ||
             std::find(std::begin(kPrefixes), std::end(kPrefixes), prefix) != std::end(kPrefixes));
        for (const Rule &rule : rules) {
            const size_t end = at + rule.from.size();
            if (end > text.size() || text.substr(at, rule.from.size()) != rule.from) {
                continue;
            }
            const auto upTo = text.substr(before, end - before);
            const bool begins =
                cut[at] || (inKatakana && rule.from.size() > 2 &&
                            std::none_of(std::begin(kOtherWords), std::end(kOtherWords),
                                         [&](std::u32string_view other) { return upTo.ends_with(other); }));
            size_t next = end;
            while (rule.stem && next < text.size() && !cut[next]) {
                ++next;
            }
            const bool ends = rule.stem ? isHiragana(text.substr(end, next - end)) &&
                                              (next > end || isHiragana(rule.from.substr(rule.from.size() - 1)))
                                        : static_cast<bool>(cut[end]);
            const bool already = rule.to.size() > rule.from.size() && text.substr(at).starts_with(rule.to);
            if (begins && ends && !already && (!rule.stem || isReadSo(at, rule))) {
                found = &rule;
                break;
            }
        }
        if (found) {
            out += found->to;
            at += found->from.size();
            ++count;
        } else {
            out += text[at++];
        }
    }
    if (changed) {
        *changed += count;
    }
    return out;
}

std::string ownNotationMessage(OwnNotation::Problem problem) {
    using P = OwnNotation::Problem;
    switch (problem) {
    case P::None: return {};
    case P::Empty: return "先に出す形と、ほかの形の両方を書いてください。";
    case P::Same: return "先に出す形と同じものが、ほかの形にもあります。";
    case P::Taken: return "同じ語が、ほかの行にあります。1 つの語は、1 つの行にまとめてください。";
    case P::Text: return "使えない文字があるか、長すぎます（40 文字まで。# では始められません）。";
    }
    return {};
}

std::string othersOf(const OwnNotation::Pair &pair) {
    std::string out;
    for (const auto &other : pair.others) {
        out += (out.empty() ? "" : "、") + other;
    }
    return out;
}

} // namespace aster
