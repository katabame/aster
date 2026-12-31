#include "pastetext.h"

#include <algorithm>
#include <vector>

namespace aster {

namespace {

bool isSpace(char32_t c) { return c == U' ' || c == U'　' || c == U'\t' || c == 0xA0; }

// A letter that stands with others in a word, or a mark behind one (but not of Japanese).
bool isNarrow(char32_t c) {
    return (c > U' ' && c < 0x7F) || (c >= 0xC0 && c < 0x500) || (c >= 0x2010 && c < 0x2030);
}

std::vector<std::u32string> linesOf(std::u32string_view text) {
    std::vector<std::u32string> lines(1);
    for (const char32_t c : text) {
        if (c == U'\n') {
            lines.emplace_back();
        } else {
            lines.back() += c;
        }
    }
    return lines;
}

std::u32string_view trimmed(std::u32string_view line) {
    while (!line.empty() && isSpace(line.front())) {
        line.remove_prefix(1);
    }
    while (!line.empty() && isSpace(line.back())) {
        line.remove_suffix(1);
    }
    return line;
}

// Whether the line is not the rest of the one before it.
bool beginsParagraph(std::u32string_view line) {
    if (line.empty() || line.front() == U'　' || line.front() == U'\t') {
        return true;
    }
    line = trimmed(line);
    if (line.empty()) {
        return true;
    }
    if (std::u32string_view(U"・●○■□◆◇▼▽★☆※◎•‣①②③④⑤⑥⑦⑧⑨⑩>").find(line.front()) !=
        std::u32string_view::npos) {
        return true;
    }
    if ((line.front() == U'-' || line.front() == U'*' || line.front() == U'+') && line.size() > 1 &&
        isSpace(line[1])) {
        return true;
    }
    size_t digits = 0;
    while (digits < line.size() && line[digits] >= U'0' && line[digits] <= U'9') {
        ++digits;
    }
    return digits > 0 && digits < 3 && digits + 1 < line.size() &&
           (line[digits] == U'.' || line[digits] == U')') && isSpace(line[digits + 1]);
}

} // namespace

std::u32string plainPaste(std::u32string_view text) {
    std::u32string out;
    for (size_t i = 0; i < text.size(); ++i) {
        const char32_t c = text[i];
        if (c == U'\r' || c == 0x2028 || c == 0x2029 || c == 0x85) {
            if (i + 1 >= text.size() || text[i + 1] != U'\n') {
                out += U'\n';
            }
        } else if (c == U'\n' || c == U'\t' || (c >= 0x20 && c != 0x7F && !(c >= 0x80 && c < 0xA0) &&
                                                c != 0xFEFF && !(c >= 0x202A && c <= 0x202E) &&
                                                !(c >= 0x2066 && c <= 0x2069))) {
            out += c; // (nor what turns the direction of the text)
        }
    }
    while (!out.empty() && out.back() == U'\n') {
        out.pop_back();
    }
    return out;
}

std::u32string joinLines(std::u32string_view text, bool paragraphs) {
    std::u32string out;
    bool begins = true; // nothing is on the line yet
    for (const std::u32string &line : linesOf(text)) {
        if (paragraphs && !begins && beginsParagraph(line)) {
            out += U'\n';
            begins = true;
        }
        std::u32string_view part = trimmed(line);
        if (paragraphs && begins && !line.empty() && line.front() == U'　') {
            part = std::u32string_view(line).substr(0, line.find_last_not_of(U" 　\t") + 1); // (as it is)
        }
        if (part.empty()) {
            continue;
        }
        if (!begins && isNarrow(out.back()) && isNarrow(part.front())) {
            out += U' ';
        }
        out += part;
        begins = false;
    }
    while (!out.empty() && out.back() == U'\n') {
        out.pop_back();
    }
    std::replace(out.begin(), out.end(), U'\t', U' ');
    return out;
}

std::u32string quoteLines(std::u32string_view text) {
    std::u32string out;
    for (const std::u32string &line : linesOf(text)) {
        out += (out.empty() ? U"" : U"\n") + std::u32string(line.empty() ? U">" : U"> ") + line;
    }
    return out;
}

} // namespace aster
