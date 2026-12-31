#pragma once

#include <chrono>
#include <optional>
#include <string>
#include <string_view>

namespace aster {

// The time elsewhere. The places and their summer times are in a table of our own, as Windows
// and many Linux containers have no data that std::chrono could read.
struct WorldPlace {
    std::string name;  // ニューヨーク
    size_t index = 0;  // of the table
};

// The place whose name (as it reads, in hiragana) the text begins with; takes it off.
std::optional<WorldPlace> takeWorldPlace(std::string_view &text);

// How far its clocks are ahead of UTC at a moment, in minutes.
int worldOffset(const WorldPlace &place, std::chrono::sys_seconds at);

// The moment when its clocks show this (as if it were UTC).
std::chrono::sys_seconds worldMoment(const WorldPlace &place, std::chrono::sys_seconds shown);

} // namespace aster
