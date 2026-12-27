#pragma once

#include <cstdint>
#include <filesystem>
#include <list>
#include <string>
#include <string_view>
#include <unordered_set>
#include <utility>
#include <vector>

namespace aster {

// Remembers which text the user chose for a reading, most recent first, and
// after what (the last characters left of it).
class UserHistory {
public:
    struct Entry {
        std::string reading;
        std::string text;
        int64_t time = 0; // last chosen, seconds since 1970 (0: not known)
        int count = 1;
        std::vector<std::string> contexts; // most recent first

        bool operator==(const Entry &) const = default;
    };
    // A text learned for a reading. `fits`: it is what the user wants here;
    // otherwise it was chosen after other text, and the model knows better.
    struct Found {
        std::string text;
        bool fits = true;
    };

    // The entries that may not be wanted any more, for the settings windows.
    enum class Unused {
        Any,         // all of them
        Year,        // not chosen for a year (or it is not known when)
        OnceQuarter, // chosen only once, and that three months ago or more
    };
    static const std::vector<std::pair<Unused, const char *>> &unusedKinds(); // with their names
    static bool isUnused(const Entry &entry, Unused kind, int64_t now);
    // The day it was last chosen: 2026/12/27 (empty: not known).
    static std::string lastChosen(const Entry &entry);

    // How many entries are kept. What goes first is what will hardly be chosen
    // again: a whole sentence chosen once, long before a word or a name, and
    // that before what was chosen often. The latest ones stay in any case.
    static constexpr size_t kCapacity = 20000;
    explicit UserHistory(size_t capacity = kCapacity) : capacity_(capacity) {}

    // Records that `text` was committed for `reading`.
    void record(const std::string &reading, const std::string &text,
                const std::string &leftContext = {}, int64_t time = 0);
    // Forgets `text` for the readings starting with `reading`. False if it was
    // not learned.
    bool forget(const std::string &reading, const std::string &text);
    // The reading `text` was last chosen for (empty: none). A prediction is
    // learned for the kana typed so far (きょ → 今日): those are passed over
    // when `whole`, the reading found by other means, or another one goes on.
    std::string readingOf(const std::string &text, const std::string &whole = {}) const;
    // Texts chosen for exactly this reading, most recent first.
    std::vector<std::string> lookup(const std::string &reading) const;
    // The same for use after `leftContext`: those that fit first.
    std::vector<Found> find(const std::string &reading, const std::string &leftContext) const;
    // Texts whose reading starts with `prefix`: those chosen after the same
    // text first, then most recent first.
    std::vector<std::string> predict(const std::string &prefix, size_t limit,
                                     const std::string &leftContext = {}) const;
    // What was chosen after the same text as `leftContext` (more than its last
    // few characters), best match first.
    std::vector<Entry> next(const std::string &leftContext, size_t limit) const;
    // What is kept of the text left of a choice: the end of its sentence.
    static std::string contextOf(const std::string &leftContext);
    // Puts the learned texts for `reading` first, keeping the rest in order.
    void rerank(const std::string &reading, std::vector<std::string> &candidates) const;

    void clear() {
        entries_.clear();
        ++revision_;
        unread_ = false; // (nor is what a file has wanted any more)
    }
    size_t size() const { return entries_.size(); }
    const std::list<Entry> &entries() const { return entries_; }
    // Another number whenever the entries may have changed.
    uint64_t revision() const { return revision_; }
    // Replaces everything (most recent first). False: it was the same.
    bool assign(std::vector<Entry> entries);
    // Forgets only this reading of `text` (forget() takes longer ones too).
    bool erase(const std::string &reading, const std::string &text);
    // Forgets these (of entries()).
    void erase(const std::unordered_set<const Entry *> &those);
    // Adds entries from elsewhere; of one that is there the newer time and the
    // higher count stay. False: nothing changed.
    bool merge(const std::vector<Entry> &entries);

    // TSV: reading, text, time, count and the contexts of an entry a line,
    // most recent first (only reading and text before 0.12.0). After a line
    // "# later" come those chosen since then, the latest one last: each stands
    // for what was there of it before.
    bool load(const std::string &path);
    // If load() could not read the file (another program had it, or there was none): takes
    // what it has now, with what was chosen since then. False: it still cannot be read.
    bool catchUp(const std::string &path);
    // False: it cannot be written, or what is there cannot be read and would be lost.
    bool save(const std::string &path);
    // After record(): the same, but only adds that entry to the file, unless
    // much was added already. If another program wrote the file since it was
    // loaded or saved here (a second input method), what it has is taken, too.
    bool saveLatest(const std::string &path);
    // The same as text (all in the first part).
    std::string text() const;
    static std::vector<Entry> parse(std::string_view text);

    // What was learned, in figures: for the settings window and aster-cli.
    struct Stats {
        size_t entries = 0;  // texts learned
        size_t choices = 0;  // times they were chosen
        size_t lastWeek = 0; // of them, chosen in the seven days before `now`
        std::vector<Entry> top; // chosen most often (then most recently)
    };
    Stats stats(size_t top, int64_t now) const;

private:
    size_t capacity_;
    std::list<Entry> entries_;
    uint64_t revision_ = 0;
    // The file as it was left here (0 bytes: not known), and how many entries
    // were added to it.
    uintmax_t fileSize_ = 0;
    size_t added_ = 0;
    bool unread_ = false; // there may be a file with entries that are not known here
};

// Changes to the history by another program (aster-cli, the settings window).
// The input method has the history in memory and writes it whole, so they do
// not write that file but leave the changes next to it, in files of their own
// ("history-changes-*.tsv"), for the input method to take.
struct HistoryChanges {
    struct Forgotten {
        std::string reading;
        std::string text;
        int64_t time = 0; // when: what was learned after that stays
    };
    std::vector<Forgotten> forgotten;
    std::vector<UserHistory::Entry> learned;

    // Writes them for the history at `historyPath`. False: cannot be written.
    bool leave(const std::string &historyPath) const;
    // What was left for it, and by which files. Nothing is removed.
    static HistoryChanges find(const std::string &historyPath,
                               std::vector<std::filesystem::path> *files = nullptr);
    // The entries of `history` that are to be forgotten, and when that was.
    std::vector<std::pair<const UserHistory::Entry *, int64_t>>
    forgets(const UserHistory &history) const;
    // Makes them in `history` alone (for showing it).
    void apply(UserHistory &history) const;
};

} // namespace aster
