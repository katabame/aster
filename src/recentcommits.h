#pragma once

#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

namespace aster {

// What was committed lately, to be put into a text again (KeyAction::RecentCommits):
// the last one first. In memory only: it is in no file, and is sent nowhere.
class RecentCommits {
public:
    static constexpr size_t kMost = 20;

    // One was committed (a text that is there already moves to the front). Left out: a
    // single kana, letter or mark, and what is very long.
    void add(const std::string &text);
    // It was taken back, or is not wanted there.
    void remove(const std::string &text);
    void clear();
    std::vector<std::string> texts() const;

    // A text that is committed piece by piece, to be put in again as a whole if it gets lost.
    // `passage`: the one that this goes on (0: none). Returns which it is now: another one when
    // that is very long.
    static constexpr size_t kPassages = 10;
    uint64_t write(uint64_t passage, const std::string &text);
    // The end of it was taken back (false: it does not end so), or the last character.
    bool takeBack(uint64_t passage, const std::string &text);
    void takeBackOne(uint64_t passage);
    // Those of more than one commit that are not short, the last one first.
    std::vector<std::string> passages() const;

private:
    struct Passage {
        uint64_t id = 0;
        std::string text;
        size_t commits = 0;
    };
    Passage *passageOf(uint64_t id);

    mutable std::mutex mutex_; // (in Windows, an application may type in several threads)
    std::vector<std::string> texts_;
    std::vector<Passage> passages_;
    uint64_t last_ = 0; // the number of the newest
};

} // namespace aster
