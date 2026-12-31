#include "slips.h"

#include "utf8.h"

#include <algorithm>
#include <utility>

namespace aster {

namespace {

// What stands before a word, if it is not the first one: particles and marks.
bool endsWord(char32_t c) {
    return std::u32string_view(U"はがをにでとものへや、。！？「」『』（）()・　 ").find(c) !=
               std::u32string_view::npos ||
           (c > 0x20 && c < 0x7F);
}

// And after it: particles, です and the like, and marks.
bool followsWord(char32_t c) {
    return endsWord(c) || std::u32string_view(U"かよねなだっさしするらまみじゃ").find(c) !=
                              std::u32string_view::npos;
}

} // namespace

bool Slips::load(const std::string &path) {
    const auto text = fileContents(pathFromUtf8(path));
    if (!text) {
        return false;
    }
    assign(*text);
    return !slips_.empty();
}

void Slips::assign(std::string_view text) {
    slips_.clear();
    longest_ = 0;
    while (!text.empty()) {
        std::string_view line = text.substr(0, text.find('\n'));
        text.remove_prefix(std::min(text.size(), line.size() + 1));
        if (!line.empty() && line.back() == '\r') {
            line.remove_suffix(1);
        }
        std::string_view fields[4];
        for (auto &field : fields) {
            field = line.substr(0, line.find('\t'));
            line.remove_prefix(std::min(line.size(), field.size() + 1));
        }
        if (fields[0].empty() || fields[0].front() == '#' || fields[1].empty() || fields[2].empty()) {
            continue;
        }
        Slip slip;
        slip.right = toU32(std::string(fields[1]));
        for (std::string_view texts = fields[2]; !texts.empty();) {
            const std::string_view one = texts.substr(0, texts.find('|'));
            slip.texts.emplace_back(one);
            texts.remove_prefix(std::min(texts.size(), one.size() + 1));
        }
        slip.behindAny = fields[3].find('a') != std::string_view::npos;
        slip.beforeAny = fields[3].find('b') != std::string_view::npos;
        const std::u32string wrong = toU32(std::string(fields[0]));
        longest_ = std::max(longest_, wrong.size());
        slips_[wrong] = std::move(slip);
    }
}

std::optional<Slips::Found> Slips::find(std::u32string_view reading) const {
    constexpr size_t kMaxReading = 80;
    if (reading.size() > kMaxReading) {
        return std::nullopt;
    }
    for (size_t begin = 0; begin < reading.size(); ++begin) {
        for (size_t length = std::min(longest_, reading.size() - begin); length > 1; --length) {
            const auto it = slips_.find(std::u32string(reading.substr(begin, length)));
            if (it == slips_.end()) {
                continue;
            }
            const Slip &slip = it->second;
            const size_t end = begin + length;
            if ((begin > 0 && !slip.behindAny && !endsWord(reading[begin - 1])) ||
                (end < reading.size() && !slip.beforeAny && !followsWord(reading[end]))) {
                continue;
            }
            Found found;
            found.reading = std::u32string(reading.substr(0, begin)) + slip.right +
                            std::u32string(reading.substr(end));
            found.right = slip.right;
            found.texts = slip.texts;
            found.whole = length == reading.size() && !slip.beforeAny;
            return found;
        }
    }
    return std::nullopt;
}

} // namespace aster
