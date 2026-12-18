#pragma once

#include <string>
#include <string_view>

namespace aster {

// The text of an INI file of Fcitx5 (conf/aster.conf), where `key` is one of
// the settings before the first section.
std::string confValue(std::string_view text, std::string_view key);
// The text with another value for it; everything else stays as it is.
std::string withConfValue(std::string_view text, std::string_view key, std::string_view value);

} // namespace aster
