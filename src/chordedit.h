#pragma once

#include "chord.h"

#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace aster {

// The user's table of chords (kOwnChordTable) while it is changed in a settings window. What
// else is in the file, such as comments, stays where it is.
class ChordEditor {
public:
    enum class State { Same, Changed, Added }; // than in the table that comes with Aster
    struct Row {
        size_t line = 0; // which one it is, for `set` and `remove`
        std::string keys;
        std::string kana; // or a key ({Space})
        State state = State::Same;
        ChordProblem problem = ChordProblem::None;
    };

    // `standard`: the text of the table that comes with Aster, `text`: of the one to change.
    ChordEditor(std::string_view standard, std::string_view text);

    std::vector<Row> rows() const; // as they are in the file
    // Puts a chord in the place of the one in `line` (nullopt: a new one, at the end). Taken:
    // there is another one with these keys, in some order.
    ChordProblem set(std::optional<size_t> line, const std::string &keys, const std::string &kana);
    void remove(size_t line);

    std::string text() const;
    // What the keys type when they are pressed together ("": nothing).
    std::string typed(std::string_view keys) const;

private:
    struct Line {
        std::string text; // without the line break
        std::string keys; // ("": it has no chord)
        std::string kana;
    };
    static std::vector<Line> linesOf(std::string_view text);

    std::vector<Line> standard_, lines_;
    bool carriageReturns_ = false;
};

// A chord for something that the user types often.
struct ChordSuggestion {
    std::string keys;
    std::string kana;
    size_t saves = 0; // so many chords less to press, as often as it was typed
};
// Those worth the most, up to `count`, for readings and how often each was chosen. Their keys are
// free in the table, and letters of the words where those are.
std::vector<ChordSuggestion> suggestChords(const std::vector<std::pair<std::string, size_t>> &readings,
                                           const ChordEditor &table, size_t count = 30);

// What to tell when a chord was not taken.
std::string chordMessage(ChordProblem problem, const std::string &keys);

} // namespace aster
