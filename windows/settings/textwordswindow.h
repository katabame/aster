#pragma once

#include "textwords.h"

#include <windows.h>

#include <string>
#include <vector>

namespace aster::win {

// Has `program` (aster-server --learn-from) look for words to learn in the
// user's texts, in a modal window, and asks which of them to learn. Returns
// those (none: it was closed), and in `report` all that was told.
std::vector<TextWord> chooseTextWords(HWND owner, HFONT font, int dpi, const std::wstring &program,
                                      const std::vector<std::wstring> &files, TextWordsReport &report);

} // namespace aster::win
