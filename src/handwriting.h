#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace aster {

// Finds kanji by how they are written (strokes.tsv, from KanjiVG): with a pen, a finger or the
// mouse. The strokes may be in another order, a few of them missing, or two joined to one.
class Handwriting {
public:
    struct Point {
        float x = 0, y = 0;
    };
    using Stroke = std::vector<Point>;

    bool load(const std::string &path);
    bool loaded() const { return !kanji_.empty(); }
    // The kanji that look most like it, the likeliest first.
    std::vector<std::string> find(const std::vector<Stroke> &strokes, size_t count = 20) const;

private:
    static constexpr size_t kPoints = 8; // of a stroke
    static constexpr size_t kGrid = 8, kDirections = 4;
    static constexpr size_t kFeatures = kGrid * kGrid * kDirections;
    using Line = std::array<Point, kPoints>; // a stroke, points at equal distances
    using Features = std::array<float, kFeatures>;
    // In a box of its own size, with the points of all strokes as `points` has them.
    static void normalize(std::vector<Line> &lines);
    static Line resampled(const Stroke &stroke);
    // How much of a line in which direction there is in each part of the box.
    static Features featuresOf(const std::vector<Line> &lines);
    // `again`: which stroke is which is looked at once more after that.
    static float distance(const std::vector<Line> &written, const std::vector<Line> &kanji,
                          bool again = true);

    struct Kanji {
        std::string text;
        std::vector<Line> lines;
        Features features;
    };
    std::vector<Kanji> kanji_;
};

} // namespace aster
