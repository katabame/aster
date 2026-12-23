#pragma once

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace aster {

class Connection;
class Dictionary;
class LatticeConverter;
class UserDictionary;

// Where in a reading names may be that the dictionary does not have.
struct NamePlace {
    size_t begin = 0; // of the reading
    size_t end = 0;
    std::vector<std::string> names; // what is read like that
    // How much likelier one of them is meant than the words of the dictionary, by
    // Mozc's costs (the difference of the natural logarithms).
    float lead = 0.0f;
};

struct NameData {
    const Dictionary *names = nullptr; // names.tsv: reading<TAB>name, in order of the bytes
    const Dictionary *dictionary = nullptr;
    const Connection *connection = nullptr;
    const LatticeConverter *lattice = nullptr;
    const UserDictionary *user = nullptr; // null: none
};

// The places in `reading`, the likeliest first, where a name is at least as
// likely as `least` says (see NamePlace::lead), and that of the whole reading.
// `cost`: of a name, as Mozc's costs of words are.
std::vector<NamePlace> findNames(std::u32string_view reading, const NameData &data, int cost,
                                 float least);

} // namespace aster
