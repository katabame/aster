#pragma once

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
};

struct MixedReading {
    struct Word {
        std::string typed;
        std::string written; // the same, or as it is usually written
    };
    std::u32string reading; // kana, with the words as they were typed
    std::vector<Word> words; // and the tokens
    size_t length = 0;      // the keys it is for
    int cost = 0;           // as the lattice's
    std::optional<int> slip; // that of the likeliest reading with one slip instead
};

// Whether there may be English words in what `typed` makes: letters are left,
// or kana that Japanese does not have next to each other (へっぉ).
bool mayHaveEnglish(std::u32string_view reading);

// The best reading of the keys with English words or tokens in it, whatever the
// difference to a slip (for tuning). nullopt: there is none, or the reading
// without any is better. Letters that belong to neither stay as they are.
//
// `complete` is given while the keys are being typed (live conversion): so many
// make whole kana, and those after them the beginning of one. The reading is
// for all the keys if it ends in such a word, which may be the beginning of one
// too (githu, main.cp), and for the first `complete` if not.
std::optional<MixedReading> bestMixed(std::string_view typed, const MixedData &data,
                                      const std::function<bool()> &cancelled = {},
                                      std::optional<size_t> complete = std::nullopt);

// The reading with such words in it, if that is what was meant and not a slip of
// the fingers.
std::optional<MixedReading> findEnglish(std::string_view typed, const MixedData &data,
                                        const std::function<bool()> &cancelled = {},
                                        std::optional<size_t> complete = std::nullopt);

} // namespace aster
