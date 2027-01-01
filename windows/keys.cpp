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

std::optional<Key> keyOf(WPARAM vk, LPARAM lParam) {
    using S = Key::Sym;
    const auto isDown = [](const BYTE *keys, int key) { return (keys[key] & 0x80) != 0; };
    BYTE state[256];
    if (!GetKeyboardState(state)) {
        return std::nullopt;
    }
    Key key;
    key.native = vk;
    key.time = static_cast<uint32_t>(GetMessageTime());
    key.nativeState = static_cast<uint64_t>(lParam);
    key.shift = isDown(state, VK_SHIFT);
    key.ctrl = isDown(state, VK_CONTROL);
    key.alt = isDown(state, VK_MENU);
    key.super = isDown(state, VK_LWIN) || isDown(state, VK_RWIN);

    // Which key it is. The scan codes of the main keys are those of Linux but
    // for the keys of ろ and ー; the extended ones (the keypad's /) are not
    // main keys.
    const unsigned scanCode = static_cast<unsigned>((lParam >> 16) & 0xff);
    const bool extended = (lParam & (1 << 24)) != 0;
    key.code = extended ? 0x100 + scanCode
               : scanCode == 0x73 ? 89
               : scanCode == 0x7D ? 124
                                  : scanCode;

    switch (vk) {
    case VK_SHIFT:
    case VK_LSHIFT:
    case VK_RSHIFT:
    case VK_CONTROL:
    case VK_LCONTROL:
    case VK_RCONTROL:
    case VK_MENU:
    case VK_LMENU:
    case VK_RMENU:
    case VK_LWIN:
    case VK_RWIN:
    case VK_CAPITAL:
    case VK_NUMLOCK:
    case VK_SCROLL:
        return std::nullopt; // modifiers alone are never for us
    default: break;
    }
    key.sym = symOf(static_cast<unsigned>(vk));
    if (key.sym != S::Other) {
        return key;
    }
    if (key.ctrl && !key.alt && !key.super && vk >= 'A' && vk <= 'Z') {
        key.sym = S::Char;
        key.ch = static_cast<char>('a' + (vk - 'A'));
        return key;
    }
    // The character the keyboard layout produces (JIS and US layouts differ
    // in symbols), ignoring Ctrl and Alt.
    for (int vkMod : {VK_CONTROL, VK_LCONTROL, VK_RCONTROL, VK_MENU, VK_LMENU, VK_RMENU}) {
        state[vkMod] = 0;
    }
    wchar_t buf[8] = {};
    const UINT scan = static_cast<UINT>((lParam >> 16) & 0xff);
    // Flag 4: do not change the keyboard state (dead keys).
    const int n = ToUnicodeEx(static_cast<UINT>(vk), scan, state, buf, 8, 4, GetKeyboardLayout(0));
    if (n == 1 && buf[0] >= 0x21 && buf[0] <= 0x7e) {
        key.sym = S::Char;
        key.ch = static_cast<char>(buf[0]);
    } else if (n == 0 && vk >= VK_NUMPAD0 && vk <= VK_DIVIDE) { // (some layouts leave out the keypad)
        key.sym = S::Char;
        key.ch = "0123456789*+,-./"[vk - VK_NUMPAD0];
    }
    return key;
}

} // namespace aster::win
