#pragma once

#include <cstddef>
#include <iosfwd>
#include <string>
#include <string_view>
#include <vector>

namespace aster {

// One conversion whose outcome is known, from the files scripts/build-eval.py
// writes: kind<TAB>left context<TAB>reading<TAB>answer[<TAB>answer...]. Kinds:
//   expect     the first candidate is one of the answers
//   expect:N   one of the first N candidates is
//   match      the first candidate matches one of the answers (regular expressions)
//   not-match  the first candidate matches none of them
struct EvalItem {
    enum class Kind { Expect, Match, NotMatch };
    Kind kind = Kind::Expect;
    size_t within = 1; // N of expect:N
    std::string leftContext;
    std::string rightContext; // after U+EE07 in the context column
    std::string reading;
    std::vector<std::string> answers;
};

// Reads such a file (# starts a comment). False, with the number of the first
// bad line in `badLine`, if a line cannot be read.
bool readEvalItems(std::istream &in, std::vector<EvalItem> &items, size_t *badLine = nullptr);

// Full-width digits and letters as half-width ones: ３００ for 300 is a matter
// of style, not a wrong conversion.
std::string foldWidth(std::string_view text);

struct EvalOutcome {
    bool correct = false;       // as the item's kind says
    bool correctFolded = false; // the same with foldWidth
    bool found = false;         // (expect) an answer is among the candidates, width folded
    size_t errors = 0;          // (expect) characters to change, insert or delete in the
                                // first candidate for the nearest answer, width folded
    size_t length = 0;          // characters of that answer
};

EvalOutcome evaluate(const EvalItem &item, const std::vector<std::string> &candidates);

} // namespace aster
