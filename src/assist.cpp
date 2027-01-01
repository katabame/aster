// The part of the session for a text that is selected and that a language model
// on this computer is to write in another way (see assistanttext.h), or in English
// (translation.h). What it wrote is shown first: the text in the application stays as it is
// until Enter. What is being converted, though, is there in English at once, before the candidate.

#include "session.h"

#include "letters.h"
#include "pastetext.h"
#include "segments.h"
#include "utf8.h"

#include <algorithm>
#include <utility>

namespace aster {

namespace {

constexpr size_t kColumns = 72; // of a line shown (36 kanji or kana)
constexpr size_t kLines = 10;   // on a page (Fcitx has labels for no more than that)

bool isNarrow(char32_t c) { return c < 0x500 || (c >= 0xFF61 && c <= 0xFF9F); }

// The text in lines that are not too long: words of Latin letters stay whole, and
// 、 and 。 do not begin one.
std::vector<std::string> linesOf(const std::u32string &text) {
    constexpr std::u32string_view kNotFirst = U"、。，．,.！？!?」』）)】〕ー";
    std::vector<std::string> lines;
    std::u32string line;
    size_t width = 0;
    auto end = [&](std::u32string rest) {
        lines.push_back(toU8(line.empty() ? U"　" : line));
        line = std::move(rest);
        width = 0;
        for (const char32_t c : line) {
            width += isNarrow(c) ? 1 : 2;
        }
    };
    for (size_t i = 0; i < text.size(); ++i) {
        const char32_t c = text[i];
        if (c == U'\n' || c == U'\r') {
            i += c == U'\r' && i + 1 < text.size() && text[i + 1] == U'\n';
            end({});
            continue;
        }
        const size_t wide = isNarrow(c) ? 1 : 2;
        if (width + wide > kColumns && kNotFirst.find(c) == std::u32string_view::npos) {
            const size_t space = isNarrow(c) && c != U' ' ? line.rfind(U' ') : std::u32string::npos;
            if (space != std::u32string::npos && line.size() - space < kColumns / 2 &&
                std::all_of(line.begin() + static_cast<std::ptrdiff_t>(space), line.end(), isNarrow)) {
                std::u32string rest = line.substr(space + 1);
                line.resize(space);
                end(std::move(rest));
            } else {
                end({});
            }
        }
        line += c == U'\t' ? U' ' : c;
        width += wide;
    }
    if (!line.empty() || lines.empty()) {
        end({});
    }
    return lines;
}

} // namespace

// The text, if a language model may be asked to write it in another way.
std::string Session::assistable(const std::string &text) const {
    const std::u32string chars = toU32(text);
    const bool written = std::any_of(chars.begin(), chars.end(), [](char32_t c) {
        return c > U' ' && c != U'　';
    });
    return config_.assistantCommands.empty() || !mayChange() || host_.sensitive() || !written ||
                   chars.size() > kMaxSelection
               ? std::string()
               : text;
}

// Shows what it may be asked to do.
bool Session::openAssistant() {
    std::string text = assistable(changing());
    if (text.empty()) {
        return false;
    }
    dismissAfterCommit();
    menu_ = Menu{};
    menu_->text = std::move(text);
    menu_->commands = config_.assistantCommands;
    updateUI();
    return true;
}

// The text, if there is something in it to be said in English (or it is English), and what can
// do that.
std::string Session::translatable(const std::string &text) const {
    const std::u32string chars = toU32(text);
    // (A word by itself may be anything: names are not to be translated.)
    const size_t space = chars.find(U' ');
    const bool english = from_ != From::Candidate && becomesJapanese(chars) &&
                         space != std::u32string::npos &&
                         chars.find_first_not_of(U" \r\n", space) != std::u32string::npos;
    return !mayChange() || host_.sensitive() || chars.size() > kMaxSelection ||
                   (!english && std::none_of(chars.begin(), chars.end(), isJapaneseLetter)) ||
                   !host_.canTranslate()
               ? std::string()
               : text;
}

bool Session::translate() {
    const std::string text = translatable(changing());
    if (text.empty()) {
        return false;
    }
    askAssistant(text, {becomesJapanese(toU32(text)) ? "日本語にする" : "英語にする", kToEnglish});
    return true;
}

// The text, if it may be put into another language, and there is a model that knows some.
std::string Session::speakable(const std::string &text) const {
    const std::u32string chars = toU32(text);
    return !mayChange() || host_.sensitive() || chars.size() > kMaxSelection ||
                   std::none_of(chars.begin(), chars.end(), isAnyLetter) || !host_.knowsLanguages()
               ? std::string()
               : text;
}

// Those to choose from, with their codes.
std::vector<Rephrasing> Session::languages() const {
    std::vector<Rephrasing> out;
    for (const Language &one : kLanguages) {
        out.push_back({one.name, one.code});
    }
    return out;
}

bool Session::openLanguages() {
    const From from = from_;
    std::string text = speakable(changing());
    if (text.empty()) {
        return false;
    }
    dismissAfterCommit();
    from_ = from;
    menu_ = Menu{};
    menu_->text = std::move(text);
    menu_->chosen = KeyAction::TranslateTo;
    menu_->words = languages();
    selectLanguage();
    updateUI();
    return true;
}

// The one that was chosen last is likely to be it again.
void Session::selectLanguage() {
    for (size_t i = 0; i < menu_->words.size(); ++i) {
        if (menu_->words[i].word == language_) {
            menu_->selected = i;
        }
    }
}

void Session::translateTo(const std::string &text, const Rephrasing &language) {
    language_ = language.word;
    askAssistant(text, {language.text + "にする", kToLanguage + language.word});
}

// Has what is converted in English: all of it, as its segments are now.
void Session::translateCandidate(const Key &key) {
    if (!host_.canTranslate()) {
        host_.notify("翻訳のモデルがありません。Aster の設定画面で取得してください");
        return;
    }
    if (!segments_.empty()) {
        std::string whole;
        for (size_t i = 0; i < segments_.size(); ++i) {
            whole += i == active_ && !candidates_.empty() ? candidates_[static_cast<size_t>(selected_)]
                                                          : segments_[i].text;
        }
        leaveSegments();
        if (pendingId_ != 0) { // (it is converted anew first)
            queuedKeys_.push_front(key);
            return;
        }
        if (candidates_[static_cast<size_t>(selected_)] != whole) {
            offerChanged(whole, {}, false, "");
        }
    }
    dismissAfterCommit();
    from_ = From::Candidate;
    if (!translate()) {
        from_ = From::Selection;
        updateUI();
    }
}

// Whether a language model may be asked to write something.
bool Session::mayWrite() const {
    return !config_.assistantCommands.empty() && !host_.sensitive() && !host_.trying() && mayChange();
}

// The text left of the caret that is to go on: all that is told of it, as the paragraphs before
// say what it is about.
std::string Session::leftToGoOn() {
    if (!mayWrite() || from_ == From::Candidate || !host_.selectedText().empty()) {
        return {};
    }
    const std::string text =
        host_.terminal() ? leftText() : host_.textBeforeCaret(kMaxSelection).value_or(std::string());
    const std::u32string chars = toU32(text);
    constexpr std::ptrdiff_t kLeast = 2;
    return std::count_if(chars.begin(), chars.end(), [](char32_t c) { return c > U' ' && c != U'　'; }) < kLeast
               ? std::string()
               : text;
}

bool Session::askToGoOn() {
    dismissAfterCommit();
    const std::string text = leftToGoOn();
    if (text.empty()) {
        return false;
    }
    from_ = From::Left;
    clip_ = text;
    askAssistant(text, {"続き", kGoOn});
    return true;
}

// An answer to what is on the clipboard. What is selected, or being converted, are its points, and
// it takes their place.
bool Session::askToReply() {
    if (!mayWrite()) {
        return false;
    }
    constexpr size_t kMostReceived = 4000;
    const From from = from_ == From::Candidate ? From::Candidate : From::Selection;
    dismissAfterCommit();
    updateUI(); // (before what is told)
    from_ = from;
    std::u32string received = plainPaste(toU32(host_.clipboardText()));
    if (received.empty() || received.size() > kMostReceived) {
        from_ = From::Selection;
        host_.notify(received.empty() ? "返信する文章を、先にコピーしてください"
                                      : "コピーした文章が長すぎます（" + std::to_string(kMostReceived) + " 文字まで）");
        return true;
    }
    const std::string copied = toU8(received), points = changing();
    if (points.empty()) {
        from_ = From::Clipboard;
        clip_ = copied;
    }
    askAssistant(points.empty() ? copied : points, {"返信", kReply},
                 points.empty() ? copied : toU8(received + kSegmentsSeparator + toU32(points)));
    assist_->received = copied;
    updateUI();
    return true;
}

void Session::askAssistant(const std::string &text, const AssistantCommand &command,
                           const std::string &sent) {
    assist_ = Assist();
    assist_->text = text;
    assist_->name = command.name;
    if (languageAsked(command.instruction)) {
        constexpr std::string_view kMade = "にする"; // (韓国語にする)
        assist_->into = command.name.substr(0, command.name.size() - kMade.size());
    }
    assist_->writes = command.instruction == kGoOn    ? Assist::Writes::More
                      : command.instruction == kReply ? Assist::Writes::Reply
                                                      : Assist::Writes::Nothing;
    ConversionRequest request;
    request.id = newRequestId();
    request.kind = RequestKind::Assist;
    request.kana = toU32(command.instruction) + kSegmentsSeparator + toU32(sent.empty() ? text : sent);
    request.length = request.kana.size();
    request.useHistory = false;
    assistId_ = request.id;
    if (!assist_->into.empty() && from_ == From::Candidate) {
        correctionId_ = 0; // superseded
        pendingId_ = request.id; // keys typed meanwhile wait: they are for what comes
    }
    submit(std::move(request));
    updateUI();
}

// Nothing is waited for any more: the model need not go on.
void Session::stopAssistant() {
    from_ = From::Selection;
    clip_.clear();
    pendingId_ = pendingId_ == assistId_ ? 0 : pendingId_;
    if (std::exchange(assistId_, 0) != 0) {
        ConversionRequest nothing;
        nothing.id = newRequestId();
        nothing.kind = RequestKind::Assist;
        nothing.useHistory = false;
        backend_.submit(std::move(nothing));
    }
    assist_.reset();
}

void Session::onAssisted(const ConversionResult &result) {
    pendingId_ = pendingId_ == assistId_ ? 0 : pendingId_;
    assistId_ = 0;
    if (!assist_) {
        replayQueuedKeys();
        return;
    }
    const std::string into = assist_->into;
    const bool translates = !into.empty();
    std::string told;
    if (!stillAfterCommit()) {
        // (Something else is selected by now: it is left alone.)
    } else if (result.kind != RequestKind::Assist) {
        told = translates ? "翻訳できません（変換サーバーが古い版です）"
                          : "LLM で書き換えられません（変換サーバーが古い版です）";
    } else if (result.candidates.empty() || result.candidates.front().empty()) {
        told = !result.learned.empty() ? result.learned.front()
               : translates            ? "訳した文が届きませんでした"
                                       : "LLM の答えが届きませんでした";
    } else if (result.candidates.front() == assist_->text) {
        told = "「" + assist_->name + "」で変わるところはありません";
    } else if (translates && from_ == From::Candidate) {
        assist_.reset();
        offerChanged(result.candidates.front(), {}, true, into.c_str());
        replayQueuedKeys();
        return;
    } else {
        assist_->written = result.candidates.front();
        const std::u32string written = toU32(assist_->written);
        assist_->lines = linesOf(written);
        assist_->changes = translates || assist_->writes != Assist::Writes::Nothing
                               ? std::string()
                               : changesBetween(toU32(assist_->text), written);
        updateUI();
        return;
    }
    assist_.reset();
    if (from_ == From::Candidate) {
        leaveText(told);
        replayQueuedKeys();
        return;
    }
    updateUI();
    if (!told.empty()) {
        host_.notify(told);
    }
}

// What a key does while it is waited for, or shown (nullopt: it is the
// application's, and ends that). What would be typed is not: it would take the
// place of the selected text.
std::optional<Session::AssistKey> Session::assistKey(const Key &key) const {
    if (!assist_) {
        return std::nullopt;
    }
    const auto idle = config_.keymap.lookup(key, KeyState::Idle);
    if (idle == KeyAction::EditSelection || idle == KeyAction::Assist) {
        return AssistKey::Stop; // (as for the list that it was chosen from)
    }
    switch (config_.keymap.lookup(key, KeyState::Conversion).value_or(KeyAction::Convert)) {
    case KeyAction::NextCandidate:
    case KeyAction::NextPage: return AssistKey::Next;
    case KeyAction::PrevCandidate:
    case KeyAction::PrevPage: return AssistKey::Prev;
    case KeyAction::Commit: return assist_->lines.empty() ? AssistKey::Nothing : AssistKey::Take;
    case KeyAction::Backspace:
    case KeyAction::Cancel: return AssistKey::Stop;
    default: break;
    }
    const bool types = !hasModifier(key) && (key.sym == Key::Sym::Char ||
                                             key.sym == Key::Sym::Space || kanaOf(key) != 0);
    return types ? std::optional(AssistKey::Nothing) : std::nullopt;
}

void Session::handleAssistKey(AssistKey key) {
    const size_t pages = (assist_->lines.size() + kLines - 1) / kLines;
    switch (key) {
    case AssistKey::Take: takeAssisted(); return;
    case AssistKey::Next:
    case AssistKey::Prev:
        if (pages < 2) {
            return;
        }
        assist_->page = (assist_->page + (key == AssistKey::Next ? 1 : pages - 1)) % pages;
        break;
    case AssistKey::Stop: stopAssistant(); break;
    case AssistKey::Nothing: return;
    }
    updateUI();
}

// Puts what was written in the place of the selected text.
void Session::takeAssisted() {
    const Assist done = std::move(*assist_);
    assist_.reset();
    updateUI();
    if (changing() == done.text && done.writes == Assist::Writes::More) {
        from_ = From::Selection;
        clip_.clear();
        pasteText(done.written, "続きを入れました" + hint(KeyAction::UndoCommit, " で消せます）", "（"));
    } else if (changing() == done.text && done.writes == Assist::Writes::Reply) {
        replaceSelection(done.text, done.written,
                         "返信を入れました" + hint(KeyAction::UndoCommit, " で消せます）", "（"));
    } else if (changing() == done.text) { // (else something else is selected by now)
        replaceSelection(done.text, done.written,
                         (done.into.empty() ? "書き換えました" : done.into + "にしました") + hintToUndo());
    }
}

void Session::viewAssist(SessionView &view) const {
    const std::string stop = hint(KeyAction::Cancel, " でやめる");
    if (assist_->lines.empty()) {
        view.aux = !assist_->into.empty() ? assist_->into + "にしています…  " + stop
                   : assist_->writes != Assist::Writes::Nothing
                       ? "LLM が" + assist_->name + "を書いています…  " + stop
                       : "LLM が書き換えています（" + assist_->name + "）…  " + stop;
        return;
    }
    const size_t pages = (assist_->lines.size() + kLines - 1) / kLines;
    view.pageSize = static_cast<int>(kLines);
    for (size_t i = assist_->page * kLines; i < std::min(assist_->lines.size(), (assist_->page + 1) * kLines);
         ++i) {
        view.candidates.push_back({assist_->lines[i], ""});
    }
    const bool puts = assist_->writes != Assist::Writes::Nothing;
    view.aux = assist_->name + ": " + hint(KeyAction::Commit, puts ? " で入れる  " : " で置き換え  ") + stop;
    if (pages > 1) {
        view.aux += "  [" + std::to_string(assist_->page + 1) + "/" + std::to_string(pages) + "]" +
                    hint(KeyAction::NextPage, " で次へ", " ");
    }
    if (!assist_->changes.empty()) {
        view.description = "変わるところ: " + assist_->changes;
    } else if (!assist_->into.empty() || !assist_->received.empty()) {
        // (To be compared: a small model takes some things wrongly.)
        constexpr size_t kShown = 200;
        std::u32string text = toU32(!assist_->into.empty() ? assist_->text : assist_->received);
        std::replace_if(text.begin(), text.end(), [](char32_t c) { return c < 0x20; }, U' ');
        view.description = (!assist_->into.empty() ? "元の文章: " : "受け取った文章: ") + toU8(text.substr(0, kShown)) +
                           (text.size() > kShown ? "…" : "");
    }
}

} // namespace aster
