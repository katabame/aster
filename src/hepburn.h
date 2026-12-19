#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace aster {

// A reading in Roman letters (ヘボン式), the likeliest first: as in passports
// (Tokyo, Shimbashi), the same in capitals, and with signs for long vowels as
// the cabinet notice of 2025 writes them (Tōkyō, Shinbashi). Without those
// that look the same. Empty: it is not only kana.
//
// Only the reading is known: the おう of おもう is taken for a long vowel, too.
std::vector<std::string> hepburn(std::u32string_view reading);

} // namespace aster
