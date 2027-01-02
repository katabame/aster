// The part of the session for English that goes on from word to word with the input method on:
// push, Space, it becomes push it, while push, Space, site stays pushして.
//
// The first word is converted by the space, as anything else is. When a letter follows it, both
// go on in one composition, which begins with the word (lead_). From then on a space commits the
// words before the last one, which begins the next composition: Japanese may be joined to it
// (pull requestを), and what follows is looked at as something that comes after English (run_).

#include "session.h"

#include "letters.h"
#include "tokens.h"
#include "utf8.h"

#include <algorithm>
#include <utility>
#include <vector>

namespace aster {

namespace {

constexpr std::string_view kMarks = ",.!?;:";

bool hasLetter(std::string_view text) {
    return std::any_of(text.begin(), text.end(),
                       [](unsigned char c) { return isAsciiLetter(c); });
}

// The key of a mark that the romaji table made of it.
char32_t keyOf(char32_t mark) {
    constexpr std::u32string_view kMade = U"、。・ー〜「」", kKeys = U",./-~[]";
    const size_t at = kMade.find(mark);
    return at != std::u32string_view::npos        ? kKeys[at]
           : mark >= U'！' && mark <= U'～' ? mark - U'！' + U'!'
                                                  : mark;
}

// The last word of what was typed, in small letters (empty: it is none of English).
std::string lastWord(std::string_view text) {
    const size_t end = text.find_last_not_of(" ,.!?;:") + 1;
    text = text.substr(0, end);
    text = text.substr(text.find_last_of(' ') + 1);
    std::string word;
    for (size_t i = 0; i < text.size(); ++i) {
        const auto c = static_cast<unsigned char>(text[i]);
        if (!isAsciiLetter(c) && (c != '\'' || i == 0 || i + 1 == text.size())) {
            return {};
        }
        word += isCapital(text[i]) ? static_cast<char>(c - 'A' + 'a') : text[i];
    }
    return word;
}

// It stands for itself, before what is asked about (mixed.h): of English for sure, for its
// capital letter.
std::string capital(std::string word) {
    if (word.empty()) {
        return "En";
    }
    word[0] = static_cast<char>(word[0] - 'a' + 'A');
    return word;
}

// A letter, or a chord of them.
bool typesLetter(const Key &key) {
    return !key.pressed.empty() || (key.sym == Key::Sym::Char && !hasModifier(key) &&
                                    isAsciiLetter(static_cast<unsigned char>(key.ch)));
}

} // namespace

// Whether what is composed comes after English and a space (or begins with these).
bool Session::goesOn() const {
    return findsEnglish() &&
           (lead_ > 0 || (run_.words > 0 && (run_.spaced || typed_.starts_with(' '))));
}

// Whether a word with a capital letter is one as any other then: it needs no letters that stay as
// they are typed until a space.
bool Session::takesCapitals() const {
    return goesOn() && (composer_.empty() || mayTypeWords());
}

// The keys as they are asked about: after words of English that stand for those before them.
std::string Session::keysBefore() const {
    std::string out;
    if (!goesOn()) {
        return out;
    }
    if (run_.words > 0 && (run_.spaced || typed_.starts_with(' '))) {
        out = (run_.words > 1 ? "En " : "") + capital(run_.last) + (run_.spaced ? " " : "");
    }
    return lead_ > 0 ? out + capital(lastWord(typed_.substr(0, lead_))) : out;
}

TypedKeys Session::afterWords(TypedKeys keys) const {
    const std::string before = keysBefore();
    if (before.empty()) {
        return keys;
    }
    const auto moved = [&](size_t at) { return std::max(at, lead_) - lead_ + before.size(); };
    keys.keys = before + keys.keys.substr(std::min(lead_, keys.keys.size()));
    std::erase_if(keys.chords, [this](const TypedChord &chord) { return chord.begin < lead_; });
    for (auto &chord : keys.chords) {
        chord.begin = moved(chord.begin);
    }
    if (keys.complete) {
        keys.complete = moved(*keys.complete);
    }
    return keys;
}

// The answer to that, for the keys as they were typed. So many of them make whole kana.
ConversionResult Session::ofTyped(ConversionResult result, std::string_view keys,
                                  size_t complete) const {
    const std::string before = keysBefore();
    if (before.empty()) {
        return result;
    }
    std::vector<std::string> stand;
    for (size_t at = 0; at < before.size();) {
        const size_t end = std::min(before.find(' ', at), before.size());
        stand.push_back(before.substr(at, end - at));
        at = end + 1;
    }
    size_t words = stand.size();
    if (result.kind != RequestKind::English || !result.kana.starts_with(toU32(before)) ||
        result.length < before.size() || result.candidates.size() < words ||
        result.candidates.size() != result.learned.size() ||
        !std::equal(stand.begin(), stand.end(), result.candidates.begin())) {
        words = result.candidates.size(); // (nothing is known of what follows)
        result.learned.resize(words);
        complete = std::max(complete, lead_);
        result.kana = toU32(before) + kanaOfKeys(keys.substr(std::min(lead_, keys.size()), complete - lead_));
        result.length = before.size() + complete - lead_;
    }
    for (auto *list : {&result.candidates, &result.learned}) {
        list->erase(list->begin(), list->begin() + static_cast<std::ptrdiff_t>(words));
    }
    const std::string lead = typed_.substr(0, lead_);
    result.kana = toU32(lead) + result.kana.substr(before.size());
    result.length = result.length - before.size() + lead_;
    if (lead_ > 0) {
        result.candidates.insert(result.candidates.begin(), lead);
        result.learned.insert(result.learned.begin(), leadWritten_);
    }
    return result;
}

// What the keys read with the words of English that were found (empty: there are none).
std::u32string Session::readAnswer(ConversionResult &result, std::string_view keys,
                                   size_t complete) const {
    result = ofTyped(std::move(result), keys, complete);
    const auto &words = result.candidates;
    if (result.kind != RequestKind::English || words.empty() ||
        words.size() != result.learned.size() || result.length > keys.size()) {
        return {};
    }
    return asWritten(readingWithWords(result, keys), words);
}

// The marks and spaces between words of English as they were typed, and no space next to kana.
std::u32string Session::asWritten(const std::u32string &reading,
                                  const std::vector<std::string> &words) const {
    if (!goesOn()) {
        return reading;
    }
    std::u32string out;
    bool before = run_.words > 0 && (run_.spaced || typed_.starts_with(' ')); // English is
    bool spaced = before && run_.spaced; // and a space was between two of them, or is now
    auto between = [&](std::u32string_view text, bool after) {
        const bool kana = std::any_of(text.begin(), text.end(), [](char32_t c) {
            return isJapaneseLetter(c) && c != U'ー';
        });
        spaced = !kana && (spaced || (before && text.find(U' ') != std::u32string_view::npos));
        for (const char32_t c : text) {
            if (!kana) {
                out += before && (after || spaced) ? keyOf(c) : c;
            } else if (c != U' ') {
                out += c;
            }
        }
    };
    size_t at = 0;
    for (const auto &word : words) {
        const std::u32string text = toU32(word);
        const size_t found = reading.find(text, at);
        if (found == std::u32string::npos) {
            break;
        }
        between(std::u32string_view(reading).substr(at, found - at), true);
        out += text;
        at = found + text.size();
        before = true;
    }
    between(std::u32string_view(reading).substr(at), false);
    return out;
}

// The keys typed into an empty composition.
void Session::retype(Composer &composer) const {
    const std::string keys = composedKeys();
    const size_t lead = std::min(lead_, keys.size());
    composer.clear();
    composer.insertLiteral(toU32(keys.substr(0, lead)));
    for (const char c : std::string_view(keys).substr(lead)) {
        composer.insert(c);
    }
}

// What was typed after a space is Japanese, and that is no space between words.
void Session::dropSpace() {
    if (!typed_.starts_with(' ')) {
        return;
    }
    typed_.erase(0, 1);
    for (auto &chord : chords_) {
        --chord.begin;
    }
    retype(composer_);
    composer_.flush();
}

// The kana that the keys typed make.
std::u32string Session::kanaTyped() const {
    const std::string keys = composedKeys();
    const size_t lead = std::min(lead_, keys.size());
    return toU32(keys.substr(0, lead)) + kanaOfKeys(std::string_view(keys).substr(lead));
}

// Goes on with a word (and maybe a mark) that is English, as it was typed, and a space.
void Session::resumeTyping(std::string keys, std::string written) {
    clear();
    beginTyping();
    lead_ = keys.find_last_not_of(kMarks) + 1;
    typed_ = std::move(keys) + ' ';
    leadWritten_ = std::move(written);
    retype(composer_);
}

// Whether a word that was typed can begin English.
bool Session::canLead(const std::string &keys) const {
    return findsEnglish() && !config_.kanaInput &&
           !config_.thumbShift && !host_.sensitive() && hasLetter(keys) &&
           keys.find(' ') == std::string::npos && isAsciiText(toU32(keys)) &&
           keys.find_last_not_of(kMarks) != std::string::npos;
}

// A letter typed after a space has converted a word of English: the space is one between words
// if English follows. Kept as it was typed, the word goes on being composed; in another form
// (GitHub) it is committed.
bool Session::goOnInEnglish(const Key &key) {
    // (ls -l, a = b. After these there is Japanese as well: github、 and github（, and the digits
    // choose a candidate.)
    constexpr std::string_view kJapaneseToo = "()[],.!?:;0123456789";
    const bool sign = key.sym == Key::Sym::Char && !hasModifier(key) && key.ch != 0 &&
                      kJapaneseToo.find(key.ch) == std::string_view::npos;
    if (!spaceTyped_ || !(typesLetter(key) || sign) || !segments_.empty() || candidates_.empty() ||
        !committed_.text.empty() || !reconverted_.empty() || predicted_ ||
        convLength_ != composer_.kana().size()) {
        return false;
    }
    const std::string keys = *spaceTyped_, text = candidates_[selected_];
    if (!canLead(keys)) {
        return false;
    }
    std::u32string typed = toU32(text);
    for (char32_t &c : typed) {
        c = keyOf(c);
    }
    if (toU8(typed) == keys) {
        const std::string written =
            englishWords_.size() == 1 && keys.starts_with(englishWords_[0].first)
                ? englishWords_[0].second
                : keys.substr(0, keys.find_last_not_of(kMarks) + 1);
        resumeTyping(keys, written);
    } else if (isAsciiText(toU32(text)) && hasLetter(text)) {
        commitAll();
        beginTyping();
        typed_ = " ";
        composer_.insert(' ');
    } else {
        return false;
    }
    typeKey(key);
    return true;
}

// The same after a word that a capital letter began, and a space ended (Thank).
bool Session::goOnAfterCapital(const Key &key) {
    const std::u32string text = composer_.displayText();
    if (!typesLetter(key) || composer_.alphaMode() || goesOn() || typed_.empty() ||
        text != toU32(typed_) || composer_.displayCursor() < text.size() ||
        std::none_of(typed_.begin(), typed_.end(), isCapital) || !reconverted_.empty() ||
        !committed_.text.empty() || !canLead(typed_)) {
        return false;
    }
    const std::string word = typed_;
    resumeTyping(word, word);
    typeKey(key);
    return true;
}

// The space that followed the word at the beginning was deleted: that is typed as before.
void Session::leaveLead() {
    if (typed_ == " ") {
        clear();
        return;
    }
    // (Once the caret was in it, it is text: the keys are only those that were typed since.)
    if (lead_ == 0 || typed_.size() > lead_ || kanaTyped() != composer_.kana() ||
        composer_.displayCursor() < composer_.displayText().size()) {
        return;
    }
    lead_ = 0;
    leadWritten_.clear();
    if (!goesOn() && std::any_of(typed_.begin(), typed_.end(), isCapital)) {
        composer_.clear();
        composer_.insertLiteral(toU32(typed_));
        composer_.setAlphaMode(true);
    } else {
        retype(composer_);
    }
}

// A space after a word that follows English: if it is English as well, nothing is converted.
// What it is can be asked only now that it is known to be whole.
bool Session::endWord() {
    if (!goesOn() || !mayTypeWords() ||
        composer_.displayCursor() < composer_.displayText().size()) {
        return false;
    }
    if (typed_.ends_with(' ')) { // another one: all that is there goes in
        auto undo = undoFor(typed_, typed_);
        commitWords(typed_);
        keepUndo(std::move(undo));
        updateUI();
        return true;
    }
    if (!hasLetter(typed_) && lead_ == 0 && !typed_.starts_with(' ')) { // (3)
        resumeTyping(typed_, typed_);
        updateUI();
        return true;
    }
    clearPrediction();
    cancelLive();
    TypedKeys keys = typedKeys();
    keys.keys += ' ';
    ConversionRequest request;
    request.id = newRequestId();
    request.kind = RequestKind::English;
    request.kana = afterWords(std::move(keys)).request();
    request.length = request.kana.size();
    request.useHistory = canLearn();
    wordId_ = pendingId_ = request.id; // keys typed meanwhile wait
    submit(std::move(request));
    updateUI();
    return true;
}

void Session::onWord(ConversionResult &result) {
    wordId_ = pendingId_ = 0;
    const std::string keys = typed_ + ' ';
    const std::u32string reading = readAnswer(result, keys, keys.size());
    if (!reading.empty() && isAsciiText(reading)) {
        const std::string text = toU8(reading);
        const size_t last = text.find_last_of(' ', text.size() - 2) + 1; // (0: there is one word)
        const std::string word = text.substr(last, text.size() - 1 - last);
        const std::string written =
            word.starts_with(result.candidates.back()) ? result.learned.back() : word;
        if (last > 0) {
            commitWords(text.substr(0, last));
        }
        resumeTyping(word, written);
        updateUI();
    } else {
        convertTyped();
    }
    if (pendingId_ == 0) {
        replayQueuedKeys();
    }
}

void Session::commitWords(std::string text) {
    clear();
    commitText(text, false);
    undo_.reset(); // (what is composed next is not taken back together with them)
}

// Something was committed: whether that is English, and goes on with what was there.
void Session::noteRun(const std::string &text) {
    const std::u32string chars = toU32(text);
    if (chars.empty() || !isAsciiText(chars) || host_.sensitive()) {
        run_ = {};
        return;
    }
    const bool on = run_.words > 0 && (run_.spaced || text.front() == ' ');
    const bool laughs =
        std::all_of(text.begin(), text.end(), [&](char c) { return c == text.front(); });
    if (!hasLetter(text) || (laughs && text.size() > 1)) {
        run_.spaced = run_.words > 0 && text.back() == ' ';
        run_ = on || text == " " ? run_ : Run{};
        return;
    }
    size_t words = on ? run_.words : 0;
    for (size_t at = 0; at < text.size();) {
        const size_t end = std::min(text.find(' ', at), text.size());
        words += hasLetter(std::string_view(text).substr(at, end - at));
        at = end + 1;
    }
    run_ = {words, text.back() == ' ', lastWord(text)};
}

// The same of what the application tells: a line that has nothing but English so far.
Session::Run Session::runBefore() {
    if (host_.sensitive()) {
        return {};
    }
    std::string line = host_.textBeforeCaret(kHistoryLength).value_or("");
    line.erase(0, line.find_last_of("\r\n") + 1);
    if (line.empty() || !isAsciiText(toU32(line))) {
        return {};
    }
    Run run;
    run.spaced = line.back() == ' ';
    line.erase(line.find_last_not_of(' ') + 1);
    const size_t word = line.find_last_of(' ') + 1; // the last one
    if (!hasLetter(std::string_view(line).substr(word))) {
        return {};
    }
    run.words = 1 + (word > 0 && hasLetter(std::string_view(line).substr(0, word)));
    run.last = lastWord(line);
    return run;
}

// Whether a space goes in as one between words of English, with nothing composed.
bool Session::followsEnglish() {
    return findsEnglish() && (run_.words > 0 || runBefore().words > 0);
}

} // namespace aster
