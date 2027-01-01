#include "recentcommits.h"

#include "letters.h"
#include "pastetext.h"
#include "session.h"
#include "utf8.h"

#include <algorithm>
#include <utility>

namespace aster {

namespace {

constexpr size_t kLongest = 1000; // characters
constexpr size_t kLongestPassage = 12000; // bytes
constexpr size_t kLeastPassage = 12; // characters

// Whether it is worth a line: not は, a or 、 alone (but 🍣, ← and 齋).
bool isWorthALine(const std::u32string &text) {
    if (text.empty() || text.size() > kLongest) {
        return false;
    }
    const bool said = std::any_of(text.begin(), text.end(), [](char32_t c) {
        return c > U' ' && c != U'　';
    });
    if (text.size() > 1 || !said) {
        return said;
    }
    const char32_t c = text[0];
    const bool kana = c >= 0x3000 && c <= 0x30FF; // (with 、。「」〜)
    const bool wide = c >= 0xFF00 && c <= 0xFFEF; // (！, Ａ, ｱ)
    return c > 0xFF && !kana && !wide;
}

} // namespace

void RecentCommits::add(const std::string &text) {
    if (!isWorthALine(toU32(text))) {
        return;
    }
    std::lock_guard lock(mutex_);
    std::erase(texts_, text);
    texts_.insert(texts_.begin(), text);
    texts_.resize(std::min(texts_.size(), kMost));
}

void RecentCommits::remove(const std::string &text) {
    std::lock_guard lock(mutex_);
    std::erase(texts_, text);
    std::erase_if(passages_, [&](const Passage &one) { return one.text == text; });
}

void RecentCommits::clear() {
    std::lock_guard lock(mutex_);
    texts_.clear();
    passages_.clear();
}

RecentCommits::Passage *RecentCommits::passageOf(uint64_t id) {
    const auto it = std::find_if(passages_.begin(), passages_.end(), [id](const Passage &one) { return one.id == id; });
    return it == passages_.end() ? nullptr : &*it;
}

uint64_t RecentCommits::write(uint64_t passage, const std::string &text) {
    std::lock_guard lock(mutex_);
    Passage *open = passage != 0 ? passageOf(passage) : nullptr;
    if (!open || open->text.size() + text.size() > kLongestPassage) {
        passages_.insert(passages_.begin(), Passage{++last_, {}, 0});
        passages_.resize(std::min(passages_.size(), kPassages));
        open = &passages_.front();
    }
    open->text += text;
    ++open->commits;
    return open->id;
}

bool RecentCommits::takeBack(uint64_t passage, const std::string &text) {
    std::lock_guard lock(mutex_);
    Passage *open = passageOf(passage);
    if (!open || !open->text.ends_with(text)) {
        return false;
    }
    open->text.resize(open->text.size() - text.size());
    open->commits -= std::min<size_t>(open->commits, 1);
    return true;
}

void RecentCommits::takeBackOne(uint64_t passage) {
    std::lock_guard lock(mutex_);
    if (Passage *open = passageOf(passage); open && !open->text.empty()) {
        std::u32string text = toU32(open->text);
        text.pop_back();
        open->text = toU8(text);
    }
}

std::vector<std::string> RecentCommits::passages() const {
    std::lock_guard lock(mutex_);
    std::vector<std::string> out;
    for (const Passage &one : passages_) {
        if (one.commits > 1 && toU32(one.text).size() >= kLeastPassage) {
            out.push_back(one.text);
        }
    }
    return out;
}

std::vector<std::string> RecentCommits::texts() const {
    std::lock_guard lock(mutex_);
    return texts_;
}

// What the session does with them: they are kept only if the user has a key for the
// list, and not where nothing is to be learned.

namespace {

// The text without the space that was put before it for the letters left of it.
std::string withoutSpace(const std::string &text, const std::string &shown, bool spaces) {
    return spaces && shown.starts_with(' ') && !text.starts_with(' ') ? shown.substr(1) : shown;
}

} // namespace

void Session::noteRecent(const std::string &text, const std::string &shown) {
    if (host_.sensitive() || host_.learningDisabled() || host_.learningPaused()) {
        return;
    }
    if (RecentCommits *recent = host_.recentCommits()) {
        recent->add(withoutSpace(text, shown, config_.spaceAroundAlnum));
    }
}

void Session::unnoteRecent(const std::string &text, const std::string &shown) {
    if (RecentCommits *recent = host_.recentCommits()) {
        recent->remove(withoutSpace(text, shown, config_.spaceAroundAlnum));
    }
}

// The text that is written in several commits: what goes in left of the caret, and what goes out.
void Session::writePassage(const std::u32string &text) {
    RecentCommits *recent = host_.recentCommits();
    if (!recent || host_.sensitive() || host_.learningDisabled() || host_.learningPaused()) {
        passage_ = {};
        return;
    }
    // (A field that is empty but for what was just put there: the message before was sent.)
    const bool goesOn = passage_.id != 0 && !passage_.fresh;
    passage_.id = recent->write(goesOn ? passage_.id : 0, (goesOn ? passage_.between : std::string()) + toU8(text));
    passage_.between.clear();
    passage_.fresh = false;
}

void Session::takeFromPassage(const std::u32string &text) {
    RecentCommits *recent = host_.recentCommits();
    if (passage_.id != 0 && !(recent && passage_.between.empty() && recent->takeBack(passage_.id, toU8(text)))) {
        passage_ = {}; // (it is another text by now)
    }
}

// Before something is committed: whether it goes where there is nothing yet.
void Session::notePlace() {
    if (passage_.id != 0) {
        const auto left = host_.surroundingText();
        passage_.fresh = left && left->empty() && host_.textAfterCaret().empty();
    }
}

// A key that the application got: it may be part of what is written, or go elsewhere.
void Session::notePassage(const Key &key) {
    if (passage_.id == 0 || key.modifier) {
        return;
    }
    using S = Key::Sym;
    const bool plain = !hasModifier(key);
    if (plain && key.sym == S::Space) {
        passage_.between += ' ';
    } else if (plain && key.sym == S::Char && isVisibleAscii(key.ch)) {
        passage_.between += static_cast<char>(key.ch);
    } else if (key.sym == S::Return && !key.ctrl && !key.alt && !key.super && !host_.terminal() &&
               host_.surroundingText()) {
        passage_.between += '\n';
    } else if (plain && key.sym == S::BackSpace) {
        if (!passage_.between.empty()) {
            passage_.between.pop_back();
        } else if (RecentCommits *recent = host_.recentCommits()) {
            recent->takeBackOne(passage_.id);
        }
    } else {
        passage_ = {}; // (the caret moved, or something else was done)
    }
}

// The list, if it may be shown: the last commit, then the text that it is the end of, as one, the
// other commits, and last the other texts. (Keys of a chord may be down already: those typed after
// the key for it, while that waited for a conversion.)
std::vector<Session::Recent> Session::recentTexts() {
    const RecentCommits *recent = host_.recentCommits();
    std::vector<Recent> out;
    if (!recent || host_.sensitive()) {
        return out;
    }
    for (const std::string &text : recent->texts()) {
        out.push_back({text, false});
    }
    const auto passages = recent->passages();
    for (size_t i = 0; i < passages.size(); ++i) {
        const auto at = i == 0 ? out.begin() + (out.empty() ? 0 : 1) : out.end();
        out.insert(at, {passages[i], true});
    }
    return out;
}

bool Session::openRecentCommits() {
    std::vector<Recent> texts = recentTexts();
    if (texts.empty()) {
        return false;
    }
    dismissAfterCommit();
    menu_ = Menu{};
    menu_->text = host_.selectedText(); // (as for what is typed, one takes its place)
    menu_->recent = std::move(texts);
    updateUI();
    return true;
}

// One is not wanted in the list.
void Session::forgetRecent(size_t index) {
    if (RecentCommits *recent = host_.recentCommits()) {
        recent->remove(menu_->recent[index].text);
    }
    menu_->recent.erase(menu_->recent.begin() + static_cast<std::ptrdiff_t>(index));
    if (menu_->recent.empty()) {
        menu_.reset();
    } else {
        menu_->selected = std::min(index, menu_->recent.size() - 1);
    }
}

// Puts one in again. Ctrl+BackSpace takes it away.
void Session::commitRecent(const std::string &recent) {
    // (It is in the list that goes away. And a line break would run a command in a terminal.)
    const std::string text =
        host_.runsLines() && recent.find('\n') != std::string::npos
            ? toU8(joinLines(plainPaste(toU32(recent)), false))
            : recent;
    const std::string shown = afterCaret(text);
    clear();
    pieces_.clear();
    passage_.fresh = toU32(text).size() >= kLeastPassage; // (a whole text is not twice in one)
    host_.commit(shown);
    noteAdded(toU32(shown));
    Undo undo;
    undo.text = text;
    undo.shown = shown;
    keepUndo(std::move(undo)); // (it is the last one now)
    updateUI();
}

} // namespace aster
