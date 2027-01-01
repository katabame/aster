#pragma once

#include "homophones.h"

#include <string_view>
#include <vector>

namespace aster {

// Why a phrase is wrong, as it is shown. (Of those, the first and the last are usual in talk:
// nobody is stopped from sending them. See sendcheck.cpp.)
constexpr const char *kSaidTwice = "意味の重なり"; // 後で後悔する
constexpr const char *kIdiom = "慣用句の誤り";     // 的を得た
constexpr const char *kWrongKana = "かなの誤り";   // こんにちわ
constexpr const char *kWrongKanji = "漢字の誤り";  // 絶対絶命
constexpr const char *kTalk = "話し言葉";          // 違くて

// The phrases of a text that are often written wrongly, with what is right, in the order they
// are in. By a table written by hand: only what is wrong whatever it is about.
std::vector<Homophone> misusesOf(std::u32string_view text);

} // namespace aster
