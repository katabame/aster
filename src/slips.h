#pragma once

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace aster {

// Words and phrases that are often remembered wrongly (data/corrections.tsv): しゅみれーしょん
// for シミュレーション, まとをえた for 的を射た. Mozc's data has others, for a whole reading only
// (Extra::Kind::Correction); these are found within a sentence as well.
class Slips {
public:
    struct Found {
        std::u32string reading;         // all of it, as it should be
        std::u32string right;           // the part that was wrong
        std::vector<std::string> texts; // how that is written: one of these
        bool whole = false;             // there is nothing else, and it is a whole word
    };

    bool load(const std::string &path);
    void assign(std::string_view text);
    size_t size() const { return slips_.size(); }

    // The first of them in a reading (of those that begin there, the longest).
    std::optional<Found> find(std::u32string_view reading) const;

private:
    struct Slip {
        std::u32string right;
        std::vector<std::string> texts;
        bool behindAny = false;
        bool beforeAny = false;
    };
    std::unordered_map<std::u32string, Slip> slips_;
    size_t longest_ = 0;
};

} // namespace aster
