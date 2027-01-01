#include "handwriting.h"

#include "utf8.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <string_view>
#include <utility>

namespace aster {

namespace {

float squared(float value) { return value * value; }

// Tuned on kanji that were shaken, slanted, and written with strokes in another order, joined
// or left out.
constexpr float kStays = 0.02f, kMissing = 0.25f, kBent = 0.05f, kShape = 0.25f;

} // namespace

Handwriting::Line Handwriting::resampled(const Stroke &stroke) {
    Line out{};
    float total = 0;
    for (size_t i = 1; i < stroke.size(); ++i) {
        total += std::hypot(stroke[i].x - stroke[i - 1].x, stroke[i].y - stroke[i - 1].y);
    }
    if (total <= 0) {
        out.fill(stroke.empty() ? Point{} : stroke.front());
        return out;
    }
    float passed = 0;
    size_t i = 1;
    for (size_t n = 0; n < kPoints; ++n) {
        const float wanted = total * static_cast<float>(n) / static_cast<float>(kPoints - 1);
        float length = std::hypot(stroke[i].x - stroke[i - 1].x, stroke[i].y - stroke[i - 1].y);
        while (i + 1 < stroke.size() && passed + length < wanted) {
            passed += length;
            ++i;
            length = std::hypot(stroke[i].x - stroke[i - 1].x, stroke[i].y - stroke[i - 1].y);
        }
        const float t = length > 0 ? std::clamp((wanted - passed) / length, 0.0f, 1.0f) : 0.0f;
        out[n] = {stroke[i - 1].x + (stroke[i].x - stroke[i - 1].x) * t,
                  stroke[i - 1].y + (stroke[i].y - stroke[i - 1].y) * t};
    }
    return out;
}

void Handwriting::normalize(std::vector<Line> &lines) {
    float left = std::numeric_limits<float>::max(), top = left, right = -left, bottom = -left;
    for (const Line &line : lines) {
        for (const Point &p : line) {
            left = std::min(left, p.x);
            right = std::max(right, p.x);
            top = std::min(top, p.y);
            bottom = std::max(bottom, p.y);
        }
    }
    // (一 stays flat, and 日 narrower than it is high: somewhat.)
    const float longest = std::max({right - left, bottom - top, 1e-3f});
    const auto side = [longest](float length) {
        const float part = length / longest;
        return part < 0.25f ? longest : length * std::pow(part, -0.5f);
    };
    const float width = side(right - left), height = side(bottom - top);
    const float middleX = (left + right) / 2, middleY = (top + bottom) / 2;
    for (Line &line : lines) {
        for (Point &p : line) {
            p = {0.5f + (p.x - middleX) / width, 0.5f + (p.y - middleY) / height};
        }
    }
}

Handwriting::Features Handwriting::featuresOf(const std::vector<Line> &lines) {
    Features out{};
    for (const Line &line : lines) {
        for (size_t i = 1; i < kPoints; ++i) {
            const float dx = line[i].x - line[i - 1].x, dy = line[i].y - line[i - 1].y;
            const float length = std::hypot(dx, dy);
            if (length <= 0) {
                continue;
            }
            // Its direction (which way it is drawn does not matter), between two of the four.
            const float angle = (std::atan2(dy, dx) / 3.14159265f + 1.0f) * static_cast<float>(kDirections);
            const auto first = static_cast<size_t>(angle);
            const float second = angle - static_cast<float>(first);
            constexpr int kParts = 3; // of a piece, each in its place
            for (int part = 0; part < kParts; ++part) {
                const float t = (static_cast<float>(part) + 0.5f) / kParts;
                const float x = (line[i - 1].x + dx * t) * kGrid - 0.5f,
                            y = (line[i - 1].y + dy * t) * kGrid - 0.5f;
                const float cellX = std::floor(x), cellY = std::floor(y);
                for (int nx = 0; nx < 2; ++nx) {
                    for (int ny = 0; ny < 2; ++ny) {
                        const float px = cellX + static_cast<float>(nx), py = cellY + static_cast<float>(ny);
                        if (px < 0 || py < 0 || px >= kGrid || py >= kGrid) {
                            continue;
                        }
                        const float weight = length / kParts * (1 - std::abs(x - px)) * (1 - std::abs(y - py));
                        const size_t at = (static_cast<size_t>(py) * kGrid + static_cast<size_t>(px)) * kDirections;
                        out[at + first % kDirections] += weight * (1 - second);
                        out[at + (first + 1) % kDirections] += weight * second;
                    }
                }
            }
        }
    }
    float sum = 0;
    for (float &value : out) {
        value = std::sqrt(value); // (a long line is no more than two short ones)
        sum += value * value;
    }
    for (float &value : out) {
        value /= std::sqrt(std::max(sum, 1e-6f));
    }
    return out;
}

// The strokes of one for those of the other, whatever their order is: the nearest ones first.
float Handwriting::distance(const std::vector<Line> &written, const std::vector<Line> &kanji,
                            bool again) {
    struct Pair {
        float distance, order;
        uint16_t written, kanji;
        bool back;
    };
    std::vector<Pair> pairs;
    pairs.reserve(written.size() * kanji.size());
    for (size_t i = 0; i < written.size(); ++i) {
        for (size_t k = 0; k < kanji.size(); ++k) {
            float along = 0, back = 0;
            for (size_t p = 0; p < kPoints; ++p) {
                const Point &a = written[i][p], &b = kanji[k][p], &c = kanji[k][kPoints - 1 - p];
                along += squared(a.x - b.x) + squared(a.y - b.y);
                back += squared(a.x - c.x) + squared(a.y - c.y);
            }
            // (Drawn from the other end: that is rare.)
            const bool turned = back * 1.5f + 0.05f < along;
            const float order = 0.03f * std::abs(static_cast<float>(i) / static_cast<float>(written.size()) -
                                         static_cast<float>(k) / static_cast<float>(kanji.size()));
            const float d = std::sqrt((turned ? back * 1.5f + 0.05f : along) / kPoints) + order;
            pairs.push_back({d, order, static_cast<uint16_t>(i), static_cast<uint16_t>(k), turned});
        }
    }
    std::sort(pairs.begin(), pairs.end(),
              [](const Pair &a, const Pair &b) { return a.distance < b.distance; });
    std::vector<char> usedWritten(written.size()), usedKanji(kanji.size());
    std::vector<const Pair *> taken;
    const size_t few = std::min(written.size(), kanji.size());
    for (const Pair &pair : pairs) {
        if (taken.size() == few) {
            break;
        }
        if (!usedWritten[pair.written] && !usedKanji[pair.kanji]) {
            usedWritten[pair.written] = usedKanji[pair.kanji] = 1;
            taken.push_back(&pair);
        }
    }
    // Nobody writes in just the box of the kanji: what is written is moved, stretched and
    // slanted to where its strokes fit best (x' = a x + b y + c, and the same for y), but for
    // so much that it would be another one.
    float m[3][3] = {}, vx[3] = {}, vy[3] = {};
    for (const Pair *pair : taken) {
        for (size_t p = 0; p < kPoints; ++p) {
            const Point &from = written[pair->written][p];
            const Point &to = kanji[pair->kanji][pair->back ? kPoints - 1 - p : p];
            const float row[3] = {from.x, from.y, 1};
            for (int i = 0; i < 3; ++i) {
                for (int k = 0; k < 3; ++k) {
                    m[i][k] += row[i] * row[k];
                }
                vx[i] += row[i] * (to.x - from.x);
                vy[i] += row[i] * (to.y - from.y);
            }
        }
    }
    const float points = static_cast<float>(taken.size() * kPoints);
    m[0][0] += kStays * points;
    m[1][1] += kStays * points;
    m[2][2] += 0.1f * kStays * points;
    // (By Cramer's rule.)
    const auto det = [](const float (&d)[3][3]) {
        return d[0][0] * (d[1][1] * d[2][2] - d[1][2] * d[2][1]) -
               d[0][1] * (d[1][0] * d[2][2] - d[1][2] * d[2][0]) +
               d[0][2] * (d[1][0] * d[2][1] - d[1][1] * d[2][0]);
    };
    const float whole = det(m);
    float ax[3] = {}, ay[3] = {};
    for (int column = 0; column < 3 && std::abs(whole) > 1e-9f; ++column) {
        float x[3][3], y[3][3];
        for (int i = 0; i < 3; ++i) {
            for (int k = 0; k < 3; ++k) {
                x[i][k] = k == column ? vx[i] : m[i][k];
                y[i][k] = k == column ? vy[i] : m[i][k];
            }
        }
        ax[column] = det(x) / whole;
        ay[column] = det(y) / whole;
    }
    const float bent =
        kBent * std::sqrt(squared(ax[0]) + squared(ax[1]) + squared(ay[0]) + squared(ay[1]));
    if (again) {
        std::vector<Line> fitted = written;
        for (Line &line : fitted) {
            for (Point &p : line) {
                p = {p.x + ax[0] * p.x + ax[1] * p.y + ax[2], p.y + ay[0] * p.x + ay[1] * p.y + ay[2]};
            }
        }
        return distance(fitted, kanji, false) + bent;
    }
    float sum = 0;
    for (const Pair *pair : taken) {
        float all = 0;
        for (size_t p = 0; p < kPoints; ++p) {
            const Point &from = written[pair->written][p];
            const Point &to = kanji[pair->kanji][pair->back ? kPoints - 1 - p : p];
            all += squared(from.x + ax[0] * from.x + ax[1] * from.y + ax[2] - to.x) +
                   squared(from.y + ay[0] * from.x + ay[1] * from.y + ay[2] - to.y);
        }
        sum += std::sqrt(all / kPoints) + pair->order + (pair->back ? 0.05f : 0.0f);
    }
    const auto more = static_cast<float>(std::max(written.size(), kanji.size()));
    const float missing = more - static_cast<float>(few);
    return (sum + kMissing * missing) / more + bent;
}

bool Handwriting::load(const std::string &path) {
    const auto text = fileContents(pathFromUtf8(path));
    std::vector<Kanji> all;
    for (std::string_view rest = text ? std::string_view(*text) : std::string_view(); !rest.empty();) {
        const size_t end = std::min(rest.find('\n'), rest.size());
        std::string_view line = rest.substr(0, end);
        rest.remove_prefix(std::min(end + 1, rest.size()));
        const size_t tab = line.find('\t');
        if (tab == std::string_view::npos) {
            continue;
        }
        Kanji kanji;
        kanji.text = std::string(line.substr(0, tab));
        line.remove_prefix(tab + 1);
        constexpr size_t kLength = 2 * kPoints;
        for (; line.size() >= kLength; line.remove_prefix(std::min(kLength + 1, line.size()))) {
            Line stroke{};
            for (size_t i = 0; i < kPoints; ++i) {
                stroke[i] = {static_cast<float>(line[2 * i] - '0'), static_cast<float>(line[2 * i + 1] - '0')};
            }
            kanji.lines.push_back(stroke);
        }
        if (!kanji.lines.empty()) {
            normalize(kanji.lines);
            kanji.features = featuresOf(kanji.lines);
            all.push_back(std::move(kanji));
        }
    }
    kanji_ = std::move(all);
    return loaded();
}

std::vector<std::string> Handwriting::find(const std::vector<Stroke> &strokes, size_t count) const {
    std::vector<Line> written;
    for (const Stroke &stroke : strokes) {
        if (!stroke.empty()) {
            written.push_back(resampled(stroke));
        }
    }
    constexpr size_t kMostStrokes = 60, kLooked = 1500;
    if (written.empty() || written.size() > kMostStrokes) {
        return {};
    }
    normalize(written);
    const Features features = featuresOf(written);
    std::vector<std::pair<float, const Kanji *>> found;
    for (const Kanji &kanji : kanji_) {
        float same = 0;
        for (size_t i = 0; i < kFeatures; ++i) {
            same += features[i] * kanji.features[i];
        }
        const auto more = std::abs(static_cast<float>(kanji.lines.size()) - static_cast<float>(written.size()));
        found.emplace_back(1 - same + 0.01f * more, &kanji);
    }
    const auto nearer = [](const auto &a, const auto &b) { return a.first < b.first; };
    const size_t looked = std::min(found.size(), kLooked);
    std::partial_sort(found.begin(), found.begin() + static_cast<std::ptrdiff_t>(looked), found.end(), nearer);
    found.resize(looked);
    for (auto &[far, kanji] : found) {
        far = kShape * far + distance(written, kanji->lines);
    }
    std::stable_sort(found.begin(), found.end(), nearer);
    std::vector<std::string> out;
    for (const auto &[far, kanji] : found) {
        if (out.size() == count) {
            break;
        }
        out.push_back(kanji->text);
    }
    return out;
}

} // namespace aster
