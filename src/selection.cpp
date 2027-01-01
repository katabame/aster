// The part of the session that changes a text selected in the application:
// into hiragana, katakana or another width, with the readings of its kanji, in
// another style, as the settings have it, or into another word for it. What is to
// be done is chosen from a list (EditSelection), which begins with converting it
// again (reconvert.cpp) and ends with what a language model may do (assist.cpp).
// Text with kanji is read first.

#include "session.h"

#include "computed.h"
#include "furigana.h"
#include "honorific.h"
#include "kana.h"
#include "letters.h"
#include "rephrase.h"
#include "respell.h"
#include "segments.h"
#include "utf8.h"

#include <algorithm>
#include <cstdlib>
#include <utility>

namespace aster {

namespace {

constexpr size_t kMaxText = 400; // characters selected (with kanji: selectedWord's)
constexpr size_t kShown = 12;    // characters of a text in the list
constexpr size_t kMenuPage = 10; // of the list (each with a digit; Fcitx shows no more)
constexpr size_t kRecentShown = 30;      // characters of a recent commit in the list
constexpr size_t kRecentDescribed = 100; // the same, of the one that is chosen

bool changesSelection(KeyAction action) {
    using A = KeyAction;
    return action == A::Hiragana || action == A::Katakana || action == A::HalfKatakana ||
           action == A::FullAlpha || action == A::HalfAlpha || action == A::Furigana;
}

bool isKanaAction(KeyAction action) {
    return action == KeyAction::Hiragana || action == KeyAction::Katakana ||
           action == KeyAction::HalfKatakana;
}

// The beginning of a text, on one line.
std::string inALine(const std::string &text, size_t length) {
    std::u32string line = toU32(text);
    const bool cut = line.size() > length;
    line.resize(std::min(line.size(), length));
    for (char32_t &c : line) {
        c = c == U'\n' || c == U'\r' ? U'⏎' : c == U'\t' ? U' ' : c;
    }
    return toU8(line) + (cut ? "…" : "");
}

// What the action makes of a text (of its reading, for kana).
std::u32string changed(KeyAction action, std::u32string_view text) {
    switch (action) {
    case KeyAction::Hiragana: return katakanaToHiragana(toFullWidthKana(text));
    case KeyAction::Katakana: return hiraganaToKatakana(toFullWidthKana(text));
    case KeyAction::HalfKatakana: return toHalfWidth(text);
    case KeyAction::FullAlpha: return toFullWidthAscii(text);
    case KeyAction::HalfAlpha: return toHalfWidthAscii(text);
    default: return std::u32string(text);
    }
}

} // namespace

// How many characters a text has, and lines. (A longer one may be known only in part.)
std::string Session::lengthOf(const std::u32string &text) {
    size_t length = 0, lines = 1;
    for (size_t i = 0; i < text.size(); ++i) {
        const char32_t c = text[i];
        const bool joins = (c >= 0xFE00 && c <= 0xFE0F) || (c >= 0xE0100 && c <= 0xE01EF) || c == 0x200D ||
                           c == 0x3099 || c == 0x309A || (c >= 0x300 && c < 0x370);
        lines += c == U'\n' && i + 1 < text.size() ? 1 : 0;
        length += c >= 0x20 && !joins ? 1 : 0;
    }
    return text.size() > kMaxSelection
               ? std::to_string(kMaxSelection) + " 文字以上"
               : std::to_string(length) + " 文字" + (lines > 1 ? "、" + std::to_string(lines) + " 行" : "");
}

// The text that is to be changed, as it is now.
std::string Session::changing() {
    if (from_ == From::Candidate) {
        return mode_ == Mode::Conversion && !candidates_.empty()
                   ? candidates_[static_cast<size_t>(selected_)]
                   : std::string();
    }
    if (from_ == From::Left) {
        return isLeft(clip_) ? clip_ : std::string();
    }
    return from_ == From::Clipboard ? clip_ : host_.selectedText();
}

// The text left of the caret is to be changed from now on. False: there is none.
bool Session::takeLeft() {
    clip_ = leftText();
    from_ = clip_.empty() ? From::Selection : From::Left;
    return !clip_.empty();
}

// The list of what may be made of it.
bool Session::openLeftChanges() {
    dismissAfterCommit();
    if (takeLeft() && openChanges()) {
        return true;
    }
    from_ = From::Selection;
    clip_.clear();
    return false;
}

bool Session::translateLeft() {
    dismissAfterCommit();
    if (takeLeft() && translate()) {
        return true;
    }
    from_ = From::Selection;
    clip_.clear();
    return false;
}

bool Session::mayChange() const {
    return from_ == From::Candidate ? mode_ == Mode::Conversion : !composing();
}

// What comes after it.
std::u32string Session::afterChanging() {
    std::u32string after = toU32(host_.textAfterCaret());
    if (from_ == From::Candidate) {
        std::u32string rest;
        for (size_t i = active_ + 1; i < segments_.size(); ++i) {
            rest += toU32(segments_[i].text);
        }
        after.insert(0, segments_.empty() ? composer_.kana().substr(convLength_) : rest);
    }
    return after;
}

// The selected text, if the action changes it (empty: it does not, or nothing
// is selected).
std::string Session::selectionFor(KeyAction action) {
    return changesSelection(action) && !composing() ? selectionFor(action, host_.selectedText())
                                                    : std::string();
}

// The same for this text (as selected).
std::string Session::selectionFor(KeyAction action, const std::string &text) const {
    if (!changesSelection(action) || !mayChange()) {
        return {};
    }
    const std::u32string chars = toU32(text);
    if (host_.sensitive() || chars.empty() || chars.size() > kMaxText ||
        std::any_of(chars.begin(), chars.end(), [](char32_t c) { return c < 0x20; })) {
        return {};
    }
    if (action == KeyAction::Furigana || (isKanaAction(action) && hasKanji(chars))) {
        // (Its reading is to be found: as for one to convert again.)
        return hasKanji(chars) && !wordIn(text).empty() ? text : std::string();
    }
    return changed(action, chars) != chars ? text : std::string();
}

bool Session::changeSelection(KeyAction action) {
    const std::string text = selectionFor(action);
    if (text.empty()) {
        return false;
    }
    const std::u32string chars = toU32(text);
    if (action != KeyAction::Furigana && !(isKanaAction(action) && hasKanji(chars))) {
        replaceSelection(text, toU8(changed(action, chars)));
        return true;
    }
    askAbout(text, [this, action, text, chars] {
        selectionChange_ = SelectionChange{action, text, {}};
        ConversionRequest request;
        request.id = newRequestId();
        request.kind = RequestKind::Reading;
        request.kana = chars;
        request.length = request.kana.size();
        request.useHistory = canLearn();
        selectionId_ = pendingId_ = request.id; // keys typed meanwhile wait
        submit(std::move(request));
    });
    return true;
}

void Session::onSelectionChange(const ConversionResult &result) {
    selectionId_ = 0;
    pendingId_ = 0;
    if (!selectionChange_) {
        replayQueuedKeys();
        return;
    }
    SelectionChange &change = *selectionChange_;
    // (The selection changed meanwhile: leave the text alone.)
    const bool same = changing() == change.text;
    if (change.reading.empty()) { // its reading
        if (!same || result.kind != RequestKind::Reading || result.candidates.empty() ||
            result.candidates.front().empty()) {
            selectionChange_.reset();
            if (same) {
                leaveText("読みが分かりません");
            }
            replayQueuedKeys();
            return;
        }
        change.reading = toU32(result.candidates.front());
        if (change.action != KeyAction::Furigana) {
            const SelectionChange done = std::move(change);
            selectionChange_.reset();
            replaceSelection(done.text, toU8(changed(done.action, done.reading)));
            replayQueuedKeys();
            return;
        }
        // Which kanji read what, by the words of it.
        ConversionRequest request;
        request.id = newRequestId();
        request.kind = RequestKind::Segments;
        request.kana = change.reading + kSegmentsSeparator + toU32(change.text);
        request.length = request.kana.size();
        request.useHistory = false;
        selectionId_ = pendingId_ = request.id;
        submit(std::move(request));
        return;
    }
    const SelectionChange done = std::move(change);
    selectionChange_.reset();
    std::vector<std::pair<std::u32string, std::u32string>> parts = {
        {toU32(done.text), done.reading}}; // (if it cannot be taken apart)
    if (result.kind == RequestKind::Segments &&
        result.candidates.size() == result.learned.size()) {
        std::vector<std::pair<std::u32string, std::u32string>> words;
        std::u32string texts, readings;
        for (size_t i = 0; i < result.candidates.size(); ++i) {
            words.emplace_back(toU32(result.candidates[i]), toU32(result.learned[i]));
            texts += words.back().first;
            readings += words.back().second;
        }
        if (texts == parts[0].first && readings == done.reading) {
            parts = std::move(words);
        }
    }
    std::string out;
    for (const auto &[text, reading] : parts) {
        for (const auto &part : splitFurigana(text, reading)) {
            out += part.reading.empty()
                       ? writePlain(toU8(part.text), config_.furiganaStyle)
                       : writeFurigana(toU8(part.text), toU8(part.reading), config_.furiganaStyle);
        }
    }
    if (same && out != done.text) {
        replaceSelection(done.text, out);
    }
    replayQueuedKeys();
}

// The text (as selected), if it is Japanese text whose style may be changed.
std::string Session::restylable(const std::string &text) const {
    if (!mayChange()) {
        return {};
    }
    const std::u32string chars = toU32(text);
    const bool kana = std::any_of(chars.begin(), chars.end(), [](char32_t c) {
        return c >= U'ぁ' && c <= U'ゖ';
    });
    return host_.sensitive() || !kana || chars.size() > kMaxSelection ? std::string() : text;
}

bool Session::restyleSelection() {
    const std::string text = restylable(changing());
    if (text.empty()) {
        return false;
    }
    requestRewriting(RequestKind::Restyle, text);
    return true;
}

// The text, if the settings may have it otherwise: which words they have is for
// the backend to find.
std::string Session::respellable(const std::string &text) const {
    const std::u32string chars = toU32(text);
    if (!mayChange() || host_.sensitive() || chars.size() > kMaxSelection) {
        return {};
    }
    const bool words =
        config_.notation && std::any_of(chars.begin(), chars.end(), isJapaneseLetter);
    return words || respellMarks(chars, config_).changed > 0 ? text : std::string();
}

bool Session::respellSelection() {
    const std::string text = respellable(changing());
    if (text.empty()) {
        return false;
    }
    if (config_.notation) {
        requestRewriting(RequestKind::Respell, text);
    } else {
        respell(text, toU32(text), 0);
    }
    return true;
}

// Has the backend write the selected text in another way.
void Session::requestRewriting(RequestKind kind, const std::string &text) {
    askAbout(text, [this, kind, text] {
        ConversionRequest request;
        request.id = newRequestId();
        request.kind = kind;
        request.kana = toU32(text);
        request.length = request.kana.size();
        request.useHistory = false;
        rewriting_ = {kind, text};
        correctionId_ = 0; // superseded
        rewriteId_ = pendingId_ = request.id; // keys typed meanwhile wait
        submit(std::move(request));
    });
}

void Session::onRewritten(const ConversionResult &result) {
    const Rewriting asked = std::exchange(rewriting_, {});
    rewriteId_ = 0;
    pendingId_ = 0;
    if (asked.kind == RequestKind::Restyle) {
        restyle(asked.text, result);
    } else if (changing() == asked.text) {
        // (Without an answer the marks are still changed.)
        const bool found = result.kind == RequestKind::Respell && !result.candidates.empty() &&
                           !result.learned.empty();
        respell(asked.text, toU32(found ? result.candidates[0] : asked.text),
                found ? std::strtoul(result.learned[0].c_str(), nullptr, 10) : 0);
    }
    replayQueuedKeys();
}

void Session::restyle(const std::string &text, const ConversionResult &result) {
    std::string told;
    if (result.kind != RequestKind::Restyle) {
        told = "文体を変えられません（変換サーバーが古い版です）";
    } else if (!result.modelAvailable) {
        told = "辞書のデータがないので、文体を変えられません";
    } else if (changing() != text) {
        // (Something else is selected by now: it is left alone.)
    } else if (result.candidates.empty() || result.learned.size() < 3) {
        told = "です・ます や だ・である で終わる文が見つかりません";
    } else {
        const std::string style = result.learned[0] == "polite" ? "です・ます" : "だ・である";
        const std::string &changed = result.learned[1], &left = result.learned[2];
        if (changed == "0") {
            told = "書き換えられる文末がありません（" + style + " にそろえるところでした）";
        } else {
            std::string done = changed + " 文を " + style + " に書き換えました" + hintToUndo();
            if (left != "0") {
                done += "。" + left + " 文は書き換えられませんでした";
            }
            replaceSelection(text, result.candidates[0], done);
        }
    }
    if (!told.empty()) {
        leaveText(told);
    }
}

// Writes the selected text as the settings have it. In `words`, `changed` of its
// words already are.
void Session::respell(const std::string &text, std::u32string_view words, size_t changed) {
    const Respelled respelled = respellMarks(words, config_);
    changed += respelled.changed;
    if (changed == 0 && from_ == From::Clipboard) {
        pasteText(text, "設定と違う表記はないので、そのまま貼り付けました");
        return;
    }
    if (changed == 0) {
        leaveText("設定と違う表記はありません");
        return;
    }
    replaceSelection(text, toU8(respelled.text),
                     std::to_string(changed) + " か所を設定のとおりに書き換えました" + hintToUndo());
}

// How what replaced a text is taken back.
std::string Session::hintToUndo() const {
    return from_ == From::Candidate ? std::string() // (the candidate is still there)
                                    : hint(KeyAction::UndoCommit, " で戻せます）", "（");
}

// What may be done with the text (none: nothing is selected, or nothing would change it).
std::vector<KeyAction> Session::changesOfText() {
    using A = KeyAction;
    std::vector<KeyAction> actions;
    if (!mayChange()) {
        return actions;
    }
    const std::string text = changing(); // (asked once: Windows reads it each time)
    const bool candidate = from_ == From::Candidate, left = from_ == From::Left;
    if (!candidate && !left && !reconvertible(text).empty()) {
        actions.push_back(A::Reconvert);
    }
    for (const KeyAction action :
         {A::Hiragana, A::Katakana, A::HalfKatakana, A::FullAlpha, A::HalfAlpha, A::Furigana}) {
        // (Its kana are candidates as well. And nobody has a whole line in them.)
        if (((!candidate && !left) || action == A::Furigana) && !selectionFor(action, text).empty()) {
            actions.push_back(action);
        }
    }
    if (!restylable(text).empty()) {
        actions.push_back(A::Restyle);
    }
    // (A candidate is as the settings have it.)
    if (!candidate && !respellable(text).empty()) {
        actions.push_back(A::Respell);
    }
    if (!rephrasings(text).empty()) {
        actions.push_back(A::Rephrase);
    }
    if (!assistable(text).empty()) {
        actions.push_back(A::Assist);
    }
    // (New ones go to the end: those who choose by the digits know where the others are.)
    if (!rewritable(text).empty()) {
        actions.push_back(A::Rewrite);
    }
    if (canLookUp(text)) {
        actions.push_back(A::LookUp);
    }
    if (!honorable(text).empty()) {
        actions.push_back(A::Honorific);
    }
    if (!translatable(text).empty()) {
        actions.push_back(A::Translate);
    }
    if (candidate && !charactersOf(text).empty()) {
        actions.push_back(A::OneCharacter);
    }
    if (!speakable(text).empty()) {
        actions.push_back(A::TranslateTo);
    }
    return actions;
}

// What may be said for the text (none: it is no word, or no other is known).
std::vector<Rephrasing> Session::rephrasings(const std::string &text) {
    const std::u32string chars = toU32(text);
    if (!mayChange() || host_.sensitive() || chars.empty() || chars.size() > kMaxRephrased) {
        return {};
    }
    return rephrase(chars, afterChanging(),
                    [this](const std::string &word) { return host_.lookupSynonyms(word); });
}

bool Session::openRephrasings() {
    std::string text = changing();
    std::vector<Rephrasing> words = rephrasings(text);
    if (words.empty()) {
        return false;
    }
    dismissAfterCommit();
    menu_ = Menu{};
    menu_->text = std::move(text);
    menu_->chosen = KeyAction::Rephrase;
    menu_->words = std::move(words);
    updateUI();
    return true;
}

// The other ways to write the text, if it is a date or a number (`word`: what is told of it).
std::vector<Rephrasing> Session::rewritable(const std::string &text) const {
    std::vector<Rephrasing> out;
    if (mayChange() && !host_.sensitive()) {
        for (auto &one : rewritings(text, host_.now())) {
            out.push_back({std::move(one.text), std::move(one.comment)});
        }
    }
    return out;
}

bool Session::openRewritings() {
    std::string text = changing();
    std::vector<Rephrasing> words = rewritable(text);
    if (words.empty()) {
        return false;
    }
    dismissAfterCommit();
    menu_ = Menu{};
    menu_->text = std::move(text);
    menu_->chosen = KeyAction::Rewrite;
    menu_->words = std::move(words);
    updateUI();
    return true;
}

// The text, if there may be something in it to be said out of respect.
std::string Session::honorable(const std::string &text) const {
    const std::u32string chars = toU32(text);
    if (!mayChange() || host_.sensitive() || chars.size() > kMaxSelection) {
        return {};
    }
    const bool kana = std::any_of(chars.begin(), chars.end(), [](char32_t c) {
        return c >= U'ぁ' && c <= U'ゖ';
    });
    return (kana && chars.size() > 1) || !honorificsOfWord(chars).empty() ? text : std::string();
}

// Asks for the ways to say it. The list that is open stays until they are there.
bool Session::askHonorifics() {
    honored_ = honorable(changing());
    if (honored_.empty()) {
        return false;
    }
    ConversionRequest request;
    request.id = newRequestId();
    request.kind = RequestKind::Honorific;
    request.kana = toU32(honored_);
    request.length = request.kana.size();
    request.useHistory = false;
    correctionId_ = 0; // superseded
    honorificId_ = pendingId_ = request.id; // keys typed meanwhile wait
    submit(std::move(request));
    return true;
}

void Session::onHonorifics(const ConversionResult &result) {
    honorificId_ = pendingId_ = 0;
    const std::string text = std::exchange(honored_, {});
    if (changing() != text) { // (something else is selected by now)
        closeMenu();
        updateUI();
        replayQueuedKeys();
        return;
    }
    if (result.kind != RequestKind::Honorific || result.candidates.empty() ||
        result.candidates.size() != result.learned.size()) {
        menu_.reset();
        updateUI();
        leaveText(result.kind != RequestKind::Honorific
                      ? "敬語にできません（変換サーバーが古い版です）"
                      : "敬語にできる言葉が見つかりません");
        replayQueuedKeys();
        return;
    }
    if (!menu_) {
        menu_ = Menu{};
        menu_->text = text;
    }
    menu_->chosen = KeyAction::Honorific;
    menu_->selected = 0;
    menu_->words.clear();
    for (size_t i = 0; i < result.candidates.size(); ++i) {
        menu_->words.push_back({result.candidates[i], result.learned[i]});
    }
    updateUI();
    replayQueuedKeys();
}

std::vector<std::string> Session::wordsToLookUp(const std::string &text) {
    const std::u32string chars = toU32(text);
    if (!mayChange() || host_.sensitive() || chars.empty() || chars.size() > kMaxRephrased) {
        return {};
    }
    return dictionaryForms(
        chars, [this](const std::string &word) { return !host_.senses(word, 1).empty(); });
}

bool Session::canLookUp(const std::string &text) {
    // (What has kanji can at least be read.)
    return mayChange() && !host_.sensitive() &&
           ((hasKanji(toU32(text)) && !wordIn(text).empty()) || !wordsToLookUp(text).empty());
}

bool Session::openLookUp() {
    std::string text = changing();
    if (!canLookUp(text)) {
        return false;
    }
    dismissAfterCommit();
    menu_ = Menu{};
    menu_->text = std::move(text);
    lookUp();
    return true;
}

// Shows what the text of the menu means, and how it is read once that is known.
void Session::lookUp() {
    constexpr size_t kSenses = 5; // of a word
    menu_->chosen = KeyAction::LookUp;
    menu_->selected = 0;
    for (const std::string &word : wordsToLookUp(menu_->text)) {
        for (std::string &sense : host_.senses(word, kSenses)) {
            menu_->senses.push_back({std::move(sense), word == menu_->text ? "" : word});
        }
    }
    const std::string word = wordIn(menu_->text);
    if (!word.empty() && hasKanji(toU32(word))) {
        ConversionRequest request;
        request.id = newRequestId();
        request.kind = RequestKind::Reading;
        request.kana = toU32(word);
        request.length = request.kana.size();
        request.useHistory = canLearn();
        menu_->asked = true;
        correctionId_ = 0; // superseded
        lookUpId_ = request.id; // (keys do not wait for it)
        submit(std::move(request));
    }
    updateUI();
}

void Session::onLookedUp(const ConversionResult &result) {
    lookUpId_ = 0;
    if (!menu_ || menu_->chosen != KeyAction::LookUp) {
        return; // (closed meanwhile)
    }
    menu_->asked = false;
    if (result.kind == RequestKind::Reading && !result.candidates.empty()) {
        menu_->reading = result.candidates.front();
    }
    updateUI();
}

// The kanji of a candidate to take one of (none: it is one already, or too long to be a word).
std::vector<Rephrasing> Session::charactersOf(const std::string &text) const {
    constexpr size_t kMaxWord = 12;
    const std::u32string chars = toU32(text);
    std::vector<Rephrasing> out;
    if (chars.size() < 2 || chars.size() > kMaxWord) {
        return out;
    }
    for (size_t i = 0; i < chars.size(); ++i) {
        // (With the sign for its variant: 辻󠄀.)
        const bool variant = i + 1 < chars.size() && chars[i + 1] >= 0xE0100 && chars[i + 1] <= 0xE01EF;
        const std::string one = toU8(chars.substr(i, variant ? 2 : 1));
        if (hasKanji(chars.substr(i, 1)) && std::none_of(out.begin(), out.end(), [&](const Rephrasing &other) {
                return other.text == one;
            })) {
            out.push_back({one, one});
        }
    }
    return out;
}

void Session::openCharacters() {
    dismissAfterCommit();
    from_ = From::Candidate;
    std::string text = changing();
    std::vector<Rephrasing> characters = charactersOf(text);
    if (characters.empty()) {
        from_ = From::Selection;
        host_.notify("この候補から取れる漢字はありません");
        return;
    }
    menu_ = Menu{};
    menu_->text = std::move(text);
    menu_->chosen = KeyAction::OneCharacter;
    menu_->words = std::move(characters);
    updateUI();
}

// Of the candidate that is chosen, or that of the active segment.
void Session::openCandidateMenu() {
    dismissAfterCommit();
    from_ = From::Candidate;
    if (!openChanges()) {
        openOperations();
    }
}

bool Session::openSelectionMenu() {
    dismissAfterCommit();
    return openChanges();
}

bool Session::openChanges() {
    std::vector<KeyAction> actions = changesOfText();
    if (actions.empty()) {
        return false;
    }
    if (from_ != From::Left) { // (that is where it was opened from)
        actions.push_back(KeyAction::Operations); // (at the end, for the digits of the others)
    }
    menu_ = Menu{};
    menu_->text = changing();
    menu_->actions = std::move(actions);
    if (std::count(menu_->actions.begin(), menu_->actions.end(), KeyAction::Rephrase) > 0) {
        for (const auto &[text, word] : rephrasings(menu_->text)) {
            if (!menu_->said.empty() && toU32(menu_->said + text).size() >= kShown) {
                menu_->said += "…";
                break;
            }
            menu_->said += (menu_->said.empty() ? "" : "、") + text;
        }
    }
    updateUI();
    return true;
}

// What a key does while it is chosen (nullopt: it is the application's, and
// ends the choosing). What would be typed is not: it would take the place of
// the selected text.
std::optional<std::pair<Session::MenuKey, size_t>> Session::menuKey(const Key &key) const {
    if (!menu_) {
        return std::nullopt;
    }
    const bool plain = !hasModifier(key);
    const bool finds =
        menu_->chosen == KeyAction::Operations || menu_->chosen == KeyAction::Phrases;
    if (finds && plain && key.sym == Key::Sym::Char && isAsciiLetter(static_cast<unsigned char>(key.ch)) &&
        kanaOf(key) == 0) {
        return std::pair(MenuKey::Type, static_cast<size_t>(static_cast<unsigned char>(key.ch)));
    }
    if (finds && kanaOf(key) != 0 && !(key.ch >= '0' && key.ch <= '9')) {
        return std::pair(MenuKey::Type, static_cast<size_t>(kanaOf(key)));
    }
    // (Alt may still be held: Alt+; opened the list. 0 is the tenth.)
    if (key.sym == Key::Sym::Char && !key.ctrl && !key.super && key.ch >= '0' && key.ch <= '9') {
        const size_t index = menu_->selected / kMenuPage * kMenuPage +
                             (key.ch == '0' ? 9 : static_cast<size_t>(key.ch - '1'));
        if (index < menu_->size()) {
            return std::pair(MenuKey::Choose, index);
        }
    }
    if (const auto idle = config_.keymap.lookup(key, KeyState::Idle);
        idle == KeyAction::EditSelection || (finds && (idle == KeyAction::Operations || idle == KeyAction::Phrases)) ||
        (!menu_->recent.empty() && idle == KeyAction::RecentCommits)) {
        return std::pair(MenuKey::Stop, size_t{0}); // (pressed again: it closes)
    }
    const KeyAction action =
        config_.keymap.lookup(key, KeyState::Conversion).value_or(KeyAction::Convert);
    switch (action) {
    case KeyAction::NextCandidate: return std::pair(MenuKey::Next, size_t{0});
    case KeyAction::PrevCandidate: return std::pair(MenuKey::Prev, size_t{0});
    case KeyAction::NextPage:
    case KeyAction::PrevPage:
        if (menu_->size() <= kMenuPage) {
            break;
        }
        return std::pair(action == KeyAction::NextPage ? MenuKey::NextPage : MenuKey::PrevPage,
                         size_t{0});
    case KeyAction::Forget:
        if (menu_->recent.empty()) {
            break;
        }
        return std::pair(MenuKey::Forget, menu_->selected);
    case KeyAction::Commit: return std::pair(MenuKey::Choose, menu_->selected);
    case KeyAction::Backspace:
        return std::pair(finds && !menu_->typed.empty() ? MenuKey::Type : MenuKey::Back, size_t{0});
    case KeyAction::Cancel: return std::pair(MenuKey::Back, size_t{0});
    default: break;
    }
    const bool types = plain && (key.sym == Key::Sym::Char || key.sym == Key::Sym::Space ||
                                 kanaOf(key) != 0);
    return types ? std::optional(std::pair(MenuKey::Nothing, size_t{0})) : std::nullopt;
}

void Session::handleMenuKey(MenuKey key, size_t index) {
    const size_t count = menu_->size();
    switch (key) {
    case MenuKey::Choose: chooseFromMenu(index); return;
    case MenuKey::Next: menu_->selected = (menu_->selected + 1) % count; break;
    case MenuKey::Prev: menu_->selected = (menu_->selected + count - 1) % count; break;
    case MenuKey::NextPage:
        menu_->selected = std::min(count - 1, (menu_->selected / kMenuPage + 1) * kMenuPage);
        break;
    case MenuKey::PrevPage:
        menu_->selected = (std::max(menu_->selected / kMenuPage, size_t{1}) - 1) * kMenuPage;
        break;
    case MenuKey::Forget: forgetRecent(index); break;
    case MenuKey::Back:
        if (menu_->chosen != KeyAction::PasteAs && !menu_->pastes.empty()) { // to those
            const KeyAction from = std::exchange(menu_->chosen, KeyAction::PasteAs);
            menu_->commands.clear();
            menu_->words.clear();
            menu_->selected = static_cast<size_t>(
                std::find_if(menu_->pastes.begin(), menu_->pastes.end(),
                             [from](const Menu::Paste &paste) { return paste.then == from; }) -
                menu_->pastes.begin());
            break;
        }
        if (menu_->further() && !menu_->actions.empty()) { // to what may be done
            const KeyAction from = std::exchange(menu_->chosen, KeyAction::EditSelection);
            menu_->words.clear();
            menu_->commands.clear();
            menu_->senses.clear();
            menu_->reading.clear();
            menu_->operations.clear();
            lookUpId_ = 0;
            menu_->selected = static_cast<size_t>(
                std::find(menu_->actions.begin(), menu_->actions.end(), from) -
                menu_->actions.begin());
            break;
        }
        closeMenu();
        break;
    case MenuKey::Stop: closeMenu(); break;
    case MenuKey::Type:
        if (menu_->chosen == KeyAction::Phrases) {
            typeInPhrases(static_cast<char32_t>(index));
        } else {
            typeInOperations(static_cast<char32_t>(index));
        }
        return;
    case MenuKey::Nothing: return;
    }
    updateUI();
}

void Session::closeMenu() {
    menu_.reset();
    from_ = From::Selection;
    clip_.clear();
}

void Session::chooseFromMenu(size_t index) {
    if (!menu_->recent.empty()) {
        commitRecent(menu_->recent[index].text);
        return;
    }
    if (menu_->chosen == KeyAction::Operations) {
        runOperation(menu_->operations[index]);
        return;
    }
    if (menu_->chosen == KeyAction::Phrases) {
        commitPhrase(menu_->found[index]);
        return;
    }
    if (menu_->chosen == KeyAction::PasteAs) {
        choosePaste(index);
        return;
    }
    if (menu_->chosen == KeyAction::LookUp) { // (there is nothing to do with it)
        lookUpId_ = 0;
        closeMenu();
        updateUI();
        return;
    }
    if (const KeyAction action = menu_->further() ? KeyAction::Convert : menu_->actions[index];
        action == KeyAction::LookUp) {
        lookUp();
        return;
    } else if (action == KeyAction::Honorific) {
        askHonorifics();
        return;
    } else if (action == KeyAction::Operations) {
        showOperations();
        return;
    } else if (action == KeyAction::Rephrase || action == KeyAction::Rewrite ||
               action == KeyAction::OneCharacter || action == KeyAction::TranslateTo ||
               action == KeyAction::Assist) {
        // (The list stays, with words or commands in it.)
        if (action == KeyAction::Rephrase) {
            menu_->words = rephrasings(menu_->text);
        } else if (action == KeyAction::Rewrite) {
            menu_->words = rewritable(menu_->text);
        } else if (action == KeyAction::OneCharacter) {
            menu_->words = charactersOf(menu_->text);
        } else if (action == KeyAction::TranslateTo) {
            menu_->words = languages();
        } else {
            menu_->commands = config_.assistantCommands;
        }
        menu_->chosen = action;
        menu_->selected = 0;
        if (action == KeyAction::TranslateTo) {
            selectLanguage();
        }
        if (!menu_->further()) {
            closeMenu(); // (what follows the text has changed, or the setting)
        }
        updateUI();
        return;
    }
    const Menu menu = std::move(*menu_);
    menu_.reset();
    updateUI();
    if (changing() != menu.text) {
        from_ = From::Selection;
        return; // (something else is selected by now)
    }
    if (menu.chosen == KeyAction::TranslateTo) {
        translateTo(menu.text, menu.words[index]);
        return;
    }
    if (!menu.words.empty()) {
        // (A number is in the width that it is chosen in.)
        replaceSelection(menu.text, menu.words[index].text, {}, menu.chosen == KeyAction::Rewrite);
        return;
    }
    if (!menu.commands.empty()) {
        askAssistant(menu.text, menu.commands[index]);
        return;
    }
    const KeyAction action = menu.actions[index];
    if (from_ == From::Candidate && action == KeyAction::Furigana) {
        from_ = From::Selection;
        nextFurigana();
    } else if (action == KeyAction::Reconvert) {
        reconvertSelected();
    } else if (action == KeyAction::Restyle) {
        restyleSelection();
    } else if (action == KeyAction::Respell) {
        respellSelection();
    } else if (action == KeyAction::Translate) {
        translate();
    } else {
        changeSelection(action);
    }
}

void Session::viewMenu(SessionView &view) const {
    const std::u32string text = toU32(menu_->text);
    auto cut = [&](std::u32string_view chars) {
        return toU8(chars.substr(0, kShown)) + (chars.size() > kShown ? "…" : "");
    };
    view.conversion = true;
    view.pageSize = static_cast<int>(kMenuPage);
    view.selected = static_cast<int>(menu_->selected);
    const size_t pages = (menu_->size() + kMenuPage - 1) / kMenuPage;
    const std::string page = pages > 1 ? "  [" + std::to_string(menu_->selected / kMenuPage + 1) +
                                             "/" + std::to_string(pages) + "]"
                                       : "";
    if (!menu_->recent.empty()) {
        for (const auto &recent : menu_->recent) {
            view.candidates.push_back({inALine(recent.text, kRecentShown),
                                       recent.passage ? "文章、" + lengthOf(toU32(recent.text)) : ""});
        }
        const std::string &chosen = menu_->recent[menu_->selected].text;
        if (toU32(chosen).size() > kRecentShown) {
            view.description = inALine(chosen, kRecentDescribed);
        }
        view.aux = "最近の確定" + hint(KeyAction::Forget, " で一覧から消す）", "（") + page;
        return;
    }
    if (menu_->chosen == KeyAction::Operations) {
        viewOperations(view);
        return;
    }
    if (menu_->chosen == KeyAction::Phrases) {
        viewPhrases(view);
        view.aux += page;
        return;
    }
    if (menu_->chosen == KeyAction::PasteAs) {
        for (const auto &paste : menu_->pastes) {
            view.candidates.push_back({paste.name, inALine(paste.text, 2 * kShown)});
        }
        view.aux = "貼り付け: " + inALine(menu_->text, 2 * kShown) + page;
        if (const std::string &chosen = menu_->pastes[menu_->selected].text; !chosen.empty()) {
            view.description = inALine(chosen, kRecentDescribed);
        }
        return;
    }
    if (menu_->chosen == KeyAction::LookUp) {
        constexpr size_t kSense = 40; // characters of one in the list
        for (const auto &sense : menu_->senses) {
            view.candidates.push_back({inALine(sense.text, kSense), sense.word});
        }
        if (menu_->senses.empty()) {
            view.candidates.push_back({"意味は辞書にありません", ""});
        } else if (const std::string &sense = menu_->senses[menu_->selected].text;
                   toU32(sense).size() > kSense) {
            view.description = sense;
        }
        view.aux = "「" + cut(text) + "」" +
                   (!menu_->reading.empty() ? "（" + menu_->reading + "）"
                    : menu_->asked          ? "（…）"
                                            : "") +
                   page;
        return;
    }
    if (menu_->chosen == KeyAction::Rewrite) {
        for (const auto &word : menu_->words) {
            view.candidates.push_back({word.text, word.word});
        }
        view.aux = menu_->words.front().word == kSumName ? "選択した数の合計と平均" + page
                                                         : "「" + cut(text) + "」の書き方" + page;
        return;
    }
    if (menu_->chosen == KeyAction::TranslateTo) {
        for (const auto &word : menu_->words) {
            view.candidates.push_back({word.text, ""});
        }
        view.aux = "「" + inALine(menu_->text, kShown) + "」をどの言語にするか" + page;
        return;
    }
    if (menu_->chosen == KeyAction::Honorific) {
        constexpr size_t kSaid = 36; // characters of one in the list
        for (const auto &word : menu_->words) {
            view.candidates.push_back({inALine(word.text, kSaid), word.word});
        }
        const std::string &chosen = menu_->words[menu_->selected].text;
        if (toU32(chosen).size() > kSaid) {
            view.description = inALine(chosen, 2 * kRecentDescribed);
        }
        view.aux = "「" + inALine(menu_->text, kShown) + "」の敬語" + page;
        return;
    }
    if (!menu_->words.empty()) {
        for (const auto &word : menu_->words) {
            view.candidates.push_back({word.text, ""});
        }
        view.aux = (menu_->chosen == KeyAction::OneCharacter ? "「" + cut(text) + "」のうち 1 字だけ"
                                                            : "「" + cut(text) + "」の言い換え") +
                   page;
        if (config_.showMeanings) {
            const std::string &word = menu_->words[menu_->selected].word;
            view.description = host_.describe(word);
            constexpr std::string_view kSuru = "する";
            if (view.description.empty() && word.size() > kSuru.size() && word.ends_with(kSuru)) {
                view.description = host_.describe(word.substr(0, word.size() - kSuru.size()));
            }
        }
        return;
    }
    if (!menu_->commands.empty()) {
        for (const auto &command : menu_->commands) {
            view.candidates.push_back({command.name, ""});
        }
        view.aux = "LLM で書き換える: " + cut(text) + page;
        return;
    }
    for (const KeyAction action : menu_->actions) {
        std::string name, becomes;
        switch (action) {
        case KeyAction::Reconvert: name = "再変換"; break;
        case KeyAction::Hiragana: name = "ひらがな"; break;
        case KeyAction::Katakana: name = "カタカナ"; break;
        case KeyAction::HalfKatakana: name = "半角カナ"; break;
        case KeyAction::FullAlpha: name = "全角英数"; break;
        case KeyAction::HalfAlpha: name = "半角英数"; break;
        case KeyAction::Furigana: name = "ふりがな"; break;
        case KeyAction::Restyle: name = "文体をそろえる（です・ます / だ・である）"; break;
        case KeyAction::Respell: name = "表記をそろえる（設定のとおりに）"; break;
        case KeyAction::Assist: name = "LLM で書き換える"; break;
        case KeyAction::Rewrite: name = "書き方を変える"; break;
        case KeyAction::LookUp: name = "調べる"; break;
        case KeyAction::Honorific: name = "敬語にする"; break;
        case KeyAction::Translate: name = becomesJapanese(toU32(menu_->text)) ? "日本語にする" : "英語にする"; break;
        case KeyAction::OneCharacter: name = "1 字だけ入れる"; break;
        case KeyAction::TranslateTo: name = "ほかの言語にする"; break;
        case KeyAction::Operations: name = "ほかの操作…"; break;
        default: name = "言い換え"; break;
        }
        if (action == KeyAction::Reconvert) {
            becomes = cut(kanaOfLetters(menu_->text)); // (kyouha: きょうは)
        } else if (action == KeyAction::Respell && !config_.notation) {
            becomes = std::to_string(respellMarks(text, config_).changed) + " か所";
        } else if (action == KeyAction::Rephrase) {
            becomes = menu_->said;
        } else if (action == KeyAction::Rewrite) {
            const auto words = rewritable(menu_->text);
            if (!words.empty() && words.front().word == kSumName) {
                name = "合計と平均";
                becomes = words.front().text;
                view.candidates.push_back({name, becomes});
                continue;
            }
            for (const auto &word : words) {
                if (toU32(becomes + word.text).size() > 2 * kShown && !becomes.empty()) {
                    break;
                }
                becomes += (becomes.empty() ? "" : "、") + word.text;
            }
        } else if (action == KeyAction::OneCharacter) {
            for (const auto &one : charactersOf(menu_->text)) {
                becomes += (becomes.empty() ? "" : "、") + one.text;
            }
        } else if (action == KeyAction::LookUp) {
            becomes = "読みと意味";
        } else if (action == KeyAction::Honorific) {
            becomes = "尊敬語、謙譲語";
        } else if (changesSelection(action) && action != KeyAction::Furigana &&
                   !(isKanaAction(action) && hasKanji(text))) {
            becomes = cut(changed(action, text)); // (with kanji, it is to be read first)
        }
        view.candidates.push_back({name, becomes});
    }
    view.aux =
        (from_ == From::Candidate ? "変換中の「" + cut(text) + "」を"
         : from_ == From::Left    ? "カーソルの左の文章を: " + inALine(menu_->text, kShown)
                                  : "選択した文字列を: " + inALine(menu_->text, kShown)) +
        (from_ != From::Candidate && (text.size() > kShown || text.find(U'\n') != text.npos)
             ? "（" + lengthOf(text) + "）"
             : "") +
        page;
}

// Runs `then`, which replaces text in the application, once that is safe. Keys
// typed meanwhile wait.
void Session::whenSettled(const std::string &selected, std::function<void()> then) {
    if (from_ == From::Candidate || from_ == From::Clipboard) { // (nothing in the application goes)
        then();
        return;
    }
    const uint64_t id = newRequestId();
    settlingId_ = pendingId_ = id;
    host_.settle(selected, [this, id, then = std::move(then)](bool safe) {
        if (settlingId_ != id) {
            return; // given up meanwhile
        }
        settlingId_ = pendingId_ = 0;
        if (safe) {
            then();
        } else {
            leaveText("選択されている文字を正しく受け取れないので、変えませんでした");
        }
        replayQueuedKeys();
    });
}

// Asks for something about the selected text, which is replaced when the answer is there.
void Session::askAbout(const std::string &selected, std::function<void()> ask) {
    if (from_ == From::Selection && host_.settlesAtKeys()) {
        whenSettled(selected, std::move(ask));
    } else {
        ask();
    }
}

// Tells why a text in the application stays as it is. Keys typed ahead are not
// for that: they would take its place.
void Session::leaveText(const std::string &told) {
    if (from_ == From::Candidate) { // (nothing would: they go on as after any candidate)
        from_ = From::Selection;
        notice_ = told;
        updateUI();
        return;
    }
    queuedKeys_.clear();
    from_ = From::Selection;
    clip_.clear();
    host_.unsettle();
    host_.notify(told);
}

// What was made of the candidate comes before it, and is chosen. (It is not learned: it is
// not what the reading is converted to.) `asIs`: not in the width that is set.
void Session::offerChanged(const std::string &after, const std::string &told, bool asIs,
                           const char *comment) {
    from_ = From::Selection;
    clearFurigana();
    const auto there = std::find(candidates_.begin(), candidates_.end(), after);
    if (there != candidates_.end()) {
        selected_ = static_cast<int>(there - candidates_.begin());
    } else {
        const std::string text = asIs ? after : shown(after);
        std::erase(candidates_, text);
        selected_ = std::min(selected_, static_cast<int>(candidates_.size()));
        candidates_.insert(candidates_.begin() + selected_, text);
        candidateComments_[text] = comment;
        computed_.insert(text);
        verbatim_.insert(text);
        noMeaning_.insert(text);
    }
    notice_ = told;
    updateUI();
}

// Puts `after` in the place of the selected text, `before`, and tells the user
// `told`; Ctrl+BackSpace puts that back.
void Session::replaceSelection(const std::string &before, const std::string &after,
                               const std::string &told, bool asIs) {
    if (from_ == From::Candidate) {
        offerChanged(after, told, asIs);
        return;
    }
    if (from_ == From::Clipboard) {
        pasteText(after, told);
        return;
    }
    if (from_ == From::Left) {
        from_ = From::Selection;
        clip_.clear();
        // (What they begin with stays there: a terminal needs a BackSpace for each character.)
        const std::u32string old = toU32(before), next = toU32(after);
        size_t same = static_cast<size_t>(
            std::mismatch(old.begin(), old.end(), next.begin(), next.end()).first - old.begin());
        same = std::min(same, std::max(old.size(), size_t{1}) - 1);
        replaceLeft(toU8(old.substr(same)), toU8(next.substr(std::min(same, next.size()))), told);
        return;
    }
    whenSettled(before, [this, before, after, told] {
        clear();
        pieces_.clear();
        host_.deleteSelection();
        forgetRow();
        host_.commit(after);
        noteAdded(toU32(after));
        Undo undo;
        undo.text = undo.shown = after;
        undo.replaced = before;
        undo_ = std::move(undo);
        updateUI();
        if (!told.empty()) {
            host_.notify(told);
        }
    });
}

} // namespace aster
