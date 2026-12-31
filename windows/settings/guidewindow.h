#pragma once

#include "guide.h"

#include <windows.h>

#include <functional>
#include <map>
#include <string>

namespace aster::win {

// The first settings (Guide), a page a subject, with a field to try them in, modal. `config`
// makes the settings of a session of those that a guide has. What was chosen in the end is
// returned (empty: nothing, or it was closed).
std::map<std::string, std::string>
openGuide(HWND owner, HFONT font, int dpi, SettingValue now,
          const std::function<void(const SettingValue &, SessionConfig &)> &config);

} // namespace aster::win
