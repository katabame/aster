#pragma once

#include "apps.h"
#include "discord.h"
#include "keymap.h"
#include "localbackend.h"
#include "meanings.h"
#include "shortcodes.h"
#include "update.h"
#include "session.h"
#include "wordlist.h"

#include <fcitx-config/configuration.h>
#include <fcitx-config/iniparser.h>
#include <fcitx-utils/event.h>
#include <fcitx-utils/eventdispatcher.h>
#include <fcitx-utils/key.h>
#include <fcitx/action.h>
#include <fcitx/addonfactory.h>
#include <fcitx/addonmanager.h>
#include <fcitx/inputcontextproperty.h>
#include <fcitx/inputmethodengine.h>
#include <fcitx/instance.h>

#include <array>
#include <atomic>
#include <condition_variable>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <thread>
#include <vector>

namespace aster {

// The keys of an action, as Fcitx keys.
inline fcitx::KeyList defaultKeys(KeyAction action) {
    return fcitx::Key::keyListFromString(keyActions()[static_cast<size_t>(action)].defaults);
}
inline std::string keyActionDescription(KeyAction action) {
    return keyActions()[static_cast<size_t>(action)].description;
}
inline fcitx::ListConstrain<fcitx::KeyConstrain> keyConstrain() {
    return fcitx::KeyListConstrain(fcitx::KeyConstrainFlag::AllowModifierLess);
}

enum class AsterFuriganaStyle { Paren, Html, Aozora };
FCITX_CONFIG_ENUM_NAME(AsterFuriganaStyle, "paren", "html", "aozora");
enum class AsterAlnumWidth { Keep, Half, Full };
FCITX_CONFIG_ENUM_NAME(AsterAlnumWidth, "keep", "half", "full");
enum class AsterPunctuation { Japanese, Western, CommaWestern, PeriodWestern };
FCITX_CONFIG_ENUM_NAME(AsterPunctuation, "、。", "，．", "，。", "、．");

// What the choices are called in fcitx5-configtool (aster.conf has the names
// above).
struct AsterFuriganaStyleNames : fcitx::EnumAnnotation {
    static void dumpDescription(fcitx::RawConfig &config) {
        config.setValueByPath("EnumI18n/0", "学校（がっこう）");
        config.setValueByPath("EnumI18n/1", "<ruby>（HTML）");
        config.setValueByPath("EnumI18n/2", "｜学校《がっこう》");
    }
};
struct AsterAlnumWidthNames : fcitx::EnumAnnotation {
    static void dumpDescription(fcitx::RawConfig &config) {
        config.setValueByPath("EnumI18n/0", "変えない");
        config.setValueByPath("EnumI18n/1", "半角にそろえる");
        config.setValueByPath("EnumI18n/2", "全角にそろえる");
    }
};

// Which key does what while composing (the "Keys" group of aster.conf).
FCITX_CONFIGURATION(
    AsterKeyConfig,
    fcitx::KeyListOption convert{this, "Convert", keyActionDescription(KeyAction::Convert),
                              defaultKeys(KeyAction::Convert), keyConstrain()};
    fcitx::KeyListOption predict{this, "Predict", keyActionDescription(KeyAction::Predict),
                              defaultKeys(KeyAction::Predict), keyConstrain()};
    fcitx::KeyListOption commit{this, "Commit", keyActionDescription(KeyAction::Commit),
                              defaultKeys(KeyAction::Commit), keyConstrain()};
    fcitx::KeyListOption cancel{this, "Cancel", keyActionDescription(KeyAction::Cancel),
                              defaultKeys(KeyAction::Cancel), keyConstrain()};
    fcitx::KeyListOption backspace{this, "Backspace", keyActionDescription(KeyAction::Backspace),
                              defaultKeys(KeyAction::Backspace), keyConstrain()};
    fcitx::KeyListOption del{this, "Delete", keyActionDescription(KeyAction::Delete),
                              defaultKeys(KeyAction::Delete), keyConstrain()};
    fcitx::KeyListOption left{this, "Left", keyActionDescription(KeyAction::Left),
                              defaultKeys(KeyAction::Left), keyConstrain()};
    fcitx::KeyListOption right{this, "Right", keyActionDescription(KeyAction::Right),
                              defaultKeys(KeyAction::Right), keyConstrain()};
    fcitx::KeyListOption home{this, "Home", keyActionDescription(KeyAction::Home),
                              defaultKeys(KeyAction::Home), keyConstrain()};
    fcitx::KeyListOption end{this, "End", keyActionDescription(KeyAction::End),
                              defaultKeys(KeyAction::End), keyConstrain()};
    fcitx::KeyListOption nextCandidate{this, "NextCandidate", keyActionDescription(KeyAction::NextCandidate),
                              defaultKeys(KeyAction::NextCandidate), keyConstrain()};
    fcitx::KeyListOption prevCandidate{this, "PrevCandidate", keyActionDescription(KeyAction::PrevCandidate),
                              defaultKeys(KeyAction::PrevCandidate), keyConstrain()};
    fcitx::KeyListOption nextPage{this, "NextPage", keyActionDescription(KeyAction::NextPage),
                              defaultKeys(KeyAction::NextPage), keyConstrain()};
    fcitx::KeyListOption prevPage{this, "PrevPage", keyActionDescription(KeyAction::PrevPage),
                              defaultKeys(KeyAction::PrevPage), keyConstrain()};
    fcitx::KeyListOption shrink{this, "Shrink", keyActionDescription(KeyAction::Shrink),
                              defaultKeys(KeyAction::Shrink), keyConstrain()};
    fcitx::KeyListOption expand{this, "Expand", keyActionDescription(KeyAction::Expand),
                              defaultKeys(KeyAction::Expand), keyConstrain()};
    fcitx::KeyListOption hiragana{this, "Hiragana", keyActionDescription(KeyAction::Hiragana),
                              defaultKeys(KeyAction::Hiragana), keyConstrain()};
    fcitx::KeyListOption katakana{this, "Katakana", keyActionDescription(KeyAction::Katakana),
                              defaultKeys(KeyAction::Katakana), keyConstrain()};
    fcitx::KeyListOption halfKatakana{this, "HalfKatakana", keyActionDescription(KeyAction::HalfKatakana),
                              defaultKeys(KeyAction::HalfKatakana), keyConstrain()};
    fcitx::KeyListOption fullAlpha{this, "FullAlpha", keyActionDescription(KeyAction::FullAlpha),
                              defaultKeys(KeyAction::FullAlpha), keyConstrain()};
    fcitx::KeyListOption halfAlpha{this, "HalfAlpha", keyActionDescription(KeyAction::HalfAlpha),
                              defaultKeys(KeyAction::HalfAlpha), keyConstrain()};
    fcitx::KeyListOption prevSegment{this, "PrevSegment",
                                     keyActionDescription(KeyAction::PrevSegment),
                                     defaultKeys(KeyAction::PrevSegment), keyConstrain()};
    fcitx::KeyListOption nextSegment{this, "NextSegment",
                                     keyActionDescription(KeyAction::NextSegment),
                                     defaultKeys(KeyAction::NextSegment), keyConstrain()};
    fcitx::KeyListOption forget{this, "Forget", keyActionDescription(KeyAction::Forget),
                              defaultKeys(KeyAction::Forget), keyConstrain()};
    fcitx::KeyListOption pauseLearning{this, "PauseLearning", keyActionDescription(KeyAction::PauseLearning),
                              defaultKeys(KeyAction::PauseLearning), keyConstrain()};
    fcitx::KeyListOption undoCommit{this, "UndoCommit", keyActionDescription(KeyAction::UndoCommit),
                              defaultKeys(KeyAction::UndoCommit), keyConstrain()};
    fcitx::KeyListOption reconvert{this, "Reconvert", keyActionDescription(KeyAction::Reconvert),
                              defaultKeys(KeyAction::Reconvert), keyConstrain()};
    fcitx::KeyListOption addWord{this, "AddWord", keyActionDescription(KeyAction::AddWord),
                              defaultKeys(KeyAction::AddWord), keyConstrain()};
    fcitx::KeyListOption block{this, "Block", keyActionDescription(KeyAction::Block),
                              defaultKeys(KeyAction::Block), keyConstrain()};
    fcitx::KeyListOption furigana{this, "Furigana", keyActionDescription(KeyAction::Furigana),
                                  defaultKeys(KeyAction::Furigana), keyConstrain()};
    fcitx::KeyListOption fixCommit{this, "FixCommit", keyActionDescription(KeyAction::FixCommit),
                                   defaultKeys(KeyAction::FixCommit), keyConstrain()};
    fcitx::KeyListOption restyle{this, "Restyle", keyActionDescription(KeyAction::Restyle),
                                 defaultKeys(KeyAction::Restyle), keyConstrain()};
    fcitx::KeyListOption respell{this, "Respell", keyActionDescription(KeyAction::Respell),
                                 defaultKeys(KeyAction::Respell), keyConstrain()};
    fcitx::KeyListOption rephrase{this, "Rephrase", keyActionDescription(KeyAction::Rephrase),
                                  defaultKeys(KeyAction::Rephrase), keyConstrain()};
    fcitx::KeyListOption assist{this, "Assist", keyActionDescription(KeyAction::Assist),
                                defaultKeys(KeyAction::Assist), keyConstrain()};
    fcitx::KeyListOption editSelection{this, "EditSelection",
                                       keyActionDescription(KeyAction::EditSelection),
                                       defaultKeys(KeyAction::EditSelection), keyConstrain()};
    fcitx::KeyListOption recentCommits{this, "RecentCommits",
                                       keyActionDescription(KeyAction::RecentCommits),
                                       defaultKeys(KeyAction::RecentCommits), keyConstrain()};);

FCITX_CONFIGURATION(
    AsterConfig,
    fcitx::Option<std::string> modelPath{
        this, "ModelPath", "Zenz のモデル（.gguf）のパス（空なら自動で探す）", ""};
    fcitx::Option<std::string> dictionaryPath{
        this, "DictionaryPath", "辞書のパス（空なら自動で探す）", ""};
    fcitx::Option<std::string> appDictionaries{
        this, "AppDictionaries",
        "特定のアプリだけで使う辞書（例: code = programming; soffice.bin = 医療, 法律）",
        ""};
    fcitx::Option<std::string> profile{
        this, "Profile", "プロフィール（変換の参考にする。例: 山田/エンジニア）", ""};
    fcitx::Option<std::string> appProfiles{
        this, "AppProfiles", "アプリごとのプロフィール（例: foot, code = 山田/エンジニア; thunderbird = 山田/営業）",
        ""};
    fcitx::Option<bool> useContext{this, "UseContext",
                                   "カーソルの前の文章を変換に使う", true};
    fcitx::Option<bool> enableNames{
        this, "EnableNames",
        "固有名詞の辞書を使う（人名、作品名、地名など。先に「Aster の設定」の「データ」で取得します）", false};
    fcitx::Option<int, fcitx::IntConstrain> numCandidates{
        this, "NumCandidates", "モデルが出す候補の数", 6, fcitx::IntConstrain(1, 16)};
    fcitx::Option<int, fcitx::IntConstrain> beamWidth{
        this, "BeamWidth", "探索の幅（大きいほど遅い）", 6, fcitx::IntConstrain(1, 16)};
    fcitx::Option<int, fcitx::IntConstrain> pageSize{
        this, "PageSize", "1 ページの候補の数", 9, fcitx::IntConstrain(1, 10)};
    fcitx::Option<int, fcitx::IntConstrain> threads{
        this, "Threads", "変換に使うスレッド数（0: 自動）", 0, fcitx::IntConstrain(0, 64)};
    fcitx::Option<bool> enablePrediction{this, "EnablePrediction",
                                         "入力中に予測候補を出す", true};
    fcitx::Option<int, fcitx::IntConstrain> numPredictions{
        this, "NumPredictions", "予測候補の数", 4, fcitx::IntConstrain(1, 9)};
    fcitx::Option<bool> enableLearning{
        this, "EnableLearning", "選んだ候補を学習する（~/.local/share/aster に保存）", true};
    fcitx::Option<bool> enableEmoji{this, "EnableEmoji",
                                    "絵文字を候補に出す", true};
    fcitx::Option<bool> enableEnglishCompletion{
        this, "EnableEnglishCompletion", "英単語を補完する（Shift+英字で始めた語）", true};
    fcitx::Option<bool> enableEmojiShortcodes{
        this, "EnableEmojiShortcodes", "絵文字コードを使う（:+1: や :smile:）", true};
    fcitx::Option<bool> enableSymbols{this, "EnableSymbols",
                                      "記号と顔文字を候補に出す（ひだり → ←）", true};
    fcitx::Option<bool> enableSingleKanji{
        this, "EnableSingleKanji", "単漢字と旧字体を候補に出す（あい → 藍）", true};
    fcitx::Option<bool> enableDateTime{
        this, "EnableDateTime", "日付と時刻を候補に出す（きょう → 2026/12/16）", true};
    fcitx::Option<bool> enableCalculator{
        this, "EnableCalculator", "計算の結果と数字の書き方を候補に出す（12*3= → 36）", true};
    fcitx::Option<bool> enablePostalCode{
        this, "EnablePostalCode", "郵便番号の住所を候補に出す（1000001 → 東京都千代田区千代田）",
        true};
    fcitx::Option<bool> predictNext{
        this, "PredictNext", "確定した後に、続きの言葉を出す（Tab で選ぶ）", false};
    fcitx::Option<bool> predictPhrases{
        this, "PredictPhrases", "分けて確定した文を 2 回書いたら、文全体を予測に出す", false};
    fcitx::Option<bool> checkHomophones{
        this, "CheckHomophones", "同音の誤変換らしい語を、確定した後に知らせる",
        false};
    fcitx::Option<bool> suggestWords{
        this, "SuggestWords",
        "続けて 3 回打った 2 語を、1 つの語として登録するか尋ねる", false};
    fcitx::Option<bool> enableRomaji{
        this, "EnableRomaji", "ローマ字を候補に出す（とうきょう → Tokyo）", true};
    fcitx::Option<bool> enableTranslations{
        this, "EnableTranslations", "英訳を候補に出す（りんご → apple）", true};
    fcitx::Option<bool> enableKanjiParts{
        this, "EnableKanjiParts", "部品の名前で漢字を探す（さんずいあお → 清）", true};
    fcitx::Option<bool> correctKeyShift{
        this, "CorrectKeyShift", "手が 1 キー横にずれた入力を補正する（lupijs → きょうは）", true};
    fcitx::Option<bool> correctTypos{
        this, "CorrectTypos", "打ち間違いを直した候補を出す（arigatuo → ありがとう）",
        true};
    fcitx::Option<bool> correctEnglish{
        this, "CorrectEnglish",
        "かなのまま打った英単語を見分ける（へっぉ → hello、ぎてゅbに → githubに）", true};
    fcitx::Option<bool> keepTyped{
        this, "KeepTyped",
        "URL・ファイル名・数字の記号を打ったとおりに入れる（https://…、main.cpp、3.14）", true};
    fcitx::Option<bool> liveConversion{
        this, "LiveConversion", "ライブ変換（入力しながら変換する）", false};
    fcitx::Option<bool> commitOnPeriod{
        this, "CommitOnPeriod", "ライブ変換中に 。！？ を打つと確定する", false};
    fcitx::Option<bool> chordInput{
        this, "ChordInput", "ローマ字のキーを同時に押して入力する（K+O → こ。標準のローマ字表だけ）",
        false};
    fcitx::Option<std::string> chordTable{
        this, "ChordTable",
        "同時押しで語を入れる表（空: 使わない、standard: 付属の表、ほかはファイル。「Aster の設定」で編集できます）",
        ""};
    fcitx::Option<std::string> romajiTable{
        this, "RomajiTable", "ローマ字表（空: 標準、azik: AZIK、ほかはファイル。「Aster の設定」で編集できます）", ""};
    fcitx::Option<bool> keepRepeatedLetters{
        this, "KeepRepeatedLetters",
        "同じ子音を 3 つ以上重ねたら「っ」にしない（wwww はそのまま、gakkou は がっこう）", false};
    fcitx::Option<bool> kanaInput{
        this, "KanaInput", "かな入力（JIS 配列）で入力する", false};
    fcitx::Option<bool> thumbShift{
        this, "ThumbShift", "親指シフト（NICOLA）で入力する", false};
    fcitx::Option<std::string> thumbLeftKey{this, "ThumbLeftKey", "左親指キー", "Muhenkan"};
    fcitx::Option<std::string> thumbRightKey{
        this, "ThumbRightKey", "右親指キー（US 配列では space など）", "Henkan"};
    fcitx::Option<int, fcitx::IntConstrain> thumbShiftTime{
        this, "ThumbShiftTime", "親指シフトで同時とみなす時間（ミリ秒）", 100,
        fcitx::IntConstrain(20, 500)};
    fcitx::Option<bool> showMeanings{this, "ShowMeanings",
                                     "選んでいる候補の意味を表示する", true};
    fcitx::Option<bool> showMeaningList{
        this, "ShowMeaningList", "候補の横に短い意味を並べる（同音異義語の使い分け）",
        true};
    fcitx::Option<bool> discordPresence{
        this, "DiscordPresence",
        "Discord のプロフィールに Aster を使っていることを表示する（今日の回数つき。文章は送らない）", false};
    fcitx::Option<bool> discordAlways{
        this, "DiscordAlways", "入力していないときも Discord に表示する", false};
    fcitx::Option<std::string> discordClientId{
        this, "DiscordClientId", "Discord の Application ID（空なら Aster のもの）", ""};
    fcitx::Option<bool> keepUsage{
        this, "KeepUsage",
        "入力した文字数と変換の回数を日ごとに記録する（文章は記録しない。「Aster の設定」で見られます）", false};
    fcitx::Option<bool> checkForUpdates{
        this, "CheckForUpdates", "新しいリリースを確認して知らせる（1 時間に 1 回、GitHub に問い合わせる）", true};
    fcitx::Option<bool> fullWidthSpace{this, "FullWidthSpace",
                                       "Space で全角の空白を入れる", true};
    fcitx::Option<bool> useGpu{
        this, "UseGpu", "変換に GPU を使う（llama.cpp が対応しているとき）", false};
    fcitx::Option<AsterPunctuation> punctuation{this, "Punctuation", "句読点",
                                                AsterPunctuation::Japanese};
    fcitx::OptionWithAnnotation<AsterFuriganaStyle, AsterFuriganaStyleNames> furiganaStyle{
        this, "FuriganaStyle", "ふりがなの形",
        AsterFuriganaStyle::Paren};
    fcitx::OptionWithAnnotation<AsterAlnumWidth, AsterAlnumWidthNames> alnumWidth{
        this, "AlnumWidth", "数字と英字の幅", AsterAlnumWidth::Keep};
    fcitx::Option<bool> autoCloseBrackets{
        this, "AutoCloseBrackets", "かっこを閉じる（「 → 「」。カーソルは間に置く）", false};
    fcitx::Option<bool> spaceAroundAlnum{
        this, "SpaceAroundAlnum", "日本語と英数字の間に空白を入れる（日本語と Linux）", false};
    fcitx::Option<bool> halfWidthSymbols{this, "HalfWidthSymbols",
                                         "！？〜 を半角（! ? ~）で入力する", false};
    fcitx::Option<std::string> symbols{
        this, "Symbols", "この形で書く記号（全角か半角のどちらかを並べる。例: （）：!?）", ""};
    fcitx::Option<bool> waveDash{this, "WaveDash", "全角のチルダ（～）を波ダッシュ（〜）にする", false};
    fcitx::Option<std::string> offApps{
        this, "OffApps", "オフで始めるアプリ（例: firefox, foot）", ""};
    fcitx::Option<std::string> escapeOffApps{
        this, "EscapeOffApps", "Esc でオフにするアプリ（例: foot, gvim）", ""};
    fcitx::Option<std::string> noLearningApps{
        this, "NoLearningApps", "学習しないアプリ（例: keepassxc）", ""};
    fcitx::OptionWithAnnotation<std::string, fcitx::ToolTipAnnotation> appSettings{
        this, "AppSettings", "アプリごとの設定（例: foot = LiveConversion=false, Punctuation=，．）", "",
        {}, {}, {"変えられる設定: " + appSettingNames()}};
    fcitx::Option<std::string> notation{
        this, "Notation",
        "先に出す表記（例: ください, できる, 子ども）", ""};
    fcitx::OptionWithAnnotation<std::string, fcitx::ToolTipAnnotation> assistantUrl{
        this, "AssistantUrl",
        "選択した文を書き換える LLM のサーバー（例: http://localhost:11434。空なら使わない）", "", {}, {},
        {"このパソコンで動いている ollama や llama-server の URL を書きます。ほかのパソコンには送りません。"}};
    fcitx::Option<std::string> assistantModel{
        this, "AssistantModel", "LLM のモデルの名前（空ならサーバーの一覧の最初のもの）", ""};
    fcitx::Option<std::string> assistantCommands{
        this, "AssistantCommands",
        "LLM への自分の指示（例: 敬語 = 取引先への敬語にする; 要約 = 1 文に要約する）", ""};
    fcitx::Option<std::string> syncFolder{
        this, "SyncFolder",
        "学習とユーザー辞書をほかの端末と共有するフォルダー（空なら共有しない）", ""};
    fcitx::Option<AsterKeyConfig> keys{this, "Keys", "キーの割り当て"};);

class AsterEngine;

// Connects a Session to one Fcitx input context.
class FcitxHost : public SessionHost {
public:
    FcitxHost(AsterEngine *engine, fcitx::InputContext *ic) : engine_(engine), ic_(ic) {}

    void commit(const std::string &text) override;
    void update(const SessionView &view) override;
    void commitAround(const std::string &left, const std::string &right) override;
    size_t leftOut() override { return std::exchange(leftOut_, 0); }
    void moveRight() override;
    bool movesCaret() const override { return takesKeys(); }
    void forwardKey(const Key &key) override;
    bool pressing() const override {
        return pressing_ || keyWaits_ || wait_ == Wait::Passing ||
               (!closeLater_.empty() && down_.empty());
    }
    bool escapeTurnsOff() const override;
    std::optional<std::string> surroundingText() override;
    std::string textAfterCaret() override;
    bool sensitive() const override;
    bool learningPaused() const override;
    void setLearningPaused(bool paused) override;
    bool learningDisabled() const override;
    std::optional<std::string> profile() const override;
    std::string program() const override;
    bool turnsOn(const Key &key) const override;
    void notify(const std::string &text) override;
    bool editWord(const std::string &reading, const std::string &stored) override;
    std::optional<std::string> textBeforeCaret(size_t length) override;
    void deleteBeforeCaret(const std::string &text) override;
    bool terminal() const override;
    bool backspace(size_t count) override;
    bool canReplace() override { return surrounding() != nullptr; }
    void settle(const std::string &selected, std::function<void(bool)> then) override;
    void unsettle() override;
    bool settlesAtKeys() override {
        return ic_->frontendName() == "dbus" && supposed().has_value();
    }
    void deleteAround(const std::string &left, const std::string &right) override;
    std::string selectedText() override;
    void deleteSelection() override;
    // The application (or the user in it) may have changed the text.
    void forgetExpected() {
        told_.clear();
        untouched_.reset();
        seen_.reset();
        bare_ = Around();
        leaveOpen();
    }
    void told();
    // Does what waits for the application to tell what is in it.
    void goOn();
    void noteKey(const fcitx::KeyEvent &event);
    void noteModifiers(bool held); // whether any is, as the keyboard has it
    void hideAlt();
    // The key goes to the application, after what was asked for before it.
    void passOn(const Key &key);
    bool waiting() const { return !waiting_.empty(); }
    // Handles a key or an answer that came just now; what it returns.
    template <typename Handle>
    bool inEvent(Handle handle) {
        inEvent_ = true;
        const bool result = handle();
        inEvent_ = false;
        return result;
    }
    void endSettling(bool safe);
    bool settling() const { return settle_ != Settle::No; }
    // What was composed is gone since a moment ago, and was not committed.
    bool dropping() const;
    void forgetKeys() { // another field is chosen
        endSettling(false);
        down_.clear();
        leaveOpen();
        if (!toPress_.empty()) {
            toPress_.clear();
            keyIn(0);
        }
    }
    std::vector<std::string> lookupEmoji(const std::vector<std::string> &keys) override;
    std::vector<std::string> completeEnglish(const std::string &prefix, size_t limit) override;
    std::optional<size_t> englishRank(const std::string &word) override;
    BlockList *blockList() override;
    Forms *forms() override;
    RecentCommits *recentCommits() override;
    bool isSymbol(const std::string &text) override;
    std::string describe(const std::string &text) override;
    std::vector<Extra> lookupExtras(const std::string &key) override;
    std::vector<std::pair<std::string, std::string>>
    lookupEmojiStartingWith(const std::string &prefix, size_t limit) override;
    std::vector<std::string> lookupPostalCode(const std::string &code) override;
    std::vector<std::pair<std::string, int>> lookupTranslations(const std::string &word) override;
    std::vector<Synonym> lookupSynonyms(const std::string &word) override;
    std::vector<KanjiParts::Found> lookupKanjiParts(const std::u32string &reading) override;
    std::vector<std::pair<std::string, std::string>> lookupShortcodes(const std::string &prefix,
                                                                      size_t limit) override;

private:
    struct Around {
        std::string text;
        unsigned int cursor = 0, anchor = 0;
        bool operator==(const Around &) const = default;
    };
    static Around aroundOf(const fcitx::SurroundingText &text) {
        return {text.text(), text.cursor(), text.anchor()};
    }

    const fcitx::SurroundingText *surrounding(); // null: not known
    std::optional<Around> supposed();
    void notePicked(const Around &now);
    std::optional<Around> aroundSelected();
    void deleteSurrounding(int offset, unsigned int size);
    // `insert` puts the text at the caret, which goes between the two.
    void insertInto(const std::string &left, const std::string &right,
                    const std::function<void()> &insert);
    void expect(const Around &before, Around after);
    bool onWayland() const;
    void waitFor(uint64_t microseconds);
    bool waitsToPass();
    void showPreedit(const std::string &text);
    static std::u32string leftOf(const Around &around);
    static bool sameEnd(const std::u32string &a, const std::u32string &b);
    static bool samePlace(const Around &a, const Around &b);
    void askToTell(const std::string &text);
    bool takesKeys() const;
    bool tellsAll(const Around &around) const;
    void settleIn(uint64_t microseconds);
    void pressArrow();
    static Around moved(Around place);
    std::optional<unsigned int> arrivedAt(const Around &now) const;
    static std::string selectedIn(const Around &around);
    void takeOutComposed(const Around &now);
    bool toldOfProbe() const;
    bool toldLate(const Around &now) const;
    void askAgain();
    bool firefox() const;
    bool libreOffice() const;
    void press(const fcitx::Key &key);
    void keyIn(uint64_t microseconds);
    void noteReleased();
    void leaveOpen();
    void send(const fcitx::Key &key);

    AsterEngine *engine_;
    fcitx::InputContext *ic_;
    // What the application told before text was committed or deleted, and until a
    // key got to it (pressing), and what it will tell (told_ is empty: it did).
    std::vector<Around> told_;
    bool dropsComposed();
    bool toldBefore(const Around &around) const {
        return std::find(told_.begin(), told_.end(), around) != told_.end();
    }
    Around expected_;
    // A deletion and what follows it, until the application told; and what is
    // around the caret after them.
    std::vector<std::function<void()>> waiting_;
    fcitx::SurroundingText held_;
    enum class Wait { No, Passing, ToAsk, Asked, Told, Cleared, Inserted, Dropped };
    Wait wait_ = Wait::No;
    bool settled_ = false; // deletes now
    std::string probe_;    // the character put there to make it tell
    int extra_ = 0;        // and to delete, where that is not done anyway
    std::unique_ptr<fcitx::EventSourceTime> waitTimer_;
    // settle(): waiting for the modifier keys to go up, then for the application
    // to tell where the caret is after an arrow key.
    enum class Settle { No, Keys, Arrow, Told };
    Settle settle_ = Settle::No;
    std::function<void(bool)> then_;
    Around before_; // what was told before that key
    Around place_;  // where the caret, or the selection, was
    bool supposed_ = false; // it did not tell of that selection
    // Where there is a caret for sure (Firefox), as text was put there; and what
    // LibreOffice told last of the sentence that the caret is in, and then of a part
    // of it, which is selected, with where that is.
    std::optional<Around> untouched_;
    Around sentence_;
    std::optional<std::pair<Around, Around>> picked_;
    // What was told last, if there is something else for the Session, and where
    // the caret is in that.
    struct Seen {
        Around told, right;
        unsigned int caret = 0;
    };
    std::optional<Seen> seen_;
    fcitx::SurroundingText shown_; // that, to be read
    // What is composed now and was before that; the same where the application
    // told of it as a part of its text; and what it told last without that.
    struct Composed {
        std::u32string text;
        size_t cursor = 0;
    };
    std::array<Composed, 2> composition_;
    std::optional<Seen> composed_;
    Around bare_;
    // What was left of the caret along with what was composed there, for each commit
    // since told_ is not empty.
    std::vector<std::u32string> replaced_;
    bool inEvent_ = false;
    bool asked_ = false;   // that or its text changed, and it told nothing since
    uint64_t changed_ = 0; // when it did
    uint64_t committed_ = 0; // the last commit
    uint64_t passBy_ = 0;  // what waits (Wait::Passing) is committed by then
    std::set<int> down_;   // the modifier keys that are held
    std::unique_ptr<fcitx::EventSourceTime> settleTimer_;
    bool deleted_ = false; // text, and nothing was committed since (askAgain)
    bool composing_ = false; // something, which was not committed
    uint64_t dropped_ = 0;   // when that went without a commit
    bool tells_ = false;     // it told of a commit before anything else was composed
    std::unique_ptr<fcitx::EventSourceTime> askTimer_;
    bool pressing_ = false; // a key that is on its way to the application
    bool keyWaits_ = false; // one that goes there after what waits (passOn)
    std::vector<fcitx::Key> toPress_; // once the modifier keys are up
    uint64_t pressBy_ = 0;            // or then
    std::string closeLater_;          // brackets, to be put there once they are
    size_t leftOut_ = 0;              // such as were not, as something else was typed
    std::optional<SessionView> behind_; // to be shown once it is there
    std::unique_ptr<fcitx::EventSourceTime> keyTimer_;
};

struct AsterState : public fcitx::InputContextProperty {
    AsterState(AsterEngine *engine, fcitx::InputContext *ic);
    FcitxHost host;
    Session session;
    bool activated = false; // at least once
};

class AsterEngine : public fcitx::InputMethodEngineV2 {
public:
    explicit AsterEngine(fcitx::Instance *instance);
    ~AsterEngine() override;

    void keyEvent(const fcitx::InputMethodEntry &entry, fcitx::KeyEvent &keyEvent) override;
    void activate(const fcitx::InputMethodEntry &entry,
                  fcitx::InputContextEvent &event) override;
    void deactivate(const fcitx::InputMethodEntry &entry,
                    fcitx::InputContextEvent &event) override;
    void reset(const fcitx::InputMethodEntry &entry, fcitx::InputContextEvent &event) override;

    const fcitx::Configuration *getConfig() const override { return &config_; }
    void setConfig(const fcitx::RawConfig &config) override;
    void reloadConfig() override;

    AsterState *state(fcitx::InputContext *ic);
    Backend &backend() { return *backend_; }
    // What was selected last, in any application (as far as Fcitx knows).
    std::string lastSelected(const fcitx::InputContext *ic);
    // Those of an application, which stay where they are when they change.
    const SessionConfig &sessionConfig(const std::string &program);
    std::vector<std::string> lookupEmoji(const std::vector<std::string> &keys);
    const WordList &englishWords() const { return englishWords_; }
    BlockList &blockList() { return blockList_; }
    Forms &forms() { return forms_; }
    RecentCommits &recentCommits() { return recentCommits_; }
    const Meanings &meanings() const { return *meanings_; }
    const Shortcodes &shortcodes() const { return shortcodes_; }
    const Extras &extras() const { return *extras_; }
    const Dictionary &postalCodes() const { return *postalCodes_; }
    const Dictionary &translations() const { return *translations_; }
    const Dictionary &synonyms() const { return *synonyms_; }
    const KanjiParts &kanjiParts() const { return *kanjiParts_; }
    // Until Fcitx restarts, or learning goes on again.
    bool learningPaused() const { return learningPaused_; }
    bool learningDisabled(const std::string &program) const;
    void setLearningPaused(bool paused, fcitx::InputContext *ic);
    std::optional<std::string> profileOf(const std::string &program) const;
    fcitx::Instance *instance() const { return instance_; }
    void showNotice(const std::string &text, fcitx::InputContext *ic);
    bool escapeTurnsOff(const std::string &program) const;
    // Whether Fcitx turns the input method on with the key.
    bool turnsOn(const Key &key) const;
    // A key goes to the application.
    void keyPassed(const Key &key, fcitx::InputContext *ic);

private:
    void turnOff(fcitx::InputContext *ic);
    void onResult(ConversionResult result);
    void applyConfig();
    void applyKeys();
    std::string resolveDataFile(const std::string &configured, const char *env,
                                const std::string &fileName) const;
    // A table named in the settings: `bundled`, which comes with Aster as
    // `fileName`, or a file (a name alone: next to the other data).
    std::string tablePath(const std::string &name, std::string_view bundled, const char *env,
                          const std::string &fileName) const;
    bool loadChords(); // whether they are other ones now
    // Gives the applications the settings of all (sessionConfig_), and those of their own.
    void updateSessionConfigs();

    void updateLoop();
    void notifyUpdate(const update::Release &release);
    // Tells once that there is no model, or no file of the names that are to be
    // used, and where to get it.
    void notifyMissing();
    // Tells what in the settings for applications cannot be read.
    void notifyUnknownSettings();
    void notifyAssistantElsewhere();

    FCITX_ADDON_DEPENDENCY_LOADER(clipboard, instance_->addonManager());
    FCITX_ADDON_DEPENDENCY_LOADER(emoji, instance_->addonManager());
    FCITX_ADDON_DEPENDENCY_LOADER(notifications, instance_->addonManager());

    fcitx::Instance *instance_;
    AsterConfig config_;
    SessionConfig sessionConfig_;
    std::map<std::string, SessionConfig> sessionConfigs_; // by the application
    WordList englishWords_;
    BlockList blockList_; // candidates not to show (blocked.tsv)
    Forms forms_;         // how dates and numbers were written (forms.tsv)
    RecentCommits recentCommits_; // in memory only
    std::string englishWordsPath_;
    std::unique_ptr<Meanings> meanings_ = std::make_unique<Meanings>(); // not movable
    std::string meaningsPath_;
    Shortcodes shortcodes_;
    std::unique_ptr<Extras> extras_ = std::make_unique<Extras>(); // not movable
    std::string extrasPath_;
    std::unique_ptr<Dictionary> postalCodes_ = std::make_unique<Dictionary>(); // not movable
    std::string postalCodesPath_;
    std::unique_ptr<Dictionary> translations_ = std::make_unique<Dictionary>();
    std::string translationsPath_;
    std::unique_ptr<Dictionary> synonyms_ = std::make_unique<Dictionary>();
    std::string synonymsPath_;
    std::unique_ptr<KanjiParts> kanjiParts_ = std::make_unique<KanjiParts>();
    std::string kanjiPartsPath_;
    std::string shortcodesPath_;
    std::string chordsPath_; // with when it was changed
    bool modelMissing_ = false;
    bool namesMissing_ = false;
    // What is offered after a commit goes when the caret moves.
    std::unique_ptr<fcitx::HandlerTableEntry<fcitx::EventHandler>> surroundingWatch_;
    fcitx::ScopedConnection modifiersWatch_;
    fcitx::EventDispatcher dispatcher_;
    std::string usagePath_; // (empty: there is no home directory)
    UsageLog usage_;
    std::unique_ptr<discord::Presence> presence_;
    std::unique_ptr<LocalBackend> backend_;
    fcitx::FactoryFor<AsterState> factory_;
    bool learningPaused_ = false;
    fcitx::SimpleAction learningAction_; // in the status area

    // Checking for new releases, on its own thread.
    std::thread updateThread_;
    std::mutex updateMutex_;
    std::condition_variable updateWake_;
    bool updateStopping_ = false;
    std::atomic<bool> checkForUpdates_{true};
    update::Fetcher updateFetcher_;
};

class AsterEngineFactory : public fcitx::AddonFactory {
public:
    fcitx::AddonInstance *create(fcitx::AddonManager *manager) override {
        return new AsterEngine(manager->instance());
    }
};

} // namespace aster
