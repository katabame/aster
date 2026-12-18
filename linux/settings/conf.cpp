#include "conf.h"

#include <vector>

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

} // namespace

std::string confValue(std::string_view text, std::string_view key) {
    const Lines lines = linesOf(text, key);
    if (lines.found == std::string_view::npos) {
        return {};
    }
    const std::string_view line = lines.all[lines.found];
    return unescaped(trim(line.substr(line.find('=') + 1)));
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

} // namespace aster
