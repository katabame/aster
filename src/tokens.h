#pragma once

#include <cstddef>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace aster {

class PressedKeys;

// What is typed with the kana on and is meant as it is typed: numbers with
// symbols in them (3.14, 12/25), and tokens: addresses (https://github.com/),
// names of files (main.cpp), of versions (v0.21.1), of variables (user_name)
// and the like.

// Whether the key may be one of a number: a digit, or . , / - :
bool isNumberKey(char key);

// Which of the symbols among the digits belong to the number (`keys`: only
// those of isNumberKey): those between two digits, a "," only between groups of
// three (1,000 but not 2,3), and a "-" before the first digit.
std::vector<bool> symbolsOfNumber(std::string_view keys);

// Where an address or the like begins that is one for sure, and that the last of
// the keys has made one: https://, ~/, and at the beginning of the text
// (`first`) ./ and --a too, and the path of a drive. What follows it may still be
// Japanese.
std::optional<size_t> beginOfToken(std::string_view keys, bool first);
// The same for a text that is there already: where the first of them begins.
std::optional<size_t> tokenWithin(std::string_view text, bool first);
// Where the name of a directory begins that the keys end with (docs/).
std::optional<size_t> directoryAtEnd(std::string_view keys);

// How common a word of English is, as its place in a list (0: the most); nullopt:
// it is not known.
using RankOf = std::function<std::optional<size_t>(const std::string &word)>;

// Whether a word found among the keys is a token: there is more in it than
// letters.
bool isToken(std::string_view word);
// Whether the keys may have a token in them: a symbol between letters.
bool mayHaveToken(std::string_view typed);
// Whether they do so though they make natural kana (origin/main, ~/.config):
// what else may have one is told by its kana (mayHaveEnglish).
bool showsToken(std::string_view typed);
bool showsToken(const PressedKeys &pressed);
// Whether they are one token and nothing else (npmjs.com), as far as that can be
// told without a dictionary.
bool isWholeToken(std::string_view typed, const RankOf &rankOf);

struct Token {
    size_t end = 0;     // the keys after it
    int cost = 0;       // as a word of the lattice: the less likely, the more
    bool known = false; // it begins with something known (https, src), not with
                        // what may be the end of a word of Japanese before it
    bool open = false;  // it might as well go on: only a particle follows it
};

// Finds the tokens among the keys, which are lower-case letters, digits and
// symbols. What they begin and end with may be joined to Japanese in romaji
// (kyouhamain.cppwohiraku): the lattice tells which of them are meant.
class TokenFinder {
public:
    // `typing`: more is typed after it, and the end may be the beginning of
    // something (main.cp). `pressed`: if they were typed in chords; `typed` is
    // the keys as they were pressed then.
    TokenFinder(std::string_view typed, RankOf rankOf, bool typing,
                const PressedKeys *pressed = nullptr);

    // Those that begin with the key at `begin`, one for each end.
    const std::vector<Token> &at(size_t begin);

private:
    // The least that the letters and digits from some place on cost, by how many
    // they are: when they end in a word or a digit, and in letters that are none.
    struct Costs {
        std::vector<int> word;
        std::vector<int> other;
        int of(size_t length) const;
    };

    // The end of the letters and digits there, with the points of a version.
    size_t endOfPiece(size_t begin) const;
    const Costs &costsFrom(size_t begin);
    int costOf(size_t begin, size_t end) { return costsFrom(begin).of(end - begin); }
    // Whether it is made of words and digits.
    bool isKnown(size_t begin, size_t end);
    size_t longestWordAt(size_t begin) const; // its length. 0: there is none
    bool endsBeforeParticle(size_t begin, size_t end) const;
    bool cutsWord(size_t begin) const;
    bool isKana(size_t begin, size_t end) const; // it may be
    // The keys from there on as Japanese has them: in the romaji of their chords.
    std::string_view after(size_t begin) const;

    void add(size_t end, int cost, bool open = false);
    void fromLetters(size_t begin);
    void fromSymbol(size_t begin);
    // The port and the path of an address, after its host.
    void afterHost(size_t at, int cost);
    // The rest of an address or a path.
    void rest(size_t from, int cost);

    std::string_view typed_;
    RankOf rankOf_;
    bool typing_;
    bool known_ = false; // of the one looked for
    std::vector<bool> kana_; // the letters that might be of a kana
    std::vector<std::string> after_; // what `after` returns (empty: the keys themselves)
    struct Word {
        size_t length;
        int cost;
        bool common; // enough for a part of a name with hyphens
    };
    std::vector<std::vector<Word>> words_; // those that begin with each key
    std::vector<Token> tokens_;
    std::unordered_map<size_t, Costs> costs_;
};

} // namespace aster
