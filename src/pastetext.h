// What becomes of a text from the clipboard before it is put in (KeyAction::PasteAs).
#pragma once

#include <string>
#include <string_view>

namespace aster {

// Without what is no text: control characters (a terminal would obey them), and the line
// breaks as \n, none at the end.
std::u32string plainPaste(std::u32string_view text);

// In one line. A space goes between the letters of two lines, and nothing between Japanese.
// `paragraphs`: a line each instead (an empty line, or a line that begins with a space or a
// mark of a list, begins one).
std::u32string joinLines(std::u32string_view text, bool paragraphs);

// Each line behind "> ".
std::u32string quoteLines(std::u32string_view text);

} // namespace aster
