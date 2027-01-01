#pragma once

#include "notation.h"
#include "sessionsettings.h"

#include <cstddef>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace aster {

// A change of how things are written, for a settings window to show, and to make if it is chosen:
// one of the words of notation.tsv, the long vowel at the end of サーバー, or a setting.
struct StyleChange {
    std::optional<size_t> group; // of Notation::groups(),
    std::optional<size_t> form;  // and of that (none: as it comes)
    std::optional<OwnNotation::LongVowel> longVowel;
    std::string setting;
    std::string value;
    // As it is shown.
    std::string name;
    std::string now;
    std::string then;
    std::string why; // 11 of 12 times (of what was learned)
};

// Ways to write that go together.
struct WritingStyle {
    const char *name;  // 公用文
    const char *about; // what it follows
};
const std::vector<WritingStyle> &writingStyles();
// What changes with one of them.
std::vector<StyleChange> changesForStyle(size_t style, const SettingValue &setting,
                                         const Notation &notation, const OwnNotation &own);

// Something that was learned.
struct WrittenText {
    std::string reading;
    std::string text;
    size_t times = 1;
};
// How someone nearly always writes, where that is not set yet: at least 3 times, and 4 of 5.
std::vector<StyleChange> changesByTexts(const std::vector<WrittenText> &written,
                                        const SettingValue &setting, const Notation &notation,
                                        const OwnNotation &own, const SegmentData &data);

// What the files have after the changes: the settings that are others, and the own spellings, if
// those are.
struct StyleResult {
    std::map<std::string, std::string> settings;
    std::optional<OwnNotation> own;
};
StyleResult withStyleChanges(const std::vector<StyleChange> &changes, Notation notation,
                             OwnNotation own);

} // namespace aster
