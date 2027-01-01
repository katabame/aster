#include "chordfit.h"

#include "chord.h"
#include "kana.h"
#include "romaji.h"
#include "keyshift.h"
#include "utf8.h"

#include <algorithm>
#include <charconv>
#include <utility>

namespace aster {

std::optional<ChordTiming> ChordTiming::parse(std::string_view text) {
    ChordTiming out;
    if (text.find_first_not_of(" ,") == std::string_view::npos) {
        return out;
    }
    uint32_t *const values[] = {&out.together, &out.apart, &out.farApart,
                                &out.overlap,  &out.pair,  &out.held};
    for (uint32_t *value : values) {
        text.remove_prefix(std::min(text.find_first_not_of(" ,"), text.size()));
        const auto parsed = std::from_chars(text.data(), text.data() + text.size(), *value);
        if (parsed.ec != std::errc{} || *value < 5 || *value > 500) {
            return std::nullopt;
        }
        text.remove_prefix(static_cast<size_t>(parsed.ptr - text.data()));
    }
    const bool ends = text.find_first_not_of(" ,") == std::string_view::npos;
    return ends && out.together <= out.apart && out.apart <= out.farApart ? std::optional(out)
                                                                          : std::nullopt;
}

std::string ChordTiming::text() const {
    if (*this == ChordTiming()) {
        return {};
    }
    std::string out;
    for (const uint32_t value : {together, apart, farApart, overlap, pair, held}) {
        out += (out.empty() ? "" : ", ") + std::to_string(value);
    }
    return out;
}

const std::vector<std::u32string> &ChordFit::sentences() {
    static const std::vector<std::u32string> all = {
        U"きょうはとてもいいてんきですね",      U"あしたのかいぎはごごさんじからです",
        U"しゃしんをとってともだちにおくった",  U"でんしゃがおくれているのでさきにはじめてください",
        U"あたらしいみせのりょうりをたべてみたい", U"しゅうまつはやまにのぼるつもりです",
        U"よていがかわったのでれんらくします",  U"このほんはさいごまでおもしろかった"};
    return all;
}

std::u32string ChordFit::typed(const std::vector<Event> &keys, const ChordTiming &timing) const {
    std::u32string out;
    if (layout_) {
        LayoutKeys pressed;
        pressed.timing = timing;
        auto put = [&out](const std::vector<LayoutKeys::Typed> &made) {
            for (const auto &one : made) {
                for (const auto &step : one.output ? one.output->steps : std::vector<LayoutStep>()) {
                    if (step.kana != 0) {
                        out += step.kana;
                    } else if (step.sym == Key::Sym::BackSpace && !out.empty()) {
                        out.pop_back();
                    }
                }
            }
        };
        for (const Event &event : keys) {
            put(event.down ? pressed.press(*layout_, event.key, event.time)
                           : pressed.release(*layout_, event.key, event.time));
        }
        put(pressed.take(*layout_));
        return out;
    }
    Chord chord;
    chord.timing = timing;
    std::string romaji;
    auto put = [&romaji](const std::vector<ChordKeys> &chords) {
        for (const auto &one : chords) {
            romaji += one.romaji;
        }
    };
    for (const Event &event : keys) {
        if (event.down) {
            chord.press(static_cast<char>(event.key), event.time);
        } else {
            put(chord.release(static_cast<char>(event.key), event.time, table_.get()));
        }
    }
    put(chord.take(table_.get()));
    return readingOf(romaji);
}

void ChordFit::add(std::u32string sentence, std::vector<Event> keys) {
    samples_.push_back({std::move(sentence), std::move(keys)});
}

size_t ChordFit::wrong(const ChordTiming &timing) const {
    size_t all = 0;
    for (const Sample &sample : samples_) {
        const std::u32string got = typed(sample.keys, timing);
        const std::u32string &want = sample.sentence;
        std::vector<size_t> row(want.size() + 1);
        for (size_t j = 0; j < row.size(); ++j) {
            row[j] = j;
        }
        for (size_t i = 1; i <= got.size(); ++i) {
            size_t corner = std::exchange(row[0], i);
            for (size_t j = 1; j <= want.size(); ++j) {
                const size_t with = corner + (got[i - 1] != want[j - 1] ? 1 : 0);
                corner = row[j];
                row[j] = std::min({row[j] + 1, row[j - 1] + 1, with});
            }
        }
        all += row.back();
    }
    return all;
}

ChordFit::Result ChordFit::fit(const ChordTiming &now) const {
    Result out;
    out.timing = now;
    out.before = out.after = wrong(now);
    for (const Sample &sample : samples_) {
        out.kana += sample.sentence.size();
    }
    // One of them after the other, in several rounds: they hardly depend on each other. Of
    // times that are as good, the middle of those next to each other: what is typed later is
    // a little quicker or slower.
    const std::vector<uint32_t ChordTiming::*> parts =
        layout_ ? std::vector{&ChordTiming::pair, &ChordTiming::held}
                : std::vector{&ChordTiming::apart, &ChordTiming::farApart, &ChordTiming::overlap,
                              &ChordTiming::together};
    constexpr uint32_t kStep = 5, kLeast = 10, kMost = 200;
    for (int round = 0; round < 3; ++round) {
        const size_t before = out.after;
        for (const auto part : parts) {
            std::vector<std::pair<size_t, uint32_t>> found; // (wrong, the time)
            for (uint32_t value = kLeast; value <= kMost; value += kStep) {
                ChordTiming with = out.timing;
                with.*part = value;
                if (with.together <= with.apart && with.apart <= with.farApart) {
                    found.emplace_back(wrong(with), value);
                }
            }
            if (found.empty()) {
                continue; // (the others are longer than what is tried here)
            }
            const size_t least = std::min_element(found.begin(), found.end())->first;
            if (least >= out.after) {
                continue; // (as they are they do as well)
            }
            size_t best = 0, length = 0;
            for (size_t i = 0; i < found.size();) {
                size_t end = i;
                while (end < found.size() && found[end].first == least) {
                    ++end;
                }
                if (end - i > length) {
                    best = i;
                    length = end - i;
                }
                i = std::max(end, i + 1);
            }
            out.timing.*part = found[best + length / 2].second;
            out.after = least;
        }
        if (out.after == before) {
            break;
        }
    }
    if (out.isOther()) {
        out.timing = now;
    }
    return out;
}

void FitRun::key(unsigned key, uint32_t time, bool down) {
    // (The keyboard repeats a key that is held. A time of 0 would mean that it is not known.)
    size_t held = 0;
    for (const auto &event : keys_) {
        if (event.key == key) {
            held = event.down ? 1 : 0;
        }
    }
    if (key != 0 && down == (held == 0)) {
        keys_.push_back({key, std::max<uint32_t>(time, 1), down});
    }
}

std::string FitRun::sentence() const {
    const auto &all = ChordFit::sentences();
    return at_ < all.size() ? toU8(all[at_]) : std::string();
}

std::string FitRun::typed() const { return toU8(fit_.typed(keys_, now_)); }

std::string FitRun::progress() const {
    const size_t all = ChordFit::sentences().size();
    return std::to_string(std::min(at_ + 1, all)) + " / " + std::to_string(all);
}

bool FitRun::next() {
    if (at_ >= ChordFit::sentences().size() || keys_.empty()) {
        return false;
    }
    fit_.add(ChordFit::sentences()[at_++], std::exchange(keys_, {}));
    return true;
}

std::string describeFit(const ChordFit::Result &result) {
    const std::string all = " / " + std::to_string(result.kana) + " 字";
    if (result.isOther()) {
        return "文と違うものが多いので、合わせられません（" + std::to_string(result.after) + all +
               "）。下の文のとおりに、同時押しで打ってください。";
    }
    if (result.after >= result.before) {
        return "今の判定のままで合っています（違う字になったもの: " + std::to_string(result.before) + all +
               "）。";
    }
    return "違う字になったもの: 今の判定では " + std::to_string(result.before) + all +
           "、指に合わせると " + std::to_string(result.after) + all + "。";
}

} // namespace aster
