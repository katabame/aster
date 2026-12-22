// The part of the session for looking at a text that is selected: words of it
// that are likely in the wrong kanji are shown one after the other, and those
// to be changed are, all at once, in the end. The selection stays until then.

#include "session.h"

#include "furigana.h"
#include "utf8.h"

#include <algorithm>
#include <cstdlib>

namespace aster {

namespace {

constexpr size_t kMaxText = 400;    // characters selected
constexpr size_t kLong = 60;        // a sentence longer than this is cut at 、
constexpr size_t kAround = 8;       // characters shown around a word

// Where the sentences of a text begin and end.
std::vector<std::pair<size_t, size_t>> sentencesOf(const std::u32string &text) {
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
        return !hasKanji(std::u32string_view(text).substr(part.first, part.second - part.first));
    });
    return out;
}

} // namespace

// The selected text, if there are kanji to look at.
std::string Session::selectedText() {
    const std::string text = host_.selectedText();
    return host_.sensitive() || !hasKanji(toU32(text)) ? std::string() : text;
}

bool Session::startProofreading() {
    const std::string selected = selectedText();
    if (selected.empty() || composing()) {
        return false;
    }
    const std::u32string text = toU32(selected);
    if (text.size() > kMaxText || text.find_first_of(U"\n\r\t") != std::u32string::npos) {
        host_.notify("見直せるのは、1 つの段落の中の " + std::to_string(kMaxText) + " 文字までです");
        return true;
    }
    Proof proof;
    proof.shown = selected;
    proof.text = text;
    proof.sentences = sentencesOf(text);
    proof.before = condition();
    proof.before.rightContext.clear();
    // (The caret may be at either end of what is selected.)
    if (std::string &left = proof.before.leftContext;
        left.size() >= selected.size() &&
        left.compare(left.size() - selected.size(), selected.size(), selected) == 0) {
        left.resize(left.size() - selected.size());
    }
    proof_ = std::move(proof);
    proofreadNext();
    updateUI();
    return true;
}

// Asks for the next sentence.
void Session::proofreadNext() {
    Proof &proof = *proof_;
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
    const auto [begin, end] = proof.sentences[proof.next++];
    for (size_t i = 0; i < std::min(result.candidates.size(), result.learned.size()); ++i) {
        char *rest = nullptr;
        const size_t at = std::strtoul(result.learned[i].c_str(), &rest, 10);
        const size_t length = std::strtoul(rest, nullptr, 10);
        if (length > 0 && at < end - begin && length <= end - begin - at) {
            proof.words.push_back({begin + at, length, toU32(result.candidates[i])});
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
    const Proof proof = std::move(*proof_);
    std::u32string text = proof.text;
    size_t changed = 0;
    for (auto word = proof.words.rbegin(); word != proof.words.rend(); ++word) {
        if (word->take) {
            text.replace(word->begin, word->length, word->instead);
            ++changed;
        }
    }
    const bool same = host_.selectedText() == proof.shown;
    clear();
    updateUI();
    if (proof.words.empty()) {
        host_.notify("誤変換らしい所は見つかりませんでした");
    } else if (text != proof.text && same) {
        replaceSelection(proof.shown, toU8(text),
                         std::to_string(changed) + " か所を直しました" +
                             hint(KeyAction::UndoCommit, " で戻せます）", "（"));
    }
    return true;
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
               (proofId_ == 0 ? "/" + std::to_string(proof.words.size()) : "") + ": " +
               (begin > 0 ? "…" : "") + toU8(proof.text.substr(begin, word.begin - begin)) + "【" +
               toU8(now) + "】" + toU8(proof.text.substr(end, kAround)) +
               (end + kAround < proof.text.size() ? "…" : "");
}

} // namespace aster
