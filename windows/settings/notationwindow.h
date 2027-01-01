#pragma once

#include "ownnotation.h"
#include "writingstyles.h"

#include <windows.h>

#include <functional>
#include <string>
#include <vector>

namespace aster::win {

// The window to change the user's own ways to write words in, modal. Nothing is kept until
// `save` (with the window as the owner of what it asks); false: it stays open.
void editNotation(HWND owner, HFONT font, int dpi, OwnNotation &own,
                  const std::function<bool(HWND)> &save);

// Shows changes of how things are written, for one of some styles or (without those) for what was
// learned. Returns those that are to be made: the ones with a tick.
std::vector<StyleChange>
chooseStyleChanges(HWND owner, HFONT font, int dpi, const wchar_t *title, const wchar_t *about,
                   const std::vector<WritingStyle> &styles,
                   const std::function<std::vector<StyleChange>(size_t style)> &find);

} // namespace aster::win
