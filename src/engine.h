#pragma once

#include "localbackend.h"
#include "meanings.h"
#include "shortcodes.h"
#include "update.h"
#include "session.h"
#include "wordlist.h"

#include <fcitx-config/configuration.h>
#include <fcitx-config/iniparser.h>
#include <fcitx-utils/eventdispatcher.h>
#include <fcitx-utils/key.h>
#include <fcitx/addonfactory.h>
#include <fcitx/addonmanager.h>
#include <fcitx/inputcontextproperty.h>
#include <fcitx/inputmethodengine.h>
#include <fcitx/instance.h>

#include <atomic>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace aster {

FCITX_CONFIGURATION(
    AsterConfig,
    fcitx::Option<std::string> modelPath{
        this, "ModelPath", "Zenz model (.gguf) path (empty: auto-detect)", ""};
    fcitx::Option<std::string> dictionaryPath{
        this, "DictionaryPath", "Word dictionary path (empty: auto-detect)", ""};
    fcitx::Option<std::string> profile{
        this, "Profile", "Profile passed to zenz-v3 (e.g. name/occupation)", ""};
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
    fcitx::Option<bool> correctKeyShift{
        this, "CorrectKeyShift", "Correct typing one key off to the side (lupijs → きょうは)", true};
    fcitx::Option<bool> showMeanings{this, "ShowMeanings",
                                     "Show the meaning of the selected candidate", true};
    fcitx::Option<bool> checkForUpdates{
        this, "CheckForUpdates", "Tell about new releases (checks GitHub once an hour)", true};
    fcitx::Option<bool> fullWidthSpace{this, "FullWidthSpace",
                                       "Insert full-width space", true};);

class AsterEngine;

// Connects a Session to one Fcitx input context.
class FcitxHost : public SessionHost {
public:
    FcitxHost(AsterEngine *engine, fcitx::InputContext *ic) : engine_(engine), ic_(ic) {}

    void commit(const std::string &text) override;
    void update(const SessionView &view) override;
    void forwardKey(const Key &key) override;
    std::optional<std::string> surroundingText() override;
    bool sensitive() const override;
    std::vector<std::string> lookupEmoji(const std::vector<std::string> &keys) override;
    std::vector<std::string> completeEnglish(const std::string &prefix, size_t limit) override;
    std::string describe(const std::string &text) override;
    std::vector<Extra> lookupExtras(const std::string &key) override;
    std::vector<std::pair<std::string, std::string>> lookupShortcodes(const std::string &prefix,
                                                                      size_t limit) override;

private:
    AsterEngine *engine_;
    fcitx::InputContext *ic_;
};

struct AsterState : public fcitx::InputContextProperty {
    AsterState(AsterEngine *engine, fcitx::InputContext *ic);
    FcitxHost host;
    Session session;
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
    const Meanings &meanings() const { return *meanings_; }
    const Shortcodes &shortcodes() const { return shortcodes_; }
    const Extras &extras() const { return *extras_; }

private:
    void onResult(ConversionResult result);
    void applyConfig();
    std::string resolveDataFile(const std::string &configured, const char *env,
                                const std::string &fileName) const;

    void updateLoop();
    void notifyUpdate(const update::Release &release);

    FCITX_ADDON_DEPENDENCY_LOADER(emoji, instance_->addonManager());
    FCITX_ADDON_DEPENDENCY_LOADER(notifications, instance_->addonManager());

    fcitx::Instance *instance_;
    AsterConfig config_;
    SessionConfig sessionConfig_;
    WordList englishWords_;
    std::string englishWordsPath_;
    std::unique_ptr<Meanings> meanings_ = std::make_unique<Meanings>(); // not movable
    std::string meaningsPath_;
    Shortcodes shortcodes_;
    std::unique_ptr<Extras> extras_ = std::make_unique<Extras>(); // not movable
    std::string extrasPath_;
    std::string shortcodesPath_;
    fcitx::EventDispatcher dispatcher_;
    std::unique_ptr<LocalBackend> backend_;
    fcitx::FactoryFor<AsterState> factory_;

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
