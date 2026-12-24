#pragma once

// The colors of the candidate window: a scheme, and colors of the user's own
// over it. Shared by the text service and the settings window.

#include "common.h"

#include <windows.h>

#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace aster::win {

struct CandidateColors {
    COLORREF background;
    COLORREF text;
    COLORREF selected;        // behind the selected candidate
    COLORREF selectedText;
    COLORREF selectedComment; // its number and comment
    COLORREF comment;         // numbers, comments, the line above
    COLORREF border;
};

// "#RRGGBB" (the "#" may be left out).
std::optional<COLORREF> parseColor(std::string_view text);
std::string formatColor(COLORREF color);

enum class ColorScheme { System, Light, Dark };

struct ColorSettings {
    ColorScheme scheme = ColorScheme::System;
    // Not set: the color of the scheme.
    std::optional<COLORREF> background;
    std::optional<COLORREF> text;
    std::optional<COLORREF> selected;
    std::optional<COLORREF> selectedText;
    std::optional<COLORREF> comment;
    std::optional<COLORREF> border;

    // `get` returns the value of a setting ("": not set). Values that cannot
    // be read count as not set; they are returned in `unknown`.
    static ColorSettings read(const std::function<std::string(const char *key)> &get,
                              std::vector<std::string> *unknown = nullptr);
};

// The font of the candidates; comments are smaller.
constexpr wchar_t kCandidateFont[] = L"Yu Gothic UI";
constexpr int kCandidatePoints = 12, kMinCandidatePoints = 8, kMaxCandidatePoints = 32;
constexpr int smallPoints(int points) { return points * 3 / 4; }

// Whether Windows shows everything in the few colors the user chose for that.
bool highContrast();

// `systemDark`: what ColorScheme::System stands for.
CandidateColors resolveColors(const ColorSettings &settings, bool systemDark);
// The same for the mode Windows is in now (dark, high contrast).
CandidateColors currentColors(const ColorSettings &settings);

} // namespace aster::win
