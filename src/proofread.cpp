// The part of the session for looking at a text that is selected: words of it
// that are likely in the wrong kanji are shown one after the other, and those
// to be changed are, all at once, in the end. The selection stays until then.

#include "session.h"

#include "furigana.h"
#include "letters.h"
#include "misuses.h"
#include "pastetext.h"
#include "segments.h"
#include "sentences.h"
#include "utf8.h"

#include <algorithm>
#include <cstdlib>

namespace aster {

namespace {

constexpr size_t kMaxText = 400;    // characters selected
constexpr size_t kAround = 8;       // characters shown around a word
constexpr const char *kNothingFound = "直した方がよさそうな所は見つかりませんでした";

} // namespace

std::vector<std::pair<size_t, size_t>> sentencesOf(const std::u32string &text) {
    constexpr size_t kLong = 60; // one longer than this is cut at 、
    constexpr std::u32string_view kEnds = U"。．！？!?", kClosing = U"」』）)】〉》”’";
    std::vector<std::pair<size_t, size_t>> out;
    size_t begin = 0;
    for (size_t i = 0; i < text.size(); ++i) {
        const bool ends = kEnds.find(text[i]) != std::u32string_view::npos;
        if (!ends && !(i - begin >= kLong && (text[i] == U'、' || text[i] == U'，'))) {
            continue;
        }
        while (ends && i + 1 < text.size() &&
               (kEnds.find(text[i + 1]) != std::u32string_view::npos ||
                kClosing.find(text[i + 1]) != std::u32string_view::npos)) {
            ++i;
        }
        out.emplace_back(begin, i + 1);
        begin = i + 1;
    }
    if (begin < text.size()) {
        out.emplace_back(begin, text.size());
    }
    std::erase_if(out, [&](const auto &part) {
        // (はい。 has nothing to look at; but there is こんにちわ。)
        constexpr size_t kShort = 6;
        const std::u32string sentence = text.substr(part.first, part.second - part.first);
        return !hasKanji(sentence) &&
               std::count_if(sentence.begin(), sentence.end(), isJapaneseLetter) <=
                   static_cast<std::ptrdiff_t>(kShort) &&
               misusesOf(sentence).empty();
    });
    return out;
}

// The selected text, if there is Japanese to look at.
std::string Session::selectedText() {
    const std::string text = host_.selectedText();
    const std::u32string chars = toU32(text);
    return host_.sensitive() || std::none_of(chars.begin(), chars.end(), isJapaneseLetter)
               ? std::string()
               : text;
}

// The text left of the caret, if nothing is selected: of its paragraph what fits, from the first
// sentence that is all there. In a terminal, which tells nothing, what was committed last in its
// line; only what takes one BackSpace each, as it may be to go.
std::string Session::leftText() {
    if (host_.sensitive() || composing()) {
        return {};
    }
    std::u32string text;
    bool cut = false;
    if (host_.terminal()) {
        size_t from = row_.size();
        while (from > 0 && row_.size() - from < kMaxText && takesOneKeyEach(row_.substr(from - 1, 1))) {
            --from;
        }
        text = row_.substr(from);
        cut = from > 0;
    } else if (host_.selectedText().empty()) {
        text = toU32(host_.textBeforeCaret(kMaxText).value_or(std::string()));
        cut = text.size() >= kMaxText;
    }
    if (const size_t line = text.find_last_of(U"\n\r\t⏎\uFFFC"); line != std::u32string::npos) {
        text.erase(0, line + 1);
    } else if (cut) {
        const size_t end = text.find_first_of(U"。．！？");
        text.erase(0, end == std::u32string::npos || end + 1 == text.size() ? 0 : end + 1);
    }
    return toU8(text);
}

// Whether the text is still left of the caret, as far as that can be known.
bool Session::isLeft(const std::string &text) const {
    return host_.terminal() ? row_.ends_with(toU32(text))
                            : host_.textBeforeCaret(toU32(text).size()) == text;
}

std::string Session::leftToProofread(bool now) {
    // (The key is one of the application's otherwise: 履歴 in a browser.)
    const std::string text = now && !undo_ ? std::string() : leftText();
    const std::u32string chars = toU32(text);
    return std::none_of(chars.begin(), chars.end(), isJapaneseLetter) ? std::string() : text;
}

bool Session::startProofreading(const std::string &left) {
    if (composing()) {
        return false;
    }
    if (const std::string selected = selectedText(); !selected.empty()) {
        return proofread(selected, false);
    }
    return !left.empty() && proofread(left, true);
}

bool Session::proofread(const std::string &selected, bool left) {
    const std::u32string text = toU32(selected);
    if (text.size() > kMaxText || text.find_first_of(U"\n\r\t") != std::u32string::npos) {
        host_.notify("見直せるのは、1 つの段落の中の " + std::to_string(kMaxText) + " 文字までです");
        return true;
    }
    Proof proof;
    proof.left = left;
    proof.shown = selected;
    proof.text = text;
    proof.sentences = sentencesOf(text);
    if (proof.sentences.empty()) { // (はい。: there is nothing to ask)
        host_.notify(kNothingFound);
        return true;
    }
    proof.before = condition();
    proof.before.rightContext.clear();
    // (The caret may be at either end of what is selected.)
    if (std::string &context = proof.before.leftContext; context.ends_with(selected)) {
        context.resize(context.size() - selected.size());
    } else if (left) { // (the context is the end of it)
        context.clear();
    }
    proof_ = std::move(proof);
    proofreadNext();
    updateUI();
    return true;
}

// Asks for the next sentence and, after them all, for what is not the same everywhere.
void Session::proofreadNext() {
    Proof &proof = *proof_;
    if (proof.next == proof.sentences.size() && proof.sentences.size() > 1) {
        ConversionRequest request;
        request.id = newRequestId();
        request.kind = RequestKind::Proofread;
        request.kana = proof.text + kSegmentsSeparator + U"mixed";
        request.length = request.kana.size();
        request.useHistory = false;
        proofId_ = request.id;
        submit(std::move(request));
        return;
    }
    if (proof.next >= proof.sentences.size()) {
        return;
    }
    const auto [begin, end] = proof.sentences[proof.next];
    ConversionRequest request;
    request.id = newRequestId();
    request.kind = RequestKind::Proofread;
    request.kana = proof.text.substr(begin, end - begin);
    for (char32_t &c : request.kana) { // (places are counted: nothing is taken out)
        c = c == U'，' ? U'、' : c == U'．' ? U'。' : c;
    }
    request.length = request.kana.size();
    request.numCandidates = config_.numCandidates;
    request.condition = proof.before;
    if (config_.useContext) {
        constexpr size_t kContext = 40;
        const std::u32string left =
            toU32(proof.before.leftContext) + proof.text.substr(0, begin);
        request.condition.leftContext =
            toU8(left.substr(left.size() - std::min(left.size(), kContext)));
    }
    request.useHistory = false;
    proofId_ = request.id;
    submit(std::move(request));
}

// A word of an answer: what to put in, where, and why.
std::optional<Session::Proof::Word> Session::proofWordOf(const std::string &instead,
                                                         const std::string &place) {
    char *rest = nullptr;
    const size_t at = std::strtoul(place.c_str(), &rest, 10);
    const size_t length = std::strtoul(rest, &rest, 10);
    if (length == 0 || length > kMaxText || at > kMaxText) {
        return std::nullopt;
    }
    return Proof::Word{at, length, toU32(instead), *rest == ' ' ? rest + 1 : ""};
}

void Session::onProofread(const ConversionResult &result) {
    proofId_ = 0;
    if (!proof_) {
        return;
    }
    if (result.kind != RequestKind::Proofread || !result.modelAvailable) {
        dismissAfterCommit();
        updateUI();
        host_.notify(result.kind != RequestKind::Proofread
                         ? "見直せません（変換サーバーが古い版です）"
                         : "モデルか辞書のデータがないので、見直せません");
        return;
    }
    if (!stillAfterCommit()) { // something else is selected by now
        dismissAfterCommit();
        updateUI();
        return;
    }
    Proof &proof = *proof_;
    const bool whole = proof.next >= proof.sentences.size();
    const auto [begin, end] =
        whole ? std::pair(size_t{0}, proof.text.size()) : proof.sentences[proof.next];
    ++proof.next;
    for (size_t i = 0; i < std::min(result.candidates.size(), result.learned.size()); ++i) {
        const auto found = proofWordOf(result.candidates[i], result.learned[i]);
        const size_t at = found ? found->begin : 0, length = found ? found->length : 0;
        const std::string reason = found ? found->reason : std::string();
        // (A server before 0.30 looks for homophones once more.)
        if (length > 0 && at < end - begin && length <= end - begin - at &&
            !(whole && reason.empty()) &&
            std::none_of(proof.words.begin(), proof.words.end(), [&](const auto &word) {
                return begin + at < word.begin + word.length && word.begin < begin + at + length;
            })) {
            proof.words.push_back({begin + at, length, toU32(result.candidates[i]), reason});
        }
    }
    proofreadNext();
    if (!finishProofreading()) {
        updateUI();
    }
}

// All was looked at: puts the words chosen in their places. False: there is more.
bool Session::finishProofreading() {
    if (proof_->at < proof_->words.size() || proofId_ != 0) {
        return false;
    }
    Proof proof = std::move(*proof_);
    std::sort(proof.words.begin(), proof.words.end(),
              [](const auto &a, const auto &b) { return a.begin < b.begin; });
    std::u32string text = proof.text;
    size_t changed = 0, first = proof.text.size();
    for (auto word = proof.words.rbegin(); word != proof.words.rend(); ++word) {
        if (word->take) {
            text.replace(word->begin, word->length, word->instead);
            ++changed;
            first = word->begin;
        }
    }
    const bool same =
        proof.left ? isLeft(proof.shown) : host_.selectedText() == proof.shown;
    clear();
    updateUI();
    if (proof.words.empty()) {
        host_.notify(kNothingFound);
    } else if (text != proof.text && same) {
        const std::string told = std::to_string(changed) + " か所を直しました" +
                                 hint(KeyAction::UndoCommit, " で戻せます）", "（");
        if (proof.left) {
            replaceLeft(toU8(proof.text.substr(first)), toU8(text.substr(first)), told);
        } else {
            replaceSelection(proof.shown, toU8(text), told);
        }
    }
    return true;
}

// Puts a text in the place of one that is left of the caret. In a terminal, in one line: a line
// break would run it.
void Session::replaceLeft(const std::string &before, const std::string &written,
                          const std::string &told) {
    const std::string after =
        host_.runsLines() ? toU8(joinLines(plainPaste(toU32(written)), false)) : written;
    auto put = [this, before, after, told] {
        host_.commit(after);
        noteAdded(toU32(after));
        Undo undo;
        undo.text = undo.shown = after;
        undo.replaced = before;
        undo_ = std::move(undo);
        updateUI();
        host_.notify(told);
    };
    if (host_.erasesWithKeys(before)) { // (what is selected would go with them: not where that may be)
        if (row_.ends_with(toU32(before)) && canTakeBack(before)) {
            takeBack(before, std::move(put));
        }
        return;
    }
    whenSettled({}, [this, before, put = std::move(put)] {
        if (isLeft(before)) {
            host_.deleteBeforeCaret(before);
            noteDeleted(toU32(before));
            put();
        }
    });
}

// `instead`: the word is to be changed.
void Session::chooseWord(bool instead) {
    proof_->words[proof_->at++].take = instead;
    proof_->keep = false;
    if (!finishProofreading()) {
        updateUI();
    }
}

// What a key does while a text is looked at (nullopt: it is the application's,
// and ends it). What would be typed is not: it would take the place of all that
// is selected.
std::optional<Session::ProofKey> Session::proofKey(const Key &key) const {
    if (!proof_) {
        return std::nullopt;
    }
    const bool asking = proof_->at < proof_->words.size();
    const bool plain = !hasModifier(key);
    if (asking && key.sym == Key::Sym::Char && plain && (key.ch == '1' || key.ch == '2')) {
        return key.ch == '1' ? ProofKey::Change : ProofKey::Keep;
    }
    switch (config_.keymap.lookup(key, KeyState::Conversion).value_or(KeyAction::Convert)) {
    case KeyAction::NextCandidate:
    case KeyAction::PrevCandidate: return asking ? ProofKey::Other : ProofKey::Nothing;
    case KeyAction::Commit:
        return !asking ? ProofKey::Nothing : proof_->keep ? ProofKey::Keep : ProofKey::Change;
    case KeyAction::Backspace:
    case KeyAction::Cancel: return ProofKey::Stop;
    default: break;
    }
    const bool types = plain && (key.sym == Key::Sym::Char || key.sym == Key::Sym::Space ||
                                 kanaOf(key) != 0);
    return types ? std::optional(ProofKey::Nothing) : std::nullopt;
}

void Session::handleProofKey(ProofKey key) {
    switch (key) {
    case ProofKey::Change: chooseWord(true); break;
    case ProofKey::Keep: chooseWord(false); break;
    case ProofKey::Other:
        proof_->keep = !proof_->keep;
        updateUI();
        break;
    case ProofKey::Nothing: break;
    case ProofKey::Stop:
        dismissAfterCommit();
        updateUI();
        break;
    }
}

void Session::viewProof(SessionView &view) const {
    const Proof &proof = *proof_;
    if (proof.at >= proof.words.size()) {
        view.aux = "見直しています… " + std::to_string(std::min(proof.next + 1, proof.sentences.size())) +
                   "/" + std::to_string(proof.sentences.size()) + " 文";
        return;
    }
    const auto &word = proof.words[proof.at];
    const std::u32string now = proof.text.substr(word.begin, word.length);
    const size_t begin = word.begin - std::min(word.begin, kAround), end = word.begin + word.length;
    view.conversion = true;
    view.pageSize = std::max(view.pageSize, 2);
    view.selected = proof.keep ? 1 : 0;
    view.candidates.push_back({toU8(word.instead), ""});
    view.candidates.push_back({toU8(now), "そのまま"});
    view.aux = "見直し " + std::to_string(proof.at + 1) +
               (proofId_ == 0 ? "/" + std::to_string(proof.words.size()) : "") +
               (word.reason.empty() ? "" : "（" + word.reason + "）") + ": " +
               (begin > 0 ? "…" : "") + toU8(proof.text.substr(begin, word.begin - begin)) + "【" +
               toU8(now) + "】" + toU8(proof.text.substr(end, kAround)) +
               (end + kAround < proof.text.size() ? "…" : "");
}

} // namespace aster
