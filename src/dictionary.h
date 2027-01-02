#pragma once

#include <functional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace aster {

// Read-only word dictionary: a TSV file of "reading<TAB>word<TAB>cost" lines
// (optionally with a fourth column),
// sorted bytewise by reading and then by cost (lower is more common). The file
// is memory-mapped and searched in place.
class Dictionary {
public:
    struct Entry {
        std::string word;
        int cost = 0;
        std::string extra; // an optional fourth column (e.g. a description)
    };

    Dictionary() = default;
    ~Dictionary();
    Dictionary(const Dictionary &) = delete;
    Dictionary &operator=(const Dictionary &) = delete;

    bool load(const std::string &path);
    bool loaded() const { return data_ != nullptr; }

    // Number of columns of the first line (5 for a dictionary with parts of
    // speech), 0 if empty.
    size_t columns() const;

    // Words whose reading is exactly `reading` (hiragana), most common first.
    std::vector<Entry> lookup(std::string_view reading, size_t limit) const;

    // Calls `each` with the lines whose reading starts with `prefix`, in the
    // file's order (shortest reading first), until it returns false.
    void forEachStartingWith(std::string_view prefix,
                             const std::function<bool(std::string_view reading, Entry &&)> &each) const;

    // Calls `each` with every line: the reading, the word and the rest of the
    // line (cost, ...).
    void forEach(const std::function<void(std::string_view reading, std::string_view word,
                                          std::string_view rest)> &each) const;

    // The whole file, as it is (empty: none is loaded). Other files can be mapped with this, too.
    std::string_view bytes() const { return {data_, size_}; }

private:
    void unload();
    // Start of the line containing offset `pos`.
    size_t lineStart(size_t pos) const;
    std::string_view readingAt(size_t lineBegin) const;

    const char *data_ = nullptr;
    size_t size_ = 0;
#ifdef _WIN32
    void *mapping_ = nullptr; // HANDLE of the file mapping
#endif
};

} // namespace aster
