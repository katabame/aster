#pragma once

#include "session.h"

#include <functional>
#include <string>

namespace aster {

// What a file of settings (or a window of them) has: the value of a setting ("": as by default).
using SettingValue = std::function<std::string(const std::string &key)>;

// The settings of a session that are a value each, by their names in the documents. Those that
// are in files of their own (tables, layouts), the keys, and what depends on the application
// are for the caller.
void readSettings(const SettingValue &value, SessionConfig &config);

// How symbols are written (Symbols, HalfWidthSymbols, WaveDash), once the caller has set the
// romaji table: they are other keys of that (setSymbols).
void readSymbols(const SettingValue &value, SessionConfig &config);

} // namespace aster
