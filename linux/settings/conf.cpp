#include "conf.h"

#include <algorithm>
#include <cctype>
#include <map>

namespace aster {

namespace {

std::string_view trim(std::string_view s) {
    const size_t begin = s.find_first_not_of(" \t\r");
    return begin == std::string_view::npos
               ? std::string_view()
               : s.substr(begin, s.find_last_not_of(" \t\r") - begin + 1);
}

std::string escaped(std::string_view value) {
    if (value.find_first_of(" \t\r\n\\\"") == std::string_view::npos) {
        return std::string(value);
    }
    std::string out = "\"";
    for (const char c : value) {
        if (c == '\\' || c == '"') {
            out += '\\';
            out += c;
        } else if (c == '\n') {
            out += "\\n";
        } else {
            out += c;
        }
    }
    return out + '"';
}

std::string unescaped(std::string_view value) {
    if (value.size() >= 2 && value.front() == '"' && value.back() == '"') {
        value = value.substr(1, value.size() - 2);
    }
    std::string out;
    for (size_t i = 0; i < value.size(); ++i) {
        if (value[i] == '\\' && i + 1 < value.size()) {
            ++i;
            out += value[i] == 'n' ? '\n' : value[i];
        } else {
            out += value[i];
        }
    }
    return out;
}

// The lines, and of the last one of them that sets `key` the number (or that
// of the first section, where one can be put).
struct Lines {
    std::vector<std::string_view> all;
    size_t section = 0;
    size_t found = std::string_view::npos;
};

Lines linesOf(std::string_view text, std::string_view key) {
    Lines lines;
    while (!text.empty()) {
        const size_t end = text.find('\n');
        lines.all.push_back(text.substr(0, end));
        text.remove_prefix(end == std::string_view::npos ? text.size() : end + 1);
    }
    for (; lines.section < lines.all.size(); ++lines.section) {
        const std::string_view line = trim(lines.all[lines.section]);
        if (!line.empty() && line.front() == '[') {
            break;
        }
        const size_t equals = line.find('=');
        if (equals != std::string_view::npos && line.front() != '#' &&
            trim(line.substr(0, equals)) == key) {
            lines.found = lines.section;
        }
    }
    return lines;
}

// What a line is, if it is no comment.
struct Entry {
    std::string_view section; // it begins this one
    std::string_view key;     // or sets this
    std::string_view value;
};

Entry entryOf(std::string_view line) {
    line = trim(line);
    if (line.empty() || line.front() == '#') {
        return {};
    }
    if (line.front() == '[' && line.back() == ']') {
        return {line.substr(1, line.size() - 2), {}, {}};
    }
    const size_t equals = line.find('=');
    return equals == std::string_view::npos
               ? Entry()
               : Entry{{}, trim(line.substr(0, equals)), trim(line.substr(equals + 1))};
}

bool isNumber(std::string_view key) {
    return !key.empty() && std::all_of(key.begin(), key.end(), [](unsigned char c) {
        return std::isdigit(c) != 0;
    });
}

} // namespace

std::optional<std::string> confSetting(std::string_view text, std::string_view key) {
    const Lines lines = linesOf(text, key);
    if (lines.found == std::string_view::npos) {
        return std::nullopt;
    }
    const std::string_view line = lines.all[lines.found];
    return unescaped(trim(line.substr(line.find('=') + 1)));
}

std::string confValue(std::string_view text, std::string_view key) {
    return confSetting(text, key).value_or("");
}

std::string withConfValue(std::string_view text, std::string_view key, std::string_view value) {
    const Lines lines = linesOf(text, key);
    const std::string set = std::string(key) + "=" + escaped(value) + "\n";
    std::string out;
    for (size_t i = 0; i <= lines.all.size(); ++i) {
        if (i == lines.found) {
            out += set;
            continue;
        }
        if (i == lines.section && lines.found == std::string_view::npos) {
            out += set;
        }
        if (i < lines.all.size()) {
            out.append(lines.all[i]) += '\n';
        }
    }
    return out;
}

ConfList confList(std::string_view text, std::string_view section, std::string_view key) {
    const std::string own = std::string(section) + "/" + std::string(key);
    std::map<int, std::string> items;
    bool set = false;
    std::string_view in;
    for (const auto line : linesOf(text, {}).all) {
        const Entry entry = entryOf(line);
        if (!entry.section.empty()) {
            in = entry.section;
            set = set || in == own;
        } else if (in == section && entry.key == key) {
            set = true; // (Convert= is the empty list)
        } else if (in == own && isNumber(entry.key) && entry.key.size() < 5) {
            items[std::stoi(std::string(entry.key))] = unescaped(entry.value);
        }
    }
    if (!set) {
        return std::nullopt;
    }
    std::vector<std::string> out;
    for (auto &[number, item] : items) {
        out.push_back(std::move(item));
    }
    return out;
}

std::string withConfList(std::string_view text, std::string_view section, std::string_view key,
                         const ConfList &items) {
    const std::string own = std::string(section) + "/" + std::string(key);
    const std::string none = std::string(key) + "=\n";
    bool empty = items && items->empty(); // (has yet to be told)
    std::string out;
    std::string_view in;
    for (const auto line : linesOf(text, {}).all) {
        const Entry entry = entryOf(line);
        in = entry.section.empty() ? in : entry.section;
        if (entry.section == own || (in == own && isNumber(entry.key)) ||
            (in == section && entry.key == key)) {
            continue; // as it was
        }
        out.append(line) += '\n';
        if (empty && entry.section == section) {
            out += none;
            empty = false;
        }
    }
    if (!items || (items->empty() && !empty)) {
        return out;
    }
    if (!out.empty() && !out.ends_with("\n\n")) {
        out += '\n';
    }
    if (empty) {
        return out + "[" + std::string(section) + "]\n" + none;
    }
    out += "[" + own + "]\n";
    for (size_t i = 0; i < items->size(); ++i) {
        out += std::to_string(i) + "=" + escaped((*items)[i]) + "\n";
    }
    return out;
}

} // namespace aster
