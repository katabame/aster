#pragma once

// The keys of other input methods, for those who are used to them: what differs from the default
// ones, by the key tables that Mozc has for the styles of MS-IME and ATOK. Keys that do what Aster
// does not know are left out.

#include "keymap.h"
#include "sessionsettings.h"

#include <string>
#include <utility>
#include <vector>

namespace aster {

struct KeyPreset {
    const char *name; // MS-IME 風
    const char *about;
    std::vector<std::pair<KeyAction, const char *>> keys;
};
// (The first is that of Aster, which changes nothing.)
const std::vector<KeyPreset> &keyPresets();

// The settings of one ("KeyCommit" and its keys; "": the default ones), for all actions whose
// keys one of them changes.
std::vector<std::pair<std::string, std::string>> settingsOf(const KeyPreset &preset);

// What it would change, as it is shown: 確定, Return, Return Control+m. (Nothing: it is in use.)
struct KeyChange {
    std::string setting; // KeyCommit
    std::string action;
    std::string before, after;
};
std::vector<KeyChange> keyChanges(const SettingValue &now, const KeyPreset &preset);

} // namespace aster
