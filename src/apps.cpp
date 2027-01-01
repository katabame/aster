#include "apps.h"

#include "session.h"

#include <utility>
#include <cctype>
#include <string>

namespace aster {

namespace {

std::string lowerCase(std::string_view text) {
    std::string out;
    for (const char c : text) {
        out += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return out;
}

std::string_view trimmed(std::string_view text) {
    const size_t first = text.find_first_not_of(" \t");
    return first == std::string_view::npos
               ? std::string_view()
               : text.substr(first, text.find_last_not_of(" \t") - first + 1);
}

// Takes what is before the first `separator` (or all) off the text.
std::string_view takeUntil(std::string_view &text, char separator) {
    const size_t end = text.find(separator);
    const std::string_view item = text.substr(0, end);
    text.remove_prefix(end == std::string_view::npos ? text.size() : end + 1);
    return item;
}

std::string normalize(std::string_view name) {
    if (const size_t slash = name.find_last_of("/\\"); slash != std::string_view::npos) {
        name.remove_prefix(slash + 1);
    }
    std::string out = lowerCase(name);
    if (out.size() > 4 && out.compare(out.size() - 4, 4, ".exe") == 0) {
        out.resize(out.size() - 4);
    }
    return out;
}

template <bool SessionConfig::*member> bool setBool(std::string_view value, SessionConfig &config) {
    const std::string word = lowerCase(value);
    const bool on = word == "true" || word == "1" || word == "yes" || word == "on";
    if (!on && word != "false" && word != "0" && word != "no" && word != "off") {
        return false;
    }
    config.*member = on;
    return true;
}

bool setAlnumWidth(std::string_view value, SessionConfig &config) {
    const std::string word = lowerCase(value);
    if (word != "keep" && word != "half" && word != "full") {
        return false;
    }
    config.alnumWidth = parseAlnumWidth(word);
    return true;
}

// The settings that can be changed for one application. (false: no such value.)
constexpr struct {
    std::string_view name;
    bool (*set)(std::string_view value, SessionConfig &config);
} kAppSettings[] = {
    {"Punctuation", parsePunctuation},
    {"AlnumWidth", setAlnumWidth},
    {"SpaceAroundAlnum", setBool<&SessionConfig::spaceAroundAlnum>},
    {"AutoCloseBrackets", setBool<&SessionConfig::autoCloseBrackets>},
    {"FullWidthSpace", setBool<&SessionConfig::fullWidthSpace>},
    {"LiveConversion", setBool<&SessionConfig::liveConversion>},
    {"EnablePrediction", setBool<&SessionConfig::enablePrediction>},
    {"PredictNext", setBool<&SessionConfig::predictNext>},
};

// Sets one, written as "name=value". False: there is no such setting or value.
bool applySetting(std::string_view setting, SessionConfig &config) {
    const std::string name = lowerCase(trimmed(takeUntil(setting, '=')));
    for (const auto &known : kAppSettings) {
        if (lowerCase(known.name) == name) {
            return known.set(trimmed(setting), config);
        }
    }
    return false;
}

// Calls `each` with the applications (empty: there are none) and one setting of
// theirs after the other.
template <typename Each> void forEachAppSetting(std::string_view list, Each &&each) {
    while (!list.empty()) {
        std::string_view settings = takeUntil(list, ';');
        const std::string_view apps =
            settings.find('=') == std::string_view::npos ? "" : trimmed(takeUntil(settings, '='));
        while (!settings.empty()) {
            if (const auto setting = trimmed(takeUntil(settings, ',')); !setting.empty()) {
                each(apps, setting);
            }
        }
    }
}

} // namespace

bool listsApp(std::string_view list, std::string_view program) {
    const std::string name = normalize(program);
    if (name.empty()) {
        return false;
    }
    // Between commas: a name with spaces in it.
    for (std::string_view rest = list; !rest.empty();) {
        if (normalize(trimmed(takeUntil(rest, ','))) == name) {
            return true;
        }
    }
    while (!list.empty()) {
        const size_t end = list.find_first_of(", \t");
        const std::string item = normalize(list.substr(0, end));
        list.remove_prefix(end == std::string_view::npos ? list.size() : end + 1);
        if (item.empty()) {
            continue;
        }
        if (item == name) {
            return true;
        }
        // org.mozilla.firefox, for firefox.
        if (name.size() > item.size() + 1 && name[name.size() - item.size() - 1] == '.' &&
            name.compare(name.size() - item.size(), item.size(), item) == 0) {
            return true;
        }
    }
    return false;
}

std::optional<std::string> profileFor(std::string_view list, std::string_view program) {
    while (!list.empty()) {
        const std::string_view item = takeUntil(list, ';');
        const size_t equals = item.find('=');
        if (equals != std::string_view::npos && listsApp(item.substr(0, equals), program)) {
            return std::string(trimmed(item.substr(equals + 1)));
        }
    }
    return std::nullopt;
}

void applyAppSettings(std::string_view list, std::string_view program, SessionConfig &config) {
    forEachAppSetting(list, [&](std::string_view apps, std::string_view setting) {
        if (listsApp(apps, program)) {
            applySetting(setting, config);
        }
    });
}

std::vector<std::string> unknownAppSettings(std::string_view list) {
    std::vector<std::string> unknown;
    SessionConfig config;
    forEachAppSetting(list, [&](std::string_view apps, std::string_view setting) {
        if (apps.empty() || !applySetting(setting, config)) {
            unknown.emplace_back(setting);
        }
    });
    return unknown;
}

std::string appSettingNames() {
    std::string names;
    for (const auto &setting : kAppSettings) {
        (names += names.empty() ? "" : ", ") += setting.name;
    }
    return names;
}

bool leavesKey(KeyAction action, const KeyBinding &key, std::string_view program) {
    return action == KeyAction::EditSelection && key.alt && key.sym == Key::Sym::Char &&
           key.ch == ';' && listsApp("excel", program);
}

bool isTerminal(std::string_view program) {
    return listsApp("alacritty, blackbox, contour, foot, footclient, ghostty, gnome-terminal, "
                    "gnome-terminal-server, kgx, kitty, konsole, lxterminal, mate-terminal, ptyxis, "
                    "ptyxis-agent, qterminal, rio, st, terminator, terminology, tilix, urxvt, "
                    "wezterm, wezterm-gui, xfce4-terminal, xterm, yakuake, conhost, mintty, "
                    "openconsole, putty, rlogin, ttermpro, windowsterminal",
                    program);
}

bool isDiscord(std::string_view program) {
    return listsApp("discord, discordcanary, discordptb, discord-canary, discord-ptb, equibop, "
                    "legcord, vesktop, webcord",
                    program);
}

bool listsAppOrTerminal(std::string_view list, std::string_view program, bool terminal) {
    return listsApp(list, program) || (terminal && listsApp(list, "terminal"));
}

bool startsOffIn(std::string_view list, FieldKind kind) {
    const std::string_view name = kind == FieldKind::Email    ? "email"
                                  : kind == FieldKind::Phone  ? "tel"
                                  : kind == FieldKind::Number ? "number"
                                  : kind == FieldKind::Url    ? "url"
                                                              : "";
    return !name.empty() && listsApp(list, name);
}

std::optional<bool> FieldSwitch::enter(bool startsOff, bool on) {
    if (startsOff == within_) {
        return std::nullopt; // (the user may have turned it on or off here)
    }
    within_ = startsOff;
    if (startsOff) {
        turnedOff_ = on;
        return on ? std::optional(false) : std::nullopt;
    }
    return std::exchange(turnedOff_, false) && !on ? std::optional(true) : std::nullopt;
}

} // namespace aster
