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
    // Whether the symbols of a number stay as they are typed (3.14, 12/25, and
    // not 3。14), and what follows https://, ~/ and the like, too.
    void setKeepTyped(bool on) { keepTyped_ = on; }
    // The latter, as far as it is typed (empty: nothing of that kind is).
    std::u32string token() const {
        return verbatim_ ? kana_.substr(tokenBegin_, cursor_ - tokenBegin_) : std::u32string();
    }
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
    // To another place in the text, and the same with what is between deleted.
    void moveTo(size_t at);
    void eraseTo(size_t at);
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
    void type(char c);
    void put(std::u32string_view text);
    void resolve(); // the pending romaji
    bool beginsWord(size_t at) const; // nothing is before it, or a space
    // What was typed is not known any more: the caret moved, or other text came.
    void forgetKeys();
    // Goes on with an address or the like that is there already, left of the
    // caret or around it. False: there is none.
    bool resumeToken();
    // The number that is left of the caret already, when it was not typed there
    // just now (`word`: also one that ends a word, as in v0.21).
    void findNumber(bool word);
    // Writes the symbols of the number as they are now that a key more, or one
    // less, is in it.
    void spellNumber();

    std::shared_ptr<const RomajiTable> table_;
    std::u32string kana_;
    size_t cursor_ = 0;
    std::string pending_;
    bool alphaMode_ = false;
    bool keepTyped_ = false;
    std::string number_;   // the digits and symbols right before the caret, as typed
    std::string keys_;     // all keys up to the caret, and where what they make
    size_t keysBegin_ = 0; // begins
    bool verbatim_ = false; // they have https:// or the like in them, which begins
    size_t tokenBegin_ = 0; // here
};

} // namespace aster
