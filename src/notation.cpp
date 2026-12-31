#include "notation.h"

#include "dictionary.h"
#include "furigana.h"
#include "kana.h"
#include "lattice.h"
#include "utf8.h"

#include <algorithm>
#include <charconv>
#include <iterator>

namespace aster {

namespace {

bool startsWith(std::string_view text, std::string_view start) {
    return text.substr(0, start.size()) == start;
}

// Whether the name of a part of speech begins as one of these (separated by |).
bool isOneOf(std::string_view name, std::string_view starts) {
    while (true) {
        const size_t end = starts.find('|');
        if (startsWith(name, starts.substr(0, end))) {
            return true;
        }
        if (end == std::string_view::npos) {
            return false;
        }
        starts.remove_prefix(end + 1);
    }
}

// Whether ない after this only ends it (本ではない, 高くない): it is written in
// kana then, also by those who write お金が無い.
bool takesEnding(std::u32string_view before) {
    static constexpr std::u32string_view kEnds[] = {U"で", U"では", U"でも", U"じゃ",
                                                    U"く", U"くは", U"くも"};
    return std::any_of(std::begin(kEnds), std::end(kEnds),
                       [&](const auto end) { return before.ends_with(end); });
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

// Whether the dictionary has the word, of one of these parts of speech.
bool isWord(const SegmentData &data, const std::string &reading, const std::string &text,
            const std::string &pos) {
    const auto entries = data.dictionary->lookup(reading, 1000);
    return std::any_of(entries.begin(), entries.end(), [&](const Dictionary::Entry &entry) {
        int lid = -1;
        std::from_chars(entry.extra.data(), entry.extra.data() + entry.extra.size(), lid);
        return entry.word == text && isOneOf(data.connection->posName(lid), pos);
    });
}

// Written only so, whatever is preferred.
bool isSetPhrase(std::string_view word) { return word == "いい加減" || word == "いい迷惑"; }

// Whether some other spelling of the group's may be in the word.
bool mayHave(const Notation::Group &group, const std::string &word, const std::string &reading) {
    return group.preferred && reading.find(group.reading) != std::string::npos &&
           std::any_of(group.forms.begin(), group.forms.end(), [&](const auto &form) {
               return form.stem != group.forms[*group.preferred].stem &&
                      word.find(form.stem) != std::string::npos;
           });
}

// The word (one, not several) with the spelling the group prefers.
std::string respelled(const Notation::Group &group, std::string word, const std::string &reading,
                      int lid, std::u32string_view before, std::u32string_view after,
                      const SegmentData &data) {
    const std::string &name = data.connection->posName(lid);
    const std::string &stem = group.forms[*group.preferred].stem;
    // At its end, of the parts of speech for that: 私達, それ程.
    if (!group.ending.empty() && isOneOf(name, group.ending) && reading.ends_with(group.reading)) {
        for (const auto &form : group.forms) {
            if (form.stem == stem || word.size() <= form.stem.size() || !word.ends_with(form.stem)) {
                continue;
            }
            std::string written = word.substr(0, word.size() - form.stem.size()) + stem;
            if (isWord(data, reading, written, group.ending)) {
                return written;
            }
        }
    }
    if (!isOneOf(name, group.pos) ||
        !(group.whole ? reading == group.reading : startsWith(reading, group.reading))) {
        return word;
    }
    const auto form = std::find_if(group.forms.begin(), group.forms.end(), [&](const auto &f) {
        return group.whole ? word == f.stem : startsWith(word, f.stem);
    });
    if (form == group.forms.end() || form->stem == stem || startsWith(word, stem)) {
        return word;
    }
    // (良化 is another word than 良い.)
    if (!group.whole && hasKanji(after.substr(0, 1)) && toU32(word).size() == 1) {
        return word;
    }
    if (group.reading == "な" && stem != group.reading && takesEnding(before)) {
        return word;
    }
    // (なつかしい begins with the な of ない, too.)
    std::string written = stem + word.substr(form->stem.size());
    return isWord(data, reading, written, group.pos) ? written : word;
}

} // namespace

Notation Notation::preferring(Group group, size_t form) {
    Notation out;
    group.preferred = form;
    out.groups_.push_back(std::move(group));
    out.active_ = true;
    return out;
}

bool Notation::load(const std::string &path) {
    const auto text = fileContents(pathFromUtf8(path));
    return text && assign(*text);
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
        const size_t plus = std::min(fields[2].find('+'), fields[2].size());
        Group group;
        group.reading = fields[0];
        group.pos = fields[1];
        group.whole = fields[2].substr(0, plus) == "whole";
        group.ending = fields[2].substr(std::min(plus + 1, fields[2].size()));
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

std::string Notation::applyToWord(std::string word, const std::string &reading, int lid, int rid,
                                  std::u32string_view before, std::u32string_view after,
                                  const SegmentData &data) const {
    auto mayChange = [&] {
        return !isSetPhrase(word) &&
               std::any_of(groups_.begin(), groups_.end(),
                           [&](const Group &group) { return mayHave(group, word, reading); });
    };
    if (!mayChange()) {
        return word;
    }
    for (const auto &group : groups_) {
        if (mayHave(group, word, reading)) {
            word = respelled(group, std::move(word), reading, lid, before, after, data);
        }
    }
    // Many words of the dictionary are several: each of them on its own.
    // (Names stay as they are, also those that count as nouns: こども家庭庁.)
    if (!mayChange() || word.find("こども") != std::string::npos ||
        data.connection->posName(lid).find("固有名詞") != std::string::npos) {
        return word;
    }
    const std::u32string text = toU32(word), said = toU32(reading);
    const std::u32string_view whole = text;
    std::string out;
    for (const auto &part : partsOf(text, said, lid, rid, data)) {
        out += applyToWord(
            toU8(whole.substr(part.textBegin, part.textEnd - part.textBegin)),
            toU8(std::u32string_view(said).substr(part.begin, part.end - part.begin)), part.lid,
            part.rid, std::u32string(before) + text.substr(0, part.textBegin),
            text.substr(part.textEnd) + std::u32string(after), data);
    }
    return out.empty() ? word : out;
}

std::string Notation::apply(const std::string &text, std::u32string_view reading,
                            const SegmentData &data) const {
    if (!active()) {
        return text;
    }
    const std::u32string text32 = toU32(text);
    const std::u32string_view whole = text32;
    std::u32string out;
    OwnNotation::Words words;
    for (const auto &word : alignWords(text32, reading, data)) {
        const std::string part = toU8(whole.substr(word.textBegin, word.textEnd - word.textBegin));
        const std::string kana =
            toU8(katakanaToHiragana(reading.substr(word.begin, word.end - word.begin)));
        const size_t begin = out.size();
        out += toU32(active_ && word.known && !word.user
                         ? applyToWord(part, kana, word.lid, word.rid,
                                       whole.substr(0, word.textBegin), whole.substr(word.textEnd),
                                       data)
                         : part);
        words.push_back({begin, out.size(), toU32(kana)});
    }
    if (out.empty()) {
        out = text32;
    }
    out = inNumberStyle(out, words, numbers_);
    return toU8(own_.apply(out, words));
}

void Notation::applyTo(std::vector<std::string> &candidates, std::u32string_view reading,
                       const SegmentData &data) const {
    if (!active()) {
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
