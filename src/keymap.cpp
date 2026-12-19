#include "keymap.h"

#include <algorithm>
#include <cctype>

namespace aster {

namespace {

using S = Key::Sym;

std::string lower(std::string_view text) {
    std::string result(text);
    for (char &c : result) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return result;
}

struct NamedSym {
    const char *name; // lower case
    S sym;
    bool shift = false;
};

constexpr NamedSym kSymNames[] = {
    {"space", S::Space},         {"return", S::Return},       {"enter", S::Return},
    {"kp_enter", S::Return},     {"backspace", S::BackSpace}, {"bs", S::BackSpace},
    {"delete", S::Delete},       {"del", S::Delete},          {"left", S::Left},
    {"right", S::Right},         {"up", S::Up},               {"down", S::Down},
    {"home", S::Home},           {"end", S::End},             {"page_up", S::PageUp},
    {"pageup", S::PageUp},       {"prior", S::PageUp},        {"page_down", S::PageDown},
    {"pagedown", S::PageDown},   {"next", S::PageDown},       {"tab", S::Tab},
    {"iso_left_tab", S::Tab, true}, {"escape", S::Escape},    {"esc", S::Escape},
    {"henkan", S::Henkan},       {"henkan_mode", S::Henkan},  {"muhenkan", S::Muhenkan},
    {"f6", S::F6},
    {"f7", S::F7},               {"f8", S::F8},               {"f9", S::F9},
    {"f10", S::F10},
};

// X key names of ASCII symbols (what Fcitx writes for Control+comma).
constexpr std::pair<const char *, char> kCharNames[] = {
    {"exclam", '!'},       {"quotedbl", '"'},     {"numbersign", '#'},  {"dollar", '$'},
    {"percent", '%'},      {"ampersand", '&'},    {"apostrophe", '\''}, {"parenleft", '('},
    {"parenright", ')'},   {"asterisk", '*'},     {"plus", '+'},        {"comma", ','},
    {"minus", '-'},        {"period", '.'},       {"slash", '/'},       {"colon", ':'},
    {"semicolon", ';'},    {"less", '<'},         {"equal", '='},       {"greater", '>'},
    {"question", '?'},     {"at", '@'},           {"bracketleft", '['}, {"backslash", '\\'},
    {"bracketright", ']'}, {"asciicircum", '^'},  {"underscore", '_'},  {"grave", '`'},
    {"braceleft", '{'},    {"bar", '|'},          {"braceright", '}'},  {"asciitilde", '~'},
};

KeyBinding charBinding(char ch, bool shift) {
    KeyBinding binding;
    binding.sym = S::Char;
    const unsigned char u = static_cast<unsigned char>(ch);
    if (std::isalpha(u)) {
        binding.shift = shift || std::isupper(u);
        binding.ch = static_cast<char>(std::tolower(u));
    } else {
        binding.ch = ch; // the character already says whether Shift was down
    }
    return binding;
}

constexpr KeyActionInfo info(KeyAction action, const char *name, const char *defaults,
                             const char *description, bool input, bool conversion,
                             bool idle = false) {
    return {action, name, defaults, description, input, conversion, idle};
}

using A = KeyAction;

constexpr std::array<KeyActionInfo, kKeyActionCount> kActions = {{
    info(A::Convert, "Convert", "space Henkan_Mode", "Convert", true, false),
    info(A::Predict, "Predict", "Tab Down", "Choose a prediction or completion", true, false),
    info(A::Commit, "Commit", "Return Control+m", "Commit", true, true),
    info(A::Cancel, "Cancel", "Escape", "Cancel (drop the input, or stop converting)", true,
         true),
    info(A::Backspace, "Backspace", "BackSpace Control+h",
         "Delete left (or stop converting)", true, true),
    info(A::Delete, "Delete", "Delete", "Delete right", true, false),
    // (Before Left and Right, which have the same keys.)
    info(A::PrevSegment, "PrevSegment", "Left", "Previous segment", false, true),
    info(A::NextSegment, "NextSegment", "Right", "Next segment", false, true),
    info(A::Left, "Left", "Left Control+b", "Move left (or stop converting)", true, true),
    info(A::Right, "Right", "Right Control+f", "Move right (or stop converting)", true, true),
    info(A::Home, "Home", "Home Control+a", "Move to the start", true, false),
    info(A::End, "End", "End Control+e", "Move to the end", true, false),
    info(A::NextCandidate, "NextCandidate", "space Henkan_Mode Tab Down", "Next candidate",
         false, true),
    info(A::PrevCandidate, "PrevCandidate", "Shift+space Shift+Henkan_Mode Shift+Tab Up",
         "Previous candidate", false, true),
    info(A::NextPage, "NextPage", "Page_Down", "Next page of candidates", false, true),
    info(A::PrevPage, "PrevPage", "Page_Up", "Previous page of candidates", false, true),
    info(A::Shrink, "Shrink", "Shift+Left", "Convert one character less", false, true),
    info(A::Expand, "Expand", "Shift+Right", "Convert one character more", false, true),
    info(A::Hiragana, "Hiragana", "F6", "Hiragana", true, true),
    info(A::Katakana, "Katakana", "F7", "Katakana", true, true),
    info(A::HalfKatakana, "HalfKatakana", "F8", "Half-width katakana", true, true),
    info(A::FullAlpha, "FullAlpha", "F9", "Full-width alphanumeric", true, true),
    info(A::HalfAlpha, "HalfAlpha", "F10", "Half-width alphanumeric", true, true),
    info(A::Forget, "Forget", "Control+Delete", "Forget that the candidate was learned", false,
         true),
    info(A::PauseLearning, "PauseLearning", "", "Stop learning, or learn again", true, true, true),
    info(A::UndoCommit, "UndoCommit", "Control+BackSpace", "Take back what was just committed",
         false, false, true),
    info(A::Reconvert, "Reconvert", "Henkan_Mode", "Convert the selected text again", false,
         false, true),
    info(A::AddWord, "AddWord", "Control+Shift+d",
         "Add the candidate, or what was just committed, to the user dictionary", false, true,
         true),
    info(A::Block, "Block", "Control+Shift+Delete", "Never show the candidate again", false,
         true),
    info(A::Furigana, "Furigana", "Control+Shift+f", "Add the readings of the kanji", false, true),
    info(A::FixCommit, "FixCommit", "Control+Shift+h",
         "Correct the kanji just committed, when others are offered", false, false, true),
}};

bool usedIn(const KeyActionInfo &info, KeyState state) {
    switch (state) {
    case KeyState::Idle: return info.idle;
    case KeyState::Input: return info.input;
    case KeyState::Conversion: return info.conversion;
    }
    return false;
}

} // namespace

const std::array<KeyActionInfo, kKeyActionCount> &keyActions() {
    static_assert(static_cast<size_t>(KeyAction::FixCommit) + 1 == kKeyActionCount);
    return kActions;
}

KeyBinding bindingOf(const Key &key) {
    if (key.sym == S::Char) {
        KeyBinding binding = charBinding(key.ch, key.shift);
        binding.ctrl = key.ctrl;
        binding.alt = key.alt;
        return binding;
    }
    KeyBinding binding;
    binding.sym = key.sym;
    binding.shift = key.shift;
    binding.ctrl = key.ctrl;
    binding.alt = key.alt;
    return binding;
}

std::optional<KeyBinding> parseKeyBinding(std::string_view text) {
    bool shift = false, ctrl = false, alt = false;
    // Modifiers are joined with "+"; the key itself may be "+".
    while (true) {
        const size_t plus = text.find('+');
        if (plus == std::string_view::npos || plus + 1 == text.size()) {
            break;
        }
        const std::string modifier = lower(text.substr(0, plus));
        if (modifier == "control" || modifier == "ctrl") {
            ctrl = true;
        } else if (modifier == "shift") {
            shift = true;
        } else if (modifier == "alt" || modifier == "super" || modifier == "meta" ||
                   modifier == "hyper") {
            alt = true;
        } else {
            return std::nullopt;
        }
        text.remove_prefix(plus + 1);
    }
    if (text.empty()) {
        return std::nullopt;
    }
    KeyBinding binding;
    if (text.size() == 1) {
        const unsigned char c = static_cast<unsigned char>(text[0]);
        if (c < 0x21 || c > 0x7e) {
            return std::nullopt;
        }
        binding = charBinding(text[0], shift);
    } else {
        const std::string name = lower(text);
        bool found = false;
        for (const auto &named : kSymNames) {
            if (name == named.name) {
                binding.sym = named.sym;
                binding.shift = shift || named.shift;
                found = true;
                break;
            }
        }
        for (const auto &[charName, ch] : kCharNames) {
            if (!found && name == charName) {
                binding = charBinding(ch, shift);
                found = true;
            }
        }
        if (!found) {
            return std::nullopt;
        }
    }
    binding.ctrl = ctrl;
    binding.alt = alt;
    return binding;
}

std::vector<KeyBinding> parseKeyBindings(std::string_view text, std::vector<std::string> *unknown) {
    std::vector<KeyBinding> result;
    size_t pos = 0;
    while (pos < text.size()) {
        const size_t start = text.find_first_not_of(" \t,", pos);
        if (start == std::string_view::npos) {
            break;
        }
        // A comma right after "+" is the key itself (Control+,).
        size_t end = start;
        while (end < text.size() && text[end] != ' ' && text[end] != '\t' &&
               !(text[end] == ',' && end > start && text[end - 1] != '+')) {
            ++end;
        }
        const std::string_view word = text.substr(start, end - start);
        if (lower(word) == "none") {
            // no key (an empty value means the default in config.ini)
        } else if (auto binding = parseKeyBinding(word)) {
            if (std::find(result.begin(), result.end(), *binding) == result.end()) {
                result.push_back(*binding);
            }
        } else if (unknown) {
            unknown->emplace_back(word);
        }
        pos = end;
    }
    return result;
}

Keymap::Keymap() {
    for (const auto &action : kActions) {
        keys_[static_cast<size_t>(action.action)] = parseKeyBindings(action.defaults);
    }
}

void Keymap::set(KeyAction action, std::vector<KeyBinding> keys) {
    keys_[static_cast<size_t>(action)] = std::move(keys);
}

const std::vector<KeyBinding> &Keymap::keys(KeyAction action) const {
    return keys_[static_cast<size_t>(action)];
}

std::optional<KeyAction> Keymap::lookup(const Key &key, KeyState state) const {
    if (key.sym == S::Other) {
        return std::nullopt;
    }
    const KeyBinding pressed = bindingOf(key);
    auto find = [&](const KeyBinding &wanted) -> std::optional<KeyAction> {
        for (const auto &action : kActions) {
            if (!usedIn(action, state)) {
                continue;
            }
            const auto &bound = keys_[static_cast<size_t>(action.action)];
            if (std::find(bound.begin(), bound.end(), wanted) == bound.end()) {
                continue;
            }
            // The arrow keys choose segments unless the user has given them to
            // something else (such as the candidates) than Left and Right do.
            const bool segments = action.action == KeyAction::PrevSegment ||
                                  action.action == KeyAction::NextSegment;
            if (segments && (wanted == KeyBinding{S::Left} || wanted == KeyBinding{S::Right})) {
                for (const auto &other : kActions) {
                    const auto &keys = keys_[static_cast<size_t>(other.action)];
                    if (usedIn(other, state) && other.action != KeyAction::PrevSegment &&
                        other.action != KeyAction::NextSegment &&
                        other.action != KeyAction::Left && other.action != KeyAction::Right &&
                        std::find(keys.begin(), keys.end(), wanted) != keys.end()) {
                        return other.action;
                    }
                }
            }
            return action.action;
        }
        return std::nullopt;
    };
    if (auto action = find(pressed)) {
        return action;
    }
    if (pressed.shift && pressed.sym != S::Char) {
        KeyBinding unshifted = pressed;
        unshifted.shift = false;
        return find(unshifted);
    }
    return std::nullopt;
}

} // namespace aster
