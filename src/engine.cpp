#include "engine.h"

#include "kana.h"
#include "utf8.h"

#include <emoji_public.h>
#include <fcitx-utils/key.h>
#include <fcitx-utils/log.h>
#include <fcitx-utils/textformatflags.h>
#include <fcitx/candidatelist.h>
#include <fcitx/inputcontext.h>
#include <fcitx/inputcontextmanager.h>
#include <fcitx/inputpanel.h>
#include <fcitx/text.h>
#include <fcitx/userinterface.h>

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <thread>

namespace aster {

namespace {

constexpr const char *kConfigFile = "conf/aster.conf";
constexpr size_t kHistoryLength = 40;
constexpr const char *kModelFileName = "zenz-v3.1-small.gguf";

class AsterCandidateWord : public fcitx::CandidateWord {
public:
    AsterCandidateWord(AsterEngine *engine, const std::string &text, int index,
                       const std::string &comment = {})
        : fcitx::CandidateWord(fcitx::Text(text)), engine_(engine), index_(index) {
        if (!comment.empty()) {
            setComment(fcitx::Text(comment));
        }
    }

    void select(fcitx::InputContext *ic) const override {
        engine_->selectCandidate(ic, index_);
    }

private:
    AsterEngine *engine_;
    int index_;
};

bool hasModifier(const fcitx::Key &key) {
    return key.states().testAny(fcitx::KeyStates{fcitx::KeyState::Ctrl, fcitx::KeyState::Alt,
                                                 fcitx::KeyState::Super, fcitx::KeyState::Super2,
                                                 fcitx::KeyState::Hyper});
}

bool isShift(const fcitx::Key &key) { return key.states().test(fcitx::KeyState::Shift); }

// Printable ASCII typed without Ctrl/Alt/Super (Shift allowed).
char printableAscii(const fcitx::Key &key) {
    if (hasModifier(key)) {
        return 0;
    }
    const auto sym = key.sym();
    if (sym >= FcitxKey_exclam && sym <= FcitxKey_asciitilde) {
        return static_cast<char>(sym);
    }
    return 0;
}

std::string cursorPrefixBytes(const std::u32string &text, size_t cursor) {
    return toU8(text.substr(0, std::min(cursor, text.size())));
}

} // namespace

AsterEngine::AsterEngine(fcitx::Instance *instance)
    : instance_(instance), factory_([](fcitx::InputContext &) { return new AsterState; }) {
    instance_->inputContextManager().registerProperty("asterState", &factory_);
    dispatcher_.attach(&instance_->eventLoop());
    worker_ = std::make_unique<ConversionWorker>(
        // Both callbacks run on the worker thread; hop to the main thread.
        [this](ConversionResult result) {
            dispatcher_.schedule(
                [this, result = std::move(result)]() mutable { onResult(std::move(result)); });
        },
        [this](const std::string &error) {
            dispatcher_.schedule([error]() { FCITX_ERROR() << "aster: " << error; });
        });
    reloadConfig();

    if (const char *xdg = std::getenv("XDG_DATA_HOME"); xdg && *xdg) {
        historyPath_ = std::string(xdg) + "/aster/history.tsv";
    } else if (const char *home = std::getenv("HOME")) {
        historyPath_ = std::string(home) + "/.local/share/aster/history.tsv";
    }
    if (!historyPath_.empty()) {
        history_.load(historyPath_);
    }
}

AsterEngine::~AsterEngine() {
    worker_.reset(); // joins the worker thread
    dispatcher_.detach();
}

AsterState *AsterEngine::state(fcitx::InputContext *ic) { return ic->propertyFor(&factory_); }

void AsterEngine::reloadConfig() {
    fcitx::readAsIni(config_, kConfigFile);
    worker_->setOptions(makeOptions());
}

void AsterEngine::setConfig(const fcitx::RawConfig &config) {
    config_.load(config, true);
    fcitx::safeSaveAsIni(config_, kConfigFile);
    worker_->setOptions(makeOptions());
}

std::string AsterEngine::resolveDataFile(const std::string &configured, const char *env,
                                         const std::string &fileName) const {
    namespace fs = std::filesystem;
    if (!configured.empty()) {
        return configured;
    }
    if (const char *value = std::getenv(env); value && *value) {
        return value;
    }
    std::vector<std::string> candidates;
    if (const char *xdg = std::getenv("XDG_DATA_HOME"); xdg && *xdg) {
        candidates.push_back(std::string(xdg) + "/aster/" + fileName);
    } else if (const char *home = std::getenv("HOME")) {
        candidates.push_back(std::string(home) + "/.local/share/aster/" + fileName);
    }
    candidates.push_back("/usr/local/share/aster/" + fileName);
    candidates.push_back("/usr/share/aster/" + fileName);
    for (const auto &path : candidates) {
        std::error_code ec;
        if (fs::exists(path, ec)) {
            return path;
        }
    }
    return {};
}

std::string AsterEngine::resolveModelPath() const {
    return resolveDataFile(*config_.modelPath, "ASTER_MODEL", kModelFileName);
}

ZenzOptions AsterEngine::makeOptions() const {
    ZenzOptions options;
    options.modelPath = resolveModelPath();
    options.dictionaryPath =
        resolveDataFile(*config_.dictionaryPath, "ASTER_DICTIONARY", "dictionary.tsv");
    options.threads = *config_.threads;
    if (options.threads <= 0) {
        const unsigned hw = std::thread::hardware_concurrency();
        options.threads = static_cast<int>(std::clamp(hw / 2, 1u, 16u));
    }
    options.beamWidth = *config_.beamWidth;
    return options;
}

void AsterEngine::activate(const fcitx::InputMethodEntry &, fcitx::InputContextEvent &) {
    // Load the model in the background so the first conversion is fast.
    worker_->preload();
}

void AsterEngine::deactivate(const fcitx::InputMethodEntry &,
                             fcitx::InputContextEvent &event) {
    auto *ic = event.inputContext();
    auto *s = state(ic);
    commitAll(ic, s);
    s->queuedKeys.clear();
}

void AsterEngine::reset(const fcitx::InputMethodEntry &, fcitx::InputContextEvent &event) {
    auto *ic = event.inputContext();
    auto *s = state(ic);
    commitAll(ic, s);
    s->queuedKeys.clear();
}

void AsterEngine::keyEvent(const fcitx::InputMethodEntry &, fcitx::KeyEvent &keyEvent) {
    auto *ic = keyEvent.inputContext();
    auto *s = state(ic);
    if (keyEvent.isRelease()) {
        return;
    }
    const auto key = keyEvent.rawKey().check(FcitxKey_KP_Enter) ? fcitx::Key(FcitxKey_Return)
                                                                : keyEvent.key();
    if (s->pendingId != 0) {
        // A conversion is running in the background.
        if (key.check(FcitxKey_Escape)) {
            cancelPending(s);
            s->queuedKeys.clear();
            updateUI(ic, s);
        } else {
            // Replay the key once the result arrives, so typing ahead behaves
            // exactly as if the conversion had been instantaneous.
            s->queuedKeys.push_back(key);
        }
        keyEvent.filterAndAccept();
        return;
    }
    if (dispatchKey(ic, s, key)) {
        keyEvent.filterAndAccept();
    }
}

bool AsterEngine::dispatchKey(fcitx::InputContext *ic, AsterState *s, const fcitx::Key &key) {
    if (s->mode == Mode::Conversion) {
        return handleConversionKey(ic, s, key);
    }
    return handleInputKey(ic, s, key);
}

void AsterEngine::replayQueuedKeys(fcitx::InputContext *ic, AsterState *s) {
    while (!s->queuedKeys.empty() && s->pendingId == 0) {
        const fcitx::Key key = s->queuedKeys.front();
        s->queuedKeys.pop_front();
        if (!dispatchKey(ic, s, key)) {
            // Not for us (e.g. Return after everything was committed).
            ic->forwardKey(key, false);
            ic->forwardKey(key, true);
        }
    }
}

void AsterEngine::cancelPending(AsterState *s) {
    if (s->pendingId == 0) {
        return;
    }
    worker_->cancel();
    if (s->pendingId == s->predictionId) {
        s->predictionId = 0;
        s->requestedKana.clear();
    }
    s->pendingId = 0;
    s->mode = Mode::Input;
    s->candidates.clear();
}

void AsterEngine::onResult(ConversionResult result) {
    instance_->inputContextManager().foreach([this, &result](fcitx::InputContext *ic) {
        auto *s = state(ic);
        if (result.kind == RequestKind::Prediction) {
            if (s->predictionId != result.id) {
                return true;
            }
            s->predictionId = 0;
            std::vector<std::string> suggestions;
            if (canLearn(ic)) {
                suggestions = history_.predict(toU8(result.kana), *config_.numPredictions);
            }
            for (auto &cand : result.candidates) {
                if (static_cast<int>(suggestions.size()) < *config_.numPredictions &&
                    std::find(suggestions.begin(), suggestions.end(), cand) == suggestions.end()) {
                    suggestions.push_back(std::move(cand));
                }
            }
            s->suggestions = std::move(suggestions);
            s->suggestionKana = std::move(result.kana);
            if (s->pendingId == result.id) {
                // Tab was pressed before the predictions arrived.
                s->pendingId = 0;
                selectSuggestions(ic, s);
                replayQueuedKeys(ic, s);
            } else {
                updateUI(ic, s);
            }
            return false;
        }
        if (s->pendingId != result.id) {
            return true;
        }
        s->pendingId = 0;
        // Model candidates first, then emoji, then the kana variants already listed.
        std::vector<std::string> merged = std::move(result.candidates);
        if (*config_.enableEmoji) {
            std::vector<std::string> keys = merged;
            keys.insert(keys.end(), s->candidates.begin(), s->candidates.end());
            for (auto &emoji : lookupEmoji(keys)) {
                if (std::find(merged.begin(), merged.end(), emoji) == merged.end()) {
                    s->emojiCandidates.insert(emoji);
                    merged.push_back(std::move(emoji));
                }
            }
        }
        for (auto &variant : s->candidates) {
            if (std::find(merged.begin(), merged.end(), variant) == merged.end()) {
                merged.push_back(std::move(variant));
            }
        }
        if (canLearn(ic)) {
            // Candidates chosen before for this reading come first.
            history_.rerank(toU8(s->composer.kana().substr(0, s->convLength)), merged);
        }
        s->candidates = std::move(merged);
        s->selected = 0;
        updateUI(ic, s);
        replayQueuedKeys(ic, s);
        return false;
    });
}

bool AsterEngine::canLearn(fcitx::InputContext *ic) const {
    return *config_.enableLearning &&
           !ic->capabilityFlags().testAny(fcitx::CapabilityFlag::PasswordOrSensitive);
}

void AsterEngine::learn(fcitx::InputContext *ic, AsterState *s, size_t length,
                        const std::string &text) {
    if (!canLearn(ic) || s->pendingId != 0) {
        return;
    }
    const std::string reading = toU8(s->composer.kana().substr(0, length));
    history_.record(reading, text);
    if (!historyPath_.empty() && !history_.save(historyPath_)) {
        FCITX_WARN() << "aster: failed to save " << historyPath_;
    }
}

std::vector<std::string> AsterEngine::lookupEmoji(const std::vector<std::string> &keys) {
    constexpr size_t kMaxEmoji = 10;
    std::vector<std::string> found;
    auto *addon = emoji();
    if (!addon) {
        return found;
    }
    // CLDR keywords are a mix of kanji, hiragana and katakana (猫, すし, ネコ),
    // so every conversion candidate of the reading serves as a key.
    for (const auto &key : keys) {
        for (const auto &e : addon->call<fcitx::IEmoji::query>("ja", key, false)) {
            if (found.size() >= kMaxEmoji) {
                return found;
            }
            if (std::find(found.begin(), found.end(), e) == found.end()) {
                found.push_back(e);
            }
        }
    }
    return found;
}

void AsterEngine::clearPrediction(AsterState *s) {
    if (s->predictionId != 0 && s->pendingId != s->predictionId) {
        worker_->cancel();
    }
    s->predictionId = 0;
    s->requestedKana.clear();
    s->suggestions.clear();
    s->suggestionKana.clear();
}

void AsterEngine::requestPrediction(fcitx::InputContext *ic, AsterState *s) {
    const std::u32string &kana = s->composer.fixedKana();
    if (!*config_.enablePrediction || s->mode != Mode::Input || s->pendingId != 0 ||
        kana.size() < 2) {
        if (s->mode == Mode::Input && s->pendingId == 0) {
            clearPrediction(s);
        }
        return;
    }
    if (kana == s->requestedKana) {
        return;
    }
    // Keep showing the previous suggestions while typing forward; drop them
    // once they no longer fit what is being typed.
    if (kana.compare(0, s->suggestionKana.size(), s->suggestionKana) != 0) {
        s->suggestions.clear();
        s->suggestionKana.clear();
    }
    ConversionRequest request;
    request.id = nextRequestId_++;
    request.kind = RequestKind::Prediction;
    request.kana = kana;
    request.length = kana.size();
    request.numCandidates = *config_.numPredictions;
    request.condition.profile = *config_.profile;
    if (*config_.useContext) {
        request.condition.leftContext = leftContext(ic, s);
    }
    s->predictionId = request.id;
    s->requestedKana = kana;
    worker_->submit(std::move(request));
}

void AsterEngine::selectSuggestions(fcitx::InputContext *ic, AsterState *s) {
    // Choosing a suggestion replaces the whole composition.
    s->composer.flush();
    const std::u32string kana = s->composer.kana();
    std::vector<std::string> candidates = std::move(s->suggestions);
    const std::string hiragana = toU8(kana);
    if (std::find(candidates.begin(), candidates.end(), hiragana) == candidates.end()) {
        candidates.push_back(hiragana);
    }
    clearPrediction(s);
    s->mode = Mode::Conversion;
    s->candidates = std::move(candidates);
    s->emojiCandidates.clear();
    s->selected = 0;
    s->convLength = kana.size();
    updateUI(ic, s);
}

void AsterEngine::insertChar(fcitx::InputContext *ic, AsterState *s, const fcitx::Key &key,
                             char ch) {
    // Shift+letter (an upper-case letter; Fcitx drops the Shift state from
    // normalized letter keys) starts an English word: letters are kept as
    // typed until Space ends it. (A lone Shift tap is left alone: Fcitx uses
    // Shift_L to switch input methods by default.)
    (void)key;
    if (std::isupper(static_cast<unsigned char>(ch))) {
        s->composer.setAlphaMode(true);
    }
    s->composer.insert(ch);
    updateUI(ic, s);
}

bool AsterEngine::handleInputKey(fcitx::InputContext *ic, AsterState *s, const fcitx::Key &key) {
    auto &c = s->composer;
    const auto sym = key.sym();

    if (c.empty()) {
        if (hasModifier(key)) {
            return false;
        }
        if (sym == FcitxKey_space && !isShift(key) && *config_.fullWidthSpace) {
            commitText(ic, s, "　");
            return true;
        }
        if (char ch = printableAscii(key)) {
            insertChar(ic, s, key, ch);
            return true;
        }
        return false;
    }

    if (char ch = printableAscii(key)) {
        insertChar(ic, s, key, ch);
        return true;
    }
    if (c.alphaMode() && sym == FcitxKey_space && !hasModifier(key)) {
        if (isShift(key)) {
            c.insertLiteral(U" "); // Shift+Space: a space inside English text
        } else {
            c.setAlphaMode(false); // Space ends the English word
        }
        updateUI(ic, s);
        return true;
    }
    if (hasModifier(key)) {
        // Emacs-like shortcuts that are common in IMEs.
        if (key.states().test(fcitx::KeyState::Ctrl)) {
            switch (sym) {
            case FcitxKey_h: c.backspace(); break;
            case FcitxKey_a: c.moveHome(); break;
            case FcitxKey_e: c.moveEnd(); break;
            case FcitxKey_b: c.moveLeft(); break;
            case FcitxKey_f: c.moveRight(); break;
            case FcitxKey_m: commitAll(ic, s); return true;
            default: return true;
            }
            if (c.empty()) {
                clear(s);
            }
            updateUI(ic, s);
        }
        return true;
    }

    switch (sym) {
    case FcitxKey_BackSpace: c.backspace(); break;
    case FcitxKey_Delete: c.del(); break;
    case FcitxKey_Left: c.moveLeft(); break;
    case FcitxKey_Right: c.moveRight(); break;
    case FcitxKey_Home: c.moveHome(); break;
    case FcitxKey_End: c.moveEnd(); break;
    case FcitxKey_Escape: clear(s); break;
    case FcitxKey_Return: commitAll(ic, s); return true;
    case FcitxKey_Tab:
    case FcitxKey_Down:
        if (*config_.enablePrediction) {
            if (!s->suggestions.empty() && s->suggestionKana == c.fixedKana()) {
                selectSuggestions(ic, s);
                return true;
            }
            if (s->predictionId != 0 && s->requestedKana == c.fixedKana()) {
                // Wait for the running prediction; keys typed meanwhile are queued.
                s->pendingId = s->predictionId;
                updateUI(ic, s);
                return true;
            }
        }
        c.flush();
        startConversion(ic, s, c.kana().size());
        return true;
    case FcitxKey_space:
    case FcitxKey_Henkan:
        c.flush();
        startConversion(ic, s, c.kana().size());
        return true;
    case FcitxKey_F6: selectVariant(ic, s, 0); return true;
    case FcitxKey_F7: selectVariant(ic, s, 1); return true;
    case FcitxKey_F8: selectVariant(ic, s, 2); return true;
    case FcitxKey_F9: selectVariant(ic, s, 3); return true;
    default: return true; // swallow other keys while composing
    }
    if (c.empty()) {
        clear(s);
    }
    updateUI(ic, s);
    return true;
}

bool AsterEngine::handleConversionKey(fcitx::InputContext *ic, AsterState *s,
                                      const fcitx::Key &key) {
    const auto sym = key.sym();
    const int total = static_cast<int>(s->candidates.size());
    const int pageSize = *config_.pageSize;
    const size_t kanaLength = s->composer.kana().size();

    if (!hasModifier(key) && sym >= FcitxKey_1 && sym <= FcitxKey_9) {
        const int index = (s->selected / pageSize) * pageSize + (sym - FcitxKey_1);
        if (index < total && (sym - FcitxKey_1) < pageSize) {
            selectCandidate(ic, index);
            return true;
        }
    }

    if (isShift(key) && !hasModifier(key) && (sym == FcitxKey_Left || sym == FcitxKey_Right)) {
        size_t length = s->convLength;
        if (sym == FcitxKey_Left && length > 1) {
            --length;
        } else if (sym == FcitxKey_Right && length < kanaLength) {
            ++length;
        }
        if (length != s->convLength) {
            startConversion(ic, s, length);
        }
        return true;
    }

    switch (sym) {
    case FcitxKey_space:
    case FcitxKey_Henkan:
    case FcitxKey_Down:
    case FcitxKey_Tab:
        if (total > 0) {
            if (isShift(key) && sym != FcitxKey_Down) {
                s->selected = (s->selected + total - 1) % total;
            } else {
                s->selected = (s->selected + 1) % total;
            }
        }
        updateUI(ic, s);
        return true;
    case FcitxKey_ISO_Left_Tab:
    case FcitxKey_Up:
        if (total > 0) {
            s->selected = (s->selected + total - 1) % total;
        }
        updateUI(ic, s);
        return true;
    case FcitxKey_Page_Down:
        if (total > 0) {
            s->selected = std::min(total - 1, (s->selected / pageSize + 1) * pageSize);
        }
        updateUI(ic, s);
        return true;
    case FcitxKey_Page_Up:
        if (total > 0) {
            s->selected = std::max(0, (s->selected / pageSize - 1) * pageSize);
        }
        updateUI(ic, s);
        return true;
    case FcitxKey_Return:
        commitSelected(ic, s, true);
        return true;
    case FcitxKey_Escape:
    case FcitxKey_BackSpace:
        s->mode = Mode::Input;
        s->candidates.clear();
        updateUI(ic, s);
        return true;
    case FcitxKey_Left:
    case FcitxKey_Right:
        s->mode = Mode::Input;
        s->candidates.clear();
        if (sym == FcitxKey_Left) {
            s->composer.moveEnd();
            s->composer.moveLeft();
        }
        updateUI(ic, s);
        return true;
    case FcitxKey_F6: selectVariant(ic, s, 0); return true;
    case FcitxKey_F7: selectVariant(ic, s, 1); return true;
    case FcitxKey_F8: selectVariant(ic, s, 2); return true;
    case FcitxKey_F9: selectVariant(ic, s, 3); return true;
    default:
        break;
    }

    if (char ch = printableAscii(key)) {
        // Typing during conversion: commit everything, then start new input.
        commitAll(ic, s);
        insertChar(ic, s, key, ch);
        return true;
    }
    if (hasModifier(key) && key.states().test(fcitx::KeyState::Ctrl) && sym == FcitxKey_m) {
        commitSelected(ic, s, true);
    }
    return true;
}

void AsterEngine::startConversion(fcitx::InputContext *ic, AsterState *s, size_t length,
                                  bool useModel) {
    const std::u32string kana = s->composer.kana();
    if (kana.empty()) {
        clear(s);
        updateUI(ic, s);
        return;
    }
    length = std::clamp<size_t>(length, 1, kana.size());
    s->composer.setAlphaMode(false);
    clearPrediction(s);
    const std::u32string reading = kana.substr(0, length);
    const std::string readingU8 = toU8(reading);

    std::vector<std::string> candidates;
    auto add = [&candidates](const std::string &text) {
        if (!text.empty() &&
            std::find(candidates.begin(), candidates.end(), text) == candidates.end()) {
            candidates.push_back(text);
        }
    };

    add(readingU8);
    add(toU8(hiraganaToKatakana(reading)));
    add(toU8(toHalfWidth(reading)));
    add(toU8(toFullWidthAscii(reading)));

    s->mode = Mode::Conversion;
    s->candidates = std::move(candidates);
    s->emojiCandidates.clear();
    s->selected = 0;
    s->convLength = length;

    if (useModel) {
        ConversionRequest request;
        request.id = nextRequestId_++;
        request.kana = kana;
        request.length = length;
        request.numCandidates = *config_.numCandidates;
        request.condition.profile = *config_.profile;
        if (*config_.useContext) {
            request.condition.leftContext = leftContext(ic, s);
        }
        s->pendingId = request.id;
        worker_->submit(std::move(request));
    }
    updateUI(ic, s);
}

void AsterEngine::selectVariant(fcitx::InputContext *ic, AsterState *s, int variant) {
    if (s->mode != Mode::Conversion) {
        s->composer.flush();
        startConversion(ic, s, s->composer.kana().size(), false);
    }
    const std::u32string reading = s->composer.kana().substr(0, s->convLength);
    std::string target;
    switch (variant) {
    case 0: target = toU8(reading); break;
    case 1: target = toU8(hiraganaToKatakana(reading)); break;
    case 2: target = toU8(toHalfWidth(reading)); break;
    default: target = toU8(toFullWidthAscii(reading)); break;
    }
    auto it = std::find(s->candidates.begin(), s->candidates.end(), target);
    if (it == s->candidates.end()) {
        s->candidates.push_back(target);
        it = s->candidates.end() - 1;
    }
    s->selected = static_cast<int>(it - s->candidates.begin());
    updateUI(ic, s);
}

void AsterEngine::selectCandidate(fcitx::InputContext *ic, int index) {
    auto *s = state(ic);
    if (s->mode == Mode::Input && s->pendingId == 0 && index >= 0 &&
        index < static_cast<int>(s->suggestions.size())) {
        const std::string text = s->suggestions[index];
        clear(s);
        commitText(ic, s, text);
        updateUI(ic, s);
        return;
    }
    if (s->mode != Mode::Conversion || index < 0 ||
        index >= static_cast<int>(s->candidates.size())) {
        return;
    }
    s->selected = index;
    commitSelected(ic, s, true);
}

void AsterEngine::commitSelected(fcitx::InputContext *ic, AsterState *s, bool continueRest) {
    if (s->mode != Mode::Conversion || s->candidates.empty()) {
        commitAll(ic, s);
        return;
    }
    const std::string text = s->candidates[s->selected];
    const size_t length = s->convLength;
    learn(ic, s, length, text);
    commitText(ic, s, text);
    s->composer.eraseFront(length);
    s->candidates.clear();
    s->mode = Mode::Input;
    if (!s->composer.empty() && continueRest) {
        // Convert the remaining reading right away.
        startConversion(ic, s, s->composer.kana().size());
        return;
    }
    if (s->composer.empty()) {
        clear(s);
    }
    updateUI(ic, s);
}

void AsterEngine::commitAll(fcitx::InputContext *ic, AsterState *s) {
    std::string text;
    if (s->mode == Mode::Conversion && !s->candidates.empty()) {
        learn(ic, s, s->convLength, s->candidates[s->selected]);
        text = s->candidates[s->selected] + toU8(s->composer.kana().substr(s->convLength));
    } else {
        text = toU8(s->composer.kana());
    }
    clear(s);
    if (!text.empty()) {
        commitText(ic, s, text);
    }
    updateUI(ic, s);
}

void AsterEngine::commitText(fcitx::InputContext *ic, AsterState *s, const std::string &text) {
    ic->commitString(text);
    s->history += toU32(text);
    if (s->history.size() > kHistoryLength) {
        s->history.erase(0, s->history.size() - kHistoryLength);
    }
}

void AsterEngine::clear(AsterState *s) {
    cancelPending(s);
    clearPrediction(s);
    s->emojiCandidates.clear();
    s->composer.clear();
    s->candidates.clear();
    s->selected = 0;
    s->convLength = 0;
    s->mode = Mode::Input;
}

std::string AsterEngine::leftContext(fcitx::InputContext *ic, AsterState *s) const {
    if (ic->capabilityFlags().test(fcitx::CapabilityFlag::SurroundingText)) {
        const auto &surrounding = ic->surroundingText();
        if (surrounding.isValid()) {
            const auto text = toU32(surrounding.text());
            const size_t cursor = std::min<size_t>(surrounding.cursor(), text.size());
            const size_t begin = cursor > kHistoryLength ? cursor - kHistoryLength : 0;
            return toU8(text.substr(begin, cursor - begin));
        }
    }
    return toU8(s->history);
}

void AsterEngine::updateUI(fcitx::InputContext *ic, AsterState *s) {
    // Every change of the composition passes through here: keep the
    // predictions in step with it.
    requestPrediction(ic, s);

    auto &panel = ic->inputPanel();
    panel.reset();

    fcitx::Text preedit;
    if (s->mode == Mode::Conversion && !s->candidates.empty()) {
        const std::string &cand = s->candidates[s->selected];
        const std::string rest = toU8(s->composer.kana().substr(s->convLength));
        preedit.append(cand, fcitx::TextFormatFlags{fcitx::TextFormatFlag::HighLight,
                                                    fcitx::TextFormatFlag::Underline});
        if (!rest.empty()) {
            preedit.append(rest, fcitx::TextFormatFlag::Underline);
        }
        preedit.setCursor(static_cast<int>(cand.size()));

        if (s->pendingId != 0) {
            panel.setAuxUp(fcitx::Text("変換中…"));
        } else {
            auto list = std::make_unique<fcitx::CommonCandidateList>();
            list->setPageSize(*config_.pageSize);
            list->setLayoutHint(fcitx::CandidateLayoutHint::Vertical);
            list->setCursorPositionAfterPaging(fcitx::CursorPositionAfterPaging::DonotChange);
            for (int i = 0; i < static_cast<int>(s->candidates.size()); ++i) {
                const auto &cand = s->candidates[i];
                list->append<AsterCandidateWord>(
                    this, cand, i, s->emojiCandidates.count(cand) ? "絵文字" : "");
            }
            list->setPage(s->selected / *config_.pageSize);
            list->setGlobalCursorIndex(s->selected);
            panel.setCandidateList(std::move(list));

            fcitx::Text aux;
            aux.append(toU8(s->composer.kana().substr(0, s->convLength)));
            aux.append("  [" + std::to_string(s->selected + 1) + "/" +
                       std::to_string(s->candidates.size()) + "]");
            panel.setAuxUp(aux);
        }
    } else if (!s->composer.empty()) {
        std::string aux = s->composer.alphaMode() ? "英単語" : "";
        if (s->pendingId != 0) {
            // Tab was pressed and the predictions are still being computed.
            aux = "変換中…";
        } else if (!s->suggestions.empty()) {
            auto list = std::make_unique<fcitx::CommonCandidateList>();
            list->setPageSize(*config_.numPredictions);
            list->setLayoutHint(fcitx::CandidateLayoutHint::Vertical);
            for (int i = 0; i < static_cast<int>(s->suggestions.size()); ++i) {
                list->append<AsterCandidateWord>(this, s->suggestions[i], i);
            }
            // Digits type text here, so the list has no selection labels.
            list->setLabels(std::vector<std::string>(s->suggestions.size(), ""));
            panel.setCandidateList(std::move(list));
            aux += aux.empty() ? "Tab で予測を選択" : "  Tab で予測を選択";
        }
        if (!aux.empty()) {
            panel.setAuxUp(fcitx::Text(aux));
        }
        const auto text = s->composer.displayText();
        preedit.append(toU8(text), fcitx::TextFormatFlag::Underline);
        preedit.setCursor(
            static_cast<int>(cursorPrefixBytes(text, s->composer.displayCursor()).size()));
    }

    if (ic->capabilityFlags().test(fcitx::CapabilityFlag::Preedit)) {
        panel.setClientPreedit(preedit);
    } else {
        panel.setPreedit(preedit);
    }
    ic->updatePreedit();
    ic->updateUserInterface(fcitx::UserInterfaceComponent::InputPanel);
}

} // namespace aster

FCITX_ADDON_FACTORY(aster::AsterEngineFactory);
