#pragma once

// The user's words of other input methods: the file that Mozc and Google Japanese Input keep them
// in, and the texts that these, MS-IME and ATOK write.

#include "userdictionary.h"

#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace aster {

// The words of a user_dictionary.db (a UserDictionaryStorage in protocol buffers). nullopt: it is none.
std::optional<std::vector<UserWord>> mozcWords(std::string_view bytes);

// The part of speech as Mozc and Aster have it (さ行五段, サ行五段* → 動詞サ行五段). One that is not known
// stays as it is.
std::string mozcPosOf(std::string_view name);

// The words of a file, whichever of these it is. `shiftJis` makes UTF-8 of a text of Windows from
// before that. nullopt: it cannot be read, or has none.
std::optional<std::vector<UserWord>>
wordsFrom(const std::filesystem::path &file,
          const std::function<std::optional<std::string>(const std::string &)> &shiftJis = {});

// The files of Mozc and Google Japanese Input that are on this computer, with their names.
struct MozcDictionary {
    std::string name; // Mozc
    std::filesystem::path file;
};
std::vector<MozcDictionary> mozcDictionaries();

} // namespace aster
