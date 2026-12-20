#pragma once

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

#include <atomic>
#include <condition_variable>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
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
                                   defaultKeys(KeyAction::FixCommit), keyConstrain()};);

FCITX_CONFIGURATION(
    AsterConfig,
    fcitx::Option<std::string> modelPath{
        this, "ModelPath", "Zenz model (.gguf) path (empty: auto-detect)", ""};
    fcitx::Option<std::string> dictionaryPath{
        this, "DictionaryPath", "Word dictionary path (empty: auto-detect)", ""};
    fcitx::Option<std::string> appDictionaries{
        this, "AppDictionaries",
        "Dictionaries used only in some applications (code = programming; soffice.bin = medicine, law)",
        ""};
    fcitx::Option<std::string> profile{
        this, "Profile", "Profile passed to zenz-v3 (e.g. name/occupation)", ""};
    fcitx::Option<std::string> appProfiles{
        this, "AppProfiles", "Profiles by application (foot, code = name/engineer; thunderbird = ...)",
        ""};
    fcitx::Option<bool> useContext{this, "UseContext",
                                   "Use the text left of the cursor as context", true};
    fcitx::Option<int, fcitx::IntConstrain> numCandidates{
        this, "NumCandidates", "Number of Zenzai candidates", 6, fcitx::IntConstrain(1, 16)};
    fcitx::Option<int, fcitx::IntConstrain> beamWidth{
        this, "BeamWidth", "Beam width of the search", 6, fcitx::IntConstrain(1, 16)};
    fcitx::Option<int, fcitx::IntConstrain> pageSize{
        this, "PageSize", "Candidates per page", 9, fcitx::IntConstrain(1, 10)};
    fcitx::Option<int, fcitx::IntConstrain> threads{
        this, "Threads", "Inference threads (0: auto)", 0, fcitx::IntConstrain(0, 64)};
    fcitx::Option<bool> enablePrediction{this, "EnablePrediction",
                                         "Show predictions while typing", true};
    fcitx::Option<int, fcitx::IntConstrain> numPredictions{
        this, "NumPredictions", "Number of predictions", 4, fcitx::IntConstrain(1, 9)};
    fcitx::Option<bool> enableLearning{
        this, "EnableLearning", "Learn chosen candidates (stored in ~/.local/share/aster)", true};
    fcitx::Option<bool> enableEmoji{this, "EnableEmoji",
                                    "Offer emoji for the reading in conversion", true};
    fcitx::Option<bool> enableEnglishCompletion{
        this, "EnableEnglishCompletion", "Complete English words (Shift+letter word mode)", true};
    fcitx::Option<bool> enableEmojiShortcodes{
        this, "EnableEmojiShortcodes", "Emoji shortcodes such as :+1: (Slack/Discord style)", true};
    fcitx::Option<bool> enableSymbols{this, "EnableSymbols",
                                      "Offer symbols and emoticons (ひだり → ←)", true};
    fcitx::Option<bool> enableSingleKanji{
        this, "EnableSingleKanji", "Offer single kanji and old forms (あい → 藍)", true};
    fcitx::Option<bool> enableDateTime{
        this, "EnableDateTime", "Offer dates and times (きょう → 2026/12/16)", true};
    fcitx::Option<bool> enableCalculator{
        this, "EnableCalculator", "Calculate and rewrite numbers (12*3= → 36, 1234 → 1,234)", true};
    fcitx::Option<bool> enablePostalCode{
        this, "EnablePostalCode", "Offer the address of a postal code (1000001 → 東京都千代田区千代田)",
        true};
    fcitx::Option<bool> predictNext{
        this, "PredictNext", "Offer what may come next after a commit (Tab takes it)", false};
    fcitx::Option<bool> checkHomophones{
        this, "CheckHomophones", "Tell when a word just committed may be in the wrong kanji",
        false};
    fcitx::Option<bool> suggestWords{
        this, "SuggestWords",
        "Offer to register words often written one after the other (山田, 花子 → 山田花子)", false};
    fcitx::Option<bool> enableRomaji{
        this, "EnableRomaji", "Offer the word in Roman letters (とうきょう → Tokyo)", true};
    fcitx::Option<bool> enableTranslations{
        this, "EnableTranslations", "Offer the word in English (りんご → apple)", true};
    fcitx::Option<bool> enableKanjiParts{
        this, "EnableKanjiParts", "Find kanji by the names of their parts (さんずいあお → 清)", true};
    fcitx::Option<bool> correctKeyShift{
        this, "CorrectKeyShift", "Correct typing one key off to the side (lupijs → きょうは)", true};
    fcitx::Option<bool> correctTypos{
        this, "CorrectTypos", "Offer what was meant for a slip of the fingers (arigatuo → ありがとう)",
        true};
    fcitx::Option<bool> correctEnglish{
        this, "CorrectEnglish",
        "Offer the letters as typed for an English word typed with kana on (hello: へっぉ)", true};
    fcitx::Option<bool> liveConversion{
        this, "LiveConversion", "Live conversion: show the conversion while typing", false};
    fcitx::Option<bool> chordInput{
        this, "ChordInput", "Chorded romaji: press the keys of a syllable together (K+O → こ)",
        false};
    fcitx::Option<std::string> romajiTable{
        this, "RomajiTable", "Romaji table (empty: standard, azik, or a file)", ""};
    fcitx::Option<bool> keepRepeatedLetters{
        this, "KeepRepeatedLetters",
        "Keep a consonant typed three times or more as it is (wwww, not っっっw)", false};
    fcitx::Option<bool> kanaInput{
        this, "KanaInput", "Type kana by the JIS kana keyboard instead of romaji", false};
    fcitx::Option<bool> thumbShift{
        this, "ThumbShift", "Type kana by thumb-shift (NICOLA) instead of romaji", false};
    fcitx::Option<std::string> thumbLeftKey{this, "ThumbLeftKey", "Left thumb key", "Muhenkan"};
    fcitx::Option<std::string> thumbRightKey{
        this, "ThumbRightKey", "Right thumb key (space on US keyboards)", "Henkan"};
    fcitx::Option<int, fcitx::IntConstrain> thumbShiftTime{
        this, "ThumbShiftTime", "Thumb-shift: keys pressed within this time go together (ms)", 100,
        fcitx::IntConstrain(20, 500)};
    fcitx::Option<bool> showMeanings{this, "ShowMeanings",
                                     "Show the meaning of the selected candidate", true};
    fcitx::Option<bool> showMeaningList{
        this, "ShowMeaningList", "Show short meanings next to the candidates when several have one",
        true};
    fcitx::Option<bool> discordPresence{
        this, "DiscordPresence",
        "Show Aster on your Discord profile while typing (with today's counts; no text)", false};
    fcitx::Option<bool> discordAlways{
        this, "DiscordAlways", "Show it on Discord always, not only while typing", false};
    fcitx::Option<std::string> discordClientId{
        this, "DiscordClientId", "Discord application id (empty: Aster's own)", ""};
    fcitx::Option<bool> checkForUpdates{
        this, "CheckForUpdates", "Tell about new releases (checks GitHub once an hour)", true};
    fcitx::Option<bool> fullWidthSpace{this, "FullWidthSpace",
                                       "Insert full-width space", true};
    fcitx::Option<bool> useGpu{
        this, "UseGpu", "Run the model on the GPU (if llama.cpp was built for one)", false};
    fcitx::Option<AsterPunctuation> punctuation{this, "Punctuation", "Punctuation",
                                                AsterPunctuation::Japanese};
    fcitx::Option<AsterFuriganaStyle> furiganaStyle{
        this, "FuriganaStyle", "How readings are added to kanji (学校（がっこう）, <ruby>, ｜学校《がっこう》)",
        AsterFuriganaStyle::Paren};
    fcitx::Option<AsterAlnumWidth> alnumWidth{
        this, "AlnumWidth", "Width of digits and letters in conversions", AsterAlnumWidth::Keep};
    fcitx::Option<bool> autoCloseBrackets{
        this, "AutoCloseBrackets", "Close brackets (「 → 「」, with the cursor between them)", false};
    fcitx::Option<bool> spaceAroundAlnum{
        this, "SpaceAroundAlnum", "Put a space between Japanese and digits or letters", false};
    fcitx::Option<bool> halfWidthSymbols{this, "HalfWidthSymbols",
                                         "Type ! ? ~ half-width (not ！？〜)", false};
    fcitx::Option<std::string> offApps{
        this, "OffApps", "Applications to start in with the input method off (firefox, foot)", ""};
    fcitx::Option<std::string> noLearningApps{
        this, "NoLearningApps", "Applications where nothing is learned", ""};
    fcitx::Option<std::string> notation{
        this, "Notation",
        "Spellings to prefer, also in sentences (such as ください, できる, 子ども)", ""};
    fcitx::Option<std::string> syncFolder{
        this, "SyncFolder",
        "Folder to share learned words and the user dictionary through (empty: not shared)", ""};
    fcitx::Option<AsterKeyConfig> keys{this, "Keys", "Keys"};);

class AsterEngine;

// Connects a Session to one Fcitx input context.
class FcitxHost : public SessionHost {
public:
    FcitxHost(AsterEngine *engine, fcitx::InputContext *ic) : engine_(engine), ic_(ic) {}

    void commit(const std::string &text) override;
    void update(const SessionView &view) override;
    void commitAround(const std::string &left, const std::string &right) override;
    void moveRight() override;
    void forwardKey(const Key &key) override;
    std::optional<std::string> surroundingText() override;
    std::string textAfterCaret() override;
    bool sensitive() const override;
    bool learningPaused() const override;
    void setLearningPaused(bool paused) override;
    bool learningDisabled() const override;
    std::optional<std::string> profile() const override;
    std::string program() const override;
    void notify(const std::string &text) override;
    bool editWord(const std::string &reading, const std::string &stored) override;
    std::optional<std::string> textBeforeCaret(size_t length) override;
    void deleteBeforeCaret(const std::string &text) override;
    bool canReplace() override { return surrounding() != nullptr; }
    void deleteAround(const std::string &left, const std::string &right) override;
    std::string selectedText() override;
    void deleteSelection() override;
    // The application (or the user in it) may have changed the text.
    void forgetExpected() { told_.reset(); }
    void told();
    // Does what waits for the application to tell what is in it.
    void goOn();
    std::vector<std::string> lookupEmoji(const std::vector<std::string> &keys) override;
    std::vector<std::string> completeEnglish(const std::string &prefix, size_t limit) override;
    std::optional<size_t> englishRank(const std::string &word) override;
    BlockList *blockList() override;
    bool isSymbol(const std::string &text) override;
    std::string describe(const std::string &text) override;
    std::vector<Extra> lookupExtras(const std::string &key) override;
    std::vector<std::string> lookupPostalCode(const std::string &code) override;
    std::vector<std::pair<std::string, int>> lookupTranslations(const std::string &word) override;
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
    void deleteSurrounding(int offset, unsigned int size);
    // `insert` puts the text at the caret, which goes between the two.
    void insertInto(const std::string &left, const std::string &right,
                    const std::function<void()> &insert);
    void expect(const Around &before, Around after);
    bool onWayland() const;
    bool waiting() const { return !waiting_.empty(); }
    void waitFor(uint64_t microseconds);
    void showPreedit(const std::string &text);
    static std::u32string leftOf(const Around &around);
    static bool sameEnd(const std::u32string &a, const std::u32string &b);
    void askToTell(const std::string &text);

    AsterEngine *engine_;
    fcitx::InputContext *ic_;
    // What the application told before text was committed or deleted, and what
    // it will tell (told_ is empty: it did).
    std::optional<Around> told_;
    Around expected_;
    // A deletion and what follows it, until the application told; and what is
    // around the caret after them.
    std::vector<std::function<void()>> waiting_;
    fcitx::SurroundingText held_;
    enum class Wait { No, ToAsk, Asked, Told, Inserted };
    Wait wait_ = Wait::No;
    bool settled_ = false; // deletes now
    std::string probe_;    // the character put there to make it tell
    int extra_ = 0;        // and to delete, where that is not done anyway
    std::unique_ptr<fcitx::EventSourceTime> waitTimer_;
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
    const SessionConfig &sessionConfig() const { return sessionConfig_; }
    std::vector<std::string> lookupEmoji(const std::vector<std::string> &keys);
    const WordList &englishWords() const { return englishWords_; }
    BlockList &blockList() { return blockList_; }
    const Meanings &meanings() const { return *meanings_; }
    const Shortcodes &shortcodes() const { return shortcodes_; }
    const Extras &extras() const { return *extras_; }
    const Dictionary &postalCodes() const { return *postalCodes_; }
    const Dictionary &translations() const { return *translations_; }
    const KanjiParts &kanjiParts() const { return *kanjiParts_; }
    // Until Fcitx restarts, or learning goes on again.
    bool learningPaused() const { return learningPaused_; }
    bool learningDisabled(const std::string &program) const;
    void setLearningPaused(bool paused, fcitx::InputContext *ic);
    std::optional<std::string> profileOf(const std::string &program) const;
    fcitx::Instance *instance() const { return instance_; }
    void showNotice(const std::string &text, fcitx::InputContext *ic);

private:
    void onResult(ConversionResult result);
    void applyConfig();
    void applyKeys();
    std::string resolveDataFile(const std::string &configured, const char *env,
                                const std::string &fileName) const;

    void updateLoop();
    void notifyUpdate(const update::Release &release);
    // Tells once that there is no model, and where to get it.
    void notifyNoModel();

    FCITX_ADDON_DEPENDENCY_LOADER(emoji, instance_->addonManager());
    FCITX_ADDON_DEPENDENCY_LOADER(notifications, instance_->addonManager());

    fcitx::Instance *instance_;
    AsterConfig config_;
    SessionConfig sessionConfig_;
    WordList englishWords_;
    BlockList blockList_; // candidates not to show (blocked.tsv)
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
    std::unique_ptr<KanjiParts> kanjiParts_ = std::make_unique<KanjiParts>();
    std::string kanjiPartsPath_;
    std::string shortcodesPath_;
    bool modelMissing_ = false;
    // What is offered after a commit goes when the caret moves.
    std::unique_ptr<fcitx::HandlerTableEntry<fcitx::EventHandler>> surroundingWatch_;
    fcitx::EventDispatcher dispatcher_;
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
