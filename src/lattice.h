#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace aster {

class Dictionary;
class UserDictionary;

// Mozc's costs of a word of one part of speech following another
// (mozc-connection.txt: the matrix size, then one cost a line, row by row of
// the left word's right id), and the parts of speech themselves
// (mozc-pos.txt: "<id> <name>" lines).
class Connection {
public:
    Connection() = default;
    Connection(const Connection &) = delete;
    Connection &operator=(const Connection &) = delete;

    // `cachePath`: optional, a file to keep the costs in as numbers, 14 MB, which every process maps
    // instead of reading the text and holding them in memory of its own. It is made here, and anew
    // whenever the text is another one.
    bool load(const std::string &connectionPath, const std::string &posPath,
              const std::string &cachePath = {});
    // Loads from memory (for tests).
    bool assign(std::string_view connection, std::string_view pos);
    bool loaded() const { return size_ > 0; }

    // Cost of a word with left id `lid` after one with right id `rid`.
    int cost(int rid, int lid) const;
    // Whether the costs are those of the file they are kept in (for tests).
    bool mapped() const { return mapped_ != nullptr; }
    // Id of a part of speech by its name (e.g. "名詞,一般,*,*,*,*,*"), or -1.
    int posId(std::string_view name) const;
    // And back (empty: none).
    const std::string &posName(int id) const;

private:
    bool assignCosts(std::string_view connection);
    void assignPos(std::string_view pos);
    bool mapCosts(const std::string &path, std::string_view stamp);

    int size_ = 0;
    const int16_t *costs_ = nullptr; // of one of these:
    std::vector<int16_t> own_;
    std::shared_ptr<const Dictionary> mapped_;
    std::unordered_map<std::string, int> pos_;
    std::vector<std::string> names_; // by id
};

// A word in a conversion: its text, the kana [begin, end) of the reading it
// stands for, and its part of speech.
struct LatticeWord {
    std::string text;
    size_t begin = 0;
    size_t end = 0;
    int lid = 0;
    int rid = 0;
    int cost = 0;
    bool user = false; // from the user's dictionary
};

struct LatticePath {
    std::vector<LatticeWord> words;
    int cost = 0;
    std::string text() const;
    bool hasUserWord() const;
};

// Conversion the way Mozc does it: every way of covering the reading with
// dictionary words forms a lattice, and the paths with the lowest word and
// connection costs win. Needs a dictionary with parts of speech (the fourth
// and fifth columns of dictionary.tsv).
class LatticeConverter {
public:
    LatticeConverter(const Dictionary &dictionary, const Connection &connection);

    // Whether the dictionary has parts of speech (an older dictionary.tsv
    // does not).
    bool available() const { return available_; }

    // Up to `maxPaths` conversions of `reading` with different texts, best
    // first. With a `boundary` (0 < boundary < reading size) no word spans
    // it, so that each path splits there into two segments. Words of `user`
    // join those of the dictionary, at a low cost.
    std::vector<LatticePath> convert(std::u32string_view reading, size_t maxPaths,
                                     size_t boundary = 0,
                                     const UserDictionary *user = nullptr) const;

    // How much more than the best conversion of `reading` the best one costs that
    // has a word more in it (less than 0: it is better), for each of `words`:
    // their places, parts of speech and costs.
    std::vector<int> behindWith(std::u32string_view reading, const std::vector<LatticeWord> &words,
                                const UserDictionary *user = nullptr) const;

    // The part of speech of a word of the user's.
    int userPosId(const std::string &pos) const;
    const Connection &connection() const { return connection_; }

    // The lowest costs of short readings that stand between two words. For many that are nearly
    // the same (typo.cpp): what the dictionary has for a part of them is looked up once.
    class Between {
    public:
        Between(const LatticeConverter &converter, const UserDictionary *user)
            : converter_(converter), user_(user) {}
        // After a word with the right id `rid`, and before one with the left id `lid` (0: at the
        // beginning, at the end), with what follows each word. The first `kept` of its characters
        // are best those of the last one, too: what they cost is known then.
        int cost(std::u32string_view reading, size_t kept, int rid, int lid);

    private:
        struct Word {
            int lid, rid, cost;
        };
        // The lowest cost of all that ends at a place, by the right id of its last word.
        struct End {
            int rid, cost;
        };
        const std::vector<Word> &wordsFor(std::u32string_view reading);
        // Goes on from each place before `reach` with the words that end behind `behind`.
        void goOn(std::u32string_view reading, size_t behind, size_t reach);
        const LatticeConverter &converter_;
        const UserDictionary *user_;
        std::unordered_map<std::u32string, std::vector<Word>> words_;
        std::u32string kept_;
        int rid_ = -1;
        std::vector<std::vector<End>> ends_;
    };

private:
    struct Lattice;
    Lattice latticeOf(std::u32string_view reading, size_t boundary,
                      const UserDictionary *user) const;

    const Dictionary &dictionary_;
    const Connection &connection_;
    bool available_ = false;
    int nounId_ = -1;       // unknown kana and words typed in ASCII
    int numberId_ = -1;     // numbers typed
    int symbolId_ = -1;     // other characters
    int periodId_ = -1;     // 。
    int commaId_ = -1;      // 、
};

} // namespace aster
