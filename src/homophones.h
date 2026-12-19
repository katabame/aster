#pragma once

#include "segments.h"

#include <string>
#include <string_view>

namespace aster {

// `text`, a conversion of `reading`, with the words that `other`, another
// conversion of it, has in other kanji as they are there (以外と簡単, 意外と簡単:
// 意外と簡単). Only words of the dictionary that both write in kanji: what is in
// kana in one of them is a way of writing, not a mistake. `kept`: 1 for each kana
// whose word is to stay. Empty: there is none.
std::string withHomophonesOf(std::u32string_view text, std::u32string_view other,
                             std::u32string_view reading, const SegmentData &data,
                             std::u32string_view kept = {});

} // namespace aster
