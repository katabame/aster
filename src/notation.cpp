#include "notation.h"

#include "dictionary.h"
#include "kana.h"
#include "lattice.h"
#include "utf8.h"

#include <algorithm>
#include <charconv>
#include <fstream>
#include <iterator>

namespace aster {

namespace {

bool startsWith(std::string_view text, std::string_view start) {
    return text.substr(0, start.size()) == start;
}

std::vector<std::string_view> fieldsOf(std::string_view line) {
    std::vector<std::string_view> fields;
    while (true) {
        const size_t tab = line.find('\t');
        fields.push_back(line.substr(0, tab));
        if (tab == std::string_view::npos) {
            return fields;
        }
        line.remove_prefix(tab + 1);
    }
}

// Whether the dictionary has the word, of such a part of speech.
bool isWord(const SegmentData &data, const std::string &reading, const std::string &text,
            const std::string &pos) {
    const auto entries = data.dictionary->lookup(reading, 1000);
    return std::any_of(entries.begin(), entries.end(), [&](const Dictionary::Entry &entry) {
        int lid = -1;
        std::from_chars(entry.extra.data(), entry.extra.data() + entry.extra.size(), lid);
        return entry.word == text && startsWith(data.connection->posName(lid), pos);
    });
}

} // namespace

bool Notation::load(const std::string &path) {
    std::ifstream in(pathFromUtf8(path), std::ios::binary);
    return in && assign(std::string((std::istreambuf_iterator<char>(in)),
                                    std::istreambuf_iterator<char>()));
}

bool Notation::assign(std::string_view text) {
    groups_.clear();
    active_ = false;
    while (!text.empty()) {
        const size_t end = text.find('\n');
        std::string_view line = text.substr(0, end);
        text.remove_prefix(end == std::string_view::npos ? text.size() : end + 1);
        if (!line.empty() && line.back() == '\r') {
            line.remove_suffix(1);
        }
        const auto fields = fieldsOf(line);
        if (startsWith(line, "#") || fields.size() < 5 || fields[0].empty()) {
            continue;
        }
        Group group{std::string(fields[0]), std::string(fields[1]), fields[2] == "whole", {}, {}};
        for (size_t i = 3; i < fields.size(); ++i) {
            const size_t equals = fields[i].find('=');
            if (equals != std::string_view::npos && equals > 0 && equals + 1 < fields[i].size()) {
                group.forms.push_back({std::string(fields[i].substr(0, equals)),
                                       std::string(fields[i].substr(equals + 1))});
            }
        }
        if (group.forms.size() > 1) {
            groups_.push_back(std::move(group));
        }
    }
    return !groups_.empty();
}

void Notation::prefer(std::string_view setting) {
    active_ = false;
    for (auto &group : groups_) {
        group.preferred.reset();
    }
    std::u32string name;
    std::vector<std::string> names;
    for (const char32_t c : toU32(std::string(setting)) + U",") {
        if (c != U',' && c != U'、' && c != U'，' && c != U' ' && c != U'　' && c != U'\t') {
            name += c;
            continue;
        }
        names.push_back(toU8(name));
        name.clear();
    }
    // (良い is a form of いい and of よい: either of those says more.)
    auto isShared = [this](const std::string &wanted) {
        return std::count_if(groups_.begin(), groups_.end(), [&](const Group &group) {
                   return std::any_of(group.forms.begin(), group.forms.end(),
                                      [&](const Form &form) { return form.name == wanted; });
               }) > 1;
    };
    std::stable_partition(names.begin(), names.end(), isShared);
    for (const auto &wanted : names) {
        for (auto &group : groups_) {
            for (size_t i = 0; i < group.forms.size(); ++i) {
                if (group.forms[i].name == wanted) {
                    group.preferred = i;
                    active_ = true;
                }
            }
        }
    }
}

std::string Notation::settingWith(size_t group, std::optional<size_t> form) const {
    std::string names;
    std::vector<std::string> seen; // (良い is a form of two words)
    for (size_t i = 0; i < groups_.size(); ++i) {
        const auto chosen = i == group ? form : groups_[i].preferred;
        if (!chosen || *chosen >= groups_[i].forms.size()) {
            continue;
        }
        const std::string &name = groups_[i].forms[*chosen].name;
        if (std::find(seen.begin(), seen.end(), name) == seen.end()) {
            names += (names.empty() ? "" : ", ") + name;
            seen.push_back(name);
        }
    }
    return names;
}

std::string Notation::apply(const std::string &text, std::u32string_view reading,
                            const SegmentData &data) const {
    if (!active_) {
        return text;
    }
    const std::u32string text32 = toU32(text);
    std::string out;
    for (const auto &word : alignWords(text32, reading, data)) {
        std::string part = toU8(text32.substr(word.textBegin, word.textEnd - word.textBegin));
        const std::string kana =
            toU8(katakanaToHiragana(reading.substr(word.begin, word.end - word.begin)));
        const std::string &pos = data.connection->posName(word.lid);
        for (const auto &group : groups_) {
            if (!group.preferred || !word.known || word.user || !startsWith(pos, group.pos) ||
                !(group.whole ? kana == group.reading : startsWith(kana, group.reading))) {
                continue;
            }
            const Form &preferred = group.forms[*group.preferred];
            const auto form =
                std::find_if(group.forms.begin(), group.forms.end(), [&](const Form &f) {
                    return group.whole ? part == f.stem : startsWith(part, f.stem);
                });
            if (form == group.forms.end() || form->stem == preferred.stem ||
                startsWith(part, preferred.stem)) {
                continue;
            }
            // (なつかしい begins with the な of ない, too.)
            std::string written = preferred.stem + part.substr(form->stem.size());
            if (isWord(data, kana, written, group.pos)) {
                part = std::move(written);
                break;
            }
        }
        out += part;
    }
    return out.empty() ? text : out;
}

void Notation::applyTo(std::vector<std::string> &candidates, std::u32string_view reading,
                       const SegmentData &data) const {
    if (!active_) {
        return;
    }
    std::vector<std::string> out;
    auto add = [&out](std::string text) {
        if (std::find(out.begin(), out.end(), text) == out.end()) {
            out.push_back(std::move(text));
        }
    };
    for (size_t i = 0; i < candidates.size(); ++i) {
        add(apply(candidates[i], reading, data));
        if (i == 0) {
            add(candidates[i]);
        }
    }
    for (auto &text : candidates) {
        add(std::move(text)); // (none is lost)
    }
    candidates = std::move(out);
}

} // namespace aster
