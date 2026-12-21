// The part of the session that changes a text selected in the application:
// into hiragana, katakana or another width (F6-F10), or with the readings of
// its kanji (Furigana). Text with kanji is read first.

#include "session.h"

#include "furigana.h"
#include "kana.h"
#include "segments.h"
#include "utf8.h"

#include <algorithm>

namespace aster {

namespace {

constexpr size_t kMaxText = 400; // characters selected (with kanji: selectedWord's)

bool changesSelection(KeyAction action) {
    using A = KeyAction;
    return action == A::Hiragana || action == A::Katakana || action == A::HalfKatakana ||
           action == A::FullAlpha || action == A::HalfAlpha || action == A::Furigana;
}

bool isKanaAction(KeyAction action) {
    return action == KeyAction::Hiragana || action == KeyAction::Katakana ||
           action == KeyAction::HalfKatakana;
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

// The selected text, if the action changes it (empty: it does not, or nothing
// is selected).
std::string Session::selectionFor(KeyAction action) {
    if (!changesSelection(action) || composing()) {
        return {};
    }
    const std::string text = host_.selectedText();
    const std::u32string chars = toU32(text);
    if (host_.sensitive() || chars.empty() || chars.size() > kMaxText ||
        std::any_of(chars.begin(), chars.end(), [](char32_t c) { return c < 0x20 || c == U'⏎'; })) {
        return {};
    }
    if (action == KeyAction::Furigana || (isKanaAction(action) && hasKanji(chars))) {
        // (Its reading is to be found: as for one to convert again.)
        return hasKanji(chars) && !selectedWord().empty() ? text : std::string();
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
    selectionChange_ = SelectionChange{action, text, {}};
    ConversionRequest request;
    request.id = newRequestId();
    request.kind = RequestKind::Reading;
    request.kana = chars;
    request.length = request.kana.size();
    request.useHistory = canLearn();
    selectionId_ = pendingId_ = request.id; // keys typed meanwhile wait
    submit(std::move(request));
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
    const bool same = host_.selectedText() == change.text;
    if (change.reading.empty()) { // its reading
        if (!same || result.kind != RequestKind::Reading || result.candidates.empty() ||
            result.candidates.front().empty()) {
            selectionChange_.reset();
            if (same) {
                host_.notify("読みが分かりません");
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

// The selected text, if it is Japanese text whose style may be changed.
std::string Session::restylable() {
    constexpr size_t kMaxRestyled = 1000; // (as much as Windows tells)
    if (composing()) {
        return {};
    }
    const std::string text = host_.selectedText();
    const std::u32string chars = toU32(text);
    const bool kana = std::any_of(chars.begin(), chars.end(), [](char32_t c) {
        return c >= U'ぁ' && c <= U'ゖ';
    });
    return host_.sensitive() || !kana || chars.size() > kMaxRestyled ? std::string() : text;
}

bool Session::restyleSelection() {
    std::string text = restylable();
    if (text.empty()) {
        return false;
    }
    ConversionRequest request;
    request.id = newRequestId();
    request.kind = RequestKind::Restyle;
    request.kana = toU32(text);
    for (char32_t &c : request.kana) { // (⏎: a line break, as RichEdit tells it)
        c = c == U'⏎' ? U'\n' : c;
    }
    request.length = request.kana.size();
    request.useHistory = false;
    restyled_ = std::move(text);
    restyleId_ = pendingId_ = request.id; // keys typed meanwhile wait
    submit(std::move(request));
    return true;
}

void Session::onRestyle(const ConversionResult &result) {
    const std::string text = std::move(restyled_);
    restyled_.clear();
    restyleId_ = 0;
    pendingId_ = 0;
    std::string told;
    if (result.kind != RequestKind::Restyle) {
        told = "文体を変えられません（変換サーバーが古い版です）";
    } else if (!result.modelAvailable) {
        told = "辞書のデータがないので、文体を変えられません";
    } else if (host_.selectedText() != text) {
        // (Something else is selected by now: it is left alone.)
    } else if (result.candidates.empty() || result.learned.size() < 3) {
        told = "です・ます や だ・である で終わる文が見つかりません";
    } else {
        const std::string style = result.learned[0] == "polite" ? "です・ます" : "だ・である";
        const std::string &changed = result.learned[1], &left = result.learned[2];
        if (changed == "0") {
            told = "書き換えられる文末がありません（" + style + " にそろえるところでした）";
        } else {
            replaceSelection(text, result.candidates[0]);
            told = changed + " 文を " + style + " に書き換えました（Ctrl+BackSpace で戻せます）";
            if (left != "0") {
                told += "。" + left + " 文は書き換えられませんでした";
            }
        }
    }
    if (!told.empty()) {
        host_.notify(told);
    }
    replayQueuedKeys();
}

// Puts `after` in the place of the selected text, `before`; Ctrl+BackSpace
// puts that back.
void Session::replaceSelection(const std::string &before, const std::string &after) {
    clear();
    pieces_.clear();
    host_.deleteSelection();
    host_.commit(after);
    history_ += toU32(after);
    Undo undo;
    undo.text = undo.shown = after;
    undo.replaced = before;
    undo_ = std::move(undo);
    updateUI();
}

} // namespace aster
