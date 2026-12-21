#pragma once

#include <cstddef>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace aster {

// A word the user registered.
struct UserWord {
    std::string reading; // hiragana
    std::string text;
    std::string pos;     // part of speech, by Mozc's names (名詞, 人名, ...)
    std::string comment;

    bool operator==(const UserWord &) const = default;
};

// The user's own words: a text file with a word a line,
//
//   reading<TAB>word<TAB>part of speech<TAB>comment
//
// (the last two may be missing), the format Mozc and Google Japanese Input
// export. Files in UTF-16 (MS-IME exports) are read too; lines starting with
// "!" or "#" are comments.
class UserDictionary {
public:
    // Reads a file. False if it cannot be read or is in another encoding.
    bool load(const std::string &path);
    // Reads from memory (the bytes of a file).
    bool assign(std::string_view bytes);
    // Adds the words of another, after those of the same reading here.
    void add(const UserDictionary &other);

    bool empty() const { return words_.empty(); }
    size_t size() const { return count_; }
    std::vector<UserWord> words() const; // sorted by reading
    bool contains(const std::string &reading, const std::string &text) const;

    // Words of exactly this reading, in the order of the file.
    std::vector<std::string> lookup(const std::string &reading) const;
    // Words whose reading starts with `prefix`.
    std::vector<std::string> predict(const std::string &prefix, size_t limit) const;
    // Words of this reading that may stand inside a sentence (abbreviations,
    // symbols and emoticons stand alone). Verbs and adjectives are there in
    // all their forms, with the part of speech of each (see inflection.h).
    std::vector<const UserWord *> inSentence(const std::string &reading) const;
    const std::map<std::string, std::vector<UserWord>> &inflected() const { return inflected_; }
    // The longest reading, in characters.
    size_t longestReading() const { return longest_; }

private:
    void add(UserWord word);

    std::map<std::string, std::vector<UserWord>> words_;
    std::map<std::string, std::vector<UserWord>> inflected_; // by the reading of the form
    size_t count_ = 0;
    size_t longest_ = 0;
};

// The parts of speech to choose from (the first is the usual one).
std::vector<std::string> userWordPos();

// Whether a text has nothing but spaces (and tabs and line breaks): not a word.
// The spaces around a word are kept: they are a part of it.
bool isBlankText(std::string_view text);

// Hiragana without surrounding spaces, as readings are stored (empty: no
// reading, e.g. it has a tab or is blank).
std::string normalizeUserReading(std::string_view reading);

// Adds words to the file (made if missing), leaving out those it has already.
// Returns how many were added, or -1 when it cannot be written.
int addUserWords(const std::string &path, const std::vector<UserWord> &words);

// Takes words (their reading and text) out of the file; the other lines stay
// as they are. Returns how many lines went, or -1 when it cannot be written.
int removeUserWords(const std::string &path, const std::vector<UserWord> &words);
// Puts `now` in the place of `old`. False if the file cannot be written, `now`
// has no reading or text, or it is another word of the file already.
bool replaceUserWord(const std::string &path, const UserWord &old, const UserWord &now);

} // namespace aster
