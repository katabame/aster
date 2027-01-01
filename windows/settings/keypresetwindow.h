#pragma once

#include "keypresets.h"

#include <windows.h>

namespace aster::win {

// Shows in a modal window what the keys of another input method would change, and returns the one
// that was chosen (null: it was closed).
const KeyPreset *chooseKeyPreset(HWND owner, HFONT font, int dpi, const SettingValue &now);

} // namespace aster::win
