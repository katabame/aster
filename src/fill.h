#pragma once

#include "session.h"

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace aster {

// The blanks of a phrase, as they are shown until something is in them: {?名前}様 is
// 〔名前〕様.
std::string blankShown(const std::string &name);

// A phrase of which parts are to be typed: each blank has a session of its own, whose
// "application" is the blank.
class Fill : private SessionHost {
public:
    struct Piece {
        std::string text; // as it is, or the name of a blank
        bool blank = false;
        std::vector<std::string> choices = {}; // what may be in it: the first is, at first
    };
    // `shown` taken apart at the blanks that the phrases (as they are in the dictionary)
    // have. Empty: it has none. `look`: how the settings have a text shown (〔ＩＤ〕).
    // `clipboard`: what is there, asked for only if one of them has it.
    using Look = std::function<std::string(const std::string &)>;
    static std::vector<Piece> piecesOf(const std::string &shown,
                                       const std::vector<std::string> &phrases,
                                       const Look &look = {},
                                       const std::function<std::string()> &clipboard = {});

    // `left`: what is left of it in the application. `update` shows it.
    Fill(Backend &backend, SessionHost &host, const SessionConfig &config, std::vector<Piece> pieces,
         std::string left, std::function<void(const SessionView &)> update);

    enum class Done { No, Commit, Cancel };
    Done processKey(const Key &key);
    Done takeOver(const Key &key); // (Session::takeOver)
    // The keys that are down, and the input mode: of the session around it when it begins, and
    // back when it is over.
    void takeOver(Session &outer) { inner_->takeOver(outer); }
    void giveBack(Session &outer) { outer.takeOver(*inner_); }
    KanaMode kanaMode() const { return inner_->kanaMode(); }
    void setKanaMode(KanaMode mode) { inner_->setKanaMode(mode); }
    // The same of a key that goes up, of an answer and of a click.
    Done releaseKey(const Key &key);
    Done onResult(ConversionResult &result, bool &taken);
    Done selectCandidate(int index);
    // The keys typed after the one that ended it: they are for what comes then.
    std::vector<Key> takeKeysLeft();
    bool wantsRelease(const Key &key) const { return inner_->wantsRelease(key); }
    bool busy() const { return inner_->busy(); }
    // What is being typed goes in as it is seen; and all of the phrase.
    std::string finish();
    void show();

private:
    // Of the session in the blank.
    void commit(const std::string &text) override;
    void update(const SessionView &view) override;
    void forwardKey(const Key &key) override { given_.push_back(key); }
    // (The keys typed after one that was given back wait until the blank is done with it.)
    bool pressing() const override { return !given_.empty(); }
    void switchSettings(const Switched &what) override;
    void kanaModeChanged(KanaMode mode) override { host_.kanaModeChanged(mode); }
    std::optional<std::string> surroundingText() override;
    std::string textAfterCaret() override;
    std::optional<std::string> textBeforeCaret(size_t length) override;
    void deleteBeforeCaret(const std::string &text) override;
    // (The phrase would go in as it is once another window has the keys.)
    bool opensWindows() const override { return false; }
    bool trying() const override { return host_.trying(); }
    bool withinPhrase() const override { return true; }
    // The others are those of the application.
    void notify(const std::string &text) override { host_.notify(text); }
    bool editWord(const std::string &reading, const std::string &stored) override {
        return host_.editWord(reading, stored);
    }
    std::string clipboardText() override { return host_.clipboardText(); }
    bool runsLines() const override { return host_.runsLines(); }
    bool canTranslate() override { return host_.canTranslate(); }
    bool knowsLanguages() override { return host_.knowsLanguages(); }
    bool turnsOn(const Key &key) const override { return host_.turnsOn(key); }
    std::optional<std::string> profile() const override { return host_.profile(); }
    std::string program() const override { return host_.program(); }
    bool sensitive() const override { return host_.sensitive(); }
    bool learningDisabled() const override { return host_.learningDisabled(); }
    bool learningPaused() const override { return host_.learningPaused(); }
    void setLearningPaused(bool paused) override { host_.setLearningPaused(paused); }
    std::vector<std::string> lookupEmoji(const std::vector<std::string> &words) override {
        return host_.lookupEmoji(words);
    }
    std::vector<Extra> lookupExtras(const std::string &key) override {
        return host_.lookupExtras(key);
    }
    std::optional<Slips::Found> findSlip(const std::u32string &reading) override {
        return host_.findSlip(reading);
    }
    std::vector<std::pair<std::string, std::string>>
    lookupEmojiStartingWith(const std::string &prefix, size_t limit) override {
        return host_.lookupEmojiStartingWith(prefix, limit);
    }
    std::vector<std::string> lookupPostalCode(const std::string &code) override {
        return host_.lookupPostalCode(code);
    }
    std::optional<Towns::Address> addressIn(const std::u32string &text) override {
        return host_.addressIn(text);
    }
    std::vector<KanjiParts::Found> lookupKanjiParts(const std::u32string &reading) override {
        return host_.lookupKanjiParts(reading);
    }
    std::vector<std::pair<std::string, int>> lookupTranslations(const std::string &word) override {
        return host_.lookupTranslations(word);
    }
    std::vector<Synonym> lookupSynonyms(const std::string &word) override {
        return host_.lookupSynonyms(word);
    }
    std::tm now() override { return host_.now(); }
    std::string describe(const std::string &text) override { return host_.describe(text); }
    std::string compare(const std::string &text) override { return host_.compare(text); }
    std::vector<std::string> senses(const std::string &text, size_t limit) override {
        return host_.senses(text, limit);
    }
    std::vector<std::pair<std::string, std::string>> lookupShortcodes(const std::string &prefix,
                                                                      size_t limit) override {
        return host_.lookupShortcodes(prefix, limit);
    }
    std::string shortcodeOf(const std::string &emoji, const std::string &prefix) override {
        return host_.shortcodeOf(emoji, prefix);
    }
    std::vector<std::string> completeEnglish(const std::string &prefix, size_t limit) override {
        return host_.completeEnglish(prefix, limit);
    }
    BlockList *blockList() override { return host_.blockList(); }
    Forms *forms() override { return host_.forms(); }
    EmojiUse *emojiUse() override { return host_.emojiUse(); }
    std::optional<size_t> englishRank(const std::string &word) override {
        return host_.englishRank(word);
    }
    bool isSymbol(const std::string &text) override { return host_.isSymbol(text); }

    std::string &value() { return blanks_[at_].value; }
    std::string before() const;
    std::string after() const;
    // All of the text between two pieces, with what is in the blanks.
    std::string textOf(size_t begin, size_t end, bool shown) const;
    Done take(const Key &key);
    Done takeGiven();
    void go(size_t to);

    struct Blank {
        size_t piece = 0; // the first place it is in
        std::string value;
        // Until something is typed in it (or it is emptied), one of the choices is there.
        bool touched = false;
        size_t chosen = 0;
    };
    const std::vector<std::string> &choices() const { return pieces_[blanks_[at_].piece].choices; }
    // What is in a blank now.
    const std::string &textIn(const Blank &blank) const;
    // One of several is being chosen: nothing is typed in the blank.
    bool choosing() const;
    std::optional<Done> choose(const Key &key);
    SessionHost &host_;
    SessionConfig config_;
    std::vector<Piece> pieces_;
    std::string left_;
    std::vector<size_t> blankOf_; // of each piece that is one
    std::vector<Blank> blanks_;
    size_t at_ = 0;
    SessionView view_; // of the session in the blank
    std::vector<Key> given_; // by that session, to be done with
    std::function<void(const SessionView &)> update_;
    std::unique_ptr<Session> inner_;
};

} // namespace aster
