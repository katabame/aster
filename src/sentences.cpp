#include "sentences.h"

#include "lattice.h"
#include "segments.h"

#include <algorithm>
#include <iterator>

namespace aster {

namespace {

bool opens(char32_t c) { return std::u32string_view(U"「『（(【［[〈《“‘").find(c) != std::u32string_view::npos; }
bool closes(char32_t c) { return std::u32string_view(U"」』）)】］]〉》”’").find(c) != std::u32string_view::npos; }
bool endsSentence(char32_t c) {
    return std::u32string_view(U"。．！？!?\r\n").find(c) != std::u32string_view::npos;
}

} // namespace

Pos posOf(const Connection &connection, int id) {
    Pos pos;
    if (id < 0) {
        return pos;
    }
    const std::string &name = connection.posName(id);
    std::string *fields[] = {&pos.kind, &pos.sub, &pos.detail, nullptr, &pos.type, &pos.form};
    size_t field = 0;
    for (const char c : name) {
        if (c == ',') {
            if (++field >= std::size(fields)) {
                break;
            }
        } else if (fields[field]) {
            *fields[field] += c;
        }
    }
    return pos;
}

std::vector<SentenceWord> lastWords(const std::vector<ReadWord> &found, size_t last, size_t more,
                                    std::u32string_view text, bool apart, const ReadingData &data) {
    const SegmentData parts{data.dictionary, data.connection, nullptr, data.user};
    std::vector<SentenceWord> words;
    std::function<void(const ReadWord &)> add = [&](const ReadWord &word) {
        const std::u32string_view written = text.substr(word.begin, word.end - word.begin);
        if (apart && word.known && word.lid != word.rid) {
            const auto of = partsOf(written, word.reading, word.lid, word.rid, parts);
            for (const auto &part : of) {
                add({word.begin + part.textBegin, word.begin + part.textEnd,
                     word.reading.substr(part.begin, part.end - part.begin), part.lid, part.rid,
                     part.known});
            }
            if (!of.empty()) {
                return;
            }
        }
        // (What a word is at its right end counts, for what follows it.)
        words.push_back({std::u32string(written), word.reading, posOf(*data.connection, word.rid),
                         word.known, word.begin});
    };
    for (size_t i = last - std::min(last, more); i <= last; ++i) {
        add(found[i]);
    }
    return words;
}

void forEachSentence(std::u32string_view text, const std::vector<ReadWord> &found,
                     const std::function<void(size_t end, size_t last)> &then) {
    std::vector<int> endingAtChar(text.size() + 1, -1); // the word that ends there
    for (size_t i = 0; i < found.size(); ++i) {
        endingAtChar[found[i].end] = static_cast<int>(i);
    }
    int depth = 0;
    for (size_t i = 0; i <= text.size(); ++i) {
        const char32_t c = i < text.size() ? text[i] : U'\n';
        if (opens(c)) {
            ++depth;
        } else if (closes(c)) {
            depth = std::max(depth - 1, 0);
        } else if (size_t at = i; depth == 0 && endsSentence(c)) {
            // (Spaces before a line break, or the end, are not the sentence's.)
            while ((c == U'\n' || c == U'\r') && at > 0 &&
                   (text[at - 1] == U' ' || text[at - 1] == U'　')) {
                --at;
            }
            if (at > 0 && !endsSentence(text[at - 1]) && endingAtChar[at] >= 0) {
                then(at, static_cast<size_t>(endingAtChar[at]));
            }
        }
    }
}

} // namespace aster
