#include "keys.h"

#include "apps.h"

#include <algorithm>
#include <utility>

namespace aster::win {

namespace {

using S = Key::Sym;

constexpr std::pair<unsigned, S> kSyms[] = {
    {VK_SPACE, S::Space},   {VK_RETURN, S::Return},   {VK_BACK, S::BackSpace},
    {VK_DELETE, S::Delete}, {VK_LEFT, S::Left},       {VK_RIGHT, S::Right},
    {VK_UP, S::Up},         {VK_DOWN, S::Down},       {VK_HOME, S::Home},
    {VK_END, S::End},       {VK_PRIOR, S::PageUp},    {VK_NEXT, S::PageDown},
    {VK_TAB, S::Tab},       {VK_ESCAPE, S::Escape},   {VK_CONVERT, S::Henkan},
    {VK_NONCONVERT, S::Muhenkan}, {VK_F6, S::F6},     {VK_F7, S::F7},
    {VK_F8, S::F8},         {VK_F9, S::F9},           {VK_F10, S::F10},
};

UINT modifiers(bool ctrl, bool shift, bool alt) {
    return (ctrl ? TF_MOD_CONTROL : 0u) | (shift ? TF_MOD_SHIFT : 0u) | (alt ? TF_MOD_ALT : 0u);
}

void addOnce(std::vector<TF_PRESERVEDKEY> &keys, const TF_PRESERVEDKEY &key) {
    const bool there = std::any_of(keys.begin(), keys.end(), [&](const TF_PRESERVEDKEY &other) {
        return other.uVKey == key.uVKey && other.uModifiers == key.uModifiers;
    });
    if (!there) {
        keys.push_back(key);
    }
}

} // namespace

Key::Sym symOf(unsigned vk) {
    for (const auto &[key, sym] : kSyms) {
        if (key == vk) {
            return sym;
        }
    }
    return S::Other;
}

std::optional<TF_PRESERVEDKEY> preservedKey(const KeyBinding &binding, HKL layout) {
    if (binding.super) {
        return std::nullopt;
    }
    if (binding.sym == S::Char) {
        const SHORT scanned = VkKeyScanExW(static_cast<wchar_t>(binding.ch), layout);
        if (scanned == -1 || (HIBYTE(scanned) & ~1)) { // (more than Shift: AltGr)
            return std::nullopt;
        }
        return TF_PRESERVEDKEY{LOBYTE(scanned),
                               modifiers(binding.ctrl, binding.shift || (HIBYTE(scanned) & 1),
                                         binding.alt)};
    }
    for (const auto &[key, sym] : kSyms) {
        if (sym == binding.sym) {
            return TF_PRESERVEDKEY{key, modifiers(binding.ctrl, binding.shift, binding.alt)};
        }
    }
    return std::nullopt;
}

std::vector<TF_PRESERVEDKEY> keysToPreserve(const Keymap &keymap, HKL layout,
                                            std::string_view program) {
    std::vector<TF_PRESERVEDKEY> result;
    for (const auto &action : keyActions()) {
        for (const auto &binding : keymap.keys(action.action)) {
            if (!binding.alt || leavesKey(action.action, binding, program)) {
                continue;
            }
            if (const auto key = preservedKey(binding, layout)) {
                addOnce(result, *key);
            }
        }
    }
    return result;
}

std::vector<TF_PRESERVEDKEY> keysToPreserve(const std::vector<Hotkey> &keys) {
    std::vector<TF_PRESERVEDKEY> result;
    for (const auto &key : keys) {
        for (const unsigned vk : key.vks) {
            // Not Alt+`: Windows makes a 半角/全角 of it, which it turns the
            // input method on and off with itself. (And on a Japanese keyboard
            // that is another key: Alt+@.)
            if (key.alt && (vk != VK_OEM_3 || key.ctrl || key.shift)) {
                addOnce(result, {vk, modifiers(key.ctrl, key.shift, key.alt)});
            }
        }
    }
    return result;
}

} // namespace aster::win
