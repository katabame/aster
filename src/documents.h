#pragma once

// The documents that people write, to learn from and to look over: the text of a Word, an
// OpenDocument or an EPUB file, of a page in HTML, and of a PDF with the help of the system; and
// those of a folder that were not looked at yet.

#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace aster {

// The text of a file, a line for each paragraph. What is none of these is plain text, in UTF-8 or
// UTF-16. nullopt: it cannot be read, or is no text.
std::optional<std::string> documentText(const std::filesystem::path &path);

// Whether that is one of those that are no plain text (by its name; not HTML).
bool isPackedDocument(std::string_view path);

// Of the text in such a file, without what is not written there: changes that were taken back,
// comments, the readings above words, scripts.
enum class Markup { Word, OpenDocument, Html };
std::string textOfMarkup(std::string_view markup, Markup kind);

// The text of a PDF as the filter of Windows gives it, with a space at the end of each line: without
// those that a sentence of Japanese goes on over.
std::string withoutLineSpaces(std::string_view text);

// What is in an archive (zip), by name, for those that `wanted` says yes to. nullopt: it is none,
// or broken. (At most 64 MB of each.)
struct Packed {
    std::string name;
    std::string content;
};
std::optional<std::vector<Packed>> unpack(std::string_view archive, bool (*wanted)(std::string_view name));

// A document as it was when it was looked at.
struct SeenDocument {
    std::string path; // in UTF-8
    int64_t time = 0; // it was changed
    uint64_t size = 0;
    bool operator==(const SeenDocument &) const = default;
};
// As it is now (nullopt: it is not there).
std::optional<SeenDocument> documentNow(const std::filesystem::path &path);

// Those of a folder are not looked at again until they change: a file with a line for each, next to
// what was learned (and gone with that).
std::string seenDocumentsPath(const std::string &history);
class SeenDocuments {
public:
    void load(const std::string &path);
    bool has(const SeenDocument &document) const;
    void add(const SeenDocument &document);
    bool save() const;

    std::string folder; // that was chosen last

private:
    std::string path_;
    std::map<std::string, SeenDocument> seen_;
};

// The documents in a folder and those in it (by the ends of their names), the newest first. Not
// those of programs: hidden ones, or node_modules.
std::vector<SeenDocument> documentsIn(const std::filesystem::path &folder);

} // namespace aster
