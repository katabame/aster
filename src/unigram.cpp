#include "unigram.h"

#include <algorithm>
#include <limits>

namespace aster {

namespace {

constexpr const char *kSpace = "\xE2\x96\x81"; // ▁

size_t lengthAt(std::string_view text, size_t at) {
    const auto lead = static_cast<unsigned char>(text[at]);
    const size_t length = lead < 0x80 ? 1 : lead < 0xE0 ? 2 : lead < 0xF0 ? 3 : 4;
    return std::min(length, text.size() - at);
}

} // namespace

void Unigram::add(std::string_view piece, int id, float score) {
    least_ = std::min(least_, score);
    longest_ = std::max(longest_, piece.size());
    pieces_.try_emplace(std::string(piece), Piece{id, score});
}

bool Unigram::isWhole() const { return std::find(bytes_.begin(), bytes_.end(), -1) == bytes_.end(); }

int Unigram::byteOf(int id) const {
    const auto byte = std::find(bytes_.begin(), bytes_.end(), id);
    return byte == bytes_.end() ? -1 : static_cast<int>(byte - bytes_.begin());
}

std::vector<int> Unigram::cut(std::string_view given) const {
    std::string text;
    for (const char c : given) {
        text += c == ' ' ? std::string(kSpace) : std::string(1, c);
    }
    struct Best {
        float score = -std::numeric_limits<float>::infinity();
        size_t from = 0;
        int id = -1; // (-1: in no piece)
    };
    const float unknown = least_ - 10.0f; // (as SentencePiece has it)
    std::vector<Best> best(text.size() + 1);
    best[0].score = 0.0f;
    for (size_t i = 0; i < text.size(); i += lengthAt(text, i)) {
        const size_t one = lengthAt(text, i);
        bool known = false;
        for (size_t end = i + one; end <= std::min(text.size(), i + longest_);
             end += end < text.size() ? lengthAt(text, end) : 1) {
            const auto piece = pieces_.find(std::string_view(text).substr(i, end - i));
            if (piece == pieces_.end()) {
                continue;
            }
            known = known || end == i + one;
            if (const float score = best[i].score + piece->second.score; score > best[end].score) {
                best[end] = {score, i, piece->second.id};
            }
        }
        if (const float score = best[i].score + unknown; !known && score > best[i + one].score) {
            best[i + one] = {score, i, -1};
        }
    }
    std::vector<int> tokens;
    for (size_t end = text.size(); end > 0; end = best[end].from) {
        if (best[end].id >= 0) {
            tokens.push_back(best[end].id);
            continue;
        }
        for (size_t i = end; i > best[end].from; --i) {
            tokens.push_back(bytes_[static_cast<unsigned char>(text[i - 1])]);
        }
    }
    std::reverse(tokens.begin(), tokens.end());
    return tokens;
}

} // namespace aster
