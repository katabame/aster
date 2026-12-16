#pragma once

namespace aster {

// The JIS kana keyboard: a kana on each key.

// The kana of a key (Key::code: ぬ is the 1 key, 2), 0 for a key without one.
// ゛ and ゜ are keys of their own.
char32_t kanaOfKey(unsigned code, bool shift);

// The same by the character the key types on a JIS keyboard, when the
// platform does not tell which key it is. "\" is taken for ろ: the key of ー
// types it too.
char32_t kanaOfCharacter(char c);

// The kana with the mark ゛ or ゜ (か and ゛ → が). 0 when `mark` is not one or
// does not go with the kana.
char32_t addVoicedMark(char32_t kana, char32_t mark);

} // namespace aster
