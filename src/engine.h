#pragma once

#include "apps.h"
#include "discord.h"
#include "keymap.h"
#include "localbackend.h"
#include "meanings.h"
#include "shortcodes.h"
#include "update.h"
#include "session.h"
#include "settingfields.h"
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
#include <fcitx/menu.h>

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
enum class AsterNumberStyle { Keep, Arabic, Kanji };
FCITX_CONFIG_ENUM_NAME(AsterNumberStyle, "keep", "arabic", "kanji");
enum class AsterLatinNames { All, Abbreviations, None };
FCITX_CONFIG_ENUM_NAME(AsterLatinNames, "all", "abbreviations", "none");
enum class AsterAlnumWidth { Keep, Half, Full };
FCITX_CONFIG_ENUM_NAME(AsterAlnumWidth, "keep", "half", "full");
enum class AsterPunctuation { Japanese, Western, CommaWestern, PeriodWestern };
FCITX_CONFIG_ENUM_NAME(AsterPunctuation, "、。", "，．", "，。", "、．");

// What the choices are called in fcitx5-configtool (aster.conf has the names
// above).
inline void nameChoices(fcitx::RawConfig &config, std::string_view key) {
    const auto choices = choicesOf(*settingField(key));
    for (size_t i = 0; i < choices.size(); ++i) {
        config.setValueByPath("EnumI18n/" + std::to_string(i), choices[i].name);
    }
}
struct AsterFuriganaStyleNames : fcitx::EnumAnnotation {
    static void dumpDescription(fcitx::RawConfig &config) { nameChoices(config, "FuriganaStyle"); }
};
struct AsterNumberStyleNames : fcitx::EnumAnnotation {
    static void dumpDescription(fcitx::RawConfig &config) { nameChoices(config, "NumberStyle"); }
};
struct AsterLatinNamesNames : fcitx::EnumAnnotation {
    static void dumpDescription(fcitx::RawConfig &config) { nameChoices(config, "LatinNames"); }
};
struct AsterAlnumWidthNames : fcitx::EnumAnnotation {
    static void dumpDescription(fcitx::RawConfig &config) { nameChoices(config, "AlnumWidth"); }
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
    fcitx::KeyListOption rewrite{this, "Rewrite", keyActionDescription(KeyAction::Rewrite),
                                 defaultKeys(KeyAction::Rewrite), keyConstrain()};
    fcitx::KeyListOption lookUp{this, "LookUp", keyActionDescription(KeyAction::LookUp),
                                defaultKeys(KeyAction::LookUp), keyConstrain()};
    fcitx::KeyListOption assist{this, "Assist", keyActionDescription(KeyAction::Assist),
                                defaultKeys(KeyAction::Assist), keyConstrain()};
    fcitx::KeyListOption editSelection{this, "EditSelection",
                                       keyActionDescription(KeyAction::EditSelection),
                                       defaultKeys(KeyAction::EditSelection), keyConstrain()};
    fcitx::KeyListOption toggleLive{this, "ToggleLive", keyActionDescription(KeyAction::ToggleLive),
                                    defaultKeys(KeyAction::ToggleLive), keyConstrain()};
    fcitx::KeyListOption togglePunctuation{
        this, "TogglePunctuation", keyActionDescription(KeyAction::TogglePunctuation),
        defaultKeys(KeyAction::TogglePunctuation), keyConstrain()};
    fcitx::KeyListOption recentCommits{this, "RecentCommits",
                                       keyActionDescription(KeyAction::RecentCommits),
                                       defaultKeys(KeyAction::RecentCommits), keyConstrain()};
    fcitx::KeyListOption wordLeft{this, "WordLeft", keyActionDescription(KeyAction::WordLeft),
                                  defaultKeys(KeyAction::WordLeft), keyConstrain()};
    fcitx::KeyListOption wordRight{this, "WordRight", keyActionDescription(KeyAction::WordRight),
                                   defaultKeys(KeyAction::WordRight), keyConstrain()};
    fcitx::KeyListOption deleteWord{this, "DeleteWord", keyActionDescription(KeyAction::DeleteWord),
                                    defaultKeys(KeyAction::DeleteWord), keyConstrain()};
    fcitx::KeyListOption operations{this, "Operations", keyActionDescription(KeyAction::Operations),
                                    defaultKeys(KeyAction::Operations), keyConstrain()};
    fcitx::KeyListOption openSettings{this, "OpenSettings",
                                      keyActionDescription(KeyAction::OpenSettings),
                                      defaultKeys(KeyAction::OpenSettings), keyConstrain()};
    fcitx::KeyListOption pasteAs{this, "PasteAs", keyActionDescription(KeyAction::PasteAs),
                                 defaultKeys(KeyAction::PasteAs), keyConstrain()};
    fcitx::KeyListOption honorific{this, "Honorific", keyActionDescription(KeyAction::Honorific),
                                   defaultKeys(KeyAction::Honorific), keyConstrain()};
    fcitx::KeyListOption translate{this, "Translate", keyActionDescription(KeyAction::Translate),
                                   defaultKeys(KeyAction::Translate), keyConstrain()};
    fcitx::KeyListOption handwriting{this, "Handwriting",
                                     keyActionDescription(KeyAction::Handwriting),
                                     defaultKeys(KeyAction::Handwriting), keyConstrain()};
    fcitx::KeyListOption phrases{this, "Phrases", keyActionDescription(KeyAction::Phrases),
                                 defaultKeys(KeyAction::Phrases), keyConstrain()};
    fcitx::KeyListOption goOn{this, "GoOn", keyActionDescription(KeyAction::GoOn),
                              defaultKeys(KeyAction::GoOn), keyConstrain()};
    fcitx::KeyListOption reply{this, "Reply", keyActionDescription(KeyAction::Reply),
                               defaultKeys(KeyAction::Reply), keyConstrain()};
    fcitx::KeyListOption oneCharacter{this, "OneCharacter", keyActionDescription(KeyAction::OneCharacter),
                                      defaultKeys(KeyAction::OneCharacter), keyConstrain()};
    fcitx::KeyListOption translateTo{this, "TranslateTo", keyActionDescription(KeyAction::TranslateTo),
                                     defaultKeys(KeyAction::TranslateTo), keyConstrain()};
    fcitx::KeyListOption hiraganaMode{this, "HiraganaMode", keyActionDescription(KeyAction::HiraganaMode),
                                      defaultKeys(KeyAction::HiraganaMode), keyConstrain()};
    fcitx::KeyListOption katakanaMode{this, "KatakanaMode", keyActionDescription(KeyAction::KatakanaMode),
                                      defaultKeys(KeyAction::KatakanaMode), keyConstrain()};
    fcitx::KeyListOption halfKatakanaMode{this, "HalfKatakanaMode",
                                          keyActionDescription(KeyAction::HalfKatakanaMode),
                                          defaultKeys(KeyAction::HalfKatakanaMode), keyConstrain()};);

FCITX_CONFIGURATION(
    AsterConfig,
    fcitx::Option<std::string> modelPath{this, "ModelPath", settingLabel("ModelPath"), ""};
    fcitx::Option<std::string> dictionaryPath{
        this, "DictionaryPath", settingLabel("DictionaryPath"), ""};
    fcitx::Option<std::string> appDictionaries{
        this, "AppDictionaries", settingLabel("AppDictionaries"), ""};
    fcitx::Option<std::string> profile{this, "Profile", settingLabel("Profile"), ""};
    fcitx::Option<std::string> appProfiles{this, "AppProfiles", settingLabel("AppProfiles"), ""};
    fcitx::Option<bool> useContext{this, "UseContext", settingLabel("UseContext"), true};
    fcitx::Option<bool> enableNames{this, "EnableNames", settingLabel("EnableNames"), true};
    fcitx::Option<bool> useLanguageModel{this, "UseLanguageModel", settingLabel("UseLanguageModel"), false};
    fcitx::Option<int, fcitx::IntConstrain> numCandidates{
        this, "NumCandidates", settingLabel("NumCandidates"), 6, fcitx::IntConstrain(1, 16)};
    fcitx::Option<int, fcitx::IntConstrain> beamWidth{
        this, "BeamWidth", settingLabel("BeamWidth"), 6, fcitx::IntConstrain(1, 16)};
    fcitx::Option<int, fcitx::IntConstrain> pageSize{
        this, "PageSize", settingLabel("PageSize"), 9, fcitx::IntConstrain(1, 10)};
    fcitx::Option<int, fcitx::IntConstrain> threads{
        this, "Threads", settingLabel("Threads"), 0, fcitx::IntConstrain(0, 64)};
    fcitx::Option<bool> enablePrediction{
        this, "EnablePrediction", settingLabel("EnablePrediction"), true};
    fcitx::Option<int, fcitx::IntConstrain> numPredictions{
        this, "NumPredictions", settingLabel("NumPredictions"), 4, fcitx::IntConstrain(1, 9)};
    fcitx::Option<bool> enableLearning{
        this, "EnableLearning", settingLabel("EnableLearning"), true};
    fcitx::Option<bool> enableEmoji{this, "EnableEmoji", settingLabel("EnableEmoji"), true};
    fcitx::Option<bool> enableEnglishCompletion{
        this, "EnableEnglishCompletion", settingLabel("EnableEnglishCompletion"), true};
    fcitx::Option<bool> enableEmojiShortcodes{
        this, "EnableEmojiShortcodes", settingLabel("EnableEmojiShortcodes"), true};
    fcitx::Option<bool> enableSymbols{this, "EnableSymbols", settingLabel("EnableSymbols"), true};
    fcitx::Option<bool> enableSingleKanji{
        this, "EnableSingleKanji", settingLabel("EnableSingleKanji"), true};
    fcitx::Option<bool> enableDateTime{
        this, "EnableDateTime", settingLabel("EnableDateTime"), true};
    fcitx::Option<bool> enableCalculator{
        this, "EnableCalculator", settingLabel("EnableCalculator"), true};
    fcitx::Option<bool> enablePostalCode{
        this, "EnablePostalCode", settingLabel("EnablePostalCode"), true};
    fcitx::Option<bool> predictNext{this, "PredictNext", settingLabel("PredictNext"), false};
    fcitx::Option<bool> predictPhrases{
        this, "PredictPhrases", settingLabel("PredictPhrases"), false};
    fcitx::Option<bool> hintHomophones{
        this, "HintHomophones", settingLabel("HintHomophones"), false};
    fcitx::Option<bool> checkHomophones{
        this, "CheckHomophones", settingLabel("CheckHomophones"), false};
    fcitx::Option<bool> suggestWords{this, "SuggestWords", settingLabel("SuggestWords"), false};
    fcitx::Option<bool> enableRomaji{this, "EnableRomaji", settingLabel("EnableRomaji"), true};
    fcitx::Option<bool> enableTranslations{
        this, "EnableTranslations", settingLabel("EnableTranslations"), true};
    fcitx::Option<bool> enableKanjiParts{
        this, "EnableKanjiParts", settingLabel("EnableKanjiParts"), true};
    fcitx::Option<bool> correctKeyShift{
        this, "CorrectKeyShift", settingLabel("CorrectKeyShift"), true};
    fcitx::Option<bool> correctTypos{this, "CorrectTypos", settingLabel("CorrectTypos"), true};
    fcitx::Option<bool> correctEnglish{
        this, "CorrectEnglish", settingLabel("CorrectEnglish"), true};
    fcitx::Option<bool> keepTyped{this, "KeepTyped", settingLabel("KeepTyped"), true};
    fcitx::Option<bool> liveConversion{
        this, "LiveConversion", settingLabel("LiveConversion"), false};
    fcitx::Option<bool> commitOnPeriod{
        this, "CommitOnPeriod", settingLabel("CommitOnPeriod"), false};
    fcitx::Option<bool> chordInput{this, "ChordInput", settingLabel("ChordInput"), false};
    fcitx::Option<std::string> chordTiming{
        this, "ChordTiming", settingLabel("ChordTiming"), ""};
    fcitx::Option<std::string> chordTable{
        this, "ChordTable",
        "同時押しで語を入れる表（空: 使わない、standard: 付属の表、ほかはファイル。「Aster の設定」で編集できます）",
        ""};
    fcitx::Option<std::string> romajiTable{
        this, "RomajiTable", "ローマ字表（空: 標準、azik: AZIK、ほかはファイル。「Aster の設定」で編集できます）", ""};
    fcitx::Option<bool> keepRepeatedLetters{
        this, "KeepRepeatedLetters", settingLabel("KeepRepeatedLetters"), false};
    fcitx::Option<bool> kanaInput{
        this, "KanaInput", "かな入力（JIS 配列）で入力する", false};
    fcitx::Option<std::string> kanaLayout{this, "KanaLayout", settingLabel("KanaLayout"), ""};
    fcitx::Option<bool> thumbShift{this, "ThumbShift", settingLabel("ThumbShift"), false};
    fcitx::Option<std::string> thumbLeftKey{
        this, "ThumbLeftKey", settingLabel("ThumbLeftKey"), "Muhenkan"};
    fcitx::Option<std::string> thumbRightKey{
        this, "ThumbRightKey", settingLabel("ThumbRightKey"), "Henkan"};
    fcitx::Option<int, fcitx::IntConstrain> thumbShiftTime{
        this, "ThumbShiftTime", settingLabel("ThumbShiftTime"), 100, fcitx::IntConstrain(20, 500)};
    fcitx::Option<bool> showMeanings{this, "ShowMeanings", settingLabel("ShowMeanings"), true};
    fcitx::Option<bool> showMeaningList{
        this, "ShowMeaningList", settingLabel("ShowMeaningList"), true};
    fcitx::Option<bool> discordPresence{
        this, "DiscordPresence", settingLabel("DiscordPresence"), false};
    fcitx::Option<bool> discordAlways{this, "DiscordAlways", settingLabel("DiscordAlways"), false};
    fcitx::Option<bool> discordSpeed{this, "DiscordSpeed", settingLabel("DiscordSpeed"), false};
    fcitx::Option<std::string> discordClientId{
        this, "DiscordClientId", settingLabel("DiscordClientId"), ""};
    fcitx::Option<bool> keepUsage{
        this, "KeepUsage",
        "入力した文字数と変換の回数を日ごとに記録する（文章は記録しない。「Aster の設定」で見られます）", false};
    fcitx::Option<bool> checkForUpdates{
        this, "CheckForUpdates", settingLabel("CheckForUpdates"), true};
    fcitx::Option<bool> autoBackup{this, "AutoBackup", settingLabel("AutoBackup"), true};
    fcitx::Option<bool> fullWidthSpace{
        this, "FullWidthSpace", settingLabel("FullWidthSpace"), true};
    fcitx::Option<bool> useGpu{this, "UseGpu", settingLabel("UseGpu"), false};
    fcitx::Option<AsterPunctuation> punctuation{
        this, "Punctuation", settingLabel("Punctuation"), AsterPunctuation::Japanese};
    fcitx::OptionWithAnnotation<AsterFuriganaStyle, AsterFuriganaStyleNames> furiganaStyle{
        this, "FuriganaStyle", settingLabel("FuriganaStyle"), AsterFuriganaStyle::Paren};
    fcitx::OptionWithAnnotation<AsterAlnumWidth, AsterAlnumWidthNames> alnumWidth{
        this, "AlnumWidth", settingLabel("AlnumWidth"), AsterAlnumWidth::Keep};
    fcitx::OptionWithAnnotation<AsterNumberStyle, AsterNumberStyleNames> numberStyle{
        this, "NumberStyle", settingLabel("NumberStyle"), AsterNumberStyle::Keep};
    fcitx::OptionWithAnnotation<AsterLatinNames, AsterLatinNamesNames> latinNames{
        this, "LatinNames", settingLabel("LatinNames"), AsterLatinNames::All};
    fcitx::Option<bool> autoCloseBrackets{
        this, "AutoCloseBrackets", settingLabel("AutoCloseBrackets"), false};
    fcitx::Option<bool> spaceAroundAlnum{
        this, "SpaceAroundAlnum", settingLabel("SpaceAroundAlnum"), false};
    fcitx::Option<bool> halfWidthSymbols{
        this, "HalfWidthSymbols", settingLabel("HalfWidthSymbols"), false};
    fcitx::Option<std::string> symbols{this, "Symbols", settingLabel("Symbols"), ""};
    fcitx::Option<bool> waveDash{this, "WaveDash", settingLabel("WaveDash"), false};
    fcitx::Option<std::string> offApps{this, "OffApps", settingLabel("OffApps"), ""};
    fcitx::Option<std::string> escapeOffApps{
        this, "EscapeOffApps", settingLabel("EscapeOffApps"), ""};
    fcitx::Option<std::string> commandApps{
        this, "CommandApps", settingLabel("CommandApps"), "terminal"};
    fcitx::Option<std::string> asciiFields{
        this, "AsciiFields", settingLabel("AsciiFields"), "email, tel, number"};
    fcitx::Option<std::string> checkBeforeSend{
        this, "CheckBeforeSend", settingLabel("CheckBeforeSend"), ""};
    fcitx::Option<std::string> noLearningApps{
        this, "NoLearningApps", settingLabel("NoLearningApps"), ""};
    fcitx::OptionWithAnnotation<std::string, fcitx::ToolTipAnnotation> appSettings{
        this, "AppSettings", settingLabel("AppSettings"),
        "", {}, {}, {"変えられる設定: " + appSettingNames()}};
    fcitx::Option<std::string> notation{this, "Notation", settingLabel("Notation"), ""};
    fcitx::OptionWithAnnotation<std::string, fcitx::ToolTipAnnotation> assistantUrl{
        this, "AssistantUrl", settingLabel("AssistantUrl"),
        "", {}, {}, {"このパソコンで動いている ollama や llama-server の URL を書きます。ほかのパソコンには送りません。"}};
    fcitx::Option<std::string> assistantModel{
        this, "AssistantModel", settingLabel("AssistantModel"), ""};
    fcitx::Option<std::string> assistantCommands{
        this, "AssistantCommands", settingLabel("AssistantCommands"), ""};
    fcitx::Option<std::string> syncFolder{this, "SyncFolder", settingLabel("SyncFolder"), ""};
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
    bool placesCaret(const std::string &right) const override;
    void forwardKey(const Key &key) override;
    bool pressing() const override {
        return pressing_ || keyWaits_ || wait_ == Wait::Passing ||
               (!closeLater_.empty() && down_.empty());
    }
    bool escapeTurnsOff() const override;
    bool takesCommands() const override;
    std::optional<std::string> surroundingText() override;
    std::string textAfterCaret() override;
    bool sensitive() const override;
    bool learningPaused() const override;
    void setLearningPaused(bool paused) override;
    void switchSettings(const Switched &what) override;
    void kanaModeChanged(KanaMode mode) override;
    bool learningDisabled() const override;
    bool checksBeforeSend() const override;
    std::optional<std::string> profile() const override;
    std::string program() const override;
    bool turnsOn(const Key &key) const override;
    void notify(const std::string &text) override;
    bool editWord(const std::string &reading, const std::string &stored) override;
    bool openSettings() override;
    bool openHandwriting() override;
    std::string clipboardText() override;
    bool canTranslate() override;
    bool knowsLanguages() override;
    std::optional<std::string> textBeforeCaret(size_t length) override;
    void deleteBeforeCaret(const std::string &text) override;
    bool tellsNoMore() override;
    bool terminal() const override;
    bool backspace(size_t count) override;
    bool erasesWithKeys(const std::string &text) override;
    void whenReleased(std::function<void(bool)> then) override;
    bool canReplace() override { return surrounding() != nullptr; }
    void settle(const std::string &selected, std::function<void(bool)> then) override;
    void unsettle() override;
    bool settlesAtKeys() override {
        return ic_->frontendName() == "dbus" && supposed().has_value();
    }
    void deleteAround(const std::string &left, const std::string &right) override;
    std::string selectedText() override;
    void deleteSelection() override;
    // Another application may be behind the same input context.
    void enter() { likeFirefox_ = likeOffice_ = false; }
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
    EmojiUse *emojiUse() override;
    RecentCommits *recentCommits() override;
    bool isSymbol(const std::string &text) override;
    std::string describe(const std::string &text) override;
    std::string compare(const std::string &text) override;
    std::vector<std::string> senses(const std::string &text, size_t limit) override;
    std::vector<Extra> lookupExtras(const std::string &key) override;
    std::vector<std::pair<std::string, std::string>>
    lookupEmojiStartingWith(const std::string &prefix, size_t limit) override;
    std::vector<std::string> lookupPostalCode(const std::string &code) override;
    std::optional<Towns::Address> addressIn(const std::u32string &text) override;
    std::vector<std::pair<std::string, int>> lookupTranslations(const std::string &word) override;
    std::vector<Synonym> lookupSynonyms(const std::string &word) override;
    std::vector<KanjiParts::Found> lookupKanjiParts(const std::u32string &reading) override;
    std::vector<std::pair<std::string, std::string>> lookupShortcodes(const std::string &prefix,
                                                                      size_t limit) override;
    std::string shortcodeOf(const std::string &emoji, const std::string &prefix) override;
    std::optional<Slips::Found> findSlip(const std::u32string &reading) override;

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
    void notePicked(const Around &now, bool caret);
    std::optional<Around> aroundSelected();
    void deleteSurrounding(int offset, unsigned int size);
    // `insert` puts the text at the caret, which goes between the two.
    void insertInto(const std::string &left, const std::string &right,
                    const std::function<void()> &insert);
    void expect(const Around &before, Around after);
    bool onWayland() const;
    bool inGnomeShell() const;
    void waitFor(uint64_t microseconds);
    bool waitsToPass();
    void showPreedit(const std::string &text);
    static std::u32string leftOf(const Around &around);
    static bool isSentenceAt(const Around &now, const std::u32string &left, const std::u32string &right);
    static bool sameEnd(const std::u32string &a, const std::u32string &b);
    static bool samePlace(const Around &a, const Around &b);
    static Around paragraphOf(const Around &around);
    bool isThere(const Around &now, const Around &there) const;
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
    bool libreOffice() const; // with its module for GTK 3
    bool tellsSentences() const;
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
    // settle(): waiting for the modifier keys to go up (for no more than that: Released, in
    // whenReleased), then for the application to tell where the caret is after an arrow key; or
    // what is around something that is composed there for that (Probed), and that to go (Seen).
    enum class Settle { No, Released, Probed, Seen, Keys, Arrow, Told };
    Settle settle_ = Settle::No;
    std::function<void(bool)> then_;
    uint64_t heldBy_ = 0; // no longer than that
    bool there_ = false;  // the caret is where it was (Seen)
    void probe();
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
    uint64_t deletedAt_ = 0;    // when that was
    bool toldThen_ = false;     // it told what is around the caret at the last commit
    bool composing_ = false; // something, which was not committed
    uint64_t dropped_ = 0;   // when that went without a commit
    std::u32string droppedText_; // what that was
    bool likeFirefox_ = false; // an application behind GNOME Shell that tells what Firefox does
    bool likeOffice_ = false;  // or LibreOffice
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
    FieldSwitch fieldSwitch;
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

    std::string subModeLabelImpl(const fcitx::InputMethodEntry &entry, fcitx::InputContext &ic) override;

    const fcitx::Configuration *getConfig() const override { return &config_; }
    void setConfig(const fcitx::RawConfig &config) override;
    void reloadConfig() override;

    AsterState *state(fcitx::InputContext *ic);
    Backend &backend() { return *backend_; }
    // What was selected last, in any application (as far as Fcitx knows).
    std::string lastSelected(const fcitx::InputContext *ic);
    // What is on the clipboard (empty: nothing, or the addon for it is off).
    std::string clipboardText(const fcitx::InputContext *ic);
    // Whether the model that translates is there (it may have been fetched just now).
    bool canTranslate();
    bool knowsLanguages() const;
    std::string translatorModel() const;
    // Those of an application, which stay where they are when they change.
    const SessionConfig &sessionConfig(const std::string &program);
    std::vector<std::string> lookupEmoji(const std::vector<std::string> &keys);
    const WordList &englishWords() const { return englishWords_; }
    BlockList &blockList() { return blockList_; }
    Forms &forms() { return forms_; }
    EmojiUse &emojiUse() { return emojiUse_; }
    RecentCommits &recentCommits() { return recentCommits_; }
    const Meanings &meanings() const { return *meanings_; }
    const Shortcodes &shortcodes() const { return shortcodes_; }
    const Slips &slips() const { return slips_; }
    const Towns &towns() const { return *towns_; }
    const Extras &extras() const { return *extras_; }
    const Dictionary &postalCodes() const { return *postalCodes_; }
    const Dictionary &translations() const { return *translations_; }
    const Dictionary &synonyms() const { return *synonyms_; }
    const KanjiParts &kanjiParts() const { return *kanjiParts_; }
    // Until Fcitx restarts, or learning goes on again.
    bool learningPaused() const { return learningPaused_; }
    bool learningDisabled(const std::string &program) const;
    bool checksBeforeSend(const std::string &program, bool terminal) const;
    void setLearningPaused(bool paused, fcitx::InputContext *ic);
    void switchSettings(const Switched &what);
    // In the status area.
    void showKanaMode(KanaMode mode, fcitx::InputContext *ic);
    std::optional<std::string> profileOf(const std::string &program) const;
    fcitx::Instance *instance() const { return instance_; }
    void showNotice(const std::string &text, fcitx::InputContext *ic);
    bool escapeTurnsOff(const std::string &program) const;
    bool takesCommands(const std::string &program, bool terminal) const;
    // Whether Fcitx turns the input method on with the key.
    bool turnsOn(const Key &key) const;
    // A key goes to the application.
    void keyPassed(const Key &key, fcitx::InputContext *ic);

private:
    void turnOff(fcitx::InputContext *ic);
    // The caret is in this field now, or it is another kind of field.
    void fieldEntered(fcitx::InputContext *ic);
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
    EmojiUse emojiUse_;   // which emoji were put in (emoji-used.tsv)
    RecentCommits recentCommits_; // in memory only
    std::string englishWordsPath_;
    std::unique_ptr<Meanings> meanings_ = std::make_unique<Meanings>(); // not movable
    std::string meaningsPath_;
    Shortcodes shortcodes_;
    Slips slips_;
    std::string slipsPath_;
    std::unique_ptr<Towns> towns_ = std::make_unique<Towns>(); // not movable
    std::string townsPath_;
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
    // What is offered after a commit goes when the caret moves.
    std::unique_ptr<fcitx::HandlerTableEntry<fcitx::EventHandler>> surroundingWatch_;
    std::unique_ptr<fcitx::HandlerTableEntry<fcitx::EventHandler>> focusWatch_, capabilityWatch_;
    std::map<std::string, FieldSwitch> fieldSwitches_; // where the fields (of a program) share
                                                       // whether it is on
    fcitx::ScopedConnection modifiersWatch_;
    fcitx::EventDispatcher dispatcher_;
    std::string usagePath_; // (empty: there is no home directory)
    UsageLog usage_;
    std::unique_ptr<discord::Presence> presence_;
    std::unique_ptr<LocalBackend> backend_;
    fcitx::FactoryFor<AsterState> factory_;
    bool learningPaused_ = false;
    Switched switched_; // with a key, over the settings
    fcitx::SimpleAction learningAction_; // in the status area
    fcitx::SimpleAction kanaAction_;     // the same, with a menu of these
    fcitx::Menu kanaMenu_;
    std::array<fcitx::SimpleAction, 3> kanaActions_;

    // Checking for new releases, on its own thread.
    std::thread updateThread_;
    std::mutex updateMutex_;
    std::condition_variable updateWake_;
    bool updateStopping_ = false;
    std::atomic<bool> checkForUpdates_{true}, autoBackup_{true};
    update::Fetcher updateFetcher_;
};

class AsterEngineFactory : public fcitx::AddonFactory {
public:
    fcitx::AddonInstance *create(fcitx::AddonManager *manager) override {
        return new AsterEngine(manager->instance());
    }
};

} // namespace aster
