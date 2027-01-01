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

// The others are only for what they fit (empty: it is no such text, or nothing would change).

// Cells with tabs between them, as from Excel, as a table in Markdown.
std::u32string markdownTable(std::u32string_view text);
// The addresses in it without what only tells their site where one comes from (utm_source,
// fbclid, and the names of things in those of Amazon).
std::u32string withoutTracking(std::u32string_view text);
// %E3%81%82 as あ. What is ASCII stays: %2F would mean something else.
std::u32string readableAddresses(std::u32string_view text);
// Lines of a program, between ```.
std::u32string codeBlock(std::u32string_view text);
// A list in Markdown, an item a line.
std::u32string bulletList(std::u32string_view text);

} // namespace aster
