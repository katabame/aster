#include "thumbshift.h"

namespace aster {

namespace {

struct ThumbKey {
    unsigned code;
    char32_t plain;
    char32_t right; // with the right thumb key
    char32_t left;
};

constexpr ThumbKey kKeys[] = {
    // The digits select candidates and stay digits alone.
    {2, 0, 0, U'？'},        {3, 0, 0, U'／'},        {4, 0, 0, U'～'},
    {5, 0, 0, U'「'},        {6, 0, 0, U'」'},        {7, 0, U'［', 0},
    {8, 0, U'］', 0},        {9, 0, U'（', 0},        {10, 0, U'）', 0},
    {16, U'。', 0, U'ぁ'},   {17, U'か', U'が', U'え'}, {18, U'た', U'だ', U'り'},
    {19, U'こ', U'ご', U'ゃ'}, {20, U'さ', U'ざ', U'れ'}, {21, U'ら', U'よ', U'ぱ'},
    {22, U'ち', U'に', U'ぢ'}, {23, U'く', U'る', U'ぐ'}, {24, U'つ', U'ま', U'づ'},
    {25, U'，', U'ぇ', U'ぴ'}, {26, U'、', 0, 0},       {27, U'゛', U'゜', U'゜'},
    {30, U'う', U'ゔ', U'を'}, {31, U'し', U'じ', U'あ'}, {32, U'て', U'で', U'な'},
    {33, U'け', U'げ', U'ゅ'}, {34, U'せ', U'ぜ', U'も'}, {35, U'は', U'み', U'ば'},
    {36, U'と', U'お', U'ど'}, {37, U'き', U'の', U'ぎ'}, {38, U'い', U'ょ', U'ぽ'},
    {39, U'ん', U'っ', 0},
    {44, U'．', 0, U'ぅ'},   {45, U'ひ', U'び', U'ー'}, {46, U'す', U'ず', U'ろ'},
    {47, U'ふ', U'ぶ', U'や'}, {48, U'へ', U'べ', U'ぃ'}, {49, U'め', U'ぬ', U'ぷ'},
    {50, U'そ', U'ゆ', U'ぞ'}, {51, U'ね', U'む', U'ぺ'}, {52, U'ほ', U'わ', U'ぼ'},
    {53, U'・', U'ぉ', 0},
};

} // namespace

char32_t thumbKana(unsigned code, ThumbFace face) {
    for (const auto &key : kKeys) {
        if (key.code == code) {
            const char32_t kana = face == ThumbFace::Left    ? key.left
                                  : face == ThumbFace::Right ? key.right
                                                             : 0;
            return kana != 0 ? kana : key.plain;
        }
    }
    return 0;
}

bool ThumbShift::pressThumb(ThumbFace face, uint32_t time, uint32_t limit) {
    if (down_ == face) {
        return false; // the key repeats
    }
    down_ = face;
    thumbTime_ = time;
    used_ = usedBefore_ = key_ != 0 && keyDown_ && keyPlain_ && time - keyTime_ <= limit;
    if (used_) {
        keyPlain_ = false;
    }
    return used_;
}

ThumbShift::Typed ThumbShift::pressKey(unsigned code, uint32_t time, uint32_t limit) {
    Typed typed;
    if (down_ != ThumbFace::Plain) {
        if (!usedBefore_) {
            typed.face = down_; // all the keys typed while it is held
        } else if (key_ != 0 && time - thumbTime_ <= limit &&
                   time - thumbTime_ < thumbTime_ - keyTime_) {
            typed.face = down_;
            typed.takeBack = true;
            usedBefore_ = false;
        }
        used_ = true;
    }
    key_ = code;
    keyTime_ = time;
    keyDown_ = true;
    keyPlain_ = typed.face == ThumbFace::Plain;
    return typed;
}

bool ThumbShift::releaseThumb(ThumbFace face) {
    if (down_ != face) {
        return false;
    }
    down_ = ThumbFace::Plain;
    usedBefore_ = false;
    return !used_;
}

void ThumbShift::releaseKey(unsigned code) {
    if (key_ == code) {
        keyDown_ = false;
    }
}

std::optional<ThumbFace> ThumbShift::interrupt() {
    key_ = 0;
    keyDown_ = false;
    if (down_ == ThumbFace::Plain || used_) {
        return std::nullopt;
    }
    used_ = true;
    return down_;
}

} // namespace aster
