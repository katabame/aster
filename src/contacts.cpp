#include "contacts.h"

#include "kana.h"
#include "letters.h"
#include "utf8.h"

#include <algorithm>
#include <array>
#include <set>
#include <utility>

namespace aster {

namespace {

// N;LANGUAGE=ja;SORT-AS="やまだ,たろう":山田;太郎;;; (the name in capitals)
struct Property {
    std::string name;
    std::vector<std::pair<std::string, std::string>> parameters;
    std::string value;

    bool has(std::string_view text) const { // ENCODING=QUOTED-PRINTABLE, or only the second
        return std::any_of(parameters.begin(), parameters.end(),
                           [&](const auto &one) { return one.second == text || one.first == text; });
    }
    std::string parameter(std::string_view key) const {
        const auto it = std::find_if(parameters.begin(), parameters.end(),
                                     [&](const auto &one) { return one.first == key; });
        return it == parameters.end() ? std::string() : it->second;
    }
};

std::string capitals(std::string_view text) {
    std::string out(text);
    for (char &c : out) {
        c = c >= 'a' && c <= 'z' ? static_cast<char>(c - 0x20) : c;
    }
    return out;
}

// The lines, with those that were folded in one.
std::vector<std::string> linesOf(std::string_view text) {
    std::vector<std::string> lines;
    for (size_t begin = 0; begin < text.size();) {
        const size_t end = std::min(text.find('\n', begin), text.size());
        std::string_view line = text.substr(begin, end - begin);
        begin = end + 1;
        if (line.ends_with('\r')) {
            line.remove_suffix(1);
        }
        const bool quoted = !lines.empty() && lines.back().ends_with('=') &&
                            capitals(lines.back().substr(0, lines.back().find(':'))).find("QUOTED-PRINTABLE") !=
                                std::string::npos;
        if (quoted) {
            lines.back().pop_back();
            lines.back() += line;
        } else if (!lines.empty() && (line.starts_with(' ') || line.starts_with('\t'))) {
            lines.back() += line.substr(1);
        } else {
            lines.emplace_back(line);
        }
    }
    return lines;
}

std::optional<Property> propertyOf(const std::string &line) {
    // (The colon before the value is not one between quotation marks.)
    std::vector<std::string> parts(1);
    size_t at = 0;
    for (bool quoted = false; at < line.size() && (quoted || line[at] != ':'); ++at) {
        if (line[at] == '"') {
            quoted = !quoted;
        } else if (line[at] == ';' && !quoted) {
            parts.emplace_back();
        } else {
            parts.back() += line[at];
        }
    }
    if (at >= line.size()) {
        return std::nullopt;
    }
    Property out;
    out.name = capitals(parts[0]);
    if (const size_t group = out.name.find('.'); group != std::string::npos) { // (item1.ORG)
        out.name.erase(0, group + 1);
    }
    for (size_t i = 1; i < parts.size(); ++i) {
        const size_t equals = parts[i].find('=');
        const std::string key = capitals(parts[i].substr(0, equals));
        std::string value = equals == std::string::npos ? std::string() : parts[i].substr(equals + 1);
        out.parameters.emplace_back(key, key == "SORT-AS" ? value : capitals(value));
    }
    out.value = line.substr(at + 1);
    return out;
}

std::string fromQuotedPrintable(const std::string &text) {
    std::string out;
    for (size_t i = 0; i < text.size(); ++i) {
        auto digit = [&](size_t at) {
            const char c = at < text.size() ? text[at] : '\0';
            return c >= '0' && c <= '9' ? c - '0' : c >= 'A' && c <= 'F' ? c - 'A' + 10 : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
        };
        if (text[i] == '=' && digit(i + 1) >= 0 && digit(i + 2) >= 0) {
            out += static_cast<char>(digit(i + 1) * 16 + digit(i + 2));
            i += 2;
        } else {
            out += text[i];
        }
    }
    return out;
}

// The parts of a value between semicolons (or what else is between them), without the signs before
// those that are in them.
std::vector<std::string> partsOf(const std::string &value, char between) {
    std::vector<std::string> parts(1);
    for (size_t i = 0; i < value.size(); ++i) {
        if (value[i] == '\\' && i + 1 < value.size()) {
            const char next = value[++i];
            parts.back() += next == 'n' || next == 'N' ? ' ' : next;
        } else if (value[i] == between) {
            parts.emplace_back();
        } else {
            parts.back() += value[i];
        }
    }
    for (std::string &part : parts) {
        const size_t first = part.find_first_not_of(" \t");
        part = first == std::string::npos ? std::string() : part.substr(first, part.find_last_not_of(" \t") - first + 1);
    }
    return parts;
}

std::string partAt(const std::vector<std::string> &parts, size_t at) {
    return at < parts.size() ? parts[at] : std::string();
}

// A reading in hiragana, whatever kana it was written in (empty: it is none).
std::string readingOf(const std::string &written) {
    std::u32string kana = katakanaToHiragana(toFullWidthKana(toU32(written)));
    std::erase_if(kana, [](char32_t c) { return c == U' ' || c == U'　' || c == U'・'; });
    const bool all = !kana.empty() && std::all_of(kana.begin(), kana.end(), [](char32_t c) {
        return (c >= U'ぁ' && c <= U'ゔ') || c == U'ー';
    });
    return all ? toU8(kana) : std::string();
}

bool isKana(const std::string &text) { return !readingOf(text).empty(); }

// 山田 太郎 in one field: as many parts as its reading has.
std::vector<std::string> wordsOf(const std::string &text) {
    std::u32string plain = toU32(text);
    std::replace(plain.begin(), plain.end(), U'　', U' ');
    std::vector<std::string> out;
    for (const std::string &part : partsOf(toU8(plain), ' ')) {
        if (!part.empty()) {
            out.push_back(part);
        }
    }
    return out;
}

} // namespace

std::optional<Contacts>
readContacts(std::string_view bytes,
             const std::function<std::optional<std::string>(const std::string &)> &shiftJis) {
    auto decoded = decodeText(bytes);
    if (!decoded && shiftJis) {
        decoded = shiftJis(std::string(bytes));
    }
    if (!decoded) {
        return std::nullopt;
    }
    Contacts out;
    std::set<std::pair<std::string, std::string>> there;
    auto add = [&](const std::string &reading, const std::string &text, const char *pos) {
        // (What is written in kana needs no word: 桜 would be さくら everywhere.)
        if (!reading.empty() && !text.empty() && !isKana(text) && there.emplace(reading, text).second) {
            out.words.push_back({reading, text, pos, "連絡先"});
        }
    };
    std::array<std::string, 2> name, reading; // 姓, 名
    std::string organization, organizationReading, sorted;
    bool within = false, any = false;
    for (const std::string &line : linesOf(*decoded)) {
        auto property = propertyOf(line);
        if (!property) {
            continue;
        }
        const std::string what = capitals(property->value);
        if (property->name == "BEGIN" && what == "VCARD") {
            within = any = true;
            name = reading = {};
            organization = organizationReading = sorted = {};
            continue;
        }
        if (!within) {
            continue;
        }
        if (property->name == "END" && what == "VCARD") {
            within = false;
            // (Some have all of the reading in one.)
            if (const auto parts = wordsOf(sorted); reading[0].empty() && reading[1].empty() && !parts.empty()) {
                if (parts.size() == 2) {
                    reading = {readingOf(parts[0]), readingOf(parts[1])};
                } else if (parts.size() == 1 && name[1].empty()) {
                    reading[0] = readingOf(parts[0]);
                }
            }
            ++out.people;
            add(reading[0], name[0], "姓");
            add(reading[1], name[1], "名");
            add(organizationReading, organization, "組織");
            out.unread += (reading[0].empty() && !name[0].empty() && !isKana(name[0]) &&
                           std::any_of(name[0].begin(), name[0].end(), [](char c) { return static_cast<unsigned char>(c) >= 0x80; }))
                              ? 1
                              : 0;
            continue;
        }
        if (property->has("QUOTED-PRINTABLE")) {
            property->value = fromQuotedPrintable(property->value);
            const std::string charset = property->parameter("CHARSET");
            if (shiftJis && (charset == "SHIFT_JIS" || charset == "SHIFT-JIS" || charset == "CP932")) {
                property->value = shiftJis(property->value).value_or("");
            }
            if (!decodeText(property->value)) {
                continue;
            }
        }
        const std::string &value = property->value;
        const auto sortAs = partsOf(property->parameter("SORT-AS"), ',');
        if (property->name == "N") {
            const auto parts = partsOf(value, ';');
            name = {partAt(parts, 0), partAt(parts, 1)};
            for (size_t i = 0; i < 2; ++i) {
                reading[i] = reading[i].empty() ? readingOf(partAt(sortAs, i)) : reading[i];
            }
        } else if (property->name == "X-PHONETIC-LAST-NAME") {
            reading[0] = readingOf(partAt(partsOf(value, ';'), 0));
        } else if (property->name == "X-PHONETIC-FIRST-NAME") {
            reading[1] = readingOf(partAt(partsOf(value, ';'), 0));
        } else if (property->name == "SOUND" && property->has("X-IRMC-N")) { // (of phones of Japan)
            const auto parts = partsOf(value, ';');
            if (parts.size() > 1) {
                reading = {readingOf(partAt(parts, 0)), readingOf(partAt(parts, 1))};
            } else {
                sorted = value;
            }
        } else if (property->name == "SORT-STRING") {
            sorted = partAt(partsOf(value, ';'), 0);
        } else if (property->name == "ORG") {
            organization = partAt(partsOf(value, ';'), 0);
            organizationReading = organizationReading.empty() ? readingOf(partAt(sortAs, 0)) : organizationReading;
        } else if (property->name == "X-PHONETIC-ORG" || property->name == "X-PHONETIC-ORGANIZATION") {
            organizationReading = readingOf(partAt(partsOf(value, ';'), 0));
        }
    }
    return any ? std::optional(std::move(out)) : std::nullopt;
}

std::string dictionaryText(const std::vector<UserWord> &words, std::string_view title) {
    std::string out = "# " + std::string(title) + "\n";
    for (const UserWord &word : words) {
        out += word.reading + "\t" + word.text + "\t" + word.pos + "\t" + word.comment + "\n";
    }
    return out;
}

} // namespace aster
