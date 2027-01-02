// What the unit tests share. They are in several files because one file of all
// took longer to compile than everything else.
#ifndef ASTER_TESTS_H
#define ASTER_TESTS_H

#include "assistant.h"
#include "assistanttext.h"
#include "gpustate.h"
#include "composer.h"
#include "conjugation.h"
#include "cpushare.h"
#include "dictionaries.h"
#include "dictionary.h"
#include "evaluation.h"
#include "discord.h"
#include "json.h"
#include "hepburn.h"
#include "history.h"
#include "holidays.h"
#include "http.h"
#include "inflection.h"
#include "extras.h"
#include "textwords.h"
#include "tokens.h"
#include "typo.h"
#include "kana.h"
#include "kanjireadings.h"
#include "keymap.h"
#include "kanalayout.h"
#include "chord.h"
#include "keyshift.h"
#include "latin.h"
#include "lattice.h"
#include "learnedwords.h"
#include "learntext.h"
#include "wordsuggest.h"
#include "worker.h"
#include "meanings.h"
#include "mixed.h"
#include "protocol.h"
#include "notation.h"
#include "ownnotation.h"
#include "backup.h"
#include "secret.h"
#include "segments.h"
#include "romajiedit.h"
#include "session.h"
#include "settingfields.h"
#include "shortcodes.h"
#include "synckey.h"
#include "releasenotes.h"
#include "testserver.h"
#include "tokens.h"
#include "wordlist.h"
#include "update.h"
#include "apps.h"
#include "computed.h"
#include "worldtime.h"
#include "reading.h"
#include "rephrase.h"
#include "respell.h"
#include "restyle.h"
#include "localbackend.h"
#include "longreading.h"
#include "misuses.h"
#include "writingstyles.h"
#include "userdictionary.h"
#include "utf8.h"
#include "zenz.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#ifdef _WIN32
#include <share.h>
#else
#include <poll.h>
#include <sys/prctl.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/utsname.h>
#include <unistd.h>
#endif
#include <filesystem>
#include <map>
#include <random>
#include <set>
#include <tuple>
#include <fstream>
#include <iostream>
#include <iterator>
#include <limits>
#include <memory>
#include <numeric>
#include <sstream>
#include <thread>

inline int failures = 0;

inline void expect(const std::string &name, const std::string &got, const std::string &want) {
    if (got != want) {
        std::cerr << "FAIL " << name << ": got '" << got << "' want '" << want << "'\n";
        ++failures;
    }
}

// What sends something over the network does so with curl (on Windows, with WinHTTP).
inline bool haveCurl() {
#ifdef _WIN32
    return true;
#else
    std::string_view path = std::getenv("PATH") ? std::getenv("PATH") : "";
    while (!path.empty()) {
        const size_t end = path.find(':');
        if (const std::string directory(path.substr(0, end));
            !directory.empty() && access((directory + "/curl").c_str(), X_OK) == 0) {
            return true;
        }
        path.remove_prefix(end == std::string_view::npos ? path.size() : end + 1);
    }
    return false;
#endif
}

inline std::string romaji(const std::string &in) {
    aster::Composer c;
    for (char ch : in) c.insert(ch);
    return aster::toU8(c.kana());
}

// Records what a Session asks of the backend and the platform.
struct FakeBackend : aster::Backend {
    std::vector<aster::ConversionRequest> submitted;
    std::vector<std::pair<std::string, std::string>> recorded;
    int cancels = 0;
    void submit(aster::ConversionRequest request) override { submitted.push_back(request); }
    void cancel() override { ++cancels; }
    void preload() override {}
    void record(const std::string &reading, const std::string &text) override {
        recorded.emplace_back(reading, text);
    }
    std::vector<std::pair<std::string, std::string>> forgotten;
    void forget(const std::string &reading, const std::string &text) override {
        forgotten.emplace_back(reading, text);
    }
    std::vector<std::pair<std::string, std::string>> added;
    void addWord(const std::string &reading, const std::string &text) override {
        added.emplace_back(reading, text);
    }
    size_t characters = 0, conversions = 0;
    void noteUsage(size_t c, size_t v) override {
        characters += c;
        conversions += v;
    }
    aster::Pace pace;
    void notePace(const aster::Pace &more) override { pace += more; }
};

struct FakeHost : aster::SessionHost {
    std::string committed;
    aster::SessionView view;
    std::vector<aster::Key> forwarded;
    bool isSensitive = false;
    std::string edited = "-"; // the word to change
    bool canEdit = true;
    std::string clip; // what is on the clipboard, and how often it was read
    int clipRead = 0;
    std::string clipboardText() override {
        ++clipRead;
        return clip;
    }
    bool translates = false;
    bool languages = false;
    bool canTranslate() override { return translates; }
    bool knowsLanguages() override { return languages; }
    bool opensSettings = false;
    int settingsOpened = 0;
    bool openSettings() override {
        settingsOpened += opensSettings;
        return opensSettings;
    }
    bool editWord(const std::string &reading, const std::string &stored) override {
        edited = reading + "=" + stored;
        return canEdit;
    }
    void commit(const std::string &text) override { committed += text; }
    void update(const aster::SessionView &v) override {
        view = v;
        telling.clear();
    }
    std::function<void(const aster::Key &)> passed; // Session::keyPassed
    bool slow = false;          // what the host presses takes a while to get there
    bool forwardsLater = false; // and is a key as any other then, as on Windows
    bool underway = false;
    bool pressing() const override { return underway; }
    void forwardKey(const aster::Key &key) override {
        forwarded.push_back(key);
        if (!forwardsLater && passed) passed(key);
        underway = slow || forwardsLater;
    }
    bool escapes = false;
    bool escapeTurnsOff() const override { return escapes; }
    bool commands = false;
    bool takesCommands() const override { return commands; }
    bool turnsOnWith = false; // 変換 turns the input method on
    bool turnsOn(const aster::Key &key) const override {
        return turnsOnWith && key.sym == aster::Key::Sym::Henkan;
    }
    std::string app;
    std::string program() const override { return app; }
    bool sensitive() const override { return isSensitive; }
    // The application tells what is in it: `committed`, the caret at its end,
    // and `selected`.
    bool tells = false;
    std::string selected;
    int deletedSelections = 0;
    bool tellsSigns = false; // ⏎ for line breaks, as RichEdit does
    size_t tellsUpTo = 1000; // characters
    bool late = false; // what is committed gets there later (an old field on Windows)
    std::string arrived;
    bool arriving() const override { return late && arrived != committed; }
    std::optional<std::string> textBeforeCaret(size_t length) override {
        if (!tells || !selected.empty()) return std::nullopt;
        length = std::min(length, tellsUpTo);
        auto text = aster::toU32(late ? arrived : committed);
        if (tellsSigns) std::replace(text.begin(), text.end(), U'\n', U'⏎');
        return aster::toU8(text.substr(text.size() - std::min(text.size(), length)));
    }
    bool replaces = true;
    bool canReplace() override { return replaces; }
    bool settlesAtOnce = true;
    std::function<void(bool)> settling;
    int unsettled = 0;
    void settle(const std::string &, std::function<void(bool)> then) override {
        if (settlesAtOnce) {
            then(true);
        } else {
            settling = std::move(then);
        }
    }
    void unsettle() override { ++unsettled; }
    bool settlesAtKeys() override { return atKeys; }
    bool atKeys = false;
    void deleteBeforeCaret(const std::string &text) override {
        committed.resize(committed.size() - text.size());
    }
    bool checks = false; // CheckBeforeSend
    bool checksBeforeSend() const override { return checks; }
    bool isTerminal = false; // each BackSpace takes a character out of `committed`
    size_t backspaces = 0;
    bool terminal() const override { return isTerminal; }
    bool refusesKeys = false;
    bool bySentence = false; // as LibreOffice: no more than of the one that the caret is in
    bool erasesWithKeys(const std::string &text) override {
        return isTerminal || (bySentence && text.find("。") != std::string::npos);
    }
    bool backspace(size_t count) override {
        if (refusesKeys) {
            return false;
        }
        auto text = aster::toU32(committed);
        text.resize(text.size() - std::min(text.size(), count));
        committed = aster::toU8(text);
        backspaces += count;
        underway = slow;
        return true;
    }
    std::string selectedText() override { return tells ? selected : ""; }
    void deleteSelection() override {
        selected.clear();
        ++deletedSelections;
    }
    std::string notified;
    std::string telling; // the same, until something else is drawn
    void notify(const std::string &text) override { notified = telling = text; }
    std::optional<std::string> appProfile;
    std::optional<std::string> profile() const override { return appProfile; }
    bool noLearning = false;
    bool learningDisabled() const override { return noLearning; }
    bool paused = false;
    bool learningPaused() const override { return paused; }
    void setLearningPaused(bool p) override { paused = p; }
    std::map<std::string, std::string> meanings;
    std::string describe(const std::string &text) override {
        auto it = meanings.find(text);
        return it == meanings.end() ? "" : it->second;
    }
    std::map<std::string, std::vector<aster::Extra>> extras;
    std::vector<aster::Extra> lookupExtras(const std::string &key) override {
        auto it = extras.find(key);
        return it == extras.end() ? std::vector<aster::Extra>{} : it->second;
    }
    bool isSymbol(const std::string &text) override {
        using K = aster::Extra::Kind;
        for (const auto &[key, list] : extras) {
            for (const auto &extra : list) {
                if (extra.text == text && (extra.kind == K::Symbol || extra.kind == K::Emoticon)) return true;
            }
        }
        return false;
    }
    std::map<std::string, std::vector<std::string>> postalCodes;
    std::vector<std::string> lookupPostalCode(const std::string &code) override {
        auto it = postalCodes.find(code);
        return it == postalCodes.end() ? std::vector<std::string>{} : it->second;
    }
    aster::Towns towns;
    std::optional<aster::Towns::Address> addressIn(const std::u32string &text) override {
        return towns.addressIn(text);
    }
    std::map<std::string, std::vector<std::pair<std::string, int>>> translations;
    std::vector<std::pair<std::string, int>> lookupTranslations(const std::string &word) override {
        auto it = translations.find(word);
        return it == translations.end() ? std::vector<std::pair<std::string, int>>{} : it->second;
    }
    std::map<std::string, std::vector<std::string>> synonyms; // (用いる, or 用いる w1)
    std::vector<aster::Synonym> lookupSynonyms(const std::string &word) override {
        return synonymsIn(synonyms, word);
    }
    static std::vector<aster::Synonym>
    synonymsIn(const std::map<std::string, std::vector<std::string>> &synonyms, const std::string &word) {
        std::vector<aster::Synonym> found;
        if (auto it = synonyms.find(word); it != synonyms.end()) {
            for (const std::string &other : it->second) {
                const size_t space = other.find(' ');
                found.push_back({other.substr(0, space),
                                 space == std::string::npos ? "" : other.substr(space + 1)});
            }
        }
        return found;
    }
    std::tm now() override { // Wednesday
        std::tm t{};
        t.tm_year = 126, t.tm_mon = 11, t.tm_mday = 16, t.tm_hour = 14, t.tm_min = 5;
        return t;
    }
    aster::Shortcodes shortcodes;
    std::vector<std::pair<std::string, std::string>> lookupShortcodes(const std::string &prefix,
                                                                      size_t limit) override {
        return shortcodes.complete(prefix, limit);
    }
    aster::WordList words;
    std::vector<std::string> completeEnglish(const std::string &prefix, size_t limit) override {
        return words.complete(prefix, limit);
    }
    std::optional<size_t> englishRank(const std::string &word) override { return words.rank(word); }
    std::string after; // the text right of the caret
    std::string textAfterCaret() override { return after; }
    aster::BlockList blocked;
    aster::BlockList *blockList() override {
        blocked.refresh();
        return &blocked;
    }
    aster::Forms written;
    aster::Forms *forms() override {
        written.refresh();
        return &written;
    }
    std::string shortcodeOf(const std::string &emoji, const std::string &prefix) override {
        return shortcodes.codeOf(emoji, prefix);
    }
    aster::Slips slips;
    std::optional<aster::Slips::Found> findSlip(const std::u32string &reading) override {
        return slips.find(reading);
    }
    aster::EmojiUse emojiUsed;
    aster::EmojiUse *emojiUse() override {
        emojiUsed.refresh();
        return &emojiUsed;
    }
    aster::RecentCommits recent;
    bool keepsRecent = true;
    aster::RecentCommits *recentCommits() override { return keepsRecent ? &recent : nullptr; }
};

// While it lives, nobody can read the file: another program has it, say.
class Unreadable {
public:
    explicit Unreadable(const std::filesystem::path &path) : path_(path) {
#ifdef _WIN32
        file_ = _wfsopen(path.c_str(), L"rb", _SH_DENYRW);
#else
        std::filesystem::permissions(path, std::filesystem::perms::none);
        root_ = geteuid() == 0 && seteuid(65534) == 0; // (root reads it all the same)
#endif
    }
    ~Unreadable() {
#ifdef _WIN32
        if (file_) {
            std::fclose(file_);
        }
#else
        // (Nothing could look into this process any more, as the leak sanitizer does.)
        if (root_ && (seteuid(0) != 0 || prctl(PR_SET_DUMPABLE, 1, 0, 0, 0) != 0)) {
            std::cerr << "FAIL unreadable-root\n";
            ++failures;
        }
        std::error_code ec;
        std::filesystem::permissions(
            path_, std::filesystem::perms::owner_read | std::filesystem::perms::owner_write, ec);
#endif
    }
    Unreadable(const Unreadable &) = delete;
    Unreadable &operator=(const Unreadable &) = delete;

private:
    std::filesystem::path path_;
#ifdef _WIN32
    FILE *file_ = nullptr;
#else
    bool root_ = false;
#endif
};

inline void typeKeys(aster::Session &session, const std::string &text) {
    for (char ch : text) {
        session.processKey(aster::Key::character(ch));
    }
}

inline aster::ConversionResult resultFor(const aster::ConversionRequest &request,
                                         std::vector<std::string> candidates,
                                         std::vector<std::string> learned = {}) {
    aster::ConversionResult result;
    result.id = request.id;
    result.kind = request.kind;
    result.kana = request.kana;
    result.length = request.length;
    result.modelAvailable = true;
    result.candidates = std::move(candidates);
    result.learned = std::move(learned);
    return result;
}

// Answers what is asked before a conversion (whether there is English in it): that there is none.
inline void answerNoEnglish(aster::Session &session, FakeBackend &backend) {
    while (!backend.submitted.empty() &&
           backend.submitted.back().kind == aster::RequestKind::English) {
        const size_t asked = backend.submitted.size();
        auto none = resultFor(backend.submitted.back(), {});
        session.onResult(none);
        if (backend.submitted.size() == asked) {
            return;
        }
    }
}

inline std::string candidateTexts(const aster::SessionView &view) {
    std::string out;
    for (const auto &c : view.candidates) out += c.text + ",";
    return out;
}

// The tests, in the files named.
// testinput.cpp
void typedAheadTests();
void autoCommitTests();
void noticeTests();
void escapeTests();
void directTests();
void symbolTests();
void bracketTests();
void alnumTests();
void kanjiPartsTests();
void translationTests();
void romajiCandidateTests();
void furiganaTests();
void userSpaceTests();
void chordTests();
void liveConversionTests();
void thumbShiftTests();
void appSettingTests();
void repeatTests();
void emojiTests();
void romajiEditorTests();
void romajiTableTests();
void kanaInputTests();
// testsession.cpp
void afterCommitTests();
void suggestWordTests();
void sentencePhraseTests();
void sessionTests();
void sessionStateTests();
void addWordTests();
void formsTests();
void emojiUseTests();
void slipTests();
void formerTests();
void undoTests();
void shownOnTheWayTests();
void trialTests();
void punctuationTests();
void rightContextTests();
void punctuationCandidateTests();
void paceTests();
void statsTests();
void settingTests();
void blockTests();
void reconversionTests();
void recentTests();
// testselection.cpp
void selectionTests();
void settlingTests();
void rephraseTests();
void conjugationTests();
void rephraseVerbTests();
void assistantTests();
void assistTests();
void proofreadTests();
void kanaModeTests();
void fileTests();
void documentTests();
void contactTests();
void presetTests();
void importTests();
void restyleTests();
void respellTests();
void notationDataTests();
// testdata.cpp
void usageTests();
void discordTests();
void userDictionaryTests();
void backupTests();
void autoBackupTests();
void secretTests();
void encryptedSyncTests();
void encryptedBackupTests();
void longHistoryTests();
void unreadableTests();
void historyChangesTests();
void syncTests();
void phraseTests();
void historyContextTests();
void learningTests();
void textWordTests();
void learnedWordTests();
// testupdate.cpp
void updateTests();
void releaseNotesTests();
void downloadTests();
// testconvert.cpp
void deletedLetterTests();
void evaluationTests();
void gpuStateTests();
void modelTests();
void languageModelTests();
void meantTests();
void segmentTests();
void inflectionTests();
void alphaTests();
void typoTests();
void nameTests();
void computedTests();
void momentTests();
void misspelledTests();
void townTests();
void ownNotationTests();
void writingStyleTests();
void retypingTests();
void candidateChangesTests();
void operationsTests();
void pasteTests();
void honorificTests();
void translatorTests(const std::string &self); // (the path of this program, which plays another)
int fakeTranslator();
void kanaLayoutTests();
void englishTests();
void mixedTests();
void englishRunTests();
void tokenTests();
void cpuShareTests();
void modelNameTests();
void protocolTests();

#endif // ASTER_TESTS_H
