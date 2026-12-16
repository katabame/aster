#pragma once

#include <list>
#include <string>
#include <utility>
#include <vector>

namespace aster {

// Remembers which text the user chose for a reading, most recent first.
class UserHistory {
public:
    explicit UserHistory(size_t capacity = 2000) : capacity_(capacity) {}

    // Records that `text` was committed for `reading`.
    void record(const std::string &reading, const std::string &text);
    // Forgets `text` for the readings starting with `reading`. False if it was
    // not learned.
    bool forget(const std::string &reading, const std::string &text);
    // The reading `text` was last chosen for (empty: none). A prediction is
    // learned for the kana typed so far (きょ → 今日): those are passed over
    // when `whole`, the reading found by other means, or another one goes on.
    std::string readingOf(const std::string &text, const std::string &whole = {}) const;
    // Texts chosen for exactly this reading, most recent first.
    std::vector<std::string> lookup(const std::string &reading) const;
    // Texts whose reading starts with `prefix`, most recent first.
    std::vector<std::string> predict(const std::string &prefix, size_t limit) const;
    // Puts the learned texts for `reading` first, keeping the rest in order.
    void rerank(const std::string &reading, std::vector<std::string> &candidates) const;

    void clear() { entries_.clear(); }
    size_t size() const { return entries_.size(); }

    // TSV: reading<TAB>text per line, most recent first.
    bool load(const std::string &path);
    bool save(const std::string &path) const;

private:
    struct Entry {
        std::string reading;
        std::string text;
    };
    size_t capacity_;
    std::list<Entry> entries_;
};

} // namespace aster
