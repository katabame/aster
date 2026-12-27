#include "releasenotes.h"

#include <algorithm>
#include <cctype>
#include <utility>

namespace aster {

namespace {

bool isPunctuation(char c) { return std::ispunct(static_cast<unsigned char>(c)) != 0; }
bool isWord(char c) { return std::isalnum(static_cast<unsigned char>(c)) != 0; }

size_t ticksAt(std::string_view text, size_t at) {
    return std::min(text.find_first_not_of('`', at), text.size()) - at;
}

// Past the code that begins at `at`, with as many ` at its end as there; or past these, if
// it has no end.
size_t endOfCode(std::string_view text, size_t at) {
    const size_t ticks = ticksAt(text, at);
    for (size_t end = text.find('`', at + ticks); end != std::string_view::npos;) {
        const size_t here = ticksAt(text, end);
        if (here == ticks) {
            return end + ticks;
        }
        end = text.find('`', end + here);
    }
    return at + ticks;
}

// The bracket that closes the one at `at`.
size_t closing(std::string_view text, size_t at, char open, char close) {
    int depth = 0;
    for (size_t i = at; i < text.size(); ++i) {
        if (text[i] == '\\') {
            ++i;
        } else if (text[i] == '`') {
            i = endOfCode(text, i) - 1;
        } else if (text[i] == open) {
            ++depth;
        } else if (text[i] == close && --depth == 0) {
            return i;
        }
    }
    return std::string_view::npos;
}

// An address that is written as it is. Empty: there is none here.
std::string_view addressAt(std::string_view text, size_t at) {
    const std::string_view rest = text.substr(at);
    if (rest.substr(0, 8) != "https://" || (at > 0 && isWord(text[at - 1]))) {
        return {};
    }
    size_t end = 8;
    while (end < rest.size() && rest[end] > ' ' && rest[end] < 0x7f && // (日本語 follows without a space)
           std::string_view("<>\"`|").find(rest[end]) == std::string_view::npos) {
        ++end;
    }
    while (end > 8 && std::string_view(".,:;!?'*_~)").find(rest[end - 1]) != std::string_view::npos) {
        --end; // (of the sentence around it)
    }
    return end > 8 ? rest.substr(0, end) : std::string_view();
}

// Of a link: "" for one that leads elsewhere than to https://.
std::string addressOf(std::string_view url) {
    std::string out;
    if (url.substr(0, 8) != "https://") {
        return out;
    }
    for (const char c : url) {
        const auto byte = static_cast<unsigned char>(c);
        if (byte > ' ' && byte < 0x7f && std::string_view("\"<>\\^`{|}").find(c) == std::string_view::npos) {
            out += c;
        } else {
            out += '%';
            out += "0123456789ABCDEF"[byte >> 4];
            out += "0123456789ABCDEF"[byte & 15];
        }
    }
    return out;
}

class Runs {
public:
    explicit Runs(std::vector<NoteRun> &runs) : runs_(runs) {}

    // `text` with its emphasis, code and links.
    void read(std::string_view text, bool bold, const std::string &url) {
        for (size_t i = 0; i < text.size();) {
            const char c = text[i];
            if (c == '\\' && i + 1 < text.size() && isPunctuation(text[i + 1])) {
                add(text.substr(i + 1, 1), bold, false, url);
                i += 2;
            } else if (c == '`') {
                const size_t ticks = ticksAt(text, i), end = endOfCode(text, i);
                std::string_view code = text.substr(i, end - i);
                const bool closed = end > i + ticks;
                if (closed) {
                    code = code.substr(ticks, code.size() - 2 * ticks);
                    if (code.size() > 2 && code.front() == ' ' && code.back() == ' ') {
                        code = code.substr(1, code.size() - 2); // (around a ` within)
                    }
                }
                add(code, bold, closed, url);
                i = end;
            } else if (text.substr(i, 2) == "**" && (bold || text.find("**", i + 2) != std::string_view::npos)) {
                bold = !bold;
                i += 2;
            } else if (const size_t next = c == '[' && url.empty() ? link(text, i, bold) : i; next > i) {
                i = next;
            } else if (const auto address = url.empty() ? addressAt(text, i) : std::string_view();
                       !address.empty()) {
                add(address, bold, false, addressOf(address));
                i += address.size();
            } else {
                add(text.substr(i, 1), bold, false, url);
                ++i;
            }
        }
    }

    void add(std::string_view text, bool bold, bool code, const std::string &url) {
        if (!runs_.empty() && runs_.back().bold == bold && runs_.back().code == code &&
            runs_.back().url == url) {
            runs_.back().text += text;
        } else if (!text.empty()) {
            runs_.push_back({std::string(text), bold, code, url});
        }
    }

private:
    // [text](address): past it, or `at` if it is none.
    size_t link(std::string_view text, size_t at, bool bold) {
        const size_t end = closing(text, at, '[', ']');
        if (end == std::string_view::npos || end + 1 >= text.size() || text[end + 1] != '(') {
            return at;
        }
        const size_t last = closing(text, end + 1, '(', ')');
        if (last == std::string_view::npos) {
            return at;
        }
        read(text.substr(at + 1, end - at - 1), bold, addressOf(text.substr(end + 2, last - end - 2)));
        return last + 1;
    }

    std::vector<NoteRun> &runs_;
};

// The cells of | a | b |.
std::vector<std::string_view> cellsOf(std::string_view row) {
    std::vector<std::string_view> cells;
    size_t begin = 1;
    for (size_t i = 1; i <= row.size(); ++i) {
        if (i < row.size() && row[i] == '\\') {
            ++i;
        } else if (i < row.size() && row[i] == '`') {
            i = endOfCode(row, i) - 1;
        } else if (i == row.size() ? begin < i : row[i] == '|') {
            std::string_view cell = row.substr(begin, i - begin);
            cell.remove_prefix(std::min(cell.find_first_not_of(' '), cell.size()));
            cells.push_back(cell.substr(0, cell.find_last_not_of(' ') + 1));
            begin = i + 1;
        }
    }
    return cells;
}

} // namespace

std::vector<NoteLine> readNotes(std::string_view markdown) {
    std::vector<NoteLine> lines;
    std::vector<size_t> within; // how far the items are moved in that the next may belong to
    bool code = false;
    while (!markdown.empty()) {
        const size_t newline = markdown.find('\n');
        std::string_view line = markdown.substr(0, newline);
        markdown.remove_prefix(newline == std::string_view::npos ? markdown.size() : newline + 1);
        line = line.substr(0, line.find_last_not_of(" \t\r") + 1);
        const size_t indent = std::min(line.find_first_not_of(' '), line.size());
        const std::string_view text = line.substr(indent);
        if (text.substr(0, 3) == "```") {
            code = !code;
            continue;
        }
        if (code) {
            lines.push_back({NoteLine::Kind::Code, 0, {{std::string(line)}}});
            continue;
        }
        if (text.empty()) {
            continue;
        }
        NoteLine read;
        const size_t hashes = std::min(text.find_first_not_of('#'), text.size());
        const bool item = text.size() > 2 && (text[0] == '-' || text[0] == '*' || text[0] == '+') && text[1] == ' ';
        if (!item) {
            within.clear();
        }
        if (item) {
            while (!within.empty() && indent < within.back()) {
                within.pop_back();
            }
            if (within.empty() || indent >= within.back() + 2) {
                within.push_back(indent);
            }
            read.kind = NoteLine::Kind::Item;
            read.depth = static_cast<int>(within.size()) - 1;
            Runs(read.runs).read(text.substr(2), false, {});
        } else if (hashes >= 1 && hashes <= 6 && hashes < text.size() && text[hashes] == ' ') {
            read.kind = NoteLine::Kind::Heading;
            read.depth = static_cast<int>(hashes);
            Runs(read.runs).read(text.substr(hashes + 1), false, {});
        } else if (text[0] == '|') {
            if (text.find_first_not_of("|-: ") == std::string_view::npos) {
                if (!lines.empty() && lines.back().kind == NoteLine::Kind::Row) { // (it was the head)
                    for (auto &run : lines.back().runs) {
                        run.bold = true;
                    }
                }
                continue;
            }
            read.kind = NoteLine::Kind::Row;
            Runs runs(read.runs);
            const auto cells = cellsOf(text);
            for (size_t i = 0; i < cells.size(); ++i) {
                if (i > 0) {
                    runs.add(" ｜ ", false, false, {});
                }
                runs.read(cells[i], false, {});
            }
        } else {
            Runs(read.runs).read(text, false, {});
        }
        lines.push_back(std::move(read));
    }
    return lines;
}

} // namespace aster
