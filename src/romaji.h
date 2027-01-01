#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace aster {

// A line of a table, in UTF-8.
struct RomajiRule {
    std::string keys;
    std::string kana;
    std::string next; // keys left to go on with
    friend bool operator==(const RomajiRule &, const RomajiRule &) = default;
};

// Why a rule cannot be used.
enum class RomajiProblem {
    None,
    NoKeys,
    Keys,     // not what is typed: printable ASCII without capitals
    Nothing,  // makes nothing
    Next,     // not what is typed either
    LongNext, // not shorter than the keys: it would not end
};
RomajiProblem romajiProblem(const RomajiRule &rule);

// The line of a file; its keys are empty for a comment. (ヴ is as ゔ.)
RomajiRule parseRomajiRule(std::string_view line);

// A romaji table: which keys make which kana.
//
// The caller keeps the unresolved romaji in `pending`. Each call to feed()
// appends one ASCII character and returns the kana that became fixed.
class RomajiTable {
public:
    // Aster's own table.
    static const RomajiTable &standard();
    // The same, but a consonant typed three times or more stays as it is typed
    // (wwww), and so do two with no kana after them. Two with one are っ still.
    static std::shared_ptr<const RomajiTable> standardKeepingRepeats();
    // Reads a table in the format of Mozc and Google Japanese Input, a rule a
    // line: keys<TAB>kana<TAB>keys left to go on with (may be missing), such
    // as "tt<TAB>っ<TAB>t". A table with all the vowels stands on its own;
    // any other is added to the standard one. nullptr if it cannot be read or
    // has no rule.
    static std::shared_ptr<const RomajiTable> load(const std::string &path,
                                                   bool keepRepeats = false);
    static std::shared_ptr<const RomajiTable> parse(std::string_view text);
    // This table with other symbols for the keys / [ ] than ・「」, where it has
    // no other of its own.
    std::shared_ptr<const RomajiTable>
    withSymbols(const std::vector<std::pair<char, char32_t>> &symbols) const;

    // All its rules by their keys, with those it follows without a line for
    // them (a doubled consonant is っ).
    std::vector<RomajiRule> rules() const;
    // The shortest keys that make just this (っ: xtu; empty: none do).
    std::string keysFor(std::u32string_view kana) const;
    // Keys that make a whole text (です: desu, まって: matte). Empty: there are none.
    std::string keysForText(std::u32string_view kana) const;
    // Whether it has only its own rules.
    bool standsAlone() const { return !implicitRules_; }
    // Tells one that was read from a file from others (0: the standard one): both ends that read
    // the same keys must have the same.
    std::uint32_t id() const { return id_; }

    // Feeds one character. Returns the newly determined kana.
    std::u32string feed(std::string &pending, char c) const;
    // Resolves whatever is left in `pending` (e.g. trailing "n" → "ん").
    std::u32string flush(std::string &pending) const;
    // Whether `c` may start or continue a romaji sequence / maps to a symbol.
    bool accepts(char c) const;
    // Whether `pending` + `c` is a (prefix of a) romaji sequence.
    bool continues(const std::string &pending, char c) const;

private:
    struct Rule {
        std::u32string kana;
        std::string next; // shorter than the keys, so that resolving ends
    };
    void add(const std::string &keys, std::u32string kana, std::string next = {});
    void keepRepeats();
    // Takes the longest rule at the start of `pending`. False: there is none.
    bool takeLongest(std::string &pending, std::u32string &out) const;

    std::unordered_map<std::string, Rule> rules_;
    std::unordered_set<std::string> prefixes_; // proper prefixes of keys
    // A doubled consonant is っ and n before a consonant is ん (a table that
    // stands on its own says so itself).
    bool implicitRules_ = true;
    std::uint32_t id_ = 0;
    void identify();
    std::string kept_; // consonants kept when repeated (see standardKeepingRepeats)
};

} // namespace aster
