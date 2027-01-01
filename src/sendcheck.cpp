// A look at a message before Return sends it (設定 CheckBeforeSend). Its sentences are looked at
// while it is written, so that nothing has to wait at that key: what is not known by then goes.

#include "session.h"

#include "misuses.h"
#include "segments.h"
#include "sentences.h"
#include "utf8.h"

#include <algorithm>
#include <iterator>
#include <string_view>

namespace aster {

namespace {

constexpr size_t kMostKept = 16; // sentences
// Nobody is stopped for what many say: 食べれる, 一番最初.
constexpr std::string_view kUsualInTalk[] = {"ら抜き",   "さ入れ言葉", "れ足す言葉",
                                             "二重敬語", kSaidTwice,   kTalk};

bool isPlainReturn(const Key &key) {
    return key.sym == Key::Sym::Return && !key.ctrl && !key.alt && !key.super && !key.shift;
}

} // namespace

// The sentences left of the caret that may be sent now, the last few of them.
std::vector<std::u32string> Session::sentencesToSend() {
    constexpr size_t kMost = 5;
    const std::u32string text = toU32(leftToProofread(false));
    std::vector<std::u32string> out;
    for (const auto &[begin, end] : sentencesOf(text)) {
        out.push_back(text.substr(begin, end - begin));
    }
    out.erase(out.begin(), out.end() - static_cast<std::ptrdiff_t>(std::min(out.size(), kMost)));
    return out;
}

const Session::SendCheck *Session::sendCheckOf(const std::u32string &sentence) const {
    const auto found = std::find_if(sendChecks_.begin(), sendChecks_.end(),
                                    [&](const SendCheck &one) { return one.sentence == sentence; });
    return found == sendChecks_.end() ? nullptr : &*found;
}

// Asks for one that was not looked at yet, once nothing else is asked for.
void Session::requestSendCheck() {
    if (!undo_ || sendId_ != 0 || pendingId_ != 0 || nextId_ != 0 || reviewId_ != 0 || proof_ ||
        !composer_.empty() || mode_ != Mode::Input || !host_.checksBeforeSend()) {
        return;
    }
    const auto sentences = sentencesToSend();
    const auto next = std::find_if(sentences.begin(), sentences.end(),
                                   [this](const auto &one) { return !sendCheckOf(one); });
    if (next == sentences.end()) {
        return;
    }
    ConversionRequest request;
    request.id = newRequestId();
    request.kind = RequestKind::Proofread;
    request.kana = *next;
    request.length = next->size();
    request.numCandidates = config_.numCandidates;
    if (config_.useContext && next != sentences.begin()) {
        request.condition.leftContext = toU8(*(next - 1));
    }
    request.useHistory = false;
    sendId_ = request.id;
    sendAsked_ = *next;
    submit(std::move(request));
}

void Session::onSendCheck(const ConversionResult &result) {
    sendId_ = 0;
    SendCheck check{sendAsked_, {}};
    for (size_t i = 0; result.kind == RequestKind::Proofread &&
                       i < std::min(result.candidates.size(), result.learned.size());
         ++i) {
        const auto word = proofWordOf(result.candidates[i], result.learned[i]);
        if (word && word->begin + word->length <= sendAsked_.size() &&
            std::find(std::begin(kUsualInTalk), std::end(kUsualInTalk), word->reason) ==
                std::end(kUsualInTalk)) {
            check.words.push_back(*word);
        }
    }
    sendChecks_.push_front(std::move(check));
    sendChecks_.resize(std::min(sendChecks_.size(), kMostKept));
    requestSendCheck();
}

// Whether the key would send something that is likely wrong, and was not told of yet.
bool Session::stopsSending(const Key &key) {
    if (!isPlainReturn(key) || sendChecks_.empty() || !idle() || !host_.checksBeforeSend()) {
        return false;
    }
    const auto sentences = sentencesToSend();
    return std::any_of(sentences.begin(), sentences.end(), [this](const auto &one) {
        const SendCheck *check = sendCheckOf(one);
        return check && !check->told && !check->words.empty();
    });
}

void Session::tellBeforeSending() {
    sendWarning_ = SendWarning{};
    sendWarning_->text = leftToProofread(false);
    size_t begin = 0;
    const std::u32string text = toU32(sendWarning_->text);
    for (const auto &sentence : sentencesToSend()) {
        begin = std::min(text.find(sentence, begin), text.size());
        for (auto &check : sendChecks_) {
            if (check.sentence != sentence || check.told) {
                continue;
            }
            check.told = true;
            for (auto word : check.words) {
                word.begin += begin;
                sendWarning_->words.push_back(std::move(word));
            }
        }
        begin += sentence.size();
    }
    updateUI();
}

// Puts right all that was told of.
bool Session::fixBeforeSending() {
    if (!sendWarning_) {
        return false;
    }
    const SendWarning warning = std::move(*sendWarning_);
    dismissAfterCommit();
    updateUI();
    const std::u32string before = toU32(warning.text);
    std::u32string after = before;
    size_t first = before.size();
    for (auto word = warning.words.rbegin(); word != warning.words.rend(); ++word) {
        after.replace(word->begin, word->length, word->instead);
        first = word->begin;
    }
    replaceLeft(toU8(before.substr(first)), toU8(after.substr(first)),
                "直しました" + hint(KeyAction::UndoCommit, " で戻せます）", "（"));
    return true;
}

void Session::viewSendWarning(SessionView &view) const {
    const std::u32string text = toU32(sendWarning_->text);
    std::string words;
    for (const auto &word : sendWarning_->words) {
        words += (words.empty() ? "" : "、") + toU8(text.substr(word.begin, word.length)) + " → " +
                 toU8(word.instead);
    }
    view.aux = "送る前に: " + words + hint(KeyAction::FixCommit, " で直す、Enter で送る）", "（");
}

} // namespace aster
