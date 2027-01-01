// The part of the session with the list of what else can be done (KeyAction::Operations), the
// last entry of the list of changes: it is there without a key to remember for each. What is
// typed looks for one by its name.

#include "session.h"

#include "composer.h"
#include "letters.h"
#include "utf8.h"

#include <algorithm>
#include <iterator>
#include <string_view>
#include <utility>

namespace aster {

namespace {

struct Operation {
    KeyAction action;
    const char32_t *reading; // of the words of its name,
    const char *words;       // and what else it may be looked for by
};

constexpr Operation kOperations[] = {
    // (Of the candidate that is chosen.)
    {KeyAction::AddWord, U"この こうほを ゆーざー じしょに とうろく", "add word dictionary register"},
    {KeyAction::Forget, U"この こうほの がくしゅうを けす", "forget learned"},
    {KeyAction::Block, U"この こうほを こんご ださない", "block hide never"},
    // (While nothing is composed.)
    {KeyAction::RecentCommits, U"さいきんの かくていから いれる", "recent history"},
    {KeyAction::PasteAs, U"くりっぷぼーどから ととのえて はりつける", "paste clipboard"},
    {KeyAction::PauseLearning, U"がくしゅうを とめる さいかいする", "learning pause stop resume"},
    {KeyAction::ToggleLive, U"らいぶ へんかんを おん おふにする", "live conversion toggle"},
    {KeyAction::TogglePunctuation, U"くとうてんを 、。，．に する", "punctuation comma period toggle"},
    {KeyAction::OpenSettings, U"あすたーの せっていを ひらく", "aster settings options preferences config"},
    {KeyAction::Handwriting, U"てがきで かんじを さがす", "handwriting kanji draw"},
    {KeyAction::FixCommit, U"いま かいた ぶんしょうを みなおす かーそるの ひだりの", "proofread check"},
    {KeyAction::Translate, U"いま かいた ぶんしょうを えいごに にほんごに する かーそるの ひだりの",
     "translate english japanese"},
    {KeyAction::EditSelection, U"いま かいた ぶんしょうを かきかえる かえる かーそるの ひだりの",
     "rewrite change"},
    {KeyAction::Phrases, U"ていけいぶんから いれる ゆーざー じしょの", "phrases templates snippets"},
    {KeyAction::GoOn, U"つづきを かかせる", "llm continue go on write"},
    {KeyAction::Reply, U"へんしんを かかせる こぴーした ぶんしょうへの へんじを", "llm reply answer"},
    {KeyAction::OneCharacter, U"いちじだけ いれる この こうほの かんじを", "one character single kanji"},
    {KeyAction::HiraganaMode, U"ひらがなで にゅうりょくする もーど", "hiragana input mode"},
    {KeyAction::KatakanaMode, U"かたかなで にゅうりょくする もーど", "katakana input mode"},
    {KeyAction::HalfKatakanaMode, U"はんかく かなで かたかなで にゅうりょくする もーど", "half width katakana input mode"},
};

const Operation &operationOf(KeyAction action) {
    return *std::find_if(std::begin(kOperations), std::end(kOperations),
                         [action](const Operation &one) { return one.action == action; });
}

// Whether this is how one of the words begins, or it and those after it.
template <typename Char>
bool beginsWord(std::basic_string_view<Char> words, std::basic_string_view<Char> typed) {
    for (size_t begin = 0; begin < words.size(); ++begin) {
        if (begin > 0 && words[begin - 1] != ' ') {
            continue;
        }
        size_t at = begin, same = 0;
        for (; at < words.size() && same < typed.size(); ++at) {
            if (words[at] == typed[same]) {
                ++same;
            } else if (words[at] != ' ') {
                break;
            }
        }
        if (same == typed.size()) {
            return true;
        }
    }
    return false;
}

} // namespace

std::string Session::operationName(KeyAction action) const {
    switch (action) {
    case KeyAction::AddWord: return "この候補をユーザー辞書に登録";
    case KeyAction::Forget: return "この候補の学習を消す";
    case KeyAction::Block: return "この候補を今後出さない";
    case KeyAction::RecentCommits: return "最近の確定から入れる";
    case KeyAction::PasteAs: return "クリップボードから整えて貼り付ける";
    case KeyAction::PauseLearning: return host_.learningPaused() ? "学習を再開する" : "学習を止める";
    case KeyAction::ToggleLive:
        return config_.liveConversion ? "ライブ変換をオフにする" : "ライブ変換をオンにする";
    case KeyAction::TogglePunctuation:
        return config_.period == U'．' ? "句読点を 、。 にする" : "句読点を ，． にする";
    case KeyAction::OpenSettings: return "Aster の設定を開く";
    case KeyAction::Handwriting: return "手書きで漢字を探す";
    case KeyAction::FixCommit: return "カーソルの左の文章を見直す";
    case KeyAction::Translate:
        return becomesJapanese(toU32(const_cast<Session *>(this)->leftText()))
                   ? "カーソルの左の文章を日本語にする"
                   : "カーソルの左の文章を英語にする";
    case KeyAction::EditSelection: return "カーソルの左の文章を書き換える…";
    case KeyAction::Phrases: return "定型文から入れる…";
    case KeyAction::GoOn: return "LLM に続きを書かせる";
    case KeyAction::Reply:
        return from_ == From::Candidate || !host_.selectedText().empty()
                   ? "コピーした文章への返信を LLM に書かせる（これを要点に）"
                   : "コピーした文章への返信を LLM に書かせる";
    case KeyAction::OneCharacter: return "この候補の漢字を 1 字だけ入れる…";
    case KeyAction::HiraganaMode: return "ひらがなで入力する";
    case KeyAction::KatakanaMode: return "カタカナで入力する";
    case KeyAction::HalfKatakanaMode: return "半角カナで入力する";
    default: return {};
    }
}

// The kana of what was typed to find something in a list, without the letters that make none yet.
std::u32string Session::kanaOfTyped(const std::string &typed) const {
    const std::u32string keys = toU32(typed);
    if (!std::all_of(keys.begin(), keys.end(), isAsciiLetter)) {
        return keys;
    }
    Composer composer;
    composer.setTable(romajiTable());
    for (const char c : typed) {
        composer.insert(c);
    }
    return composer.fixedKana();
}

// Those there are now; with something typed, those that have a word that begins with it.
std::vector<KeyAction> Session::operationsNow(const std::string &typed) {
    using A = KeyAction;
    const bool converting = mode_ == Mode::Conversion && !candidates_.empty();
    std::vector<KeyAction> all;
    if (converting && !host_.sensitive() && !host_.trying()) {
        const std::string &text = candidates_[static_cast<size_t>(selected_)];
        all.push_back(A::AddWord);
        if (std::find(learned_.begin(), learned_.end(), text) != learned_.end()) {
            all.push_back(A::Forget);
        }
        if (host_.blockList()) {
            all.push_back(A::Block);
        }
    }
    if (!converting && !recentTexts().empty()) {
        all.push_back(A::RecentCommits);
    }
    if (!converting && !host_.sensitive() && !host_.trying()) {
        all.push_back(A::PasteAs);
    }
    if (config_.enableLearning && !host_.trying()) {
        all.push_back(A::PauseLearning);
    }
    all.push_back(A::ToggleLive);
    all.push_back(A::TogglePunctuation);
    if (host_.opensWindows()) {
        all.push_back(A::OpenSettings);
    }
    if (!converting && host_.opensWindows()) {
        all.push_back(A::Handwriting);
    }
    if (!converting && !leftToProofread(false).empty()) {
        all.push_back(A::FixCommit);
    }
    if (const std::string left = converting ? std::string() : leftText(); !left.empty()) {
        if (!translatable(left).empty()) {
            all.push_back(A::Translate);
        }
        if (!restylable(left).empty() || !assistable(left).empty() || !respellable(left).empty()) {
            all.push_back(A::EditSelection);
        }
    }
    if (!converting && !host_.sensitive() && !host_.trying() && !host_.withinPhrase()) {
        all.push_back(A::Phrases);
    }
    if (!leftToGoOn().empty()) {
        all.push_back(A::GoOn);
    }
    if (mayWrite()) {
        all.push_back(A::Reply);
    }
    if (!converting) {
        for (const KeyAction action : {A::HiraganaMode, A::KatakanaMode, A::HalfKatakanaMode}) {
            if (modeOf(action) != kanaMode_) {
                all.push_back(action);
            }
        }
    }
    if (converting && !charactersOf(candidates_[static_cast<size_t>(selected_)]).empty()) {
        all.push_back(A::OneCharacter);
    }
    if (typed.empty()) {
        return all;
    }
    const std::u32string kana = kanaOfTyped(typed);
    std::erase_if(all, [&](KeyAction action) {
        const Operation &one = operationOf(action);
        return !beginsWord<char>(one.words, typed) && !beginsWord<char32_t>(one.reading, kana);
    });
    return all;
}

// Whether the key for the list of changes has this one where there is nothing to change. Not in
// an application that tells nothing of its text: the key may be one of its own (Emacs). A
// terminal tells nothing either.
bool Session::offersOperations() {
    return !host_.sensitive() && (host_.terminal() || host_.textBeforeCaret(1) ||
                                  !host_.selectedText().empty());
}

bool Session::openOperations() {
    const From from = from_;
    dismissAfterCommit();
    menu_ = Menu{};
    from_ = from;
    menu_->text = changing(); // (it goes when that is another)
    showOperations();
    return true;
}

// In the list that is open.
void Session::showOperations() {
    menu_->chosen = KeyAction::Operations;
    menu_->typed.clear();
    menu_->operations = operationsNow({});
    menu_->selected = 0;
    updateUI();
}

// A letter (or a kana), or none: the last one goes. What fits nothing is not taken.
void Session::typeInOperations(char32_t c) {
    std::u32string typed = toU32(menu_->typed);
    if (c != 0) {
        typed += c >= U'A' && c <= U'Z' ? c + 0x20 : c;
    } else if (!typed.empty()) {
        typed.pop_back();
    }
    std::vector<KeyAction> found = operationsNow(toU8(typed));
    if (found.empty()) {
        return;
    }
    menu_->typed = toU8(typed);
    menu_->operations = std::move(found);
    menu_->selected = 0;
    updateUI();
}

void Session::runOperation(KeyAction action) {
    using A = KeyAction;
    const From from = from_;
    closeMenu();
    if (action == A::GoOn || action == A::Reply) {
        from_ = from;
        updateUI();
        if (action == A::GoOn) {
            askToGoOn();
        } else {
            askToReply();
        }
        return;
    }
    if (action == A::RecentCommits) {
        if (!openRecentCommits()) {
            updateUI();
        }
        return;
    }
    if (action == A::PasteAs) {
        openPaste();
        return;
    }
    if (action == A::Phrases) {
        openPhrases();
        return;
    }
    if (action == A::OneCharacter) {
        openCharacters();
        return;
    }
    updateUI(); // (before what is told, which it would take away)
    if (action == A::Translate) {
        translateLeft();
        return;
    }
    if (action == A::EditSelection) {
        openLeftChanges();
        return;
    }
    switch (action) {
    case A::AddWord: addWord(); break;
    case A::Forget: forgetSelected(); break;
    case A::Block: blockSelected(); break;
    case A::PauseLearning: pauseLearning(); break;
    case A::ToggleLive:
    case A::TogglePunctuation: toggle(action); break;
    case A::HiraganaMode:
    case A::KatakanaMode:
    case A::HalfKatakanaMode: switchKana(modeOf(action)); break;
    case A::OpenSettings: openSettings(); break;
    case A::Handwriting: openHandwriting(); break;
    case A::FixCommit:
        if (const std::string left = leftToProofread(false); !left.empty()) {
            proofread(left, true);
        }
        break;
    default: break;
    }
}

void Session::openSettings() {
    if (!host_.openSettings()) {
        host_.notify("設定画面を開けません");
    }
}

void Session::openHandwriting() {
    if (!host_.openHandwriting()) {
        host_.notify("手書きの窓を開けません");
    }
}

void Session::viewOperations(SessionView &view) const {
    for (const KeyAction action : menu_->operations) {
        const auto &keys = config_.keymap.keys(action);
        view.candidates.push_back({operationName(action), keys.empty() ? "" : nameOf(keys.front())});
    }
    view.aux = menu_->typed.empty() ? "操作（文字を打つと絞り込み）" : "操作: " + menu_->typed;
    if (from_ == From::Selection && menu_->typed.empty() && !menu_->text.empty()) {
        view.aux += "  選択: " + lengthOf(toU32(menu_->text));
    }
}

} // namespace aster
