#pragma once

#include "dictionary.h"

#include <cstddef>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace aster {

struct SegmentData;

// The towns of the cities of Japan by how they read (data/towns.tsv): 諫早市 and かなやまち are
// 金谷町. Hardly any reading has two of them in one city, and only half of them are words of the
// dictionary.
class Towns {
public:
    bool load(const std::string &path) { return dictionary_.load(path); }
    bool loaded() const { return dictionary_.loaded(); }

    bool isCity(std::string_view text) const;
    // The town of a city whose reading `reading` begins with, the longest, best first, with
    // how much of it that is. Empty: there is none.
    struct Match {
        size_t length = 0; // kana
        std::vector<std::string> names;
    };
    Match find(std::string_view city, std::u32string_view reading) const;

    // The conversions of `reading` with the towns in it as they are written: where a candidate
    // has a city, or the text left of it ends with one (`before`), what follows is one of its
    // towns. The likeliest first (nothing: there is no town in it).
    std::vector<std::string> inConversion(const std::vector<std::string> &candidates,
                                          std::u32string_view reading, std::string_view before,
                                          const SegmentData &data) const;

    // The postal code of the address that a text has (諫早市金谷町1-2), and where that begins and
    // ends without what is not in the table. nullopt: there is none.
    struct Address {
        std::string code; // seven digits
        size_t begin = 0; // characters
        size_t end = 0;
    };
    std::optional<Address> addressIn(std::u32string_view text) const;

private:
    Dictionary dictionary_;
};

} // namespace aster
