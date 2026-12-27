#pragma once

#include "chordedit.h"

#include <windows.h>

#include <functional>

namespace aster::win {

// The window to change a table of chords in, modal. Nothing is kept until `save` (with the
// window as the owner of what it asks); false: it stays open. True: the user wants the file, as
// it was saved, in a text editor.
bool editChordTable(HWND owner, HFONT font, int dpi, ChordEditor &editor,
                    const std::function<bool(HWND)> &save);

} // namespace aster::win
