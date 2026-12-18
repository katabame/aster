#pragma once

#include <string>
#include <vector>

namespace aster {

struct UserWord;

// The parts of speech that inflect, by Mozc's names for them (what Mozc and
// Google Japanese Input export), with an example each for the settings window.
struct InflectingPos {
    const char *name;
    const char *example;
};
const std::vector<InflectingPos> &inflectingPos();

// The forms of a verb or an adjective the user registered in its dictionary
// form (ググる, 動詞ラ行五段: ググら, ググり, ググっ, ...): what auxiliary verbs
// and particles follow. `pos` of each is the part of speech as Mozc's id.def
// names it. Empty when the word does not inflect, or is not in its dictionary
// form.
std::vector<UserWord> inflect(const UserWord &word);

} // namespace aster
