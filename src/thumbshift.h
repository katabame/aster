#pragma once

#include <cstdint>
#include <optional>

namespace aster {

// Thumb-shift input (NICOLA, http://nicola.sunicom.co.jp/spec/kikaku.htm): a
// key types one kana alone and others together with a thumb key, pressed
// within a short time before or after it.

enum class ThumbFace { Plain, Left, Right }; // which thumb key

// The kana of a key (Key::code), 0 for a key without one. A digit has none
// alone; a key without a kana for the thumb types its plain one.
char32_t thumbKana(unsigned code, ThumbFace face);

// Tells which kana of the key is meant. A kana is typed right away, as if
// alone, and typed again when a thumb key turns out to belong to it.
class ThumbShift {
public:
    // A thumb key went down. Returns whether the last key typed belongs to
    // it and is to be typed again on this face.
    bool pressThumb(ThumbFace face, uint32_t time, uint32_t limit);
    struct Typed {
        ThumbFace face = ThumbFace::Plain;
        // The last key was typed again for a thumb key that is nearer to this
        // one: it is to become plain again first.
        bool takeBack = false;
    };
    // A key with kana went down.
    Typed pressKey(unsigned code, uint32_t time, uint32_t limit);
    // Keys went up. releaseThumb returns whether the thumb key was pressed
    // alone (it then does what it does otherwise).
    bool releaseThumb(ThumbFace face);
    void releaseKey(unsigned code);
    // Another key went down: no kana is typed again after it. Returns the
    // thumb key pressed alone so far, whose action goes first.
    std::optional<ThumbFace> interrupt();
    // The same for the other thumb key; kana may still be typed again.
    bool interruptOther(ThumbFace face) const {
        return down_ != ThumbFace::Plain && down_ != face && !used_;
    }
    // Nothing is to be typed again.
    void forgetKey() {
        key_ = 0;
        keyDown_ = false;
    }

    bool holds(ThumbFace face) const { return down_ == face; }
    ThumbFace held() const { return down_; } // Plain: none
    bool aloneSoFar() const { return down_ != ThumbFace::Plain && !used_; }
    bool holdsKey(unsigned code) const { return code != 0 && keyDown_ && key_ == code; }
    // Whether the key typed last may turn out to belong to a thumb key.
    bool mayChange(unsigned code) const { return holdsKey(code) && keyPlain_; }
    unsigned lastKey() const { return key_; }
    void clear() { *this = ThumbShift(); }

private:
    ThumbFace down_ = ThumbFace::Plain; // Plain: no thumb key is down
    uint32_t thumbTime_ = 0;
    bool used_ = false;      // by a key
    bool usedBefore_ = false; // by a key pressed before it
    unsigned key_ = 0;       // the last key typed (0: none to type again)
    uint32_t keyTime_ = 0;
    bool keyDown_ = false;
    bool keyPlain_ = true;
};

} // namespace aster
