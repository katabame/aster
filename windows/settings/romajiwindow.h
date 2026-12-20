#pragma once

#include "romajiedit.h"

#include <windows.h>

#include <functional>
#include <string>

namespace aster::win {

// The window to change a romaji table in, modal. Nothing is kept until `save`
// (with the window as the owner of what it asks); false: it stays open.
void editRomajiTable(HWND owner, HFONT font, int dpi, RomajiEditor &editor,
                     const std::function<bool(HWND)> &save);

// The text of a file ("": it cannot be read).
std::string readTable(const std::wstring &path);
bool writeTable(const std::wstring &path, const std::string &text);

} // namespace aster::win
