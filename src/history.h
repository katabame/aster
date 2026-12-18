#pragma once

#include <cstdint>
#include <list>
#include <string>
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

    explicit UserHistory(size_t capacity = 2000) : capacity_(capacity) {}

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
    // What is kept of the text left of a choice: the end of its sentence.
    static std::string contextOf(const std::string &leftContext);
    // Puts the learned texts for `reading` first, keeping the rest in order.
    void rerank(const std::string &reading, std::vector<std::string> &candidates) const;

    void clear() { entries_.clear(); }
    size_t size() const { return entries_.size(); }
    const std::list<Entry> &entries() const { return entries_; }
    // Replaces everything (most recent first). False: it was the same.
    bool assign(std::vector<Entry> entries);

    // TSV: reading, text, time, count and the contexts of an entry a line,
    // most recent first (only reading and text before 0.12.0).
    bool load(const std::string &path);
    bool save(const std::string &path) const;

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
};

} // namespace aster
