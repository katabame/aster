#include "colors.h"

#include <algorithm>
#include <cctype>
#include <cstdio>

namespace aster::win {

namespace {

constexpr CandidateColors kLight = {
    RGB(0xff, 0xff, 0xff), RGB(0x1f, 0x1f, 0x1f), RGB(0xe4, 0xda, 0xf6), RGB(0x1f, 0x1f, 0x1f),
    RGB(0x76, 0x6e, 0x84), RGB(0x76, 0x6e, 0x84), RGB(0xb4, 0xa8, 0xcc)};
constexpr CandidateColors kDark = {
    RGB(0x26, 0x24, 0x2b), RGB(0xf0, 0xf0, 0xf0), RGB(0x4d, 0x3f, 0x6e), RGB(0xff, 0xff, 0xff),
    RGB(0xc4, 0xbc, 0xd2), RGB(0xb0, 0xa8, 0xbe), RGB(0x5f, 0x55, 0x76)};

bool isDark(COLORREF c) {
    return GetRValue(c) * 299 + GetGValue(c) * 587 + GetBValue(c) * 114 < 128 * 1000;
}

bool appsUseDarkMode() {
    DWORD light = 1;
    DWORD size = sizeof(light);
    return RegGetValueW(HKEY_CURRENT_USER,
                        L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                        L"AppsUseLightTheme", RRF_RT_REG_DWORD, nullptr, &light,
                        &size) == ERROR_SUCCESS &&
           light == 0;
}

} // namespace

bool highContrast() {
    HIGHCONTRASTW contrast{};
    contrast.cbSize = sizeof(contrast);
    return SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(contrast), &contrast, 0) &&
           (contrast.dwFlags & HCF_HIGHCONTRASTON);
}

std::optional<COLORREF> parseColor(std::string_view text) {
    if (!text.empty() && text.front() == '#') {
        text.remove_prefix(1);
    }
    if (text.size() != 6 || !std::all_of(text.begin(), text.end(), [](unsigned char c) {
            return std::isxdigit(c) != 0;
        })) {
        return std::nullopt;
    }
    const unsigned long n = std::stoul(std::string(text), nullptr, 16);
    return RGB((n >> 16) & 0xff, (n >> 8) & 0xff, n & 0xff);
}

std::string formatColor(COLORREF color) {
    char out[8];
    std::snprintf(out, sizeof(out), "#%02X%02X%02X", static_cast<unsigned>(GetRValue(color)),
                  static_cast<unsigned>(GetGValue(color)), static_cast<unsigned>(GetBValue(color)));
    return out;
}

ColorSettings ColorSettings::read(const std::function<std::string(const char *key)> &get,
                                  std::vector<std::string> *unknown) {
    ColorSettings settings;
    auto reject = [unknown](const char *key, const std::string &value) {
        if (unknown) {
            unknown->push_back(std::string(key) + "=" + value);
        }
    };
    std::string scheme = get("ColorScheme");
    std::transform(scheme.begin(), scheme.end(), scheme.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (scheme == "light") {
        settings.scheme = ColorScheme::Light;
    } else if (scheme == "dark") {
        settings.scheme = ColorScheme::Dark;
    } else if (!scheme.empty() && scheme != "system") {
        reject("ColorScheme", scheme);
    }
    auto color = [&](const char *key) {
        const std::string value = get(key);
        const auto parsed = parseColor(value);
        if (!parsed && !value.empty()) {
            reject(key, value);
        }
        return parsed;
    };
    settings.background = color("ColorBackground");
    settings.text = color("ColorText");
    settings.selected = color("ColorSelected");
    settings.selectedText = color("ColorSelectedText");
    settings.comment = color("ColorComment");
    settings.border = color("ColorBorder");
    return settings;
}

CandidateColors resolveColors(const ColorSettings &settings, bool systemDark) {
    bool dark = settings.scheme == ColorScheme::Dark;
    if (settings.scheme == ColorScheme::System) {
        // The other colors have to be readable on a background of the user's.
        dark = settings.background ? isDark(*settings.background) : systemDark;
    }
    CandidateColors colors = dark ? kDark : kLight;
    colors.background = settings.background.value_or(colors.background);
    colors.text = settings.text.value_or(colors.text);
    colors.selected = settings.selected.value_or(colors.selected);
    colors.comment = settings.comment.value_or(colors.comment);
    colors.border = settings.border.value_or(colors.border);
    // The selected candidate looks like the others unless it has a color.
    colors.selectedText = settings.selectedText.value_or(
        settings.text.value_or(colors.selectedText));
    colors.selectedComment = settings.selectedText.value_or(
        settings.comment.value_or(colors.selectedComment));
    return colors;
}

CandidateColors currentColors(const ColorSettings &settings) {
    if (settings.scheme == ColorScheme::System && highContrast()) {
        const COLORREF text = GetSysColor(COLOR_WINDOWTEXT);
        const COLORREF selectedText = GetSysColor(COLOR_HIGHLIGHTTEXT);
        return {GetSysColor(COLOR_WINDOW), text, GetSysColor(COLOR_HIGHLIGHT), selectedText,
                selectedText, text, text};
    }
    return resolveColors(settings,
                         settings.scheme == ColorScheme::System && appsUseDarkMode());
}

} // namespace aster::win
