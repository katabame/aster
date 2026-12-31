#pragma once

#include "chordtiming.h"
#include "kanachords.h"

#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace aster {

class ChordTable;

// Finds the times (ChordTiming) with which what somebody types comes out right, from sentences
// that they typed with their own fingers. Only the times are kept, and only here.
class ChordFit {
public:
    struct Event {
        unsigned key = 0; // a letter, or the code of a key of the layout
        uint32_t time = 0;
        bool down = false;
    };
    // `layout` null: romaji.
    ChordFit(std::shared_ptr<const KanaLayout> layout, std::shared_ptr<const ChordTable> table)
        : layout_(std::move(layout)), table_(std::move(table)) {}

    // The sentences to type, in kana.
    static const std::vector<std::u32string> &sentences();
    // What comes out of the keys.
    std::u32string typed(const std::vector<Event> &keys, const ChordTiming &timing) const;
    void add(std::u32string sentence, std::vector<Event> keys);

    struct Result {
        ChordTiming timing;
        size_t before = 0; // kana that came out wrong with the times there were
        size_t after = 0;
        size_t kana = 0; // of all sentences
        // Something else than these was typed.
        bool isOther() const { return after * 3 > kana; }
    };
    // Those times change that make it better, as little as does.
    Result fit(const ChordTiming &now) const;

private:
    size_t wrong(const ChordTiming &timing) const;

    std::shared_ptr<const KanaLayout> layout_;
    std::shared_ptr<const ChordTable> table_;
    struct Sample {
        std::u32string sentence;
        std::vector<Event> keys;
    };
    std::vector<Sample> samples_;
};

// The window for it in both settings programs: one sentence after the other, with the keys as
// they go down and up.
class FitRun {
public:
    FitRun(std::shared_ptr<const KanaLayout> layout, std::shared_ptr<const ChordTable> table,
           const ChordTiming &now)
        : fit_(std::move(layout), std::move(table)), now_(now) {}
    void key(unsigned key, uint32_t time, bool down);
    // The sentence to type ("": all were typed), and what came out of the keys so far.
    std::string sentence() const;
    std::string typed() const;
    std::string progress() const; // 2 / 8
    void again() { keys_.clear(); } // this sentence
    // The next one. False: nothing was typed for this one yet.
    bool next();
    ChordFit::Result result() const { return fit_.fit(now_); }

private:
    ChordFit fit_;
    ChordTiming now_;
    size_t at_ = 0;
    std::vector<ChordFit::Event> keys_;
};

// What to tell of it.
std::string describeFit(const ChordFit::Result &result);

} // namespace aster
