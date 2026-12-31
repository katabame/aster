#pragma once

#include "sharedfile.h"

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace aster {

// The emoji that the user puts into texts (emoji-used.tsv, next to forms.tsv): how often each,
// the last one first. Nothing of the texts. Every application reads the file.
class EmojiUse {
public:
    void setPath(std::string path);
    const std::string &path() const { return file_.path(); }

    // Reads the file again if it changed since. False: it cannot be read.
    bool refresh();
    // Reads `text` as the file's contents.
    void assign(std::string_view text);

    // The last one first,
    std::vector<std::string> latest() const;
    // or that used most often (of those used as often, the last one).
    std::vector<std::string> favorites() const;
    // One was put in. (It is known here also if the file cannot be written.)
    void note(const std::string &emoji);
    // One is not to come before the others any more.
    void forget(const std::string &emoji);

private:
    struct Used {
        std::string emoji;
        unsigned times = 0;
    };
    void save();

    SharedFile file_;
    std::vector<Used> used_; // the last one first
};

} // namespace aster
