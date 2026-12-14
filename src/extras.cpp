#include "extras.h"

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
    } else {
        return false;
    }
    out.text = entry.word;
    out.comment = tab == std::string::npos ? "" : extra.substr(tab + 1);
    return true;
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
