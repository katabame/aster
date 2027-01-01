#include "keypresets.h"

#include <algorithm>

namespace aster {

const std::vector<KeyPreset> &keyPresets() {
    using A = KeyAction;
    static const std::vector<KeyPreset> presets = {
        {"Aster の標準", "変換中の ← → で文節を選び、Shift+← → で長さを変えます。", {}},
        {"MS-IME 風",
         "Ctrl+U・I・O・P・T で ひらがな・カタカナ・半角カナ・全角英数・半角英数、Ctrl+K・L で文節の長さ、Ctrl+Z で"
         "取り消しです。無変換でカタカナにします。",
         {{A::Commit, "Return Control+m Control+Return"},
          {A::Cancel, "Escape Control+z"},
          {A::Delete, "Delete Control+g"},
          {A::PrevSegment, "Left Control+s"},
          {A::NextSegment, "Right Control+d"},
          {A::Left, "Left Control+k Control+s"},
          {A::Right, "Right Control+l Control+d"},
          {A::Home, "Home Control+a Control+e"},
          {A::End, "End Control+f Control+n Control+x"},
          {A::NextCandidate, "space Henkan_Mode Tab Down Control+x"},
          {A::PrevCandidate, "Shift+space Shift+Henkan_Mode Shift+Tab Up Control+e"},
          {A::NextPage, "Page_Down Shift+Down"},
          {A::PrevPage, "Page_Up Shift+Up"},
          {A::Shrink, "Shift+Left Control+k"},
          {A::Expand, "Shift+Right Control+l"},
          {A::Hiragana, "F6 Control+u"},
          {A::Katakana, "F7 Control+i Muhenkan"},
          {A::HalfKatakana, "F8 Control+o"},
          {A::FullAlpha, "F9 Control+p Shift+Muhenkan"},
          {A::HalfAlpha, "F10 Control+t"},
          {A::AddWord, "Control+F7 Control+Shift+d"}}},
        {"ATOK 風",
         "変換中の ← → で文節の長さを変え、Shift+← → で文節を選びます。Shift+Space も次の候補です。Ctrl+U・I・O・P・@ で "
         "ひらがな・カタカナ・半角カナ・全角英数・半角英数にします。",
         {{A::Convert, "space Henkan_Mode Shift+space"},
          {A::Cancel, "Escape Control+bracketleft"},
          {A::Delete, "Delete Control+g"},
          {A::PrevSegment, "Shift+Left"},
          {A::NextSegment, "Shift+Right"},
          {A::Left, "Left Control+k"},
          {A::Right, "Right Control+l"},
          {A::NextCandidate, "space Henkan_Mode Shift+space Tab Down"},
          {A::PrevCandidate, "Shift+Henkan_Mode Shift+Tab Up"},
          {A::Shrink, "Left Control+k Control+Shift+Left"},
          {A::Expand, "Right Control+l Control+Shift+Right"},
          {A::Hiragana, "F6 Control+u"},
          {A::Katakana, "F7 Control+i"},
          {A::HalfKatakana, "F8 Control+o"},
          {A::FullAlpha, "F9 Control+p"},
          {A::HalfAlpha, "F10 Control+at"},
          {A::Reconvert, "Shift+Henkan_Mode Henkan_Mode"},
          {A::AddWord, "Control+F7 Control+Shift+d"}}},
    };
    return presets;
}

std::vector<std::pair<std::string, std::string>> settingsOf(const KeyPreset &preset) {
    std::vector<std::pair<std::string, std::string>> out;
    for (const KeyActionInfo &info : keyActions()) {
        const auto of = [&info](const KeyPreset &one) {
            return std::find_if(one.keys.begin(), one.keys.end(), [&](const auto &key) { return key.first == info.action; });
        };
        const bool any = std::any_of(keyPresets().begin(), keyPresets().end(),
                                     [&](const KeyPreset &one) { return of(one) != one.keys.end(); });
        if (any) {
            const auto keys = of(preset);
            out.emplace_back(std::string("Key") + info.name, keys == preset.keys.end() ? "" : keys->second);
        }
    }
    return out;
}

std::vector<KeyChange> keyChanges(const SettingValue &now, const KeyPreset &preset) {
    // (Whatever they are called in the settings: Ctrl and Control.)
    const auto shown = [](const std::vector<KeyBinding> &keys) {
        std::string out;
        for (const KeyBinding &key : keys) {
            out += (out.empty() ? "" : "  ") + nameOf(key);
        }
        return out.empty() ? std::string("（なし）") : out;
    };
    std::vector<KeyChange> out;
    for (const auto &[setting, keys] : settingsOf(preset)) {
        const auto info = std::find_if(keyActions().begin(), keyActions().end(), [&setting = setting](const KeyActionInfo &one) {
            return setting == std::string("Key") + one.name;
        });
        const std::string is = now(setting);
        const auto before = parseKeyBindings(is.empty() ? info->defaults : is);
        const auto after = parseKeyBindings(keys.empty() ? info->defaults : keys);
        if (before != after) {
            out.push_back({setting, info->description, shown(before), shown(after)});
        }
    }
    return out;
}

} // namespace aster
