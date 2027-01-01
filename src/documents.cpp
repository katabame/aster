#include "documents.h"

#include "letters.h"
#include "utf8.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <system_error>
#include <utility>

extern "C" {
#include "puff.h"
}

#ifndef _WIN32
#include <cerrno>
#include <csignal>
#include <fcntl.h>
#include <poll.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>

extern char **environ;
#endif

namespace aster {

#ifdef _WIN32
// By the filter for PDF that Windows has (windows/pdftext.cpp).
std::optional<std::string> pdfText(const std::filesystem::path &path);
#endif

namespace {

constexpr std::string_view kPacked[] = {".docx", ".docm", ".dotx", ".odt", ".ott", ".epub", ".pdf"};
constexpr size_t kMostUnpacked = 64u << 20;
constexpr size_t kMostRead = 256u << 20; // of a file

std::string lowerCase(std::string_view text) {
    std::string out(text);
    for (char &c : out) {
        c = c >= 'A' && c <= 'Z' ? static_cast<char>(c + 0x20) : c;
    }
    return out;
}

// Numbers as an archive has them: the lowest byte first.
uint32_t numberAt(std::string_view bytes, size_t at, size_t size) {
    uint32_t out = 0;
    for (size_t i = 0; i < size && at + i < bytes.size(); ++i) {
        out |= static_cast<uint32_t>(static_cast<unsigned char>(bytes[at + i])) << (8 * i);
    }
    return out;
}

// Markup -----------------------------------------------------------------------

// &amp; and the like, and &#12354;.
std::string characterOf(std::string_view name) {
    static constexpr std::pair<std::string_view, std::string_view> kNames[] = {
        {"amp", "&"},   {"lt", "<"},      {"gt", ">"},      {"quot", "\""},    {"apos", "'"},
        {"nbsp", " "},  {"hellip", "…"},  {"mdash", "—"},   {"ndash", "–"},    {"middot", "·"},
        {"lsquo", "‘"}, {"rsquo", "’"},   {"ldquo", "“"},   {"rdquo", "”"},    {"yen", "¥"},
        {"copy", "©"},  {"times", "×"},   {"rarr", "→"},    {"larr", "←"},     {"ensp", " "},
        {"emsp", "　"}, {"shy", ""},      {"zwsp", ""},
    };
    if (name.starts_with('#')) {
        const bool hex = name.size() > 1 && (name[1] == 'x' || name[1] == 'X');
        const std::string_view digits = name.substr(hex ? 2 : 1);
        uint32_t code = 0;
        const auto [end, error] =
            std::from_chars(digits.data(), digits.data() + digits.size(), code, hex ? 16 : 10);
        const bool good = error == std::errc() && end == digits.data() + digits.size() && code >= 0x20 &&
                          code <= 0x10FFFF && (code < 0xD800 || code > 0xDFFF);
        return good ? toU8(std::u32string(1, static_cast<char32_t>(code))) : std::string();
    }
    for (const auto &[known, text] : kNames) {
        if (name == known) {
            return std::string(text);
        }
    }
    return "&" + std::string(name) + ";";
}

std::string withoutEntities(std::string_view text) {
    constexpr size_t kLongest = 10;
    std::string out;
    for (size_t i = 0; i < text.size();) {
        const size_t end = text[i] == '&' ? text.find(';', i) : std::string_view::npos;
        if (end == std::string_view::npos || end - i - 1 > kLongest) {
            out += text[i++];
            continue;
        }
        out += characterOf(text.substr(i + 1, end - i - 1));
        i = end + 1;
    }
    return out;
}

bool isOneOf(std::string_view name, std::initializer_list<std::string_view> names) {
    return std::find(names.begin(), names.end(), name) != names.end();
}

// What a tag does to the text around it.
struct Tags {
    Markup kind;

    // Nothing within it is text of the document.
    bool skips(std::string_view name) const {
        switch (kind) {
        case Markup::Word: return isOneOf(name, {"w:rt", "mc:fallback", "w:del", "w:movefrom"});
        case Markup::OpenDocument:
            return isOneOf(name, {"office:annotation", "text:tracked-changes", "text:ruby-text",
                                  "office:forms", "text:sequence-decls"});
        case Markup::Html:
            return isOneOf(name, {"script", "style", "head", "rt", "rp", "template", "svg", "noscript",
                                  "title", "nav"});
        }
        return false;
    }
    // Only what is in one of these is text.
    bool holds(std::string_view name) const {
        return kind == Markup::Word ? name == "w:t"
               : kind == Markup::OpenDocument ? name == "text:p" || name == "text:h"
                                              : false;
    }
    bool breaks(std::string_view name) const {
        switch (kind) {
        case Markup::Word: return isOneOf(name, {"w:p", "w:br", "w:cr"});
        case Markup::OpenDocument: return isOneOf(name, {"text:p", "text:h", "text:line-break"});
        case Markup::Html:
            return isOneOf(name, {"p",       "div",    "li",     "h1",      "h2",      "h3",         "h4",
                                  "h5",      "h6",     "br",     "tr",      "td",      "th",         "dt",
                                  "dd",      "ul",     "ol",     "table",   "section", "article",    "header",
                                  "footer",  "main",   "aside",   "figure",  "figcaption", "blockquote",
                                  "pre",     "hr",     "form",   "option",  "button",  "address",    "summary"});
        }
        return false;
    }
    bool isSpace(std::string_view name) const { return name == "w:tab" || name == "text:tab" || name == "text:s"; }
};

// The lines of a page are broken anywhere: that is a space, but not between letters of Japanese.
std::string withoutWraps(const std::string &text) {
    std::u32string out;
    bool space = false;
    for (const char32_t c : toU32(text)) {
        if (c == U' ' || c == U'\t' || c == U'\r' || c == U'\v' || c == U'\u00A0') {
            space = true;
            continue;
        }
        const auto joins = [](char32_t at) { return isJapaneseLetter(at) || (at >= 0x3000 && at < 0x3040) || at >= 0xFF00; };
        if (space && c != U'\n' && !out.empty() && out.back() != U'\n' && !(joins(out.back()) && joins(c))) {
            out += U' ';
        }
        space = false;
        out += c;
    }
    return toU8(out);
}

// Not more than one empty line, and none at the ends.
std::string withoutGaps(const std::string &text) {
    std::string out;
    std::istringstream lines(text);
    bool gap = false;
    for (std::string line; std::getline(lines, line);) {
        const size_t end = line.find_last_not_of(" \t\r");
        line.resize(end == std::string::npos ? 0 : end + 1);
        if (line.empty()) {
            gap = !out.empty();
            continue;
        }
        out += (gap ? "\n" : "") + line + "\n";
        gap = false;
    }
    return out;
}

} // namespace

std::string textOfMarkup(std::string_view markup, Markup kind) {
    const Tags tags{kind};
    const bool held = kind != Markup::Html;
    std::string out;
    std::vector<std::string> skipping; // the tags that are, the outermost first
    size_t holding = 0;                // how many that hold text are open
    for (size_t at = 0; at < markup.size();) {
        if (markup[at] != '<') {
            const size_t end = std::min(markup.find('<', at), markup.size());
            if (skipping.empty() && (!held || holding > 0)) {
                std::string text = withoutEntities(markup.substr(at, end - at));
                if (kind != Markup::Word) {
                    std::replace(text.begin(), text.end(), '\n', ' ');
                }
                out += text;
            }
            at = end;
            continue;
        }
        if (markup.substr(at).starts_with("<!--")) {
            const size_t end = markup.find("-->", at);
            at = end == std::string_view::npos ? markup.size() : end + 3;
            continue;
        }
        if (markup.substr(at).starts_with("<![CDATA[")) {
            const size_t end = std::min(markup.find("]]>", at), markup.size());
            if (skipping.empty() && (!held || holding > 0)) {
                out += markup.substr(at + 9, end - std::min(end, at + 9));
            }
            at = std::min(end + 3, markup.size());
            continue;
        }
        // (A > may be within the quotation marks of an attribute.)
        size_t end = at + 1;
        for (char quote = 0; end < markup.size() && (quote != 0 || markup[end] != '>'); ++end) {
            const char c = markup[end];
            quote = quote != 0 ? (c == quote ? '\0' : quote) : c == '"' || c == '\'' ? c : '\0';
        }
        const std::string_view tag = markup.substr(at + 1, end - std::min(end, at + 1));
        at = std::min(end + 1, markup.size());
        const bool closes = tag.starts_with('/'), alone = tag.ends_with('/') || tag.starts_with('!') || tag.starts_with('?');
        const size_t from = closes ? 1 : 0;
        const std::string name = lowerCase(tag.substr(from, tag.find_first_of(" \t\r\n/", from) - from));
        if (!skipping.empty()) {
            // (Some ends need not be written in HTML.)
            const std::string &skipped = skipping.back();
            const bool above = kind == Markup::Html && (skipped == "rt" || skipped == "rp");
            if (closes ? name == skipped || (above && name == "ruby")
                       : (above && name == "rb") || (skipped == "head" && name == "body")) {
                skipping.pop_back();
            } else if (!closes && !alone && name == skipped && !above) {
                skipping.push_back(name);
            }
            continue;
        }
        if (!closes && !alone && tags.skips(name)) {
            if (name == "script" || name == "style") { // (what these have is no markup)
                size_t over = at;
                while ((over = markup.find("</", over)) != std::string_view::npos &&
                       lowerCase(markup.substr(over + 2, name.size())) != name) {
                    over += 2;
                }
                const size_t closed = over == std::string_view::npos ? over : markup.find('>', over);
                at = closed == std::string_view::npos ? markup.size() : closed + 1;
                continue;
            }
            skipping.push_back(name);
            continue;
        }
        if (tags.holds(name) && !alone) {
            holding = closes ? holding - std::min<size_t>(holding, 1) : holding + 1;
        }
        if (tags.isSpace(name) && !closes) {
            out += ' ';
        } else if (tags.breaks(name) && (closes || alone || kind == Markup::Html)) {
            out += '\n';
        }
    }
    return withoutGaps(kind == Markup::Word ? out : withoutWraps(out));
}

// Archives ---------------------------------------------------------------------

std::optional<std::vector<Packed>> unpack(std::string_view archive, bool (*wanted)(std::string_view name)) {
    constexpr uint32_t kEnd = 0x06054b50, kEntry = 0x02014b50, kFile = 0x04034b50;
    constexpr size_t kEndSize = 22, kEntrySize = 46, kFileSize = 30, kMostComment = 65535;
    if (archive.size() < kEndSize) {
        return std::nullopt;
    }
    size_t end = archive.size() - kEndSize;
    for (const size_t least = end - std::min(end, kMostComment); numberAt(archive, end, 4) != kEnd; --end) {
        if (end == least) {
            return std::nullopt;
        }
    }
    const size_t count = numberAt(archive, end + 10, 2);
    size_t at = numberAt(archive, end + 16, 4);
    std::vector<Packed> out;
    for (size_t i = 0; i < count; ++i) {
        if (at + kEntrySize > archive.size() || numberAt(archive, at, 4) != kEntry) {
            return std::nullopt;
        }
        const uint32_t flags = numberAt(archive, at + 8, 2), method = numberAt(archive, at + 10, 2);
        const size_t packed = numberAt(archive, at + 20, 4), size = numberAt(archive, at + 24, 4);
        const size_t nameSize = numberAt(archive, at + 28, 2), file = numberAt(archive, at + 42, 4);
        const std::string_view name = archive.substr(at + kEntrySize, nameSize);
        at += kEntrySize + nameSize + numberAt(archive, at + 30, 2) + numberAt(archive, at + 32, 2);
        if (!wanted(name)) {
            continue;
        }
        if (file + kFileSize > archive.size() || numberAt(archive, file, 4) != kFile) {
            return std::nullopt;
        }
        const size_t begin = file + kFileSize + numberAt(archive, file + 26, 2) + numberAt(archive, file + 28, 2);
        if ((flags & 1) != 0 || begin > archive.size() || packed > archive.size() - begin || size > kMostUnpacked) {
            return std::nullopt; // (encrypted, cut off, or too much)
        }
        const std::string_view content = archive.substr(begin, packed);
        if (method == 0) {
            out.push_back({std::string(name), std::string(content)});
            continue;
        }
        std::string whole(size, '\0');
        unsigned long got = static_cast<unsigned long>(size), used = static_cast<unsigned long>(packed);
        if (method != 8 || puff(reinterpret_cast<unsigned char *>(whole.data()), &got,
                                reinterpret_cast<const unsigned char *>(content.data()), &used) != 0 ||
            got != size) {
            return std::nullopt;
        }
        out.push_back({std::string(name), std::move(whole)});
    }
    return out;
}

// Files ------------------------------------------------------------------------

namespace {

bool isWordPart(std::string_view name) {
    return name == "word/document.xml" || name == "word/footnotes.xml" || name == "word/endnotes.xml";
}
bool isOpenDocumentPart(std::string_view name) { return name == "content.xml"; }
bool isPage(std::string_view name) {
    const std::string lower = lowerCase(name);
    return lower.ends_with(".xhtml") || lower.ends_with(".html") || lower.ends_with(".htm");
}

std::optional<std::string> packedText(const std::string &bytes, bool (*wanted)(std::string_view), Markup kind) {
    const auto parts = unpack(bytes, wanted);
    if (!parts || parts->empty()) {
        return std::nullopt;
    }
    std::string all;
    for (const Packed &part : *parts) {
        const auto text = decodeText(part.content);
        if (!text) {
            return std::nullopt;
        }
        all += textOfMarkup(*text, kind);
    }
    return all;
}

// Whether a sentence of Japanese goes on from the end of a line, `a`, to the next, `b`.
bool goesOn(char32_t a, char32_t b) {
    return (isJapaneseLetter(a) || a == U'、' || a == U'，') && isJapaneseLetter(b);
}

// A PDF has lines where the pages do: those within a sentence of Japanese go on, if they are about
// as long as most (a heading is not).
std::string withoutPageLines(const std::string &text) {
    const std::u32string all = toU32(text);
    std::vector<std::u32string_view> lines;
    std::vector<size_t> widths;
    for (size_t begin = 0; begin < all.size();) {
        const size_t end = std::min(all.find_first_of(U"\n\f", begin), all.size());
        std::u32string_view line = std::u32string_view(all).substr(begin, end - begin);
        line.remove_prefix(std::min(line.find_first_not_of(U" \r"), line.size()));
        line = line.substr(0, line.find_last_not_of(U" \r") + 1);
        lines.push_back(line);
        if (!line.empty()) {
            widths.push_back(line.size());
        }
        begin = end + 1;
    }
    std::sort(widths.begin(), widths.end());
    const size_t usual = widths.empty() ? 0 : widths[(widths.size() - 1) * 9 / 10];
    std::u32string out;
    for (size_t i = 0; i < lines.size(); ++i) {
        out += lines[i];
        if (i + 1 < lines.size() && !(4 * lines[i].size() >= 3 * usual && !lines[i].empty() && !lines[i + 1].empty() &&
                                      goesOn(lines[i].back(), lines[i + 1].front()))) {
            out += U'\n';
        }
    }
    return toU8(out);
}

#ifndef _WIN32
// What a program of the system writes of it (poppler's pdftotext, which most desktops have).
std::optional<std::string> pdfText(const std::filesystem::path &path) {
    constexpr int kMostMs = 60000;
    int ends[2];
    if (pipe2(ends, O_CLOEXEC) != 0) {
        return std::nullopt;
    }
    std::error_code ec;
    std::string file = std::filesystem::absolute(path, ec).string(); // (never like an option)
    std::array<std::string, 7> arguments = {"pdftotext", "-enc", "UTF-8", "-nopgbrk", "-q", file, "-"};
    std::vector<char *> argv;
    for (std::string &argument : arguments) {
        argv.push_back(argument.data());
    }
    argv.push_back(nullptr);
    posix_spawn_file_actions_t actions;
    posix_spawn_file_actions_init(&actions);
    posix_spawn_file_actions_addopen(&actions, STDIN_FILENO, "/dev/null", O_RDONLY, 0);
    posix_spawn_file_actions_adddup2(&actions, ends[1], STDOUT_FILENO);
    posix_spawn_file_actions_addopen(&actions, STDERR_FILENO, "/dev/null", O_WRONLY, 0);
    pid_t process = 0;
    const int failed = ec ? EINVAL : posix_spawnp(&process, argv[0], &actions, nullptr, argv.data(), environ);
    posix_spawn_file_actions_destroy(&actions);
    close(ends[1]);
    std::string out;
    bool whole = false;
    std::array<char, 65536> piece{};
    for (pollfd waits{ends[0], POLLIN, 0}; failed == 0 && poll(&waits, 1, kMostMs) > 0;) {
        const ssize_t got = read(ends[0], piece.data(), piece.size());
        if (got < 0 && errno == EINTR) {
            continue;
        }
        whole = got == 0;
        if (got <= 0 || out.size() > kMostUnpacked) {
            break;
        }
        out.append(piece.data(), static_cast<size_t>(got));
    }
    close(ends[0]);
    if (failed != 0) {
        return std::nullopt;
    }
    if (!whole) {
        kill(process, SIGKILL);
    }
    int status = 0;
    while (waitpid(process, &status, 0) < 0 && errno == EINTR) {
    }
    return whole && WIFEXITED(status) && WEXITSTATUS(status) == 0 ? std::optional(std::move(out)) : std::nullopt;
}
#endif

} // namespace

bool isPackedDocument(std::string_view path) {
    const std::string lower = lowerCase(path);
    return std::any_of(std::begin(kPacked), std::end(kPacked), [&](std::string_view end) { return lower.ends_with(end); });
}

std::string withoutLineSpaces(std::string_view text) {
    const std::u32string all = toU32(text);
    std::u32string out;
    for (size_t i = 0; i < all.size(); ++i) {
        if (!(all[i] == U' ' && i > 0 && i + 1 < all.size() && goesOn(all[i - 1], all[i + 1]))) {
            out += all[i];
        }
    }
    return toU8(out);
}

std::optional<std::string> documentText(const std::filesystem::path &path) {
    const std::string extension = lowerCase(toU8Path(path.extension()));
    std::error_code ec;
    if (std::filesystem::file_size(path, ec) > kMostRead || ec) {
        return std::nullopt;
    }
    if (extension == ".pdf") {
#ifdef _WIN32
        auto text = pdfText(path);
        text = text ? std::optional(withoutLineSpaces(*text)) : std::nullopt;
#else
        const auto text = pdfText(path);
#endif
        const auto good = text ? decodeText(*text) : std::nullopt;
        return good && good->find_first_not_of(" \r\n\f") != std::string::npos // (pages that are pictures)
                   ? std::optional(withoutPageLines(*good))
                   : std::nullopt;
    }
    const auto bytes = fileContents(path);
    if (!bytes) {
        return std::nullopt;
    }
    if (extension == ".docx" || extension == ".docm" || extension == ".dotx") {
        return packedText(*bytes, isWordPart, Markup::Word);
    }
    if (extension == ".odt" || extension == ".ott") {
        return packedText(*bytes, isOpenDocumentPart, Markup::OpenDocument);
    }
    if (extension == ".epub") {
        return packedText(*bytes, isPage, Markup::Html);
    }
    auto text = decodeText(*bytes);
    if (text && (extension == ".html" || extension == ".htm" || extension == ".xhtml")) {
        return textOfMarkup(*text, Markup::Html);
    }
    return text;
}

// What was looked at -----------------------------------------------------------

std::optional<SeenDocument> documentNow(const std::filesystem::path &path) {
    std::error_code ec;
    const auto time = std::filesystem::last_write_time(path, ec);
    const auto size = ec ? 0 : std::filesystem::file_size(path, ec);
    const auto whole = ec ? path : std::filesystem::absolute(path, ec);
    return ec ? std::nullopt
              : std::optional(SeenDocument{toU8Path(whole.lexically_normal()),
                                           static_cast<int64_t>(time.time_since_epoch().count()), size});
}

namespace {

constexpr std::string_view kFolderLine = "# folder\t";

bool takesALine(std::string_view path) { return path.find_first_of("\t\r\n") == std::string_view::npos; }

} // namespace

std::string seenDocumentsPath(const std::string &history) {
    return toU8Path(pathFromUtf8(history).parent_path() / "texts-seen.tsv");
}

void SeenDocuments::load(const std::string &path) {
    path_ = path;
    seen_.clear();
    folder.clear();
    std::istringstream lines(fileContents(pathFromUtf8(path)).value_or(""));
    for (std::string line; std::getline(lines, line);) {
        if (line.starts_with(kFolderLine)) {
            folder = line.substr(kFolderLine.size());
            continue;
        }
        const size_t time = line.find('\t'), size = line.find('\t', time + 1);
        if (time == std::string::npos || size == std::string::npos) {
            continue;
        }
        add({line.substr(0, time), std::strtoll(line.c_str() + time + 1, nullptr, 10),
             std::strtoull(line.c_str() + size + 1, nullptr, 10)});
    }
}

bool SeenDocuments::has(const SeenDocument &document) const {
    const auto it = seen_.find(document.path);
    return it != seen_.end() && it->second == document;
}

void SeenDocuments::add(const SeenDocument &document) {
    if (takesALine(document.path)) {
        seen_[document.path] = document;
    }
}

bool SeenDocuments::save() const {
    const auto target = linkTarget(pathFromUtf8(path_));
    auto tmp = target;
    tmp += ".tmp";
    std::error_code ec;
    std::filesystem::create_directories(target.parent_path(), ec);
    std::ofstream out(tmp, std::ios::binary);
    if (!folder.empty() && takesALine(folder)) {
        out << kFolderLine << folder << "\n";
    }
    for (const auto &[path, document] : seen_) {
        out << path << "\t" << document.time << "\t" << document.size << "\n";
    }
    out.close();
    return out && replaceFile(tmp, target);
}

std::vector<SeenDocument> documentsIn(const std::filesystem::path &folder) {
    constexpr size_t kMost = 50000;
    std::vector<SeenDocument> out;
    std::error_code ec;
    using Walk = std::filesystem::recursive_directory_iterator;
    for (Walk it(folder, std::filesystem::directory_options::skip_permission_denied, ec), end;
         !ec && it != end && out.size() < kMost; it.increment(ec)) {
        const std::string name = toU8Path(it->path().filename());
        std::error_code unknown;
        if (it->is_directory(unknown)) {
            if (name.starts_with('.') || isOneOf(name, {"node_modules", "__pycache__", "venv"})) {
                it.disable_recursion_pending();
            }
            continue;
        }
        const std::string extension = lowerCase(toU8Path(it->path().extension()));
        // (~$ is what Word has beside a file that is open.)
        if (name.starts_with('.') || name.starts_with("~$") || !it->is_regular_file(unknown) ||
            !isOneOf(extension, {".txt", ".md", ".markdown", ".org", ".tex", ".docx", ".odt", ".epub", ".html",
                                 ".htm", ".pdf"})) {
            continue;
        }
        if (auto document = documentNow(it->path())) {
            out.push_back(std::move(*document));
        }
    }
    std::sort(out.begin(), out.end(), [](const SeenDocument &a, const SeenDocument &b) {
        return a.time != b.time ? a.time > b.time : a.path < b.path;
    });
    return out;
}

} // namespace aster
