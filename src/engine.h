#pragma once

#include "composer.h"
#include "history.h"
#include "worker.h"
#include "zenz.h"

#include <fcitx-config/configuration.h>
#include <fcitx-config/iniparser.h>
#include <fcitx-utils/eventdispatcher.h>
#include <fcitx-utils/key.h>
#include <fcitx/addonfactory.h>
#include <fcitx/addonmanager.h>
#include <fcitx/inputcontextproperty.h>
#include <fcitx/inputmethodengine.h>
#include <fcitx/instance.h>

#include <cstdint>
#include <deque>
#include <memory>
#include <string>
#include <unordered_set>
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
    fcitx::Option<bool> fullWidthSpace{this, "FullWidthSpace",
                                       "Insert full-width space", true};);

enum class Mode { Input, Conversion };

struct AsterState : public fcitx::InputContextProperty {
    Composer composer;
    Mode mode = Mode::Input;
    std::vector<std::string> candidates;
    std::unordered_set<std::string> emojiCandidates; // candidates that are emoji
    int selected = 0;
    size_t convLength = 0;  // number of kana characters being converted
    std::u32string history; // recently committed text (fallback context)
    uint64_t pendingId = 0; // id of the conversion running in the background
    std::deque<fcitx::Key> queuedKeys; // keys typed while waiting for it

    // Predictions shown while typing.
    uint64_t predictionId = 0;        // running prediction request
    std::u32string requestedKana;     // reading of the latest prediction request
    std::vector<std::string> suggestions;
    std::u32string suggestionKana;    // reading the suggestions were made for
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

    void selectCandidate(fcitx::InputContext *ic, int index);

private:
    AsterState *state(fcitx::InputContext *ic);

    bool dispatchKey(fcitx::InputContext *ic, AsterState *s, const fcitx::Key &key);
    void replayQueuedKeys(fcitx::InputContext *ic, AsterState *s);
    void onResult(ConversionResult result);
    void cancelPending(AsterState *s);
    void requestPrediction(fcitx::InputContext *ic, AsterState *s);
    void clearPrediction(AsterState *s);
    void selectSuggestions(fcitx::InputContext *ic, AsterState *s);
    void insertChar(fcitx::InputContext *ic, AsterState *s, const fcitx::Key &key, char ch);
    bool handleInputKey(fcitx::InputContext *ic, AsterState *s, const fcitx::Key &key);
    bool handleConversionKey(fcitx::InputContext *ic, AsterState *s, const fcitx::Key &key);

    void startConversion(fcitx::InputContext *ic, AsterState *s, size_t length,
                         bool useModel = true);
    void selectVariant(fcitx::InputContext *ic, AsterState *s, int variant);
    void commitSelected(fcitx::InputContext *ic, AsterState *s, bool continueRest);
    void commitText(fcitx::InputContext *ic, AsterState *s, const std::string &text);
    void commitAll(fcitx::InputContext *ic, AsterState *s);
    void clear(AsterState *s);
    void updateUI(fcitx::InputContext *ic, AsterState *s);

    bool canLearn(fcitx::InputContext *ic) const;
    void learn(fcitx::InputContext *ic, AsterState *s, size_t length, const std::string &text);
    std::vector<std::string> lookupEmoji(const std::vector<std::string> &keys);
    std::string leftContext(fcitx::InputContext *ic, AsterState *s) const;
    std::string resolveModelPath() const;
    std::string resolveDataFile(const std::string &configured, const char *env,
                                const std::string &fileName) const;
    ZenzOptions makeOptions() const;

    FCITX_ADDON_DEPENDENCY_LOADER(emoji, instance_->addonManager());

    fcitx::Instance *instance_;
    AsterConfig config_;
    fcitx::FactoryFor<AsterState> factory_;
    UserHistory history_;
    std::string historyPath_;
    fcitx::EventDispatcher dispatcher_;
    std::unique_ptr<ConversionWorker> worker_;
    uint64_t nextRequestId_ = 1;
};

class AsterEngineFactory : public fcitx::AddonFactory {
public:
    fcitx::AddonInstance *create(fcitx::AddonManager *manager) override {
        return new AsterEngine(manager->instance());
    }
};

} // namespace aster
