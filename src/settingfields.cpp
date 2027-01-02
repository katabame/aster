#include "settingfields.h"

#include "chordtiming.h"

#include "apps.h"
#include "assistanttext.h"
#include "keymap.h"

#include <algorithm>
#include <charconv>
#include <iterator>
#include <vector>

namespace aster {

namespace {

#ifdef _WIN32
constexpr bool kWindows = true;
#else
constexpr bool kWindows = false;
#endif

enum class On { Both, Windows, Linux };

struct Row {
    SettingField field;
    On on = On::Both;
    const char *linuxLabel = nullptr; // where the names of applications differ
};

using P = SettingsPage;
using K = SettingKind;

constexpr Row kRows[] = {
    {{P::Input, K::KanaInput, "KanaInput", "入力方式", "false"}},
    {{P::Input, K::KanaLayout, "KanaLayout", "自分のかな配列", ""}},
    {{P::Input, K::RomajiTable, "RomajiTable", "ローマ字表", ""}},
    {{P::Input, K::Check, "KeepRepeatedLetters",
      "同じ子音を 3 つ以上重ねたら「っ」にしない（wwww はそのまま、gakkou は がっこう）", "false"}},
    {{P::Input, K::Check, "ChordInput",
      "ローマ字のキーを同時に押して入力する（K+O → こ。AZIK では使えません）", "false"}},
    {{P::Input, K::ChordTable, "ChordTable", "同時押しの表", ""}},
    {{P::Input, K::Text, "ChordTiming", "同時押しの判定（ミリ秒。空なら標準。「指に合わせる」で決まる）", ""}},
    {{P::Input, K::Check, "ThumbShift", "親指シフト（NICOLA）で入力する", "false"}},
    {{P::Input, K::Key, "ThumbLeftKey", "左親指キー", "Muhenkan"}},
    {{P::Input, K::Key, "ThumbRightKey", "右親指キー（US 配列では space など）", "Henkan"}},
    {{P::Input, K::Number, "ThumbShiftTime", "親指シフトで同時とみなす時間（ミリ秒）", "100", 20, 500}},
    {{P::Input, K::Check, "CorrectTypos", "打ち間違いと覚え間違いを直した候補を出す（arigatuo → ありがとう、あぼがど → アボカド）",
      "true"}},
    {{P::Input, K::Check, "CorrectKeyShift", "手が 1 キー横にずれた入力を補正する（lupijs → きょうは）",
      "true"}},
    {{P::Input, K::Check, "CorrectEnglish",
      "かなのまま打った英単語を見分ける（へっぉ → hello、ぎてゅbに → githubに）", "true"}},
    {{P::Input, K::Check, "KeepTyped",
      "URL・ファイル名・数字の記号を打ったとおりに入れる（https://…、main.cpp、3.14）", "true"}},
    {{P::Input, K::Check, "EnableEnglishCompletion", "英単語を補完する（Shift+英字で始めた語）", "true"}},
    {{P::Input, K::Check, "EnableEmojiShortcodes", "絵文字コードを使う（:+1: や :smile:）", "true"}},

    {{P::Conversion, K::Check, "UseContext", "カーソルの前の文章を変換に使う", "true"}},
    {{P::Conversion, K::Check, "EnableNames", "固有名詞の辞書を使う（人名、作品名、地名など）", "true"}},
    {{P::Conversion, K::Check, "LiveConversion", "ライブ変換（入力しながら変換する）", "false"}},
    {{P::Conversion, K::Check, "CommitOnPeriod", "ライブ変換中に 。！？ を打つと確定する", "false"}},
    {{P::Conversion, K::Check, "EnablePrediction", "入力中に予測候補を出す", "true"}},
    {{P::Conversion, K::Number, "NumPredictions", "予測候補の数", "4", 1, 9}},
    {{P::Conversion, K::Check, "PredictNext", "確定した後に、続きの言葉を出す（Tab で選ぶ）", "false"}},
    {{P::Conversion, K::Check, "PredictPhrases", "分けて確定した文を 2 回書いたら、文全体を予測に出す",
      "false"}},
    {{P::Conversion, K::Check, "HintHomophones",
      "ライブ変換で迷った同音語を、打っている間に知らせる", "false"}},
    {{P::Conversion, K::Check, "CheckHomophones", "同音の誤変換らしい語を、確定した後に知らせる",
      "false"}},
    {{P::Conversion, K::Text, "Profile", "プロフィール（変換の参考にする。例: 山田/エンジニア）", ""}},
    {{P::Conversion, K::Text, "AppProfiles",
      "アプリごとのプロフィール（例: Code.exe = 山田/エンジニア; OUTLOOK.EXE = 山田/営業）", ""},
     On::Both,
     "アプリごとのプロフィール（例: foot, code = 山田/エンジニア; thunderbird = 山田/営業）"},

    {{P::Model, K::Number, "NumCandidates", "モデルが出す候補の数", "6", 1, 16}},
    {{P::Model, K::Number, "BeamWidth", "探索の幅（大きいほど遅い）", "6", 1, 16}},
    {{P::Model, K::Number, "Threads", "変換に使うスレッド数（0: 自動）", "0", 0, 64}},
    {{P::Model, K::Check, "UseGpu", "変換に GPU を使う（Vulkan。使えないときは CPU で動く）",
      "false"}},
    {{P::Model, K::Check, "UseLanguageModel",
      "言語モデルで候補を並べ直す（同音語の取り違えを減らす。モデルの取得が必要）", "false"}},

    {{P::Candidates, K::Number, "PageSize", "1 ページの候補の数", "9", 1, 10}},
    {{P::Candidates, K::Check, "ShowMeanings", "選んでいる候補の意味を表示する", "true"}},
    {{P::Candidates, K::Check, "ShowMeaningList", "候補の横に短い意味を並べる（同音異義語の使い分け）",
      "true"}},
    {{P::Candidates, K::Check, "EnableEmoji", "絵文字を候補に出す", "true"}},
    {{P::Candidates, K::Check, "EnableSymbols", "記号と顔文字を候補に出す（ひだり → ←）", "true"}},
    {{P::Candidates, K::Check, "EnableSingleKanji", "単漢字と旧字体を候補に出す（あい → 藍）", "true"}},
    {{P::Candidates, K::Check, "EnableKanjiParts", "部品の名前で漢字を探す（さんずいあお → 清）",
      "true"}},
    {{P::Candidates, K::Check, "EnableDateTime", "日付と時刻を候補に出す（きょう → 2026/12/16）",
      "true"}},
    {{P::Candidates, K::Check, "EnableCalculator",
      "計算の結果と数字の書き方を候補に出す（12*3= → 36）", "true"}},
    {{P::Candidates, K::Check, "EnablePostalCode",
      "郵便番号の住所を候補に出す（1000001 → 東京都千代田区千代田）", "true"}},
    {{P::Candidates, K::Check, "EnableTranslations", "英訳を候補に出す（りんご → apple）", "true"}},
    {{P::Candidates, K::Check, "EnableRomaji", "ローマ字を候補に出す（とうきょう → Tokyo）", "true"}},
    {{P::Candidates, K::Choice, "FuriganaStyle", "ふりがなの形", "paren"}},

    {{P::Style, K::Choice, "Punctuation", "句読点", "、。"}},
    {{P::Style, K::Check, "HalfWidthSymbols", "！？〜 を半角（! ? ~）で入力する", "false"}},
    {{P::Style, K::Text, "Symbols",
      "この形で書く記号（全角か半角のどちらかを並べる。例: （）：!?）", ""}},
    {{P::Style, K::Check, "WaveDash", "全角のチルダ（～）を波ダッシュ（〜）にする", "false"}},
    {{P::Style, K::Check, "FullWidthSpace", "Space で全角の空白を入れる", "true"}},
    {{P::Style, K::Check, "KeypadDirect", "何も入力していないとき、テンキーの数字は変換せずにそのまま入れる", "false"},
     On::Windows},
    {{P::Style, K::Choice, "AlnumWidth", "数字と英字の幅", "keep"}},
    {{P::Style, K::Choice, "NumberStyle", "数の書き方（三人、二十分前）", "keep"}},
    {{P::Style, K::Choice, "LatinNames", "略語と製品名（えーぴーあい）", "all"}},
    {{P::Style, K::Check, "SpaceAroundAlnum", "日本語と英数字の間に空白を入れる（日本語と Linux）",
      "false"}},
    {{P::Style, K::Check, "AutoCloseBrackets", "かっこを閉じる（「 → 「」。カーソルは間に置く）",
      "false"}},

    {{P::Notation, K::Text, "Notation", "先に出す表記（例: ください, できる, 子ども）", ""}},

    // (The numbers are kMinCandidatePoints and kMaxCandidatePoints.)
    {{P::View, K::Number, "CandidateFontSize", "文字の大きさ（ポイント）", "12", 8, 32}, On::Windows},
    {{P::View, K::Font, "CandidateFont", "フォント", "Yu Gothic UI"}, On::Windows},
    {{P::View, K::ColorScheme, "ColorScheme", "配色", "system"}, On::Windows},
    {{P::View, K::Color, "ColorBackground", "背景", ""}, On::Windows},
    {{P::View, K::Color, "ColorText", "文字", ""}, On::Windows},
    {{P::View, K::Color, "ColorSelected", "選んでいる候補の背景", ""}, On::Windows},
    {{P::View, K::Color, "ColorSelectedText", "選んでいる候補の文字", ""}, On::Windows},
    {{P::View, K::Color, "ColorComment", "番号と注釈", ""}, On::Windows},
    {{P::View, K::Color, "ColorBorder", "枠", ""}, On::Windows},

    {{P::Words, K::Check, "SuggestWords", "続けて 3 回打った 2 語を、1 つの語として登録するか尋ねる",
      "false"}},
    {{P::Words, K::Text, "AppDictionaries",
      "特定のアプリだけで使う辞書（例: Code.exe = programming; WINWORD.EXE = 医療, 法律）", ""},
     On::Both,
     "特定のアプリだけで使う辞書（例: code = programming; soffice.bin = 医療, 法律）"},

    {{P::Learning, K::Check, "EnableLearning", "選んだ候補を学習する", "true"}},
    {{P::Learning, K::Text, "SyncFolder",
      "学習とユーザー辞書をほかの端末と共有するフォルダー（Syncthing などで同期しているもの。空なら共有しない）",
      ""}},
    {{P::Learning, K::Text, "NoLearningApps", "学習しないアプリ（例: KeePassXC.exe）", ""},
     On::Both,
     "学習しないアプリ（例: keepassxc）"},

    {{P::Assistant, K::Text, "AssistantUrl",
      "LLM のサーバー（このパソコンのもの。例: http://localhost:11434。空なら使わない）", ""}},
    {{P::Assistant, K::Text, "AssistantModel",
      "LLM のモデルの名前（例: qwen3.6。空ならサーバーの一覧の最初のもの）", ""}},
    {{P::Assistant, K::Text, "AssistantCommands",
      "LLM への自分の指示（例: 敬語 = 取引先への敬語にする; 要約 = 1 文に要約する）", ""}},

    {{P::Apps, K::Text, "OffApps", "オフで始めるアプリ（例: Code.exe, WindowsTerminal.exe）", ""},
     On::Both,
     "オフで始めるアプリ（例: firefox, foot）"},
    {{P::Apps, K::Text, "AsciiFields",
      "オフで始める入力欄（email: メール、tel: 電話番号、number: 数字、url: URL、none: 使わない）",
      "email, tel, number"}},
    {{P::Apps, K::Text, "EscapeOffApps", "Esc でオフにするアプリ（例: gvim.exe, WindowsTerminal.exe）",
      ""},
     On::Both,
     "Esc でオフにするアプリ（例: foot, gvim）"},
    {{P::Apps, K::Text, "CommandApps",
      "行の先頭の / をコマンドとしてそのまま打つアプリ（terminal は端末すべて、none は使わない。例: terminal, Discord.exe）",
      "terminal"},
     On::Both,
     "行の先頭の / をコマンドとしてそのまま打つアプリ（terminal は端末すべて、none は使わない。例: terminal, discord）"},
    {{P::Apps, K::Text, "CheckBeforeSend",
      "Enter で送る前に誤変換を調べるアプリ（terminal は端末すべて。例: Discord.exe, Slack.exe）", ""},
     On::Both,
     "Enter で送る前に誤変換を調べるアプリ（terminal は端末すべて。例: discord, slack）"},
    {{P::Apps, K::Text, "AppSettings",
      "アプリごとの設定（例: WINWORD.EXE = LiveConversion=false, Punctuation=，．）", ""},
     On::Both,
     "アプリごとの設定（例: foot = LiveConversion=false, Punctuation=，．）"},

    {{P::Usage, K::Check, "KeepUsage",
      "入力した文字数、変換の回数、打つ速さを日ごとに記録する（文章は記録しない）", "false"}},

    {{P::Updates, K::Check, "CheckForUpdates",
      "新しい版を確認して知らせる（1 時間に 1 回、GitHub に問い合わせる）", "true"}},

    {{P::Other, K::Check, "ShowMode",
      "オン・オフを切り替えたとき、カーソルのそばに あ か A を少しの間だけ表示する", "true"},
     On::Windows},
    {{P::Other, K::Check, "AutoBackup",
      "週に 1 回、設定・辞書・学習した候補のバックアップを自動で作る（このパソコンの中に、5 つまで）", "true"}},
    {{P::Other, K::Check, "DiscordPresence",
      "Discord のプロフィールに Aster を使っていることを表示する（今日の回数つき。文章は送らない）",
      "false"}},
    {{P::Other, K::Check, "DiscordAlways", "入力していないときも Discord に表示する", "false"}},
    {{P::Other, K::Check, "DiscordSpeed", "Discord に打つ速さも表示する（毎分の文字数）", "false"}},
    {{P::Other, K::Text, "DiscordClientId", "Discord の Application ID（空なら Aster のもの）", ""}},
    {{P::Other, K::Text, "ModelPath", "Zenz のモデル（.gguf）のパス（空なら自動で探す）", ""}, On::Linux},
    {{P::Other, K::Text, "DictionaryPath", "辞書のパス（空なら自動で探す）", ""}, On::Linux},
};

constexpr SettingChoice kKanaInputs[] = {{"false", "ローマ字入力"}, {"true", "かな入力（JIS 配列）"}};
constexpr SettingChoice kFuriganaStyles[] = {
    {"paren", "学校（がっこう）"}, {"html", "<ruby>（HTML）"}, {"aozora", "｜学校《がっこう》"}};
constexpr SettingChoice kPunctuations[] = {
    {"、。", "、。"}, {"，．", "，．"}, {"，。", "，。"}, {"、．", "、．"}};
constexpr SettingChoice kAlnumWidths[] = {
    {"keep", "変えない"}, {"half", "半角にそろえる"}, {"full", "全角にそろえる"}};
constexpr SettingChoice kNumberStyles[] = {
    {"keep", "変えない"}, {"arabic", "算用数字にそろえる（3人）"}, {"kanji", "漢数字にそろえる（三人）"}};
constexpr SettingChoice kLatinNames[] = {
    {"all", "英字を先に出す（API、Discord）"},
    {"abbreviations", "略語だけ英字を先に出す（API）"},
    {"none", "変えない"}};
constexpr SettingChoice kColorSchemes[] = {
    {"system", "Windows に合わせる"}, {"light", "ライト"}, {"dark", "ダーク"}};

const std::vector<SettingField> &fieldsHere() {
    static const std::vector<SettingField> fields = [] {
        std::vector<SettingField> out;
        for (const Row &row : kRows) {
            if (row.on == On::Both || (row.on == On::Windows) == kWindows) {
                out.push_back(row.field);
                if (!kWindows && row.linuxLabel) {
                    out.back().label = row.linuxLabel;
                }
            }
        }
        return out;
    }();
    return fields;
}

std::string quoted(std::string_view text) { return "「" + std::string(text) + "」"; }

} // namespace

const char *nameOf(SettingsPage page) {
    switch (page) {
    case P::Input: return "入力";
    case P::Conversion: return "変換";
    case P::Model: return "モデル";
    case P::Candidates: return "候補";
    case P::Style: return "文字の書き方";
    case P::Notation: return "表記";
    case P::View: return "候補ウィンドウ";
    case P::Keys: return "キー";
    case P::Words: return "ユーザー辞書";
    case P::Blocked: return "候補に出さない語";
    case P::Learning: return "学習";
    case P::Assistant: return "LLM で書き換え";
    case P::Apps: return "アプリごと";
    case P::Usage: return "入力の記録";
    case P::Updates: return "更新";
    case P::Diagnosis: return "診断";
    case P::Other: return "その他";
    case P::Data: return "データ";
    }
    return "";
}

std::span<const SettingField> settingFields() { return fieldsHere(); }

const SettingField *settingField(std::string_view key) {
    const auto &fields = fieldsHere();
    const auto it = std::find_if(fields.begin(), fields.end(),
                                 [key](const SettingField &field) { return key == field.key; });
    return it == fields.end() ? nullptr : &*it;
}

std::string settingLabel(std::string_view key) {
    const SettingField *field = settingField(key);
    return field ? field->label : "";
}

std::span<const SettingChoice> choicesOf(const SettingField &field) {
    const std::string_view key = field.key;
    if (key == "KanaInput") {
        return kKanaInputs;
    }
    if (key == "FuriganaStyle") {
        return kFuriganaStyles;
    }
    if (key == "Punctuation") {
        return kPunctuations;
    }
    if (key == "NumberStyle") {
        return kNumberStyles;
    }
    if (key == "LatinNames") {
        return kLatinNames;
    }
    if (key == "AlnumWidth") {
        return kAlnumWidths;
    }
    if (key == "ColorScheme") {
        return kColorSchemes;
    }
    return {};
}

std::string settingProblem(const SettingField &field, const std::string &value) {
    if (value.empty()) {
        return {}; // (the default, or none)
    }
    const std::string_view key = field.key;
    if (field.kind == K::Number) {
        int n = 0;
        const char *end = value.data() + value.size();
        const auto [at, error] = std::from_chars(value.data(), end, n);
        if (error != std::errc() || at != end || n < field.min || n > field.max) {
            return quoted(field.label) + "は " + std::to_string(field.min) + " から " +
                   std::to_string(field.max) + " までの数にしてください。";
        }
    }
    if (field.kind == K::Key && !parseKeyBinding(value)) {
        return quoted(value) + "というキーはありません。";
    }
    if (key == "ChordTiming" && !ChordTiming::parse(value)) {
        return "同時押しの判定は、5 から 500 までの 6 つの数を、カンマで区切って書いてください。\n"
               "「指に合わせる」で決めるか、空にすると標準に戻ります。";
    }
    if (key == "AssistantUrl" && !assistantAddress(value)) {
        return quoted(value) + "は使えません。\nこのパソコンで動いているサーバーの URL を書いてください"
                               "（例: http://localhost:11434）。ほかのパソコンには、文章を送りません。";
    }
    if (key == "AssistantModel" && runsElsewhere(value)) {
        return quoted(value) + "は使えません。\nollama が、文章をこのパソコンの外に送るモデルです。"
                               "このパソコンで動くモデルの名前を書いてください。";
    }
    if (key == "AppSettings") {
        if (const auto unknown = unknownAppSettings(value); !unknown.empty()) {
            return quoted(unknown[0]) +
                   "が分かりません。\n「アプリ = 設定=値, 設定=値; アプリ = …」の形で書いてください。"
                   "変えられるのは、次の設定です。\n" +
                   appSettingNames();
        }
    }
    return {};
}

} // namespace aster
