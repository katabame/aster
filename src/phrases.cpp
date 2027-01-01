// The part of the session that puts in a phrase of the user's dictionary from a list of them
// (KeyAction::Phrases): nobody has to remember the reading of each. What is typed looks for one.

#include "session.h"

#include "computed.h"
#include "kana.h"
#include "segments.h"
#include "utf8.h"

#include <algorithm>
#include <utility>

namespace aster {

namespace {

constexpr size_t kShown = 32;      // characters of a phrase in the list
constexpr size_t kDescribed = 200; // and below it

// In one line, and not too long.
std::string inALine(const std::string &text, size_t most) {
    std::u32string line = toU32(text);
    std::replace(line.begin(), line.end(), U'\n', U'⏎');
    return toU8(line.substr(0, most)) + (line.size() > most ? "…" : "");
}

std::string lower(std::string text) {
    for (char &c : text) {
        c = c >= 'A' && c <= 'Z' ? static_cast<char>(c + 0x20) : c;
    }
    return text;
}

} // namespace

bool Session::openPhrases() {
    if (host_.sensitive() || host_.trying() || host_.withinPhrase()) {
        return false;
    }
    dismissAfterCommit();
    ConversionRequest request;
    request.id = newRequestId();
    request.kind = RequestKind::Phrases;
    request.kana = std::u32string(1, kSegmentsSeparator);
    request.length = request.kana.size();
    request.useHistory = false;
    request.program = host_.program();
    phrasesId_ = pendingId_ = request.id; // (what is typed meanwhile is for the list)
    submit(std::move(request));
    updateUI();
    return true;
}

void Session::onPhrases(const ConversionResult &result) {
    phrasesId_ = pendingId_ = 0;
    if (result.kind != RequestKind::Phrases || result.candidates.empty() ||
        result.candidates.size() != result.learned.size()) {
        queuedKeys_.clear(); // (they were for the list)
        updateUI();
        host_.notify(result.kind != RequestKind::Phrases
                         ? "定型文の一覧を出せません（変換サーバーが古い版です）"
                         : "定型文がありません。ユーザー辞書に、品詞が「短縮よみ」の語か、{date} などの印のある語を登録すると、ここに出ます");
        return;
    }
    menu_ = Menu{};
    menu_->chosen = KeyAction::Phrases;
    menu_->text = host_.selectedText(); // (as for what is typed, one takes its place)
    for (size_t i = 0; i < result.candidates.size(); ++i) {
        const std::string &stored = result.candidates[i];
        menu_->phrases.push_back({result.learned[i], stored,
                                  expandTemplate(stored, host_.now()).value_or(stored)});
        menu_->found.push_back(i);
    }
    updateUI();
    replayQueuedKeys();
}

// A letter (or a kana), or none: the last one goes. What fits nothing is not taken.
void Session::typeInPhrases(char32_t c) {
    std::u32string typed = toU32(menu_->typed);
    if (c != 0) {
        typed += c;
    } else if (!typed.empty()) {
        typed.pop_back();
    }
    const std::string letters = lower(toU8(typed));
    const std::u32string kana = kanaOfTyped(letters);
    std::vector<size_t> begins, has;
    for (size_t i = 0; i < menu_->phrases.size(); ++i) {
        const auto &phrase = menu_->phrases[i];
        const std::u32string reading = toU32(phrase.reading);
        // (Of a consonant alone it is not known yet what it is to be: they all stay.)
        if (reading.starts_with(kana) || phrase.reading.starts_with(letters)) {
            begins.push_back(i);
        } else if (reading.find(kana) != reading.npos ||
                   katakanaToHiragana(toU32(phrase.shown)).find(kana) != std::u32string::npos ||
                   lower(phrase.shown).find(letters) != std::string::npos) {
            has.push_back(i);
        }
    }
    begins.insert(begins.end(), has.begin(), has.end());
    if (begins.empty()) {
        return;
    }
    menu_->typed = toU8(typed);
    menu_->found = std::move(begins);
    menu_->selected = 0;
    updateUI();
}

// Puts it in; what is to be typed in it is asked for first.
void Session::commitPhrase(size_t index) {
    const Menu::Phrase phrase = menu_->phrases[index];
    clear();
    size_t behind = 0;
    const std::string text = expandTemplate(phrase.stored, host_.now(), &behind).value_or(phrase.stored);
    templates_[text] = phrase.stored;
    if (behind != 0) {
        carets_[text] = behind;
    }
    std::optional<Undo> undo = Undo();
    undo->text = undo->shown = text;
    if (startFill(text, undo)) {
        return;
    }
    clear();
    pieces_.clear();
    placing_ = behind;
    commitText(text, false);
    keepUndo(std::move(undo));
    updateUI();
}

void Session::viewPhrases(SessionView &view) const {
    for (const size_t i : menu_->found) {
        const auto &phrase = menu_->phrases[i];
        view.candidates.push_back({inALine(phrase.shown, kShown), phrase.reading});
    }
    if (const std::string &chosen = menu_->phrases[menu_->found[menu_->selected]].shown;
        toU32(chosen).size() > kShown) {
        view.description = inALine(chosen, kDescribed);
    }
    view.aux = menu_->typed.empty() ? "定型文（文字を打つと絞り込み）" : "定型文: " + menu_->typed;
}

} // namespace aster
