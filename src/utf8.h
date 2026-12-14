#pragma once

#include <string>
#include <string_view>

namespace aster {

std::u32string toU32(std::string_view s);
std::string toU8(std::u32string_view s);
std::string toU8(char32_t c);

} // namespace aster
