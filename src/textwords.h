#pragma once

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
    static std::string endLine(size_t clauses);

    // Takes what was written next, which may end within a line.
    void read(std::string_view bytes);

    int progress = 0;
    std::vector<TextWord> words;
    std::vector<std::string> unreadable; // files: not there, or no text in UTF-8 or UTF-16
    std::optional<size_t> clauses;       // of all of the texts (set at the end)

private:
    std::string rest_; // the beginning of a line
};

} // namespace aster
