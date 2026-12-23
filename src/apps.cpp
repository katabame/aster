#include "apps.h"

#include <cctype>
#include <string>

namespace aster {

namespace {

std::string normalize(std::string_view name) {
    if (const size_t slash = name.find_last_of("/\\"); slash != std::string_view::npos) {
        name.remove_prefix(slash + 1);
    }
    std::string out;
    for (const char c : name) {
        out += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    if (out.size() > 4 && out.compare(out.size() - 4, 4, ".exe") == 0) {
        out.resize(out.size() - 4);
    }
    return out;
}

} // namespace

bool listsApp(std::string_view list, std::string_view program) {
    const std::string name = normalize(program);
    if (name.empty()) {
        return false;
    }
    // Between commas: a name with spaces in it.
    for (std::string_view rest = list; !rest.empty();) {
        const size_t end = rest.find(',');
        std::string_view item = rest.substr(0, end);
        rest.remove_prefix(end == std::string_view::npos ? rest.size() : end + 1);
        const size_t first = item.find_first_not_of(" \t");
        if (first == std::string_view::npos) {
            continue;
        }
        item = item.substr(first, item.find_last_not_of(" \t") - first + 1);
        if (normalize(item) == name) {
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
        const size_t end = list.find(';');
        const std::string_view item = list.substr(0, end);
        list.remove_prefix(end == std::string_view::npos ? list.size() : end + 1);
        const size_t equals = item.find('=');
        if (equals == std::string_view::npos || !listsApp(item.substr(0, equals), program)) {
            continue;
        }
        const std::string_view profile = item.substr(equals + 1);
        const size_t first = profile.find_first_not_of(" \t");
        if (first == std::string_view::npos) {
            return std::string();
        }
        return std::string(profile.substr(first, profile.find_last_not_of(" \t") - first + 1));
    }
    return std::nullopt;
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

} // namespace aster
