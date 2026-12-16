#pragma once

#include <string_view>

namespace aster {

// Whether a list of applications (names separated by commas or spaces) has
// the program, given by its name or path. Case and ".exe" do not matter, and
// the last part of a name such as org.mozilla.firefox will do.
bool listsApp(std::string_view list, std::string_view program);

} // namespace aster
