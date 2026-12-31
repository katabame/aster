#pragma once

#include <windows.h>

#include <string>

namespace aster::win {

// aster-settings --handwriting: finds a kanji that is written there with the mouse, a pen or a
// finger. The one that is chosen goes to the clipboard. The paths are those of the data.
void findByHandwriting(HFONT font, int dpi, const std::string &strokes, const std::string &parts);

} // namespace aster::win
