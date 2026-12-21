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
