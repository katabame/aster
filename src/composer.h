#pragma once

#include "romaji.h"

#include <memory>
#include <string>
#include <utility>

namespace aster {

// Holds the text being composed: kana plus unresolved romaji at the caret.
class Composer {
public:
    // Inserts a typed ASCII character.
    void insert(char c);
    // Inserts a kana typed with a kana keyboard: ゛ and ゜ join the kana before.
    void insertKana(char32_t kana);
    // The romaji table (null: the standard one), for what is typed from now.
    void setTable(std::shared_ptr<const RomajiTable> table) { table_ = std::move(table); }
    // Inserts text verbatim (no romaji conversion).
    void insertLiteral(std::u32string_view text);
    // Puts text before everything else; the caret stays where it is in the text.
    void insertFront(std::u32string_view text);
    // Replaces the `n` characters left of the caret with `text`.
    void replaceBeforeCursor(size_t n, std::u32string_view text);

    void backspace();
    void del();
    void moveLeft();
    void moveRight();
    void moveHome();
    void moveEnd();
    void clear();

    // English word mode: letters are inserted verbatim (no romaji).
    bool alphaMode() const { return alphaMode_; }
    void setAlphaMode(bool on);

    bool empty() const { return kana_.empty() && pending_.empty(); }
    // Resolves pending romaji (e.g. trailing "n") into kana.
    void flush();

    // Display text and caret position (in characters).
    std::u32string displayText() const;
    size_t displayCursor() const;

    // Kana typed so far, without unresolved romaji.
    const std::u32string &fixedKana() const { return kana_; }
    // The unresolved romaji.
    const std::string &pending() const { return pending_; }
    // Kana (pending romaji resolved).
    std::u32string kana() const;
    // Removes the first `n` kana characters (after a partial commit).
    void eraseFront(size_t n);

private:
    const RomajiTable &table() const { return table_ ? *table_ : RomajiTable::standard(); }

    std::shared_ptr<const RomajiTable> table_;
    std::u32string kana_;
    size_t cursor_ = 0;
    std::string pending_;
    bool alphaMode_ = false;
};

} // namespace aster
