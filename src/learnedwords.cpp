#include "learnedwords.h"

#include "dictionary.h"
#include "kana.h"
#include "kanjireadings.h"
#include "lattice.h"
#include "segments.h"
#include "utf8.h"

#include <algorithm>
#include <charconv>
#include <span>
#include <utility>

namespace aster {

namespace {

constexpr size_t kLeast = 2, kMost = 12; // kana of a word
constexpr size_t kMaxEntries = 256;      // of the dictionary, for a reading
constexpr int kCommonCost = 7000;        // at most, for a word that is in use

// Allowances (see LearnedWords::Word), measured with aster-cli --eval --learn
// and sentences with names: a word of the latest choices is likely what this
// text is about, too, and a name is hardly ever meant to be another one. How
// other words were written long ago says little, but a name stays the same.
constexpr size_t kRecent = 200, kOlder = 2000; // choices
constexpr float kRecentWord = 2.0f, kOlderWord = 1.0f;
constexpr float kName = 7.0f, kNameLikeWord = 5.0f; // (志道, as 指導)
// A single kanji is one of many ways to write something short (競, 系 and 渓 for
// けい): it says little about other texts, unless it was chosen lately.
bool isOneOfMany(std::u32string_view word) { return word.size() == 1; }
constexpr size_t kMaxSingle = 3; // variants with one word
// Many words begin with the same two kana. Then only a name is worth offering,
// if it was not chosen long ago.
constexpr size_t kFewKana = 2;

bool isHiragana(char32_t c) { return c >= U'ぁ' && c <= U'ゖ'; }

// What an unknown word may be written with (not a symbol or an emoji).
bool isLetter(char32_t c) {
    return (c >= U'一' && c <= U'鿿') || (c >= U'㐀' && c <= U'䶿') || c >= 0x20000 ||
           (c >= U'ァ' && c <= U'ヺ') || c == U'ー' || c == U'々' || c == U'〆' || c == U'・' ||
           (c >= U'0' && c <= U'9') || (c >= U'A' && c <= U'Z') || (c >= U'a' && c <= U'z');
}

bool endsWithTitle(std::u32string_view word) {
    static constexpr std::u32string_view kTitles[] = {U"さん", U"さま", U"くん", U"ちゃん"};
    return std::any_of(std::begin(kTitles), std::end(kTitles), [&](const auto title) {
        return word.size() > title.size() && word.ends_with(title);
    });
}

// Whether this is what follows a noun: particles, さん, する, です.
bool followsNoun(std::u32string_view kana) {
    static constexpr std::u32string_view kParts[] = {
        U"は",     U"が",     U"を",     U"に",     U"へ",     U"と",     U"も",
        U"の",     U"で",     U"や",     U"か",     U"だ",     U"な",     U"ね",
        U"よ",     U"から",   U"まで",   U"より",   U"だけ",   U"など",   U"しか",
        U"なら",   U"って",   U"という", U"について", U"による", U"によって",
        U"さん",   U"さま",   U"くん",   U"ちゃん", U"たち",   U"です",   U"でした",
        U"だった", U"する",   U"した",   U"して",   U"します", U"しました", U"しています",
        U"している", U"しない", U"したい", U"された", U"される", U"されて", U"できる",
        U"いたします", U"ください"};
    return kana.empty() || std::any_of(std::begin(kParts), std::end(kParts), [&](const auto part) {
               return kana.starts_with(part) && followsNoun(kana.substr(part.size()));
           });
}

} // namespace

std::optional<LearnedWords::Word> LearnedWords::wordIn(const Choice &choice,
                                                       const SegmentData &data,
                                                       const KanjiReadings *readings) {
    const std::u32string reading = toU32(choice.reading), text = toU32(choice.text);
    if (!std::all_of(reading.begin(), reading.end(),
                     [](char32_t c) { return isHiragana(c) || c == U'ー'; })) {
        return std::nullopt;
    }
    std::optional<Word> titled;
    for (size_t after = 0; after < text.size() && after + kLeast <= reading.size(); ++after) {
        if (after > 0 && (!isHiragana(text[text.size() - after]) ||
                          text[text.size() - after] != reading[reading.size() - after])) {
            break;
        }
        const std::u32string word = text.substr(0, text.size() - after);
        const std::u32string kana = reading.substr(0, reading.size() - after);
        if (kana.size() > kMost || !followsNoun(std::u32string_view(reading).substr(kana.size()))) {
            continue;
        }
        const std::string written = toU8(word);
        bool known = false, name = true;    // the word: in the dictionary, only as a name
        bool common = false, names = false; // others with this reading
        for (const auto &entry : data.dictionary->lookup(toU8(kana), kMaxEntries)) {
            int id = -1;
            std::from_chars(entry.extra.data(), entry.extra.data() + entry.extra.size(), id);
            const bool isName = data.connection->posName(id).starts_with("名詞,固有名詞");
            if (entry.word == written) {
                known = true;
                name = name && isName;
            } else if (isName) {
                names = names || !common; // (the most common one is)
            } else {
                common = common || entry.cost < kCommonCost;
            }
        }
        if (known) {
            Word found{kana, word,
                       !name || (common && isOneOfMany(word)) ? kRecentWord
                       : common                               ? kNameLikeWord
                                                              : kName};
            if (!endsWithTitle(word)) {
                return found;
            }
            // (齋藤さん is a word of the dictionary, too, but 齋藤 is what was chosen.)
            if (!titled) {
                titled = std::move(found);
            }
            continue;
        }
        if (std::all_of(word.begin(), word.end(), isLetter)) {
            // (A prediction is learned for the kana typed so far: きょ, 今日.)
            if (!readings || !readings->explains(word, kana, data.dictionary)) {
                break;
            }
            return Word{kana, word,
                        !common                      ? kName
                        : names && !isOneOfMany(word) ? kNameLikeWord
                                                      : kRecentWord};
        }
    }
    return titled;
}

void LearnedWords::clear() {
    chosen_.reset();
    recent_.clear();
    older_.clear();
    oldest_.clear();
    longest_ = 0;
    taken_.clear();
}

size_t LearnedWords::size() const {
    size_t size = recent_.size();
    for (const auto &[reading, words] : older_) {
        size += recent_.count(reading) == 0;
    }
    for (const auto &[reading, words] : oldest_) {
        size += recent_.count(reading) == 0 && older_.count(reading) == 0;
    }
    return size;
}

void LearnedWords::change(Counts &counts, const Choice &choice, bool added) {
    auto word = wordIn(choice, data_, readings_);
    if (!word) {
        return;
    }
    if (word->allowance == kRecentWord) {
        if (&counts == &oldest_ || isOneOfMany(word->text)) {
            return;
        }
        word->allowance = kOlderWord;
    }
    const auto at = counts.try_emplace(word->reading).first;
    auto &words = at->second;
    auto known = std::find_if(words.begin(), words.end(), [&](const Counted &counted) {
        return counted.word.text == word->text;
    });
    if (added) {
        longest_ = std::max(longest_, word->reading.size());
        if (known == words.end()) {
            known = words.insert(words.end(), {std::move(*word), 0, 0});
        }
        ++known->choices;
        known->latest = ++latest_;
    } else if (known != words.end() && --known->choices == 0) {
        words.erase(known);
    }
    if (words.empty()) {
        counts.erase(at);
    }
}

void LearnedWords::change(Counts &counts, std::span<const Choice> before,
                          std::span<const Choice> now) {
    // One is chosen at a time, or a few: those that are the same follow after
    // a few that are not.
    constexpr size_t kAhead = 32;
    std::vector<const Choice *> gone, come;
    size_t i = 0, k = 0;
    while (i < before.size() && k < now.size()) {
        size_t ahead = 0, more = 0; // that went, and that came
        for (; ahead <= kAhead; ++ahead) {
            if (k + ahead < now.size() && before[i] == now[k + ahead]) {
                more = std::exchange(ahead, 0);
                break;
            }
            if (i + ahead < before.size() && before[i + ahead] == now[k]) {
                break;
            }
        }
        if (ahead > kAhead) {
            break;
        }
        for (; ahead > 0; --ahead) {
            gone.push_back(&before[i++]);
        }
        for (; more > 0; --more) {
            come.push_back(&now[k++]);
        }
        ++i;
        ++k;
    }
    if (k < now.size() && i < before.size()) {
        counts.clear(); // too much changed
        gone.clear();
        come.clear();
        k = 0;
    } else {
        for (; i < before.size(); ++i) {
            gone.push_back(&before[i]);
        }
    }
    for (; k < now.size(); ++k) {
        come.push_back(&now[k]);
    }
    for (const Choice *choice : gone) {
        change(counts, *choice, false);
    }
    for (auto choice = come.rbegin(); choice != come.rend(); ++choice) { // the latest last
        change(counts, **choice, true);
    }
}

void LearnedWords::assign(std::shared_ptr<const Choices> chosen, const SegmentData &data,
                          const KanjiReadings *readings) {
    if (!chosen || !data.dictionary || !data.connection || !data.connection->loaded()) {
        clear();
        return;
    }
    if (data != data_ || readings != readings_) {
        clear();
        data_ = data;
        readings_ = readings;
    }
    auto from = [](const Choices *all, size_t begin, size_t end) {
        const size_t size = all ? all->size() : 0;
        begin = std::min(begin, size);
        return size == 0 ? std::span<const Choice>()
                         : std::span(*all).subspan(begin, std::min(end, size) - begin);
    };
    const auto before = std::exchange(chosen_, std::move(chosen));
    change(older_, from(before.get(), kRecent, kOlder), from(chosen_.get(), kRecent, kOlder));
    change(oldest_, from(before.get(), kOlder, before ? before->size() : 0),
           from(chosen_.get(), kOlder, chosen_->size()));

    auto known = std::exchange(taken_, {});
    recent_.clear();
    size_t place = 0;
    auto add = [&](const Word &word) {
        const auto [at, added] = recent_.emplace(word.reading, Recent{word, place, false});
        longest_ = std::max(longest_, word.reading.size());
        at->second.several |= !added && at->second.word.text != word.text;
    };
    for (const Choice &choice : from(chosen_.get(), 0, kRecent)) {
        std::string key = choice.reading + '\t' + choice.text;
        if (taken_.count(key) > 0) {
            continue;
        }
        Taken taken;
        if (const auto at = known.find(key); at != known.end()) {
            taken = std::move(at->second);
        } else {
            taken.word = wordIn(choice, data, readings);
            if (!taken.word) {
                for (const auto &part :
                     findSegments(toU32(choice.text), toU32(choice.reading), data)) {
                    if (auto word = wordIn({toU8(part.reading), toU8(part.text)}, data, readings)) {
                        taken.parts.push_back(std::move(*word));
                    }
                }
            }
        }
        if (taken.word) {
            add(*taken.word);
        }
        for (const auto &word : taken.parts) {
            add(word);
        }
        taken_.emplace(std::move(key), std::move(taken));
        ++place;
    }
}

bool LearnedWords::chose(std::string_view reading, std::string_view text) const {
    if (!chosen_) {
        return false;
    }
    const auto last = std::find_if(chosen_->begin(), chosen_->end(),
                                   [&](const Choice &one) { return one.reading == reading; });
    return last != chosen_->end() && last->text == text;
}

const LearnedWords::Word *LearnedWords::find(std::u32string_view reading) const {
    const Word *word = nullptr;
    if (const auto recent = recent_.find(reading); recent != recent_.end()) {
        word = recent->second.several ? nullptr : &recent->second.word;
    } else if (const auto older = older_.find(reading); older != older_.end()) {
        word = older->second.size() > 1 ? nullptr : &older->second.front().word;
    } else if (const auto oldest = oldest_.find(reading); oldest != oldest_.end()) {
        word = oldest->second.size() > 1 ? nullptr : &oldest->second.front().word;
    }
    // (To write a word in kana is a matter of the sentence, too: すでに, 既に.)
    return word && word->text != reading ? word : nullptr;
}

std::vector<LearnedWords::Variant> LearnedWords::variantsOf(std::u32string_view text,
                                                            std::u32string_view reading,
                                                            const SegmentData &data) const {
    const std::u32string hiragana = katakanaToHiragana(reading);
    const std::u32string_view kana = hiragana;
    // Whether there may be any: taking the text apart takes longer.
    bool any = false;
    for (size_t i = 0; i < kana.size() && !any; ++i) {
        for (size_t length = kLeast; length <= std::min(longest_, kana.size() - i) && !any; ++length) {
            const Word *word = find(kana.substr(i, length));
            any = word && text.find(word->text) == std::u32string_view::npos;
        }
    }
    if (!any) {
        return {};
    }
    struct Place {
        size_t begin, end; // in the text
        const Word *word;
    };
    std::vector<Place> places;
    const auto words = alignWords(text, reading, data);
    for (size_t i = 0; i < words.size(); ++i) {
        // The longest one that begins here and ends with a word, or before the
        // particles of one (斉藤さん is a word of the dictionary, too).
        const size_t from = words[i].begin;
        Place place{words[i].textBegin, 0, nullptr};
        size_t length = 0, last = i;
        for (size_t k = i; k < words.size() && !words[k].user; ++k) {
            const auto &end = words[k];
            for (size_t after = 0; end.begin + after < end.end && end.textBegin + after < end.textEnd;
                 ++after) {
                if (after > 0 && (!isHiragana(kana[end.end - after]) ||
                                  kana[end.end - after] != text[end.textEnd - after])) {
                    break;
                }
                const size_t to = end.end - after;
                if (to - from <= length || !followsNoun(kana.substr(to, after))) {
                    continue;
                }
                if (const Word *word = find(kana.substr(from, to - from))) {
                    length = to - from;
                    place.end = end.textEnd - after;
                    place.word = word;
                    last = k;
                }
            }
            if (end.end - from > longest_) {
                break;
            }
        }
        if (!place.word) {
            continue;
        }
        if (text.substr(place.begin, place.end - place.begin) != place.word->text) {
            places.push_back(place);
        }
        i = last;
    }
    std::vector<Variant> variants;
    auto add = [&](size_t first, size_t count) {
        std::u32string made;
        float allowance = 0.0f;
        size_t at = 0;
        for (size_t i = first; i < first + count; ++i) {
            made += text.substr(at, places[i].begin - at);
            made += places[i].word->text;
            at = places[i].end;
            allowance += places[i].word->allowance;
        }
        made += text.substr(at);
        variants.push_back({toU8(made), allowance});
    };
    for (size_t i = 0; i < std::min(places.size(), kMaxSingle); ++i) {
        add(i, 1);
    }
    if (places.size() > 1) {
        add(0, places.size());
    }
    return variants;
}

std::string LearnedWords::begunIn(std::u32string_view text, std::u32string_view reading,
                                  const SegmentData &data) const {
    const std::u32string hiragana = katakanaToHiragana(reading);
    const std::u32string_view kana = hiragana;
    // The one chosen last of the words of which `typed` is the first half, or more.
    auto begun = [this](std::u32string_view typed) -> const Word * {
        const bool few = typed.size() <= kFewKana;
        const Word *found = nullptr;
        size_t best = 0;
        auto look = [&](const auto &words, bool names, auto when) {
            if (found) {
                return; // (what is in the others was chosen before)
            }
            for (auto at = words.lower_bound(typed);
                 at != words.end() && at->first.starts_with(typed); ++at) {
                if (at->first.size() == typed.size() || at->first.size() > 2 * typed.size()) {
                    continue;
                }
                const Word *word = find(at->first);
                if (word && (!names || word->allowance >= kNameLikeWord) &&
                    (!found || when(at->second) > best)) {
                    found = word;
                    best = when(at->second);
                }
            }
        };
        auto latest = [](const std::vector<Counted> &words) { return words.front().latest; };
        look(recent_, few, [](const Recent &recent) { return kRecent - recent.place; });
        look(older_, true, latest);
        if (!few) {
            look(oldest_, true, latest);
        }
        return found;
    };
    // (Taking the text apart takes longer than this.)
    std::vector<const Word *> words(kana.size()); // by where they begin
    bool any = false;
    for (size_t typed = kLeast; typed < std::min(longest_, kana.size() + 1); ++typed) {
        words[kana.size() - typed] = begun(kana.substr(kana.size() - typed));
        any = any || words[kana.size() - typed];
    }
    if (!any) {
        return {};
    }
    for (const auto &place : alignWords(text, reading, data)) {
        if (const Word *word = words[place.begin]) {
            return toU8(text.substr(0, place.textBegin)) + toU8(word->text);
        }
    }
    return {};
}

} // namespace aster
