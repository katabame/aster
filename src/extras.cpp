#include "extras.h"

#include <algorithm>

namespace aster {

namespace {

// Single kanji can be many for one reading (あ: about 80).
constexpr size_t kMaxEntries = 200;

} // namespace

bool Extras::parse(const Dictionary::Entry &entry, Extra &out) {
    const std::string &extra = entry.extra;
    const size_t tab = extra.find('\t');
    const std::string kind = extra.substr(0, tab);
    if (kind == "correction") {
        out.kind = Extra::Kind::Correction;
    } else if (kind == "symbol") {
        out.kind = Extra::Kind::Symbol;
    } else if (kind == "emoticon") {
        out.kind = Extra::Kind::Emoticon;
    } else if (kind == "kanji") {
        out.kind = Extra::Kind::Kanji;
    } else if (kind == "variant") {
        out.kind = Extra::Kind::Variant;
    } else if (kind == "emoji") {
        out.kind = Extra::Kind::Emoji;
    } else {
        return false;
    }
    out.text = entry.word;
    out.comment = tab == std::string::npos ? "" : extra.substr(tab + 1);
    return true;
}

bool Extras::isSymbol(const std::string &text) const {
    if (!symbols_) {
        symbols_.emplace();
        dictionary_.forEach([this](std::string_view, std::string_view word, std::string_view rest) {
            // (cost, kind, comment)
            rest.remove_prefix(std::min(rest.find('\t'), rest.size() - 1) + 1);
            const std::string_view kind = rest.substr(0, rest.find('\t'));
            if (kind != "symbol" && kind != "emoticon") {
                return;
            }
            for (const std::string_view mark : {"、", "。", "！", "？", "〜", "～"}) {
                if (word.find(mark) != std::string_view::npos) {
                    symbols_->emplace(word);
                    return;
                }
            }
        });
    }
    return symbols_->count(text) > 0;
}

std::vector<std::pair<std::string, std::string>> Extras::emojiStartingWith(std::string_view prefix,
                                                                           size_t limit) const {
    std::vector<std::pair<std::string, std::string>> out;
    if (limit == 0) {
        return out;
    }
    std::unordered_set<std::string> seen;
    dictionary_.forEachStartingWith(prefix, [&](std::string_view reading, Dictionary::Entry &&entry) {
        Extra extra;
        if (parse(entry, extra) && extra.kind == Extra::Kind::Emoji && seen.insert(extra.text).second) {
            out.emplace_back(std::string(reading), std::move(extra.text));
        }
        return out.size() < limit;
    });
    return out;
}

std::vector<Extra> Extras::lookup(std::string_view key) const {
    std::vector<Extra> out;
    for (const auto &entry : dictionary_.lookup(key, kMaxEntries)) {
        Extra extra;
        if (parse(entry, extra)) {
            out.push_back(std::move(extra));
        }
    }
    return out;
}

} // namespace aster
