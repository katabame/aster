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
// きょうはgithubにpushする.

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

private:
    std::unordered_map<std::string, std::string> names_;
};

struct MixedData {
    const Dictionary *dictionary = nullptr;
    const Connection *connection = nullptr;
    const LatticeConverter *lattice = nullptr;
    const UserDictionary *user = nullptr; // may be null
    const WordList *words = nullptr;
    const EnglishNames *names = nullptr;  // may be null
};

struct MixedReading {
    struct Word {
        std::string typed;
        std::string written; // the same, or as it is usually written
    };
    std::u32string reading; // kana, with the words as they were typed
    std::vector<Word> words;
    int cost = 0;           // as the lattice's
    std::optional<int> slip; // that of the likeliest reading with one slip instead
};

// Whether there may be English words in what `typed` makes: letters are left,
// or kana that Japanese does not have next to each other (へっぉ).
bool mayHaveEnglish(std::u32string_view reading);

// The best reading of the keys with English words in it, whatever the
// difference to a slip (for tuning). nullopt: there is none, or the reading
// without any is better.
std::optional<MixedReading> bestMixed(std::string_view typed, const MixedData &data,
                                      const std::function<bool()> &cancelled = {});

// The reading with English words in it, if that is what was meant and not a
// slip of the fingers.
std::optional<MixedReading> findEnglish(std::string_view typed, const MixedData &data,
                                        const std::function<bool()> &cancelled = {});

} // namespace aster
