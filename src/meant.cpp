// The part of the session that tells of a slip of the fingers while a sentence is typed with live
// conversion (設定 CorrectTypos), where no candidates are shown that could have what was meant:
// the key for FixCommit puts it in the place of what was typed.

#include "session.h"

#include "keyshift.h"
#include "romaji.h"
#include "utf8.h"

#include <algorithm>
#include <utility>

namespace aster {

namespace {

// Where two texts differ, with a little around it: …いい天気ですね.
std::string differing(const std::u32string &now, const std::u32string &other) {
    constexpr size_t kAround = 4, kWhole = 16; // characters
    if (other.size() <= kWhole) {
        return toU8(other);
    }
    const size_t shorter = std::min(now.size(), other.size());
    size_t begin = 0, rest = 0;
    while (begin < shorter && now[begin] == other[begin]) {
        ++begin;
    }
    while (rest < shorter - begin && now[now.size() - 1 - rest] == other[other.size() - 1 - rest]) {
        ++rest;
    }
    const size_t from = begin - std::min(begin, kAround);
    const size_t to = std::min(other.size() - rest + kAround, other.size());
    return (from > 0 ? "…" : "") + toU8(other.substr(from, to - from)) + (to < other.size() ? "…" : "");
}

} // namespace

// Once nothing else is asked for, and so while the user pauses.
void Session::requestMeant() {
    if (!config_.correctTypos || !config_.liveConversion || config_.kanaInput ||
        config_.romajiTable || mode_ != Mode::Input || liveId_ != 0 || predictionId_ != 0 ||
        pendingId_ != 0 || meantId_ != 0 || rivalId_ != 0 || host_.sensitive() || goesOn()) {
        return;
    }
    const Live *live = liveShown();
    const std::u32string kana = composer_.displayText();
    if (!live || live->plain || live->guessed || !live->words.empty() || !live->word.empty() ||
        live->kana != kana || meantAsked_ == kana || meant_.kana == kana ||
        // (What was chosen for this before is what is meant.)
        std::find(live->learned.begin(), live->learned.end(), live->text) != live->learned.end() ||
        typed_.empty() || typedEdited_ || composer_.alphaMode() || !composer_.pending().empty() ||
        hasRepeats() || !typedMakes(composer_.kana())) {
        return;
    }
    meant_ = {};
    meantAsked_ = kana;
    ConversionRequest request;
    request.id = newRequestId();
    request.kind = RequestKind::Correction;
    TypedKeys keys = typedKeys();
    keys.complete = typed_.size(); // (the last word may go on)
    request.kana = keys.request();
    request.length = request.kana.size();
    request.numCandidates = config_.numCandidates;
    request.condition = condition();
    request.useHistory = canLearn();
    meantId_ = request.id;
    submit(std::move(request));
}

void Session::onMeant(ConversionResult &result) {
    meantId_ = 0;
    if (result.kind == RequestKind::Correction && !result.candidates.empty()) {
        expandTemplates(result);
        removeBlocked(result.candidates, toU8(result.kana), false);
        const Live *live = liveShown();
        if (!result.candidates.empty() && live && live->text != result.candidates.front()) {
            meant_ = {meantAsked_, result.kana, result.candidates.front()};
        }
    }
    updateUI(); // (and asks for that of what was typed meanwhile)
}

bool Session::meantShown() const {
    const Live *live = meant_.text.empty() ? nullptr : liveShown();
    return live && mode_ == Mode::Input && live->kana == meant_.kana &&
           meant_.kana == composer_.displayText();
}

// What is shown of it.
std::string Session::tellMeant() const {
    if (meantShown()) {
        return "もしかして: " + styled(differing(toU32(liveShown()->text), toU32(meant_.text))) +
               hint(KeyAction::FixCommit, " で直す）", "（");
    }
    return unmeant_ && mode_ == Mode::Input && composer_.displayText() == unmeant_->instead
               ? "打ち間違いを直しました" + hint(KeyAction::FixCommit, " で戻す）", "（")
               : std::string();
}

// Puts what was meant there, or what was typed again.
bool Session::takeMeant() {
    if (unmeant_ && mode_ == Mode::Input && composer_.displayText() == unmeant_->instead) {
        Unmeant was = std::move(*unmeant_);
        unmeant_.reset();
        composer_ = std::move(was.composer);
        typed_ = std::move(was.typed);
        chords_ = std::move(was.chords);
        live_ = std::move(was.live);
        liveBefore_ = {};
        meantAsked_ = composer_.displayText(); // (not told of once more)
        meant_ = {};
        return true;
    }
    if (!meantShown()) {
        return false;
    }
    const Meant meant = std::move(meant_);
    meant_ = {};
    clearPrediction();
    unmeant_ = Unmeant{composer_, typed_, chords_, *liveShown(), meant.reading};
    composer_.clear();
    chords_.clear();
    typed_ = (romajiTable() ? *romajiTable() : RomajiTable::standard()).keysForText(meant.reading);
    if (!typed_.empty() && kanaOfKeys(typed_) == meant.reading) {
        for (const char c : typed_) {
            composer_.insert(c);
        }
    } else {
        composer_.insertLiteral(meant.reading);
        typed_.clear();
        typedEdited_ = true;
    }
    live_ = {};
    live_.typed = live_.kana = live_.reading = meant.reading;
    live_.text = meant.text;
    liveBefore_ = {};
    meantAsked_ = meant.reading;
    return true;
}

} // namespace aster
