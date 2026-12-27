#pragma once

// The notes of a release, as they are written for GitHub, taken apart to be shown in a
// window: as much of Markdown as they use. (Qt reads Markdown itself: this is for Windows.)

#include <string>
#include <string_view>
#include <vector>

namespace aster {

// A piece of a line that looks the same all over.
struct NoteRun {
    std::string text;
    bool bold = false;
    bool code = false;
    // That it leads to: https://…, as it is given to a browser (日本語 as %E6%97%A5…). Empty:
    // it is no link.
    std::string url{};
    bool operator==(const NoteRun &) const = default;
};

struct NoteLine {
    enum class Kind { Text, Heading, Item, Row, Code };
    Kind kind = Kind::Text;
    int depth = 0; // of an item: how many it is within; of a heading: 1 is the largest
    std::vector<NoteRun> runs{}; // (of the row of a table: with " ｜ " between its cells)
};

std::vector<NoteLine> readNotes(std::string_view markdown);

} // namespace aster
