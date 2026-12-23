#pragma once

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

private:
    mutable std::mutex mutex_; // (in Windows, an application may type in several threads)
    std::vector<std::string> texts_;
};

} // namespace aster
