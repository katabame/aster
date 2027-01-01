#include "pastetext.h"

#include "utf8.h"

#include <algorithm>
#include <iterator>
#include <string>
#include <utility>
#include <vector>

namespace aster {

using namespace std::string_view_literals;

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
    const bool cells = text.find(U'\t') != std::u32string_view::npos; // (rows of a table stay apart)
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
        if (!begins && (cells || (isNarrow(out.back()) && isNarrow(part.front())))) {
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

namespace {

// The cells of a table, a row a line. In quotes a cell may have line breaks and tabs.
std::vector<std::vector<std::u32string>> cellsOf(std::u32string_view text) {
    std::vector<std::vector<std::u32string>> rows(1, std::vector<std::u32string>(1));
    for (size_t i = 0; i < text.size(); ++i) {
        std::u32string &cell = rows.back().back();
        if (text[i] == U'"' && cell.empty()) {
            // (It ends with a quote before the next cell: "a" b" is none.)
            std::u32string inside;
            size_t at = i + 1;
            while (at < text.size() && (text[at] != U'"' || (at + 1 < text.size() && text[at + 1] == U'"'))) {
                at += text[at] == U'"' ? 1 : 0;
                inside += text[at++];
            }
            if (at < text.size() &&
                (at + 1 == text.size() || text[at + 1] == U'\t' || text[at + 1] == U'\n')) {
                cell = std::move(inside);
                i = at;
                continue;
            }
        }
        if (text[i] == U'\t') {
            rows.back().emplace_back();
        } else if (text[i] == U'\n') {
            rows.emplace_back(1);
        } else {
            cell += text[i];
        }
    }
    return rows;
}

bool isNumber(std::u32string_view cell) {
    return !cell.empty() && cell.find_first_of(U"0123456789") != std::u32string_view::npos &&
           cell.find_first_not_of(U"0123456789,.-+%¥￥$ ") == std::u32string_view::npos;
}

// Where the address that begins at `at` ends.
size_t addressEnd(std::u32string_view text, size_t at) {
    const size_t end = text.find_first_of(U" \t\n<>\"「」『』（）、。，．　|", at);
    return std::min(end, text.size());
}

// Calls it with each address of the text, for what it is to be.
template <typename Change> std::u32string changeAddresses(std::u32string_view text, Change &&change) {
    std::u32string out;
    bool changed = false;
    for (size_t i = 0; i < text.size();) {
        const auto rest = text.substr(i);
        if (!rest.starts_with(U"http://") && !rest.starts_with(U"https://")) {
            out += text[i++];
            continue;
        }
        const size_t end = addressEnd(text, i);
        const std::u32string_view now = text.substr(i, end - i);
        const std::u32string then = change(now);
        changed = changed || then != now;
        out += then;
        i = end;
    }
    return changed ? out : std::u32string();
}

bool isOfSite(std::u32string_view host, std::u32string_view site) {
    return host == site || (host.size() > site.size() && host.ends_with(site) &&
                            host[host.size() - site.size() - 1] == U'.');
}

bool isTracking(std::u32string_view name, std::u32string_view host) {
    static constexpr std::u32string_view kNames[] = {
        U"fbclid",  U"gclid",  U"gbraid",  U"wbraid",  U"dclid",   U"msclkid", U"yclid",    U"twclid",
        U"ttclid",  U"igshid", U"igsh",    U"mc_cid",  U"mc_eid",  U"_ga",     U"_gl",      U"vero_id",
        U"_hsenc",  U"_hsmi",  U"ref_src", U"ref_url", U"mkt_tok", U"oly_enc_id", U"oly_anon_id",
        U"cmpid",   U"ncid",   U"s_cid",   U"yj_r"};
    if (name.starts_with(U"utm_") || std::find(std::begin(kNames), std::end(kNames), name) != std::end(kNames)) {
        return true;
    }
    // Names that mean something else elsewhere.
    static constexpr std::pair<std::u32string_view, std::u32string_view> kOfSites[] = {
        {U"youtube.com", U"si"},       {U"youtube.com", U"feature"}, {U"youtu.be", U"si"},
        {U"youtu.be", U"feature"},     {U"spotify.com", U"si"},      {U"twitter.com", U"s"},
        {U"twitter.com", U"t"},        {U"x.com", U"s"},             {U"x.com", U"t"},
        {U"instagram.com", U"img_index"}, {U"tiktok.com", U"_r"},    {U"tiktok.com", U"_t"},
        {U"aliexpress.com", U"spm"},   {U"aliexpress.com", U"scm"}};
    return std::any_of(std::begin(kOfSites), std::end(kOfSites), [&](const auto &one) {
        return one.second == name && isOfSite(host, one.first);
    });
}

std::u32string withoutTrackingOf(std::u32string_view address) {
    const size_t host = address.find(U"//") + 2, path = std::min(address.find(U'/', host), address.size());
    const std::u32string_view site = address.substr(host, std::min(path, address.find(U'?', host)) - host);
    // https://www.amazon.co.jp/the-name-of-it/dp/B000000000/ref=...
    if (isOfSite(site, U"amazon.co.jp") || isOfSite(site, U"amazon.com")) {
        for (const std::u32string_view mark : {std::u32string_view(U"/dp/"), std::u32string_view(U"/gp/product/")}) {
            const size_t at = address.find(mark, host);
            const size_t id = at + mark.size();
            if (at != address.npos && id + 10 <= address.size() &&
                std::all_of(address.begin() + static_cast<std::ptrdiff_t>(id),
                            address.begin() + static_cast<std::ptrdiff_t>(id + 10), [](char32_t c) {
                                return (c >= U'0' && c <= U'9') || (c >= U'A' && c <= U'Z');
                            }) &&
                (id + 10 == address.size() || address[id + 10] == U'/' || address[id + 10] == U'?')) {
                return std::u32string(address.substr(0, path)) + U"/dp/" + std::u32string(address.substr(id, 10));
            }
        }
    }
    std::u32string_view fragment;
    if (const size_t at = address.find(U'#'); at != address.npos) {
        fragment = address.substr(at);
        address = address.substr(0, at);
    }
    // (What a browser was to look for on the page.)
    if (const size_t at = fragment.find(U":~:"); at != fragment.npos) {
        fragment = fragment.substr(0, at == 1 ? 0 : at);
    }
    const size_t query = address.find(U'?');
    std::u32string out(address.substr(0, query));
    bool first = true;
    for (size_t at = query; at < address.size();) {
        const size_t end = std::min(address.find(U'&', at + 1), address.size());
        const std::u32string_view one = address.substr(at + 1, end - at - 1);
        if (!isTracking(one.substr(0, one.find(U'=')), site)) {
            out += std::exchange(first, false) ? U'?' : U'&';
            out += one;
        }
        at = end;
    }
    return out + std::u32string(fragment);
}

int hexOf(char32_t c) {
    return c >= U'0' && c <= U'9'   ? static_cast<int>(c - U'0')
           : c >= U'a' && c <= U'f' ? static_cast<int>(c - U'a') + 10
           : c >= U'A' && c <= U'F' ? static_cast<int>(c - U'A') + 10
                                    : -1;
}

std::u32string readableOf(std::u32string_view address) {
    std::u32string out;
    for (size_t i = 0; i < address.size();) {
        std::string bytes;
        size_t at = i;
        while (at + 2 < address.size() && address[at] == U'%' && hexOf(address[at + 1]) >= 8 &&
               hexOf(address[at + 2]) >= 0) {
            bytes += static_cast<char>(hexOf(address[at + 1]) * 16 + hexOf(address[at + 2]));
            at += 3;
        }
        if (bytes.empty()) {
            out += address[i++];
            continue;
        }
        const std::u32string text = toU32(bytes);
        // (Not UTF-8, or characters that one does not see: they stay as they are.)
        const bool plain = toU8(text) == bytes && std::none_of(text.begin(), text.end(), [](char32_t c) {
            return c < 0xA1 || c == 0xFFFD || c == U'　' || (c >= 0x2000 && c < 0x2070) || c == 0xFEFF ||
                   U"「」『』（）、。，．"sv.find(c) != std::u32string_view::npos;
        });
        out += plain ? text : std::u32string(address.substr(i, at - i));
        i = at;
    }
    return out;
}

} // namespace

std::u32string markdownTable(std::u32string_view text) {
    const auto rows = cellsOf(text);
    size_t columns = 0;
    for (const auto &row : rows) {
        if (row.size() < 2) {
            return {};
        }
        columns = std::max(columns, row.size());
    }
    if (rows.size() < 2) {
        return {};
    }
    std::u32string out;
    auto add = [&](const std::vector<std::u32string> &row) {
        for (size_t c = 0; c < columns; ++c) {
            out += U"| ";
            for (const char32_t letter : c < row.size() ? trimmed(row[c]) : std::u32string_view()) {
                out += letter == U'|' ? std::u32string(U"\\|")
                       : letter == U'\n' ? std::u32string(U"<br>")
                       : letter == U'\t' ? std::u32string(U" ")
                                         : std::u32string(1, letter);
            }
            out += U" ";
        }
        out += U"|";
    };
    add(rows[0]);
    out += U"\n";
    for (size_t c = 0; c < columns; ++c) {
        // (A column of numbers stands to the right.)
        const bool numbers = std::all_of(rows.begin() + 1, rows.end(), [c](const auto &row) {
            return c < row.size() && isNumber(trimmed(row[c]));
        });
        out += numbers ? U"|---:" : U"|---";
    }
    out += U"|";
    for (size_t r = 1; r < rows.size(); ++r) {
        out += U"\n";
        add(rows[r]);
    }
    return out;
}

std::u32string withoutTracking(std::u32string_view text) { return changeAddresses(text, withoutTrackingOf); }

std::u32string readableAddresses(std::u32string_view text) { return changeAddresses(text, readableOf); }

std::u32string codeBlock(std::u32string_view text) {
    const auto lines = linesOf(text);
    size_t code = 0, written = 0;
    for (const auto &line : lines) {
        const std::u32string_view part = trimmed(line);
        if (part.empty()) {
            continue;
        }
        ++written;
        const bool indented = line.front() == U'\t' || line.starts_with(U"  ");
        const bool ends = std::u32string_view(U";{}(),:>\\").find(part.back()) != std::u32string_view::npos;
        const bool begins = part.starts_with(U"#include") || part.starts_with(U"import ") ||
                            part.starts_with(U"$ ") || part.starts_with(U"//") || part.starts_with(U"#!");
        code += indented || ends || begins ? 1 : 0;
    }
    if (written < 2 || code * 3 < written || text.starts_with(U"```")) {
        return {};
    }
    const std::u32string fence = text.find(U"```") == std::u32string_view::npos ? U"```" : U"````";
    return fence + U"\n" + std::u32string(text) + U"\n" + fence;
}

std::u32string bulletList(std::u32string_view text) {
    std::u32string out;
    size_t items = 0, listed = 0, sentences = 0;
    for (const std::u32string &line : linesOf(text)) {
        std::u32string_view part = trimmed(line);
        if (part.empty()) {
            continue;
        }
        ++items;
        listed += part.starts_with(U"- ") ? 1 : 0;
        sentences += part.back() == U'。' || part.back() == U'．' ? 1 : 0;
        constexpr std::u32string_view kMarks = U"・●○■□◆◇•‣*+-";
        if (kMarks.find(part.front()) != std::u32string_view::npos && part.size() > 1 &&
            (part.front() > 0x7F || isSpace(part[1]))) {
            part = trimmed(part.substr(1));
        }
        // (Paragraphs are no items.)
        constexpr size_t kLong = 80;
        if (part.size() > kLong || part.find(U'\t') != std::u32string_view::npos) {
            return {};
        }
        out += (out.empty() ? U"- " : U"\n- ") + std::u32string(part);
    }
    // (Lines of which only the last one ends a sentence are one that was cut.)
    return items < 2 || listed == items || (sentences > 0 && sentences < items) ? std::u32string() : out;
}

} // namespace aster
