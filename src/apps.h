#pragma once

#include "keymap.h"

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace aster {

struct SessionConfig;

// Whether a list of applications (names separated by commas or spaces; a
// name that has spaces itself stands between commas) has
// the program, given by its name or path. Case and ".exe" do not matter, and
// the last part of a name such as org.mozilla.firefox will do.
bool listsApp(std::string_view list, std::string_view program);

// The profile given to a program in a list such as
// "foot, code = 山田/エンジニア; thunderbird = 山田/営業" (empty: none there).
// nullopt when the program is not in it.
std::optional<std::string> profileFor(std::string_view list, std::string_view program);

// Changes the settings for a program as a list such as
// "WINWORD.EXE = Punctuation=，．, AlnumWidth=full; foot, kitty = LiveConversion=false"
// has them for it (the last one, if it has one twice).
void applyAppSettings(std::string_view list, std::string_view program, SessionConfig &config);
// What cannot be read in such a list: settings that there are not, or that
// cannot be changed for one application, and values that they do not have.
std::vector<std::string> unknownAppSettings(std::string_view list);
// Those that can: "Punctuation, AlnumWidth, ...".
std::string appSettingNames();

// Whether a key of an action is left to the program, which has it for
// something of its own: Excel selects the visible cells with Alt+;.
bool leavesKey(KeyAction action, const KeyBinding &key, std::string_view program);

// Whether the program is a terminal, by its name (on Linux many tell it themselves).
bool isTerminal(std::string_view program);
// Whether it is Discord (or another program for it).
bool isDiscord(std::string_view program);

// Whether the program is in the list of those where a command is typed as it is (設定
// CommandApps), in which "terminal" stands for all terminals.
bool takesCommands(std::string_view list, std::string_view program, bool terminal);

// What a field is for, where it is not Japanese that is typed in it.
enum class FieldKind { Other, Email, Phone, Number, Url };
// Whether such a field starts off (設定 AsciiFields: email, tel, number, url).
bool startsOffIn(std::string_view list, FieldKind kind);

// Turns the input method off in such a field, and on again after it: unless the user turned it
// on there, or had it off before.
class FieldSwitch {
public:
    // The caret is in a field that starts off, or in another one. `on`: as it is now. What to
    // turn it to (nullopt: it stays).
    std::optional<bool> enter(bool startsOff, bool on);

private:
    bool within_ = false; // such a field
    bool turnedOff_ = false;
};

} // namespace aster
