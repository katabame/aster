#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace aster {

// The text of an INI file of Fcitx5 (conf/aster.conf), where `key` is one of
// the settings before the first section. nullopt: it is not set. (Fcitx5 puts
// those that are as by default into comments.)
std::optional<std::string> confSetting(std::string_view text, std::string_view key);
// The same, but "" then.
std::string confValue(std::string_view text, std::string_view key);
// The text with another value for it; everything else stays as it is.
std::string withConfValue(std::string_view text, std::string_view key, std::string_view value);

// A list, such as the keys that do something: `key` (Convert) of `section` (Keys) has them in
// a section of its own ([Keys/Convert]), numbered. nullopt: it is not set.
using ConfList = std::optional<std::vector<std::string>>;
ConfList confList(std::string_view text, std::string_view section, std::string_view key);
// The text with these in it (nullopt: none are set, not even that there are none).
std::string withConfList(std::string_view text, std::string_view section, std::string_view key,
                         const ConfList &items);

} // namespace aster
