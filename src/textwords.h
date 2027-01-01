#pragma once

#include "documents.h"

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace aster {

// A word of the user's texts that is converted to something else.
struct TextWord {
    std::string reading;
    std::string text;
    std::string instead; // what comes out in its place now
    std::string example; // a clause it is in, as it was written
    size_t count = 0;    // how often it is in the texts
    size_t mended = 0;   // of the places tried, those that come out right once it is learned
    bool operator==(const TextWord &) const = default;
};

// What the program that looks for such words (learntext.h) tells the settings
// window, which has no model: a line for each thing, with tabs between fields.
class TextWordsReport {
public:
    static std::string progressLine(int done); // of 1000
    static std::string wordLine(const TextWord &word);
    static std::string unreadableLine(std::string file);
    static std::string fileLine(const SeenDocument &document); // one that was read
    static std::string leftLine(size_t count);
    static std::string endLine(size_t clauses);

    // Takes what was written next, which may end within a line.
    void read(std::string_view bytes);
    // What is told of the files at the end (empty: nothing), and that they need not be looked at
    // again. (`folder`: that was chosen, if one was.)
    std::string told() const;
    bool nothingNew() const { // (a folder had none, or those that were looked at)
        return files.empty() && unreadable.empty() && words.empty() && clauses == size_t{0};
    }
    void remember(const std::string &seen, const std::string &folder) const;

    int progress = 0;
    std::vector<TextWord> words;
    std::vector<std::string> unreadable; // files: not there, or none that can be read
    std::vector<SeenDocument> files;     // that were
    size_t left = 0;                     // those of a folder that are for another time
    std::optional<size_t> clauses;       // of all of the texts (set at the end)

private:
    std::string rest_; // the beginning of a line
};

} // namespace aster
