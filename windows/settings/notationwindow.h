#pragma once

#include "ownnotation.h"

#include <windows.h>

#include <functional>

namespace aster::win {

// The window to change the user's own ways to write words in, modal. Nothing is kept until
// `save` (with the window as the owner of what it asks); false: it stays open.
void editNotation(HWND owner, HFONT font, int dpi, OwnNotation &own,
                  const std::function<bool(HWND)> &save);

} // namespace aster::win
