#pragma once

#include "extras.h"
#include "session.h"
#include "shortcodes.h"
#include "wordlist.h"

#include <functional>
#include <memory>
#include <string>

namespace aster {

// A field to try the settings in, in the settings windows of both systems: a text of one line,
// typed with a session of its own. Nothing is learned from it, no word is added, and nothing
// is counted.
class Trial : private SessionHost {
public:
    // Files of the data that a session looks up by itself ("": there is none).
    struct Data {
        std::string extras, shortcodes, english;
    };
    // `backend`: that converts. `changed`: the text or what is shown is another.
    Trial(Backend &backend, const Data &data, std::function<void()> changed);

    // With other settings: what is composed goes in first.
    void setConfig(const SessionConfig &config);
    void press(const Key &key);
    void release(const Key &key) { session_->releaseKey(key); }
    void onResult(ConversionResult result) { session_->onResult(result); }
    void clear();

    const SessionView &view() const { return view_; }
    const std::u32string &left() const { return left_; } // of the caret
    const std::u32string &right() const { return right_; }
    const std::string &told() const { return told_; }

private:
    // Lets only what is asked for through.
    struct Asking : Backend {
        explicit Asking(Backend &to) : backend(to) {}
        void submit(ConversionRequest request) override;
        void cancel() override { backend.cancel(); }
        void preload() override { backend.preload(); }
        void record(const std::string &, const std::string &) override {}
        Backend &backend;
    };

    void commit(const std::string &text) override;
    void commitAround(const std::string &left, const std::string &right) override;
    void moveRight() override;
    void update(const SessionView &view) override;
    void forwardKey(const Key &key) override { take(key); }
    void notify(const std::string &text) override;
    void switchSettings(const Switched &what) override { what.apply(config_); } // (until setConfig)
    bool opensWindows() const override { return false; }
    bool trying() const override { return true; }
    std::optional<std::string> surroundingText() override;
    std::string textAfterCaret() override;
    std::optional<std::string> textBeforeCaret(size_t length) override;
    void deleteBeforeCaret(const std::string &text) override;
    void deleteAround(const std::string &left, const std::string &right) override;
    bool learningDisabled() const override { return true; }
    std::vector<Extra> lookupExtras(const std::string &key) override { return extras_.lookup(key); }
    std::vector<std::pair<std::string, std::string>>
    lookupEmojiStartingWith(const std::string &prefix, size_t limit) override {
        return extras_.emojiStartingWith(prefix, limit);
    }
    std::vector<std::pair<std::string, std::string>> lookupShortcodes(const std::string &prefix,
                                                                      size_t limit) override {
        return shortcodes_.complete(prefix, limit);
    }
    std::string shortcodeOf(const std::string &emoji, const std::string &prefix) override {
        return shortcodes_.codeOf(emoji, prefix);
    }
    std::vector<std::string> completeEnglish(const std::string &prefix, size_t limit) override {
        return english_.complete(prefix, limit);
    }
    std::optional<size_t> englishRank(const std::string &word) override {
        return english_.rank(word);
    }
    bool isSymbol(const std::string &text) override { return extras_.isSymbol(text); }

    void take(const Key &key); // as an application does

    Asking backend_;
    Extras extras_;
    Shortcodes shortcodes_;
    WordList english_;
    std::function<void()> changed_;
    SessionConfig config_;
    SessionView view_;
    std::u32string left_, right_;
    std::string told_;
    std::unique_ptr<Session> session_;
};

} // namespace aster
