// Session: with live conversion, a sentence is committed once 。, ！ or ？ is typed after
// it, as by Enter (設定 CommitOnPeriod).

#include "letters.h"
#include "session.h"
#include "tokens.h"
#include "utf8.h"

#include <algorithm>
#include <utility>

namespace aster {

namespace {

bool endsSentence(char32_t c) { return c == U'。' || c == U'！' || c == U'？'; }

// Whether a text does. (A period after a digit or a letter belongs to 3.14 or github.com.)
bool endsSentence(const std::u32string &text) {
    return text.size() > 1 && endsSentence(text.back()) &&
           !(text.back() == U'。' && isAlnum(text[text.size() - 2]));
}

// The brackets that may follow such an end (「はい。」).
bool closesBracket(char32_t c) {
    return std::u32string_view(U"」』）】］｝)]}").find(c) != std::u32string_view::npos;
}

// Whether a text ends a sentence (nullopt: it is only the brackets after one).
std::optional<bool> endsWithSentence(const std::string &shown) {
    std::u32string text = toU32(shown);
    while (!text.empty() && closesBracket(text.back())) {
        text.pop_back();
    }
    if (text.empty()) {
        return std::nullopt;
    }
    // (As it was shown: with the marks of the settings.)
    return std::u32string_view(U"。．.！!？?").find(text.back()) != std::u32string_view::npos;
}

} // namespace

// Whether what was committed last ends a sentence.
bool Session::endedSentence() const {
    if (undo_) {
        if (const auto ends = endsWithSentence(undo_->shown)) {
            return *ends;
        }
    }
    for (auto former = former_.rbegin(); former != former_.rend(); ++former) {
        if (const auto ends = endsWithSentence(former->shown)) {
            return *ends;
        }
    }
    return false;
}

// Something was typed: if it ends a sentence, that is committed. The end may come alone,
// after the candidate it was typed over, and so may more of such marks, or a bracket,
// after a sentence that was committed (です！ and then ？).
void Session::commitTyped(TypedAfter after) {
    if (!config_.commitOnPeriod || !config_.liveConversion || mode_ != Mode::Input ||
        pendingId_ != 0 || edited_ || typesLetters() || !composer_.pending().empty() ||
        composer_.displayCursor() < composer_.displayText().size()) {
        return;
    }
    const std::u32string &kana = composer_.fixedKana();
    if (kana.empty()) {
        return;
    }
    const auto isEnd = [](char32_t c) { return endsSentence(c); };
    if (!composer_.token().empty()) {
        // (As typed so far: what follows an address may turn out to be a sentence.)
        if (std::u32string_view(U".!?").find(kana.back()) != std::u32string_view::npos) {
            dispatchKey(Key::special(Key::Sym::Sentence));
        }
    } else if (kana.size() == 1 && after != TypedAfter::Nothing) {
        const bool ended = endedSentence();
        // (After another commit it may begin a name: .env.)
        const bool begins = kana[0] == U'。' && config_.keepTyped && mayTypeWords();
        if ((isEnd(kana[0]) && (ended || after == TypedAfter::Candidate || !begins)) ||
            (closesBracket(kana[0]) && ended)) {
            commitAll();
        }
    } else if (endsSentence(kana) && !std::all_of(kana.begin(), kana.end(), isEnd)) {
        dispatchKey(Key::special(Key::Sym::Sentence)); // (not for 。。。: …)
    }
}

// The same in thumb-shift input, where a key may turn out to be another kana until it
// goes up, or another goes down.
void Session::commitTypedByThumb() {
    if (const auto after = std::exchange(typedAfter_, std::nullopt)) {
        commitTyped(*after);
    }
}

// Key::Sym::Sentence: the end of one was typed.
void Session::commitSentence(const Key &end) {
    if (mode_ != Mode::Input || composer_.empty() || waitForLive(end)) {
        return;
    }
    const Live *live = liveShown();
    if (!live) {
        return; // (there is no conversion)
    }
    const std::u32string kana = composer_.kana();
    const std::u32string read = (live->word.empty() ? live->reading : toU32(live->word)) +
                                kana.substr(std::min(live->kana.size(), kana.size()));
    if (!endsSentence(read)) {
        return; // (of example.com/search?, or after a word that is known now)
    }
    const std::string last = live->words.empty() ? std::string() : live->words.back().first;
    if (isToken(last) && toU8(read.substr(0, read.size() - 1)).ends_with(last) &&
        (read.back() == U'。' || (read.back() == U'？' && last.find('/') != std::string::npos))) {
        return; // (~/.config, and https://example.com/?q=1)
    }
    if (read.back() == U'。' && config_.keepTyped && mayTypeWords()) {
        // It may be the period of main.cpp, whose name reads as kana.
        ConversionRequest request;
        request.id = newRequestId();
        request.kind = RequestKind::Period;
        request.kana = typedKeys().request();
        request.length = request.kana.size();
        request.useHistory = canLearn();
        clearPrediction(); // (this supersedes the request for them)
        sentenceId_ = pendingId_ = request.id; // keys typed meanwhile wait
        submit(std::move(request));
        updateUI();
        return;
    }
    commitAll();
}

void Session::onPeriod(const ConversionResult &result) {
    sentenceId_ = pendingId_ = 0;
    if (result.kind == RequestKind::Period && !result.candidates.empty()) {
        updateUI(); // the name of a file or a site may go on
    } else {
        commitAll();
    }
    replayQueuedKeys();
}

} // namespace aster
