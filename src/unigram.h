#pragma once

#include <cstddef>
#include <functional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace aster {

// Cuts a text into the pieces that a language model knows, as SentencePiece does with those of
// the kind Unigram: of all ways, the one with the best sum of scores. (llama.cpp cuts some models
// of this kind in another way than they were trained with.)
class Unigram {
public:
    void clear() { *this = Unigram(); }
    void add(std::string_view piece, int id, float score);
    void addByte(unsigned char byte, int id) { bytes_[byte] = id; } // of what is in no piece
    // Whether any text can be cut (every byte has been added).
    bool isWhole() const;

    // (A space is ▁ in the pieces.)
    std::vector<int> cut(std::string_view text) const;
    // The byte that it stands for (-1: it is none of those).
    int byteOf(int id) const;

private:
    struct Hash {
        using is_transparent = void;
        size_t operator()(std::string_view text) const { return std::hash<std::string_view>()(text); }
    };
    struct Piece {
        int id = -1;
        float score = 0.0f;
    };
    std::unordered_map<std::string, Piece, Hash, std::equal_to<>> pieces_;
    std::vector<int> bytes_ = std::vector<int>(256, -1);
    size_t longest_ = 0; // piece, in bytes
    float least_ = 0.0f; // score
};

} // namespace aster
