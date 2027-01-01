#pragma once

#include "homophones.h"
#include "sharedfile.h"

#include <cstddef>
#include <functional>
#include <set>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace aster {

enum class FileKind {
    Text,
    Markdown, // without its marks, code, links and quotes
    Commit,   // a message for git: # begins a comment
};
FileKind fileKindOf(std::string_view path);

// A piece of a file that someone wrote as a text.
struct Passage {
    static constexpr size_t kNowhere = static_cast<size_t>(-1);
    std::u32string text;    // what stands for code and addresses is これ
    std::vector<size_t> at; // where each character of it is in the file (kNowhere: it is not)
    bool paragraph = false; // no heading, item of a list or cell of a table
};
std::vector<Passage> passagesOf(std::u32string_view file, FileKind kind);

// Something in a file that may be put right: file[begin, begin + length).
struct FileFinding {
    size_t begin = 0;
    size_t length = 0;
    std::u32string before;
    std::u32string instead;
    std::string reason; // (empty: a word in other kanji)
    bool operator==(const FileFinding &) const = default;
};
// How that is told: 「以外」は「意外」かもしれません. In one line of a list: 同音語: 以外 → 意外.
std::string messageOf(const FileFinding &finding);
std::string lineOf(const FileFinding &finding);

// What is not to be told of any more: a line each, as it is written in the text. Next to the
// user's words.
constexpr const char *kIgnoredFindings = "proofread-ignored.txt";
class IgnoredFindings {
public:
    void setPath(std::string path);
    const std::string &path() const { return file_.path(); }
    void refresh();
    bool has(const std::u32string &written) const { return words_.count(written) != 0; }
    bool add(const std::u32string &written);

private:
    SharedFile file_;
    std::set<std::u32string> words_;
};

// Looks over files, a sentence at a time, and remembers what it found in each: after a change
// only what is new is looked at.
class FileCheck {
public:
    // What is likely wrong in a sentence that comes after `left` (ConversionWorker::proofread).
    using Look = std::function<std::vector<Homophone>(const std::u32string &sentence,
                                                      const std::u32string &left)>;
    // What a whole text is not of one mind about (mixedOf).
    using Mixed = std::function<std::vector<Homophone>(const std::u32string &text)>;

    struct Sentence {
        std::u32string text;
        std::u32string left;
        size_t at = 0; // where it is in the file
    };
    // Those that were not looked at yet, in the order they are in.
    std::vector<Sentence> unknown(const std::vector<Passage> &passages) const;
    // What Look found in one.
    void remember(const std::u32string &sentence, std::vector<Homophone> found);
    // What is known by now, without what is ignored or written like that all over the text.
    std::vector<FileFinding> findings(const std::vector<Passage> &passages,
                                      const IgnoredFindings &ignored) const;
    static std::vector<FileFinding> mixedIn(const std::vector<Passage> &passages, const Mixed &mixed,
                                            const IgnoredFindings &ignored);

    // Both, in the order they are in; what is in the same place only once.
    static std::vector<FileFinding> together(std::vector<FileFinding> found,
                                             const std::vector<FileFinding> &mixed);

private:
    std::unordered_map<std::u32string, std::vector<Homophone>> known_;
};

// What looks at the texts (textlooker.h). Without it, `error` says why.
struct TextLooker {
    FileCheck::Look look;
    FileCheck::Mixed mixed;
    std::string error;
};

} // namespace aster
