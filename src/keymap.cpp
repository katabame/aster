#include "keymap.h"

#include <algorithm>
#include <cctype>
#include <iterator>
#include <utility>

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
    info(A::Convert, "Convert", "space Henkan_Mode", "変換", true, false),
    info(A::Predict, "Predict", "Tab Down", "予測候補・補完候補を選ぶ", true, false),
    info(A::Commit, "Commit", "Return Control+m", "確定", true, true),
    info(A::Cancel, "Cancel", "Escape", "取り消し", true,
         true),
    info(A::Backspace, "Backspace", "BackSpace Control+h",
         "左の文字を削除", true, true),
    info(A::Delete, "Delete", "Delete", "右の文字を削除", true, false),
    // (Before Left and Right, which have the same keys.)
    info(A::PrevSegment, "PrevSegment", "Left", "変換中: 前の文節を選ぶ", false, true),
    info(A::NextSegment, "NextSegment", "Right", "変換中: 次の文節を選ぶ", false, true),
    info(A::Left, "Left", "Left Control+b", "カーソルを左へ", true, true),
    info(A::Right, "Right", "Right Control+f", "カーソルを右へ", true, true),
    info(A::Home, "Home", "Home Control+a", "カーソルを先頭へ", true, false),
    info(A::End, "End", "End Control+e", "カーソルを末尾へ", true, false),
    info(A::NextCandidate, "NextCandidate", "space Henkan_Mode Tab Down", "次の候補",
         false, true),
    info(A::PrevCandidate, "PrevCandidate", "Shift+space Shift+Henkan_Mode Shift+Tab Up",
         "前の候補", false, true),
    info(A::NextPage, "NextPage", "Page_Down", "次のページ", false, true),
    info(A::PrevPage, "PrevPage", "Page_Up", "前のページ", false, true),
    info(A::Shrink, "Shrink", "Shift+Left", "変換範囲を縮める", false, true),
    info(A::Expand, "Expand", "Shift+Right", "変換範囲を伸ばす", false, true),
    info(A::Hiragana, "Hiragana", "F6", "ひらがなにする", true, true),
    info(A::Katakana, "Katakana", "F7", "カタカナにする", true, true),
    info(A::HalfKatakana, "HalfKatakana", "F8", "半角カナにする", true, true),
    info(A::FullAlpha, "FullAlpha", "F9", "全角英数にする", true, true),
    info(A::HalfAlpha, "HalfAlpha", "F10", "半角英数にする", true, true),
    info(A::Forget, "Forget", "Control+Delete", "選んでいる候補の学習を削除", false,
         true),
    info(A::PauseLearning, "PauseLearning", "", "学習を止める / 再開する", true, true, true),
    info(A::UndoCommit, "UndoCommit", "Control+BackSpace", "確定を取り消す",
         false, false, true),
    info(A::Reconvert, "Reconvert", "Henkan_Mode",
         "選択した文字列か、カーソルの左を再変換", false, false, true),
    info(A::AddWord, "AddWord", "Control+Shift+d",
         "ユーザー辞書に登録", false, true,
         true),
    info(A::Block, "Block", "Control+Shift+Delete", "選んでいる候補を今後出さない", false,
         true),
    info(A::Furigana, "Furigana", "Control+Shift+f", "選んでいる候補にふりがなを付ける", false, true),
    info(A::FixCommit, "FixCommit", "Control+Shift+h",
         "誤変換の指摘のとおりに直す（入力中は、もう一方の同音語に替える）", true, false, true),
    info(A::Restyle, "Restyle", "",
         "選択した文章の文体を変える（です・ます / だ・である）", false, false, true),
    info(A::Respell, "Respell", "",
         "選択した文章の表記を設定のとおりにそろえる", false, false, true),
    info(A::Rephrase, "Rephrase", "", "選択した語の言い換えを選ぶ", false, false, true),
    info(A::Rewrite, "Rewrite", "", "選択した日付や数の書き方を選ぶ", false, false, true),
    info(A::LookUp, "LookUp", "", "選択した語の読みと意味を見る", false, false, true),
    info(A::Assist, "Assist", "", "選択した文章を LLM で書き換える", false, false, true),
    // (Alt+;: hardly any application uses it. Of those that tell what is in
    // them, only Excel does: leavesKey leaves it that.)
    info(A::EditSelection, "EditSelection", "Alt+semicolon",
         "選択した文字列か、変換中の候補の変え方の一覧。どちらもなければ左を再変換",
         true, true, true),
    info(A::RecentCommits, "RecentCommits", "", "最近の確定の一覧から、もう一度入れる",
         false, false, true),
    info(A::ToggleLive, "ToggleLive", "", "ライブ変換をオン / オフにする", true, true, true),
    info(A::TogglePunctuation, "TogglePunctuation", "", "句読点を 、。 / ，． にする", true, true, true),
    info(A::WordLeft, "WordLeft", "Control+Left", "入力中: カーソルを前の文節へ", true, false),
    info(A::WordRight, "WordRight", "Control+Right", "入力中: カーソルを次の文節へ", true, false),
    info(A::DeleteWord, "DeleteWord", "Control+BackSpace", "入力中: 左の文節を削除", true, false),
    info(A::Operations, "Operations", "", "操作の一覧を出す", false, true, true),
    info(A::OpenSettings, "OpenSettings", "", "Aster の設定を開く", false, true, true),
    info(A::PasteAs, "PasteAs", "", "クリップボードの文章を整えて貼り付ける", false, false, true),
    info(A::Honorific, "Honorific", "", "選択した文章を敬語にする", false, false, true),
    info(A::Translate, "Translate", "", "変換中の文か、選択した文章を英語にする（英語は日本語に）", true, true, true),
    info(A::Handwriting, "Handwriting", "", "手書きで漢字を探す窓を開く", false, false, true),
    info(A::Phrases, "Phrases", "", "ユーザー辞書の定型文の一覧から入れる", false, false, true),
    info(A::GoOn, "GoOn", "", "カーソルの左の文章の続きを LLM に書かせる", false, false, true),
    info(A::Reply, "Reply", "", "コピーした文章への返信を LLM に書かせる", false, false, true),
    info(A::OneCharacter, "OneCharacter", "", "選んでいる候補の漢字を 1 字だけ入れる", false, true),
    info(A::TranslateTo, "TranslateTo", "", "変換中の文か、選択した文章を、選んだ言語にする", false, true, true),
    info(A::HiraganaMode, "HiraganaMode", "", "入力モードをひらがなにする", true, false, true),
    info(A::KatakanaMode, "KatakanaMode", "", "入力モードをカタカナにする（もう一度でひらがな）", true, false, true),
    info(A::HalfKatakanaMode, "HalfKatakanaMode", "", "入力モードを半角カナにする（もう一度でひらがな）", true, false, true),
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
    static_assert(static_cast<size_t>(KeyAction::HalfKatakanaMode) + 1 == kKeyActionCount);
    return kActions;
}

KeyBinding bindingOf(const Key &key) {
    if (key.sym == S::Char) {
        KeyBinding binding = charBinding(key.ch, key.shift);
        binding.ctrl = key.ctrl;
        binding.alt = key.alt;
        binding.super = key.super;
        return binding;
    }
    KeyBinding binding;
    binding.sym = key.sym;
    binding.shift = key.shift;
    binding.ctrl = key.ctrl;
    binding.alt = key.alt;
    binding.super = key.super;
    return binding;
}

std::optional<KeyBinding> parseKeyBinding(std::string_view text) {
    bool shift = false, ctrl = false, alt = false, super = false;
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
        } else if (modifier == "alt" || modifier == "meta") {
            alt = true;
        } else if (modifier == "super" || modifier == "hyper" || modifier == "win") {
            super = true;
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
    binding.super = super;
    return binding;
}

std::string nameOf(const KeyBinding &key) {
    static constexpr std::pair<S, const char *> kNames[] = {
        {S::Space, "Space"},   {S::Return, "Enter"},      {S::BackSpace, "BackSpace"},
        {S::Delete, "Delete"}, {S::Left, "←"},            {S::Right, "→"},
        {S::Up, "↑"},          {S::Down, "↓"},            {S::Home, "Home"},
        {S::End, "End"},       {S::PageUp, "PageUp"},     {S::PageDown, "PageDown"},
        {S::Tab, "Tab"},       {S::Escape, "Esc"},        {S::Henkan, "変換"},
        {S::Muhenkan, "無変換"}, {S::F6, "F6"},           {S::F7, "F7"},
        {S::F8, "F8"},         {S::F9, "F9"},             {S::F10, "F10"}};
    std::string name(1, static_cast<char>(std::toupper(static_cast<unsigned char>(key.ch))));
    if (key.sym != S::Char) {
        const auto it = std::find_if(std::begin(kNames), std::end(kNames),
                                     [&](const auto &named) { return named.first == key.sym; });
        name = it == std::end(kNames) ? "" : it->second;
    }
    return std::string(key.ctrl ? "Ctrl+" : "") + (key.alt ? "Alt+" : "") +
           (key.super ? "Super+" : "") + (key.shift ? "Shift+" : "") + name;
}

std::string settingOf(const KeyBinding &key) {
    static constexpr std::pair<S, const char *> kNames[] = {
        {S::Space, "space"},   {S::Return, "Return"},     {S::BackSpace, "BackSpace"},
        {S::Delete, "Delete"}, {S::Left, "Left"},         {S::Right, "Right"},
        {S::Up, "Up"},         {S::Down, "Down"},         {S::Home, "Home"},
        {S::End, "End"},       {S::PageUp, "Page_Up"},    {S::PageDown, "Page_Down"},
        {S::Tab, "Tab"},       {S::Escape, "Escape"},     {S::Henkan, "Henkan"},
        {S::Muhenkan, "Muhenkan"}, {S::F6, "F6"},         {S::F7, "F7"},
        {S::F8, "F8"},         {S::F9, "F9"},             {S::F10, "F10"}};
    std::string name;
    if (key.sym == S::Char) {
        const auto it = std::find_if(std::begin(kCharNames), std::end(kCharNames),
                                     [&](const auto &named) { return named.second == key.ch; });
        name = it == std::end(kCharNames) ? std::string(1, key.ch) : it->first;
    } else {
        const auto it = std::find_if(std::begin(kNames), std::end(kNames),
                                     [&](const auto &named) { return named.first == key.sym; });
        name = it == std::end(kNames) ? "" : it->second;
    }
    return std::string(key.ctrl ? "Control+" : "") + (key.alt ? "Alt+" : "") +
           (key.super ? "Super+" : "") + (key.shift ? "Shift+" : "") + name;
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
            // something else (such as the candidates) than Left and Right do. And
            // the keys of these are for typing first: with the same as Shrink, that
            // is done while converting.
            const bool segments = action.action == KeyAction::PrevSegment ||
                                  action.action == KeyAction::NextSegment;
            const bool moves = state == KeyState::Conversion && (action.action == KeyAction::Left ||
                                                                 action.action == KeyAction::Right);
            if (moves || (segments && (wanted == KeyBinding{S::Left} || wanted == KeyBinding{S::Right}))) {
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
