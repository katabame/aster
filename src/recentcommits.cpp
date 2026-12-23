#include "recentcommits.h"

#include "session.h"
#include "utf8.h"

#include <algorithm>
#include <utility>

namespace aster {

namespace {

constexpr size_t kLongest = 1000; // characters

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
}

void RecentCommits::clear() {
    std::lock_guard lock(mutex_);
    texts_.clear();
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
    if (config_.keymap.keys(KeyAction::RecentCommits).empty() || host_.sensitive() ||
        host_.learningDisabled() || host_.learningPaused()) {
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

// The list, if it may be shown. (Keys of a chord may be down already: those typed
// after the key for it, while that waited for a conversion.)
std::vector<std::string> Session::recentTexts() {
    const RecentCommits *recent = host_.recentCommits();
    return !recent || host_.sensitive() ? std::vector<std::string>() : recent->texts();
}

bool Session::openRecentCommits() {
    std::vector<std::string> texts = recentTexts();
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
        recent->remove(menu_->recent[index]);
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
    const std::string text = recent; // (it is in the list that goes away)
    const std::string shown = afterCaret(text);
    clear();
    pieces_.clear();
    host_.commit(shown);
    noteAdded(toU32(shown));
    Undo undo;
    undo.text = text;
    undo.shown = shown;
    keepUndo(std::move(undo)); // (it is the last one now)
    updateUI();
}

} // namespace aster
