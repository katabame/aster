#pragma once

// The names in an address book (.vcf, as phones, mail programs and Google Contacts export it):
// those whose readings are written there become words of a dictionary of their own. Nothing else
// of it is looked at, no address or number.

#include "userdictionary.h"

#include <cstddef>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace aster {

// The file with these words, in the folder "dictionaries" next to the user's (dictionaries.h).
inline constexpr const char *kContactsDictionary = "contacts.tsv";

struct Contacts {
    std::vector<UserWord> words; // 姓, 名 and 組織, each once, as they come
    size_t people = 0;
    size_t unread = 0; // of these, those with a name in kanji and no reading
};

// `shiftJis` makes UTF-8 of a text of Windows from before that, as old phones write.
// nullopt: it is no such file.
std::optional<Contacts>
readContacts(std::string_view bytes,
             const std::function<std::optional<std::string>(const std::string &)> &shiftJis = {});

// What a dictionary file with these words has in it.
std::string dictionaryText(const std::vector<UserWord> &words, std::string_view title);

} // namespace aster
