#pragma once

// The settings as the settings windows show them: one table for both systems, that the names
// in fcitx5-configtool are from as well.

#include <span>
#include <string>
#include <string_view>

namespace aster {

// The pages of the windows, in the order of their lists. (Data is one of Linux only, where it
// goes before Other; the installer has the data on Windows.)
enum class SettingsPage {
    Input,
    Conversion,
    Model, // what converts, and how fast
    Candidates,
    Style,
    Notation,
    View,
    Keys,
    Words,
    Blocked,
    Learning,
    Assistant,
    Apps,
    Usage,
    Updates,
    Diagnosis,
    Other,
    Data,
};
const char *nameOf(SettingsPage page);

enum class SettingKind {
    Check,
    Number,
    Text,
    Key,       // one, as Fcitx names it
    Choice,    // one of choicesOf
    KanaInput, // the same, but true or false
    RomajiTable,
    ChordTable,
    KanaLayout,
    ColorScheme,
    Font,
    Color, // "": as the scheme has it
};

struct SettingChoice {
    const char *value; // in the file
    const char *name;
};

struct SettingField {
    SettingsPage page;
    SettingKind kind;
    const char *key;
    const char *label;
    const char *fallback; // the default, as config.ini has it (a check: true or false)
    int min = 0;
    int max = 0;
};

// Those of this system, page by page.
std::span<const SettingField> settingFields();
// nullptr: there is none.
const SettingField *settingField(std::string_view key);
// "": there is none.
std::string settingLabel(std::string_view key);
// What a setting of the kinds Choice, KanaInput and ColorScheme can be, the default first.
std::span<const SettingChoice> choicesOf(const SettingField &field);

// What is wrong with a value that was written into a window, to be shown ("": nothing, or it
// is told elsewhere: a table that cannot be read, say).
std::string settingProblem(const SettingField &field, const std::string &value);

} // namespace aster
