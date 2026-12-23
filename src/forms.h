#pragma once

#include "computed.h"
#include "sharedfile.h"

#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace aster {

// How the user writes dates, times and numbers (forms.tsv, next to blocked.tsv): for each
// kind, the forms that were chosen from the candidates, the last one first. Nothing of the
// dates and the numbers themselves. Every application reads the file.
class Forms {
public:
    void setPath(std::string path);
    const std::string &path() const { return file_.path(); }

    // Reads the file again if it changed since. False: it cannot be read.
    bool refresh();
    // Reads `text` as the file's contents.
    void assign(std::string_view text);

    // Puts the forms that were chosen before the others of their kind.
    void sort(std::vector<Computed> &list) const;
    bool wasChosen(std::string_view kind, std::string_view form) const;
    // One was chosen. (It is known here also if the file cannot be written.)
    void note(std::string_view kind, std::string_view form);

private:
    SharedFile file_;
    std::map<std::string, std::vector<std::string>, std::less<>> chosen_;
};

} // namespace aster
