#pragma once

#include "typedkeys.h"

#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace aster {

class Connection;
class Dictionary;
class LatticeConverter;
class UserDictionary;
class WordList;

// English words typed among romaji, with kana on: kyouhagithubnipushsuru for
// きょうはgithubにpushする. And tokens (tokens.h): main.cppwohiraku for
// main.cppをひらく.

// Words the list of English words (english.txt) does not have or that are not
// written in small letters, a line each: as it is typed, and as it is written
// (vscode<TAB>VS Code).
class EnglishNames {
public:
    bool load(const std::string &path);
    void assign(std::string_view text);
    bool empty() const { return names_.empty(); }
    // How it is written; nullptr: it is not there.
    const std::string *find(const std::string &typed) const;
    // The one that a word with a mistake in it was meant to be (gihtub: github), as it is typed.
    std::optional<std::string> meant(const std::string &typed) const;
    // Whether one of them is longer than this and begins with it.
    bool continues(std::string_view typed) const;

private:
    std::unordered_map<std::string, std::string> names_;
};

struct MixedData {
    const Dictionary *dictionary = nullptr;
    const Connection *connection = nullptr;
    const LatticeConverter *lattice = nullptr;
    const UserDictionary *user = nullptr; // may be null
    const WordList *words = nullptr;      // may be null, if only tokens are looked for
    const EnglishNames *names = nullptr;  // may be null
    bool english = true; // look for English words
    bool tokens = false; // and for tokens; numbers keep their symbols (3.14)
    std::shared_ptr<const RomajiTable> table = {}; // (that of the keys: bestMixed sets it)
    bool hidden = true; // English words also where their kana are natural (menu: めぬ)
};

struct MixedReading {
    struct Word {
        std::string typed;
        std::string written; // the same, or as it is usually written (or should be: adress, address)
    };
    std::u32string reading; // kana, with the words as they were typed
    std::vector<Word> words; // and the tokens
    size_t length = 0;      // the keys it is for (of the romaji)
    int cost = 0;           // as the lattice's
    std::optional<int> slip; // that of the likeliest reading with one slip instead
};

// Whether there may be English words in what `typed` makes: letters are left,
// or kana that Japanese does not have next to each other (へっぉ).
bool mayHaveEnglish(std::u32string_view reading);

// Whether there may be one all the same, which makes kana that Japanese does have (menu: めぬ).
// `rank`: that of a word in the list of English words. `typing`: it is asked with each key, for
// words that something was typed after.
bool mayHideWord(std::string_view keys, bool typing,
                 const std::function<std::optional<size_t>(const std::string &)> &rank);

// Whether that is one of the words of two letters, which are in no list (is).
bool isShortEnglish(std::string_view word);

// The best reading of the keys with English words or tokens in it, whatever the
// difference to a slip (for tuning). nullopt: there is none, or the reading
// without any is better. Letters that belong to neither stay as they are. Those
// words are looked for among the keys as they were pressed, if they were typed
// in chords.
//
// While the keys are being typed (typed.complete), the reading is for all of
// them if it ends in such a word, which may be the beginning of one too (githu,
// main.cp), and for those that make whole kana if not.
std::optional<MixedReading> bestMixed(const TypedKeys &typed, const MixedData &data,
                                      const std::function<bool()> &cancelled = {});

// The reading with such words in it, if that is what was meant and not a slip of
// the fingers.
std::optional<MixedReading> findEnglish(const TypedKeys &typed, const MixedData &data,
                                        const std::function<bool()> &cancelled = {});

// The English word that the keys were meant to be, if they have a mistake in them and make kana
// that are no Japanese (seperate, せぺらて: separate).
std::optional<std::string> misspelledWord(const TypedKeys &typed, const MixedData &data);

// Whether a word that was found was typed with a mistake (adress and address, not github and
// GitHub, or nodejs and Node.js).
bool isMisspelled(std::string_view typed, std::string_view written);

// The word before the period at the end of the keys, if it may as well be the name of a
// file or a site that goes on (main. of main.cpp) as the end of a sentence.
std::optional<std::string> nameBeforePeriod(TypedKeys typed, const MixedData &data,
                                            const std::function<bool()> &cancelled = {});

} // namespace aster
