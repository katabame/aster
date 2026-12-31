#include "kanachords.h"

#include "utf8.h"

#include <algorithm>
#include <array>
#include <iterator>
#include <optional>
#include <utility>

namespace aster {

namespace {

// The keys of the four rows of the file (of a Japanese keyboard; the last of the first row is
// BackSpace where there is one more).
constexpr unsigned kRows[4][14] = {
    {2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 124, 0},
    {16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 0, 0},
    {30, 31, 32, 33, 34, 35, 36, 37, 38, 39, 40, 43, 0, 0},
    {44, 45, 46, 47, 48, 49, 50, 51, 52, 53, 89, 0, 0, 0},
};
constexpr std::string_view kLegends[4] = {"1234567890-^\\", "qwertyuiop@[", "asdfghjkl;:]", "zxcvbnm,./_"};

unsigned keyOf(char32_t c) {
    c = c >= 0xFF01 && c <= 0xFF5E ? c - 0xFEE0 : c;
    c = c >= U'A' && c <= U'Z' ? c + 0x20 : c;
    for (size_t row = 0; row < 4; ++row) {
        if (const size_t at = c < 0x80 ? kLegends[row].find(static_cast<char>(c)) : std::string_view::npos;
            at != std::string_view::npos) {
            return kRows[row][at];
        }
    }
    return 0;
}

std::optional<Key::Sym> symOf(char32_t c) {
    using S = Key::Sym;
    switch (c) {
    case U'後': return S::BackSpace;
    case U'入': return S::Return;
    case U'空': return S::Space;
    case U'逃': return S::Escape;
    case U'消': return S::Delete;
    case U'左': return S::Left;
    case U'右': return S::Right;
    case U'上': return S::Up;
    case U'下': return S::Down;
    case U'家': return S::Home;
    case U'終': return S::End;
    case U'前': return S::PageUp;
    case U'次': return S::PageDown;
    case U'変': return S::Henkan;
    default: return std::nullopt;
    }
}

constexpr size_t kMostKeys = 3; // pressed together

uint64_t numberOf(std::vector<unsigned> keys) {
    std::sort(keys.begin(), keys.end());
    uint64_t number = 0;
    for (const unsigned key : keys) {
        number = number << 16 | key;
    }
    return number;
}

std::u32string_view trimmed(std::u32string_view text) {
    while (!text.empty() && (text.front() == U' ' || text.front() == U'\t')) {
        text.remove_prefix(1);
    }
    while (!text.empty() && (text.back() == U' ' || text.back() == U'\t' || text.back() == U'\r')) {
        text.remove_suffix(1);
    }
    return text;
}

// The cells of a row. (A comma in quotes is one of them.)
std::vector<std::u32string> cellsOf(std::u32string_view line) {
    std::vector<std::u32string> cells(1);
    char32_t quote = 0;
    for (const char32_t c : line) {
        if (quote != 0 ? c == quote : (c == U'\'' || c == U'"')) {
            quote = quote != 0 ? 0 : c;
        } else if (quote == 0 && c == U',') {
            cells.emplace_back();
            continue;
        }
        cells.back() += c;
    }
    return cells;
}

// nullopt: there is nothing on the key. `bad`: it is something that cannot be typed here.
std::optional<KanaLayout::Output> outputOf(std::u32string_view cell, bool &bad) {
    cell = trimmed(cell);
    if (cell.empty() || cell == U"無" || cell == U"''" || cell == U"xx") {
        return std::nullopt;
    }
    KanaLayout::Output out;
    for (size_t i = 0; i < cell.size(); ++i) {
        const char32_t c = cell[i];
        if (c == U'\'' || c == U'"') { // as it is
            const size_t end = cell.find(c, i + 1);
            for (const char32_t one : cell.substr(i + 1, std::min(end, cell.size()) - i - 1)) {
                out.steps.push_back({one, 0, Key::Sym::Other});
            }
            i = std::min(end, cell.size());
            continue;
        }
        if (c >= U'0' && c <= U'9') { // the plane of the next key
            int plane = 0;
            for (; i < cell.size() && cell[i] >= U'0' && cell[i] <= U'9' && plane < 100; ++i) {
                plane = plane * 10 + static_cast<int>(cell[i] - U'0');
            }
            if (i < cell.size() || plane == 0) {
                bad = true;
                return std::nullopt;
            }
            out.plane = plane;
            break;
        }
        if (c == U' ' || c == U'\t') {
            continue;
        }
        if (const auto sym = symOf(c)) {
            out.steps.push_back({0, 0, *sym});
        } else if (c == U'濁') {
            out.steps.push_back({U'゛', 0, Key::Sym::Other});
        } else if (c == U'半') {
            out.steps.push_back({U'゜', 0, Key::Sym::Other});
        } else if (c == U'無' || c == U'挿' || c == U'印' || c < 0x20 || (c >= U'a' && c <= U'z') ||
                   (c >= U'A' && c <= U'Z')) { // (s左 and c入 are keys with Shift and Control)
            bad = true;
            return std::nullopt;
        } else {
            // Marks of the keyboard that have others of their width.
            const char32_t plain = c >= 0xFF01 && c <= 0xFF5E        ? c - 0xFEE0
                                   : c == U'￥'                      ? U'\\'
                                   : c == U'‘'                       ? U'`'
                                   : c == U'’'                       ? U'\''
                                   : c == U'”' || c == U'“'          ? U'"'
                                   : c == U'　'                      ? U' '
                                                                     : c;
            if (plain == U' ') {
                out.steps.push_back({0, 0, Key::Sym::Space});
            } else if (plain < 0x7F) {
                out.steps.push_back({0, static_cast<char>(plain), Key::Sym::Other});
            } else {
                out.steps.push_back({c, 0, Key::Sym::Other});
            }
        }
    }
    if (out.steps.empty() && out.plane == 0) {
        return std::nullopt;
    }
    return out;
}

// What the rows below a heading are for.
struct Section {
    enum class Kind { Other, Base, Shifted, Plane } kind = Kind::Other;
    std::vector<unsigned> held; // with these keys
    int plane = 0;
    bool counts = false; // it is of kana, but cannot be used
};

Section sectionOf(std::u32string_view heading) {
    std::u32string name;
    int number = 0;
    for (const char32_t c : heading) {
        const char32_t half = c >= 0xFF10 && c <= 0xFF19 ? c - 0xFEE0 : c;
        if (half >= U'0' && half <= U'9') {
            number = std::min(number * 10 + static_cast<int>(half - U'0'), 100);
        } else if (c != U' ' && c != U'　') {
            name += c;
        }
    }
    using K = Section::Kind;
    if (name == U"ローマ字シフト無し" || name == U"ローマ字シフト無" || name == U"ローマ字シフトなし") {
        return number == 0 ? Section{K::Base, {}, 0, false} : Section{K::Plane, {}, number, false};
    }
    if (name == U"ローマ字プリフィックスシフト" && number > 0) {
        return {K::Plane, {}, number, false};
    }
    if (name == U"ローマ字小指シフト") {
        return {K::Shifted, {}, 0, false};
    }
    if (name == U"ローマ字左親指シフト") {
        return {K::Base, {KanaLayout::kLeftThumb}, 0, false};
    }
    if (name == U"ローマ字右親指シフト") {
        return {K::Base, {KanaLayout::kRightThumb}, 0, false};
    }
    if (name == U"ローマ字スペースシフト") {
        return {K::Base, {KanaLayout::kSpaceBar}, 0, false};
    }
    return {K::Other, {}, 0, name.starts_with(U"ローマ字") && !name.starts_with(U"ローマ字小指")};
}

// <k>, {j}<*> or <k><y>{*}, maybe more than one of them for the same keys: the keys but for
// that of the cell (*). nullopt: it is none.
std::optional<std::vector<unsigned>> keysOf(std::u32string_view line) {
    line = line.substr(0, line.find(U' ')); // (the others are the same in another order)
    std::vector<unsigned> keys;
    while (!line.empty()) {
        const char32_t close = line.front() == U'<' ? U'>' : line.front() == U'{' ? U'}' : 0;
        const size_t end = close != 0 ? line.find(close, 2) : std::u32string_view::npos;
        if (end == std::u32string_view::npos) {
            return std::nullopt;
        }
        const std::u32string_view name = line.substr(1, end - 1);
        if (name != U"*") {
            const unsigned key = name.size() == 1 ? keyOf(name.front()) : 0;
            if (key == 0) {
                return std::nullopt;
            }
            keys.push_back(key);
        }
        line.remove_prefix(end + 1);
    }
    return keys.empty() ? std::nullopt : std::optional(keys);
}

} // namespace

void KanaLayout::add(std::vector<unsigned> keys, Output output) {
    std::sort(keys.begin(), keys.end());
    if (std::adjacent_find(keys.begin(), keys.end()) != keys.end() || keys.size() > kMostKeys) {
        ++unusable_;
        return;
    }
    for (const unsigned key : keys) {
        keys_.insert(key);
    }
    // What is less than all of them.
    for (unsigned chosen = 1; chosen + 1 < 1u << keys.size(); ++chosen) {
        std::vector<unsigned> some;
        for (size_t i = 0; i < keys.size(); ++i) {
            if (chosen >> i & 1) {
                some.push_back(keys[i]);
            }
        }
        parts_.insert(numberOf(some));
    }
    outputs_[numberOf(keys)] = std::move(output);
}

std::shared_ptr<const KanaLayout> KanaLayout::parse(std::string_view text) {
    auto layout = std::make_shared<KanaLayout>();
    const std::u32string all = toU32(std::string(text));
    Section section;
    std::vector<unsigned> with; // besides those of the section
    bool usable = true;         // what is below the last <k>
    size_t row = 0;
    for (size_t at = 0; at < all.size();) {
        const size_t end = std::min(all.find(U'\n', at), all.size());
        const std::u32string_view line = trimmed(std::u32string_view(all).substr(at, end - at));
        at = end + 1;
        if (line.empty() || line.front() == U';' || line.front() == 0xFEFF) {
            continue;
        }
        if (line.front() == U'[' && line.back() == U']') {
            section = sectionOf(line.substr(1, line.size() - 2));
            with.clear();
            usable = !section.counts;
            row = 0;
            continue;
        }
        if (line.starts_with(U"名称=") && layout->name_.empty()) {
            layout->name_ = toU8(trimmed(line.substr(3)));
            continue;
        }
        if (section.kind == Section::Kind::Other && !section.counts) {
            continue;
        }
        if (line.front() == U'<' || line.front() == U'{') {
            const auto keys = keysOf(line);
            usable = keys && section.kind == Section::Kind::Base &&
                     keys->size() + section.held.size() < kMostKeys;
            with = keys.value_or(std::vector<unsigned>());
            row = 0;
            continue;
        }
        if (row >= std::size(kRows)) {
            continue;
        }
        const auto cells = cellsOf(line);
        for (size_t i = 0; i < std::min(cells.size(), std::size(kRows[0])); ++i) {
            bool bad = false;
            auto output = outputOf(cells[i], bad);
            const unsigned key = kRows[row][i];
            if (bad || (output && (!usable || key == 0))) {
                layout->unusable_ += key != 0; // (one more in a row is BackSpace as it is)
                continue;
            }
            if (!output) {
                continue;
            }
            if (section.kind == Section::Kind::Shifted) {
                layout->shifted_[key] = std::move(*output);
            } else if (section.kind == Section::Kind::Plane) {
                layout->planes_[static_cast<uint64_t>(section.plane) << 16 | key] = std::move(*output);
            } else {
                std::vector<unsigned> keys = section.held;
                keys.insert(keys.end(), with.begin(), with.end());
                keys.push_back(key);
                layout->add(std::move(keys), std::move(*output));
            }
        }
        ++row;
    }
    return layout->outputs_.empty() ? nullptr : layout;
}

std::shared_ptr<const KanaLayout> KanaLayout::load(const std::string &path) {
    const auto bytes = fileContents(pathFromUtf8(path));
    const auto text = bytes ? decodeText(*bytes) : std::nullopt;
    return text ? parse(*text) : nullptr;
}

const KanaLayout::Output *KanaLayout::find(std::vector<unsigned> keys) const {
    const auto found = outputs_.find(numberOf(std::move(keys)));
    return found == outputs_.end() ? nullptr : &found->second;
}

bool KanaLayout::goesOn(std::vector<unsigned> keys) const {
    return parts_.count(numberOf(std::move(keys))) > 0;
}

const KanaLayout::Output *KanaLayout::shifted(unsigned key) const {
    const auto found = shifted_.find(key);
    return found == shifted_.end() ? nullptr : &found->second;
}

const KanaLayout::Output *KanaLayout::after(int plane, unsigned key) const {
    const auto found = planes_.find(static_cast<uint64_t>(plane) << 16 | key);
    return found == planes_.end() ? nullptr : &found->second;
}

std::string describeLayout(const KanaLayout &layout) {
    std::string text = (layout.name().empty() ? std::string() : layout.name() + ": ") +
                       std::to_string(layout.size()) + " 個の打ち方を使えます。";
    if (layout.unusable() > 0) {
        text += "使えない定義: " + std::to_string(layout.unusable()) + " 個";
    }
    return text;
}

// Pressing -------------------------------------------------------------------------

namespace {

// Two keys that go down within this time are meant together, whatever goes up first; else only
// if the first one is held until the second is up, or for as long as this with it.
constexpr uint32_t kTogether = 50, kHeld = 60; // milliseconds

uint32_t between(uint32_t first, uint32_t second) { // (0: not known, as if at once)
    return first == 0 || second == 0 || second < first ? 0 : second - first;
}

} // namespace

void LayoutKeys::clear() {
    down_.clear();
    pending_.clear();
    plane_ = 0;
}

bool LayoutKeys::leavePlane() { return std::exchange(plane_, 0) != 0; }

bool LayoutKeys::holds(unsigned key) const {
    auto is = [key](const Down &one) { return one.key == key; };
    return std::any_of(down_.begin(), down_.end(), is) || std::any_of(pending_.begin(), pending_.end(), is);
}

void LayoutKeys::done(const KanaLayout::Output *output, std::vector<unsigned> keys,
                      std::vector<Typed> &out) {
    out.push_back({output, 0, std::move(keys)});
    plane_ = output ? output->plane : plane_;
}

void LayoutKeys::typeAlone(const KanaLayout &layout, const Down &key, std::vector<Typed> &out) {
    const auto *output = layout.find({key.key});
    if (!output && (key.key == KanaLayout::kLeftThumb || key.key == KanaLayout::kRightThumb ||
                    key.key == KanaLayout::kSpaceBar)) {
        out.push_back({nullptr, key.key});
        return;
    }
    done(output, {key.key}, out);
}

bool LayoutKeys::typeTogether(const KanaLayout &layout, const std::vector<Down> &keys,
                              std::vector<Typed> &out, size_t held) {
    std::vector<unsigned> codes;
    for (const Down &key : keys) {
        codes.push_back(key.key);
    }
    const auto *output = layout.find(codes);
    if (output) {
        codes.erase(codes.begin(), codes.begin() + static_cast<std::ptrdiff_t>(held));
        done(output, std::move(codes), out);
    }
    return output != nullptr;
}

// A key that is held and was used with another already, if it goes with this one, too.
const LayoutKeys::Down *LayoutKeys::shiftFor(const KanaLayout &layout, unsigned key) const {
    for (auto one = down_.rbegin(); one != down_.rend(); ++one) {
        if (one->used && layout.find({one->key, key})) {
            return &*one;
        }
    }
    return nullptr;
}

// Types what is pending, as far as it cannot become something else (`all`: whatever it could
// still be). `time`: now.
void LayoutKeys::settle(const KanaLayout &layout, uint32_t time, bool all, std::vector<Typed> &out) {
    auto move = [&](size_t count, bool used) { // to those that are typed
        for (size_t i = 0; i < count; ++i) {
            pending_[i].used = used;
            down_.push_back(pending_[i]);
        }
        pending_.erase(pending_.begin(), pending_.begin() + static_cast<std::ptrdiff_t>(count));
    };
    while (!pending_.empty()) {
        std::vector<unsigned> codes;
        for (const Down &key : pending_) {
            codes.push_back(key.key);
        }
        const bool more = layout.goesOn(codes) || (pending_.size() == 1 && shiftFor(layout, codes[0]));
        const bool whole = pending_.size() > 1 && layout.find(codes) != nullptr;
        if (!all && (more || whole)) {
            return; // (it is not known before one of them goes up)
        }
        if (pending_.size() == 1) {
            typeAlone(layout, pending_[0], out);
            move(1, false);
            continue;
        }
        // The first two, if they belong together more than the second with the third.
        const uint32_t gap = between(pending_[0].time, pending_[1].time);
        const uint32_t next = pending_.size() > 2 ? between(pending_[1].time, pending_[2].time)
                                                  : between(pending_[1].time, time);
        const bool pair = layout.find({pending_[0].key, pending_[1].key}) != nullptr;
        const bool other = pending_.size() > 2 && layout.find({pending_[1].key, pending_[2].key});
        if (whole && pending_.size() > 2 &&
            between(pending_[0].time, pending_[2].time) <= 2 * kTogether) {
            typeTogether(layout, pending_, out);
            move(pending_.size(), true);
        } else if (pair && (gap <= kTogether || next >= kHeld) && !(other && next < gap)) {
            typeTogether(layout, {pending_[0], pending_[1]}, out);
            move(2, true);
        } else {
            typeAlone(layout, pending_[0], out);
            move(1, false);
        }
    }
}

std::vector<LayoutKeys::Typed> LayoutKeys::press(const KanaLayout &layout, unsigned key,
                                                 uint32_t time) {
    std::vector<Typed> out;
    const auto held = std::find_if(down_.begin(), down_.end(), [key](const Down &one) { return one.key == key; });
    if (held != down_.end()) { // (the keyboard repeats it: あああ, or BackSpace)
        if (!held->used) {
            const auto *output = layout.find({key});
            done(output && output->plane == 0 ? output : nullptr, {key}, out);
        }
        return out;
    }
    if (std::any_of(pending_.begin(), pending_.end(), [key](const Down &one) { return one.key == key; })) {
        if (pending_.size() == 1) {
            typeAlone(layout, pending_[0], out);
            down_.push_back(pending_[0]);
            pending_.clear();
        }
        return out;
    }
    if (plane_ != 0 && pending_.empty()) {
        const auto *output = layout.after(std::exchange(plane_, 0), key);
        done(output, {key}, out);
        down_.push_back({key, time, false});
        return out;
    }
    pending_.push_back({key, time, false});
    settle(layout, time, false, out);
    return out;
}

std::vector<LayoutKeys::Typed> LayoutKeys::release(const KanaLayout &layout, unsigned key,
                                                   uint32_t time) {
    std::vector<Typed> out;
    const auto held = std::find_if(down_.begin(), down_.end(), [key](const Down &one) { return one.key == key; });
    if (held != down_.end()) {
        // One that was typed with others may have been held for the next, too.
        const Down shift = *held;
        down_.erase(held);
        if (shift.used && pending_.size() == 1 && layout.find({shift.key, pending_[0].key}) &&
            between(pending_[0].time, time) >= kHeld) {
            typeTogether(layout, {shift, pending_[0]}, out, 1);
            down_.push_back(pending_[0]);
            pending_.clear();
        }
        settle(layout, time, false, out);
        return out;
    }
    const auto at = std::find_if(pending_.begin(), pending_.end(), [key](const Down &one) { return one.key == key; });
    if (at == pending_.end()) {
        return out;
    }
    if (pending_.size() == 1) {
        const Down typed = pending_[0];
        pending_.clear();
        if (const Down *shift = shiftFor(layout, typed.key)) { // (that is still down)
            typeTogether(layout, {*shift, typed}, out, 1);
        } else {
            typeAlone(layout, typed, out);
        }
        return out;
    }
    const bool last = at + 1 == pending_.end(); // the others are still held: they go with it
    const Down latest = pending_.back();
    const uint32_t gap = between(pending_.front().time, latest.time);
    if ((last || gap <= kTogether * (pending_.size() - 1) || between(latest.time, time) >= kHeld) &&
        typeTogether(layout, pending_, out)) {
        for (Down &one : pending_) {
            one.used = true;
            if (one.key != key) {
                down_.push_back(one);
            }
        }
        pending_.clear();
        return out;
    }
    // (The keys before it, and it; what comes after it may go on.)
    std::vector<Down> rest;
    if (!last && pending_.size() == 2) {
        rest.assign(pending_.begin() + 1, pending_.end());
        pending_.resize(1);
    }
    settle(layout, time, true, out);
    std::erase_if(down_, [key](const Down &one) { return one.key == key; });
    pending_.insert(pending_.end(), rest.begin(), rest.end());
    settle(layout, time, false, out);
    return out;
}

std::vector<LayoutKeys::Typed> LayoutKeys::take(const KanaLayout &layout) {
    std::vector<Typed> out;
    if (!pending_.empty()) {
        settle(layout, pending_.back().time, true, out);
    }
    return out;
}

} // namespace aster
