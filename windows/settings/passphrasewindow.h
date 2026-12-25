#pragma once

#include <windows.h>

#include <optional>
#include <string>

namespace aster::win {

// Asks for the passphrase to encrypt with, which it can make up, or for that of a file.
enum class PassphraseKind {
    New,       // long enough
    NewOrNone, // or nothing: not encrypted
    Known,     // whatever it was made with
};
// nullopt: cancelled.
std::optional<std::string> askPassphrase(HWND owner, HFONT font, int dpi, PassphraseKind kind,
                                         const wchar_t *title, const std::wstring &about);

} // namespace aster::win
