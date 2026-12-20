#include "romajiedit.h"

#include "utf8.h"

#include <algorithm>

namespace aster {

namespace {

// In a comment at the start of the file: what it was made from.
constexpr std::string_view kStandardLine = "# base: standard";
constexpr std::string_view kAzikLine = "# base: azik";

constexpr const char *kVowels[] = {"a", "i", "u", "e", "o"};

bool isVowel(const std::string &keys) {
    return std::find(std::begin(kVowels), std::end(kVowels), keys) != std::end(kVowels);
}

std::string lineOf(const RomajiRule &rule) {
    return rule.keys + '\t' + rule.kana + (rule.next.empty() ? "" : '\t' + rule.next) + '\n';
}

} // namespace

RomajiEditor::RomajiEditor(std::string_view azik) : standard_(rulesOf(RomajiTable::standard())) {
    if (const auto table = RomajiTable::parse(azik)) {
        azik_ = rulesOf(*table);
    }
    start(Base::Standard);
}

RomajiEditor::Rules RomajiEditor::rulesOf(const RomajiTable &table) {
    Rules rules;
    for (auto &rule : table.rules()) {
        const std::string keys = rule.keys;
        rules.emplace(keys, std::move(rule));
    }
    return rules;
}

const RomajiEditor::Rules &RomajiEditor::original() const {
    return base_ == Base::Standard ? standard_ : base_ == Base::Azik ? azik_ : none_;
}

bool RomajiEditor::start(Base base) {
    if (base == Base::None || (base == Base::Azik && azik_.empty())) {
        return false;
    }
    base_ = base;
    rules_ = original();
    return true;
}

bool RomajiEditor::open(std::string_view text, int *skipped) {
    const auto table = RomajiTable::parse(text);
    if (!table) {
        return false;
    }
    base_ = table->standsAlone() ? Base::None : Base::Standard;
    int unusable = 0;
    while (!text.empty()) {
        const size_t end = text.find('\n');
        std::string_view line = text.substr(0, end);
        text.remove_prefix(end == std::string_view::npos ? text.size() : end + 1);
        if (!line.empty() && line.back() == '\r') {
            line.remove_suffix(1);
        }
        if (line == kStandardLine) {
            base_ = Base::Standard;
        } else if (line == kAzikLine && !azik_.empty()) {
            base_ = Base::Azik;
        }
        unusable += line.find('\t') != std::string_view::npos &&
                    romajiProblem(parseRomajiRule(line)) != RomajiProblem::None;
    }
    rules_ = rulesOf(*table);
    if (skipped) {
        *skipped = unusable;
    }
    return true;
}

std::vector<RomajiEditor::Row> RomajiEditor::rows() const {
    const Rules &before = original();
    std::map<std::string, Row> all;
    for (const auto &[keys, rule] : before) {
        all[keys] = {rule, State::Removed};
    }
    for (const auto &[keys, rule] : rules_) {
        const auto it = before.find(keys);
        all[keys] = {rule, base_ == Base::None  ? State::Same
                           : it == before.end() ? State::Added
                           : it->second == rule ? State::Same
                                                : State::Changed};
    }
    std::vector<Row> rows;
    for (auto &[keys, row] : all) {
        rows.push_back(std::move(row));
    }
    return rows;
}

RomajiEditor::Result RomajiEditor::set(const std::string &old, const RomajiRule &rule) {
    if (rule.kana.find_first_of("\t\r\n") != std::string::npos ||
        romajiProblem(rule) != RomajiProblem::None) {
        return Result::Problem;
    }
    // (As it is read from the file: ヴ is ゔ.)
    const RomajiRule now = parseRomajiRule(rule.keys + '\t' + rule.kana + '\t' + rule.next);
    if (now.keys != old) {
        if (rules_.count(now.keys)) {
            return Result::Taken;
        }
        if (isVowel(old)) {
            return Result::Vowel;
        }
        rules_.erase(old);
    }
    rules_[now.keys] = now;
    return Result::Ok;
}

RomajiEditor::Result RomajiEditor::remove(const std::string &keys) {
    if (isVowel(keys)) {
        return Result::Vowel;
    }
    rules_.erase(keys);
    return Result::Ok;
}

void RomajiEditor::restore(const std::string &keys) {
    if (base_ == Base::None) {
        return;
    }
    if (const auto it = original().find(keys); it != original().end()) {
        rules_[keys] = it->second;
    } else {
        rules_.erase(keys);
    }
}

bool RomajiEditor::changed() const { return rules_ != original(); }

std::string RomajiEditor::text() const {
    if (base_ == Base::Standard) {
        std::string lines;
        bool whole = std::all_of(std::begin(kVowels), std::end(kVowels), [this](const char *vowel) {
            return rules_.at(vowel) != standard_.at(vowel); // (they would stand alone)
        });
        for (const auto &row : rows()) {
            whole = whole || row.state == State::Removed;
            if (row.state != State::Same) {
                lines += lineOf(row.rule);
            }
        }
        if (!whole) {
            return std::string(kStandardLine) + '\n' + lines;
        }
    }
    const std::string_view line = base_ == Base::Standard ? kStandardLine
                                  : base_ == Base::Azik   ? kAzikLine
                                                          : std::string_view();
    return (line.empty() ? "" : std::string(line) + '\n') + allText();
}

std::string RomajiEditor::allText() const {
    std::string lines;
    for (const auto &[keys, rule] : rules_) {
        lines += lineOf(rule);
    }
    return lines;
}

std::string RomajiEditor::typed(std::string_view keys) const {
    const auto table = RomajiTable::parse(text());
    const RomajiTable &used = table ? *table : RomajiTable::standard(); // (nothing changed)
    std::u32string out;
    std::string pending;
    for (const char c : keys) {
        if (c > 0x20 && c < 0x7F) {
            out += used.feed(pending, c);
        }
    }
    return toU8(out + used.flush(pending));
}

std::string romajiMessage(RomajiEditor::Result result, const RomajiRule &rule) {
    switch (result) {
    case RomajiEditor::Result::Ok: return {};
    case RomajiEditor::Result::Taken:
        return "「" + rule.keys + "」の規則はもうあります。そちらを編集してください。";
    case RomajiEditor::Result::Vowel:
        return "a、i、u、e、o の規則は、出力を変えられますが、なくすことはできません。";
    case RomajiEditor::Result::Problem: break;
    }
    switch (romajiProblem(rule)) {
    case RomajiProblem::NoKeys: return "入力するキーを書いてください。";
    case RomajiProblem::Keys:
        return "「入力」には、半角の英小文字、数字、記号だけが使えます（空白は使えません）。";
    case RomajiProblem::Nothing: return "「出力」を書いてください。";
    case RomajiProblem::Next:
        return "「次の入力」には、半角の英数字と記号だけが使えます（空白は使えません）。";
    case RomajiProblem::LongNext: return "「次の入力」は、「入力」より短くしてください。";
    case RomajiProblem::None: break;
    }
    return "「出力」に使えない文字があります。";
}

} // namespace aster
