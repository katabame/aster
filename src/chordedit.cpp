#include "chordedit.h"

#include "utf8.h"

#include <algorithm>
#include <sstream>
#include <utility>

namespace aster {

namespace {

std::string sorted(std::string_view keys) {
    std::string letters(keys);
    std::sort(letters.begin(), letters.end());
    return letters;
}

} // namespace

std::vector<ChordEditor::Line> ChordEditor::linesOf(std::string_view text) {
    if (text.starts_with("\xEF\xBB\xBF")) {
        text.remove_prefix(3);
    }
    std::vector<Line> lines;
    std::istringstream in{std::string(text)};
    for (std::string line; std::getline(in, line);) {
        if (line.ends_with('\r')) {
            line.pop_back();
        }
        Line one{line, {}, {}};
        std::istringstream fields(line);
        fields >> one.keys >> one.kana;
        if (one.keys.starts_with('#')) {
            one.keys.clear();
        }
        lines.push_back(std::move(one));
    }
    return lines;
}

ChordEditor::ChordEditor(std::string_view standard, std::string_view text)
    : standard_(linesOf(standard)), lines_(linesOf(text)),
      carriageReturns_(text.find("\r\n") != std::string_view::npos) {}

std::vector<ChordEditor::Row> ChordEditor::rows() const {
    std::vector<Row> rows;
    for (size_t i = 0; i < lines_.size(); ++i) {
        const Line &line = lines_[i];
        if (line.keys.empty()) {
            continue;
        }
        const auto same = std::find_if(standard_.begin(), standard_.end(), [&](const Line &other) {
            return !other.keys.empty() && sorted(other.keys) == sorted(line.keys);
        });
        rows.push_back({i, line.keys, line.kana,
                        same == standard_.end()     ? State::Added
                        : same->kana == line.kana ? State::Same
                                                  : State::Changed,
                        chordProblem(line.keys, line.kana)});
    }
    return rows;
}

ChordProblem ChordEditor::set(std::optional<size_t> line, const std::string &keys,
                              const std::string &kana) {
    if (const auto problem = chordProblem(keys, kana); problem != ChordProblem::None) {
        return problem;
    }
    for (size_t i = 0; i < lines_.size(); ++i) {
        if (i != line && !lines_[i].keys.empty() && sorted(lines_[i].keys) == sorted(keys)) {
            return ChordProblem::Taken;
        }
    }
    Line changed{keys + "\t" + kana, keys, kana};
    if (line && *line < lines_.size()) {
        lines_[*line] = std::move(changed);
    } else {
        lines_.push_back(std::move(changed));
    }
    return ChordProblem::None;
}

void ChordEditor::remove(size_t line) {
    // (The place stays, so that the others keep their numbers.)
    if (line < lines_.size()) {
        lines_[line] = {"\n", {}, {}};
    }
}

std::string ChordEditor::text() const {
    std::string text;
    for (const Line &line : lines_) {
        if (line.text != "\n") { // (removed)
            text += line.text + (carriageReturns_ ? "\r\n" : "\n");
        }
    }
    return text;
}

std::string ChordEditor::typed(std::string_view keys) const {
    std::string kana;
    for (const Line &line : lines_) {
        if (!line.keys.empty() && sorted(line.keys) == sorted(keys) &&
            chordProblem(line.keys, line.kana) == ChordProblem::None) {
            kana = line.kana; // (the last one counts)
        }
    }
    return kana;
}

std::string chordMessage(ChordProblem problem, const std::string &keys) {
    switch (problem) {
    case ChordProblem::None: return {};
    case ChordProblem::Letters:
        return "押すキーは、2〜8 個の英字にしてください（同じキーは 1 回だけ）。";
    case ChordProblem::Romaji:
        return "「" + keys + "」は、ローマ字の音か、その途中になるので使えません（ka、kan、ky、sh など）。";
    case ChordProblem::Kana:
        return "入るかなは、ひらがなで書いてください。キーは {Space} のように、名前をかっこに入れて書きます。";
    case ChordProblem::Key:
        return "その名前のキーは使えません。{Space}、{Enter}、{Esc}、{BackSpace}、{Control+BackSpace} "
               "のように書いてください。";
    case ChordProblem::Taken: return "「" + keys + "」と同じキーの組が、もうあります。";
    }
    return {};
}

} // namespace aster
