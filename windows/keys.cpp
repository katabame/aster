#include "keys.h"

#include "apps.h"

#include <algorithm>
#include <tuple>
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

bool besideKeypad(unsigned vk) {
    return (vk >= VK_PRIOR && vk <= VK_DOWN) || vk == VK_INSERT || vk == VK_DELETE;
}

LPARAM preservedLParam(unsigned vk) {
    // MapVirtualKey gives the scan codes of the keypad for the arrows. Without
    // the bit for the others, Windows takes them for the digits of a character
    // code, which it types when Alt goes up (Alt+Up twice: 88, X).
    const UINT scan = MapVirtualKeyW(vk, MAPVK_VK_TO_VSC_EX);
    const bool extended = (scan & 0xff00) || besideKeypad(vk);
    return 1 | static_cast<LPARAM>(scan & 0xff) << 16 | (extended ? 1 << 24 : 0) |
           1 << 29; // (Alt is held)
}

Key withCodes(Key key) {
    if (key.native != 0) {
        return key;
    }
    if (key.ch != 0) {
        const SHORT found = VkKeyScanW(static_cast<wchar_t>(key.ch));
        key.native = LOBYTE(found);
        key.shift = (HIBYTE(found) & 1) != 0;
    }
    for (const auto &[vk, sym] : kSyms) {
        if (key.native == 0 && sym == key.sym) {
            key.native = vk;
        }
    }
    const auto vk = static_cast<unsigned>(key.native);
    key.nativeState = MapVirtualKeyW(vk, MAPVK_VK_TO_VSC) << 16 | (besideKeypad(vk) ? 1u << 24 : 0u);
    return key;
}

std::vector<INPUT> pressAgain(const Key &pressed, const std::function<bool(int)> &held,
                              size_t times) {
    const Key key = withCodes(pressed);
    std::vector<INPUT> inputs;
    auto add = [&inputs](WORD vk, UINT scan, DWORD flags) {
        INPUT input{};
        input.type = INPUT_KEYBOARD;
        input.ki.wVk = vk;
        input.ki.wScan = static_cast<WORD>(scan);
        input.ki.dwFlags = flags;
        inputs.push_back(input);
    };
    // (Not Alt and the Windows key, which open a menu when they go up alone.
    // With Alt, Control may be AltGr.)
    std::vector<INPUT> back;
    for (const auto &[vk, wanted, flags] :
         {std::tuple<WORD, bool, DWORD>{VK_LSHIFT, key.shift, 0},
          {VK_RSHIFT, key.shift, 0},
          {VK_LCONTROL, key.ctrl || held(VK_MENU), 0},
          {VK_RCONTROL, key.ctrl || held(VK_MENU), KEYEVENTF_EXTENDEDKEY}}) {
        if (!wanted && held(vk)) {
            add(vk, MapVirtualKeyW(vk, MAPVK_VK_TO_VSC), flags | KEYEVENTF_KEYUP);
            back.push_back(inputs.back());
            back.back().ki.dwFlags = flags;
        }
    }
    const size_t first = inputs.size();
    if (key.ctrl && !held(VK_CONTROL)) {
        add(VK_CONTROL, MapVirtualKeyW(VK_CONTROL, MAPVK_VK_TO_VSC), 0);
    }
    if (key.alt && !held(VK_MENU)) {
        add(VK_MENU, MapVirtualKeyW(VK_MENU, MAPVK_VK_TO_VSC), 0);
    }
    if (key.shift && !held(VK_SHIFT)) {
        add(VK_SHIFT, MapVirtualKeyW(VK_SHIFT, MAPVK_VK_TO_VSC), 0);
    }
    if (key.super && !held(VK_LWIN) && !held(VK_RWIN)) {
        add(VK_LWIN, MapVirtualKeyW(VK_LWIN, MAPVK_VK_TO_VSC), KEYEVENTF_EXTENDEDKEY);
    }
    const size_t modifiersDown = inputs.size();
    // (Bit 24 of the key's lParam: the arrows, not those of the keypad.)
    const DWORD flags = ((key.nativeState >> 24) & 1) ? KEYEVENTF_EXTENDEDKEY : 0;
    for (size_t i = 0; i < times; ++i) {
        for (const DWORD up : {DWORD{0}, DWORD{KEYEVENTF_KEYUP}}) {
            add(static_cast<WORD>(key.native), (key.nativeState >> 16) & 0xff, flags | up);
        }
    }
    for (size_t i = modifiersDown; i-- > first;) {
        inputs.push_back(inputs[i]);
        inputs.back().ki.dwFlags |= KEYEVENTF_KEYUP;
    }
    inputs.insert(inputs.end(), back.begin(), back.end());
    return inputs;
}

} // namespace aster::win
