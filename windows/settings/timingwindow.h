#pragma once

#include "chordfit.h"
#include "keymap.h"

#include <windows.h>

#include <optional>

namespace aster::win {

// The window that finds the times of keys pressed together from what is typed in it (ChordFit),
// modal. `layout` null: romaji. nullopt: they stay as they are.
std::optional<ChordTiming> fitTiming(HWND owner, HFONT font, int dpi,
                                     std::shared_ptr<const KanaLayout> layout,
                                     std::shared_ptr<const ChordTable> table,
                                     const ChordTiming &now, std::optional<KeyBinding> left,
                                     std::optional<KeyBinding> right);

} // namespace aster::win
