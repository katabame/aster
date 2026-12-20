#pragma once

#include "romaji.h"

#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace aster {

// The user's own table, next to the user's other files. It is what RomajiTable
// in the settings names once a table was changed in a settings window.
inline constexpr const char *kOwnRomajiTable = "romaji.tsv";

// A romaji table while it is changed in a settings window.
class RomajiEditor {
public:
    // What the table was made from, and goes back to.
    enum class Base { Standard, Azik, None };
    enum class State { Same, Changed, Added, Removed };
    struct Row {
        RomajiRule rule; // (Removed: as the base has it)
        State state = State::Same;
    };
    enum class Result {
        Ok,
        Problem, // see romajiProblem
        Taken,   // there is a rule for these keys
        Vowel,   // a, i, u, e and o have to stay: a table without one of them
                 // is taken for additions to the standard one
    };

    // `azik`: the text of that table, if there is one.
    explicit RomajiEditor(std::string_view azik = {});

    // The table as it comes. False: there is none.
    bool start(Base base);
    // The text of a file, in place of everything. False: it is no table, and
    // nothing changed. `skipped`: the lines that cannot be used.
    bool open(std::string_view text, int *skipped = nullptr);

    Base base() const { return base_; }
    // By their keys, with the removed ones.
    std::vector<Row> rows() const;
    // Puts a rule in the place of the one for `old` ("": a new one).
    Result set(const std::string &old, const RomajiRule &rule);
    Result remove(const std::string &keys);
    // The rule for these keys as the base has it (or none).
    void restore(const std::string &keys);
    // Whether it differs from the base.
    bool changed() const;

    // For the file of the settings: where it can be, only what was changed, so
    // that it goes on from the standard table.
    std::string text() const;
    // For other input methods: every rule.
    std::string allText() const;
    // What is made of the keys.
    std::string typed(std::string_view keys) const;

private:
    using Rules = std::map<std::string, RomajiRule>;
    const Rules &original() const;
    static Rules rulesOf(const RomajiTable &table);

    Rules standard_, azik_;
    const Rules none_;
    Rules rules_;
    Base base_ = Base::Standard;
};

// What to tell when a rule was not taken.
std::string romajiMessage(RomajiEditor::Result result, const RomajiRule &rule);

} // namespace aster
