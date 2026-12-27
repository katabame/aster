#pragma once

#include <windows.h>

#include <string>

namespace aster::win {

// The SHA-256 of all that is in a file, from its beginning, in hexadecimal digits (lower
// case). Empty: it cannot be read.
std::string sha256Of(HANDLE file);

} // namespace aster::win
