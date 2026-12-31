// A kana layout of the user's (the setting KanaLayout), as the files of Yamabuki (.yab) and
// Benizara (.bnz) have them: kana on the keys, on several keys that are pressed together, with
// a thumb key, the space bar or Shift held, or after another key.
#pragma once

#include "chordtiming.h"
#include "key.h"

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace aster {

// One of these: a kana (or another character, as it is), a character as from the keyboard
// (of romaji, a digit, a mark that is written as the settings have it), or another key.
struct LayoutStep {
    char32_t kana = 0;
    char ch = 0;
    Key::Sym sym = Key::Sym::Other;
    bool operator==(const LayoutStep &) const = default;
};
struct LayoutOutput {
    std::vector<LayoutStep> steps;
    int plane = 0; // what the next key is on (0: nothing special)
    bool operator==(const LayoutOutput &) const = default;
};

class KanaLayout {
public:
    using Step = LayoutStep;
    using Output = LayoutOutput;
    // Keys by their codes (Key::code), but for the thumb keys, which the user chooses.
    static constexpr unsigned kLeftThumb = 1001, kRightThumb = 1002, kSpaceBar = 57;

    // The text of a file (in UTF-8). nullptr: there is no such layout in it.
    static std::shared_ptr<const KanaLayout> parse(std::string_view text);
    static std::shared_ptr<const KanaLayout> load(const std::string &path);

    const std::string &name() const { return name_; }
    size_t size() const { return outputs_.size() + shifted_.size() + planes_.size(); }
    size_t unusable() const { return unusable_; } // what is there and cannot be typed here

    // What keys type that are pressed together, in any order (nullptr: nothing).
    const Output *find(std::vector<unsigned> keys) const;
    // Whether more keys may make something with them.
    bool goesOn(std::vector<unsigned> keys) const;
    // With Shift, and after a key that leads to another plane.
    const Output *shifted(unsigned key) const;
    const Output *after(int plane, unsigned key) const;
    // Whether it is a key of the layout at all.
    bool has(unsigned key) const { return keys_.count(key) > 0; }

private:
    void add(std::vector<unsigned> keys, Output output);

    std::string name_;
    size_t unusable_ = 0;
    std::unordered_map<uint64_t, Output> outputs_; // by the keys, in order
    std::unordered_set<uint64_t> parts_;           // of what more keys go with
    std::unordered_map<unsigned, Output> shifted_;
    std::unordered_map<uint64_t, Output> planes_;
    std::unordered_set<unsigned> keys_;
};

// In the setting: the user's own, a file next to the user's dictionary.
inline constexpr const char *kOwnKanaLayout = "layout.txt";

// What the settings windows say about it.
std::string describeLayout(const KanaLayout &layout);

// The keys of a layout that are down, for one session, and what they turn out to type.
class LayoutKeys {
public:
    ChordTiming timing;
    struct Typed {
        const KanaLayout::Output *output = nullptr; // (nullptr: the layout has nothing for them)
        unsigned alone = 0; // or this key was pressed for what it does otherwise (a thumb key)
        std::vector<unsigned> keys{}; // that typed it, but for those that had typed something before
    };
    // Times are in milliseconds (0: not known).
    std::vector<Typed> press(const KanaLayout &layout, unsigned key, uint32_t time);
    std::vector<Typed> release(const KanaLayout &layout, unsigned key, uint32_t time);
    // Before another key is handled: what is pressed is all there will be.
    std::vector<Typed> take(const KanaLayout &layout);
    // The next key is on no other plane any more. False: it was not to be.
    bool leavePlane();
    bool holds(unsigned key) const;
    bool pending() const { return !pending_.empty(); }
    void clear();

private:
    struct Down {
        unsigned key = 0;
        uint32_t time = 0;
        bool used = false; // with others: it may go on being held for more
    };
    void typeAlone(const KanaLayout &layout, const Down &key, std::vector<Typed> &out);
    // `held`: how many of them, the first ones, had typed something before.
    bool typeTogether(const KanaLayout &layout, const std::vector<Down> &keys, std::vector<Typed> &out,
                      size_t held = 0);
    void settle(const KanaLayout &layout, uint32_t time, bool all, std::vector<Typed> &out);
    const Down *shiftFor(const KanaLayout &layout, unsigned key) const;
    void done(const KanaLayout::Output *output, std::vector<unsigned> keys, std::vector<Typed> &out);

    std::vector<Down> down_;    // typed already, and still held
    std::vector<Down> pending_; // not typed yet, in the order they went down
    int plane_ = 0;
};

} // namespace aster
