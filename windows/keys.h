#pragma once

#include "common.h"
#include "keymap.h"

#include "tsfcompat.h"

#include <functional>
#include <optional>
#include <string_view>
#include <vector>

namespace aster::win {

// The key of a message (WM_KEYDOWN), or of TSF for one. nullopt: a modifier key alone.
std::optional<Key> keyOf(WPARAM vk, LPARAM lParam);

// The key with a name of its own that a virtual key is (Sym::Other: none).
Key::Sym symOf(unsigned vk);

// A key of the settings as TSF wants one that a text service registers. The
// keyboard layout says where a character is. nullopt: it is on no key there,
// or it needs the Windows key, which TSF does not know.
std::optional<TF_PRESERVEDKEY> preservedKey(const KeyBinding &binding, HKL layout);

// The keys that TSF gives to a text service only if it has registered them:
// those with Alt. Without the ones that the program keeps for itself.
std::vector<TF_PRESERVEDKEY> keysToPreserve(const Keymap &keymap, HKL layout,
                                            std::string_view program = {});
std::vector<TF_PRESERVEDKEY> keysToPreserve(const std::vector<Hotkey> &keys);

// Whether a key is one of those beside the keypad (the arrows, Home, Delete,
// ...), which have the scan codes of the keypad's.
bool besideKeypad(unsigned vk);

// The lParam of the message for a registered key, which TSF does not tell.
LPARAM preservedLParam(unsigned vk);

// A key that was not pressed (of a chord), as the keyboard would send it: with its virtual key
// and scan code, and Shift if a character needs it.
Key withCodes(Key key);

// A key as a keyboard would send it once more: down and up (`times` times), and
// with it those of its modifiers that are not held any more. Shift and Control
// that went down since are up for it.
std::vector<INPUT> pressAgain(const Key &key, const std::function<bool(int)> &held,
                              size_t times = 1);

} // namespace aster::win
