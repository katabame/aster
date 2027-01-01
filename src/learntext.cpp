#include "learntext.h"

#include "furigana.h"
#include "homophones.h"
#include "kana.h"
#include "lattice.h"
#include "reading.h"
#include "segments.h"
#include "utf8.h"
#include "worker.h"
#include "zenz.h"

#include <algorithm>
#include <limits>
#include <map>
#include <memory>
#include <numeric>
#include <optional>
#include <utility>

namespace aster {

namespace {

constexpr size_t kContext = 40; // characters of the text before a clause
constexpr size_t kBatch = 4000; // characters read at once
constexpr int kSure = 1500;     // by how much another reading must be less likely
constexpr size_t kRight = 2;    // places that tell that a word comes out right,
constexpr size_t kPlaces = 5;   // or that it often does not
constexpr size_t kKatakana = 3; // characters of an unknown word
// How often a word must be in the texts: a name only once. (How much is allowed
// for a learned word tells whether it is one.)
constexpr size_t kLeastCount = 2;
constexpr float kName = 5.0f;
// How sure (natural logarithm) the model has to be of a word that is not
// converted to see what comes out. This finds nine in ten of those that come out
// in another way, converting one clause in ten.
constexpr float kDoubt = -0.22f; // (80%)

bool isHiragana(char32_t c) { return c >= U'ぁ' && c <= U'ゖ'; }
bool isKatakana(char32_t c) { return (c >= U'ァ' && c <= U'ヺ') || c == U'ー'; }
bool isKanji(char32_t c) {
    return c == U'々' || c == U'〆' || (c >= U'㐀' && c <= U'䶿') || (c >= U'一' && c <= U'鿿') ||
           (c >= 0x20000 && c <= 0x3FFFF);
}
bool isJapanese(char32_t c) { return isHiragana(c) || isKatakana(c) || isKanji(c); }

struct Clause {
    std::u32string text;
    std::u32string before; // in the same line
    std::vector<ReadWord> words;
    std::u32string reading;

    std::u32string wordText(size_t i) const {
        return text.substr(words[i].begin, words[i].end - words[i].begin);
    }
};

// The parts of a text that are typed in kana, between commas and all else.
void addClauses(std::u32string_view text, std::vector<Clause> &clauses) {
    for (size_t i = 0, line = 0; i < text.size();) {
        if (!isJapanese(text[i])) {
            line = text[i] == U'\n' || text[i] == U'\r' ? i + 1 : line;
            ++i;
            continue;
        }
        const size_t begin = i;
        while (i < text.size() && isJapanese(text[i])) {
            ++i;
        }
        const size_t from = std::max(line, begin > kContext ? begin - kContext : 0);
        clauses.push_back({std::u32string(text.substr(begin, i - begin)),
                           std::u32string(text.substr(from, begin - from)), {}, {}});
    }
}

// A word in katakana that the dictionary does not have (フィグマ), as one: how it
// is read is sure.
void joinKatakana(Clause &clause) {
    std::vector<ReadWord> joined;
    for (size_t i = 0; i < clause.words.size();) {
        size_t end = i;
        bool known = true;
        ReadWord all = clause.words[i];
        all.reading.clear();
        for (; end < clause.words.size(); ++end) {
            const ReadWord &word = clause.words[end];
            const std::u32string text = clause.wordText(end);
            if (!std::all_of(text.begin(), text.end(), isKatakana)) {
                break;
            }
            all.end = word.end;
            all.reading += word.reading;
            known = known && word.known;
        }
        if (known || all.end - all.begin < kKatakana) {
            joined.push_back(clause.words[i++]);
            continue;
        }
        all.known = true;
        all.otherwise = std::numeric_limits<int>::max();
        joined.push_back(std::move(all));
        i = end;
    }
    clause.words = std::move(joined);
}

// What is learned when a word is chosen, kept by reading and text.
class LearnedOf {
public:
    LearnedOf(const SegmentData &data, const KanjiReadings *readings)
        : data_(data), readings_(readings) {}

    const std::optional<LearnedWords::Word> &operator()(const std::u32string &reading,
                                                        const std::u32string &text) {
        const auto [at, added] = known_.try_emplace({reading, text});
        if (added) {
            at->second = LearnedWords::wordIn({toU8(reading), toU8(text)}, data_, readings_);
        }
        return at->second;
    }

private:
    const SegmentData data_;
    const KanjiReadings *readings_;
    std::map<std::pair<std::u32string, std::u32string>, std::optional<LearnedWords::Word>> known_;
};

// 斉藤さん is a word of the dictionary, too: 斉藤 is the one to learn.
void splitTitles(Clause &clause, LearnedOf &learnedOf) {
    for (size_t i = 0; i < clause.words.size(); ++i) {
        const std::u32string text = clause.wordText(i);
        const auto &learned = learnedOf(clause.words[i].reading, text);
        if (!learned || learned->text.size() >= text.size() || !text.starts_with(learned->text) ||
            !clause.words[i].reading.starts_with(learned->reading)) {
            continue;
        }
        ReadWord title = clause.words[i];
        ReadWord &word = clause.words[i];
        word.end = title.begin = word.begin + learned->text.size();
        word.rid = word.lid;
        word.reading = learned->reading;
        title.reading.erase(0, learned->reading.size());
        clause.words.insert(clause.words.begin() + static_cast<std::ptrdiff_t>(++i),
                            std::move(title));
    }
}

// Finds how they are read.
void read(std::vector<Clause> &clauses, const ReadingData &data) {
    for (size_t first = 0, last = 0; first < clauses.size(); first = last) {
        std::u32string all;
        for (last = first; last < clauses.size() && all.size() < kBatch; ++last) {
            all += clauses[last].text + U'\n';
        }
        const auto words = findWords(all, data);
        if (!words) {
            continue;
        }
        size_t at = 0, i = first;
        for (const auto &word : *words) {
            if (word.begin >= at + clauses[i].text.size()) { // the line break
                at += clauses[i++].text.size() + 1;
                continue;
            }
            clauses[i].words.push_back(word);
            clauses[i].words.back().begin -= at;
            clauses[i].words.back().end -= at;
            clauses[i].reading += word.reading;
        }
        for (i = first; i < last; ++i) {
            joinKatakana(clauses[i]);
        }
    }
}

// Whether this is a word by itself, not a part of one that is inflected (付い,
// 書け).
bool isWhole(const ReadWord &word, const Connection &connection) {
    const std::string &first = connection.posName(word.lid), &last = connection.posName(word.rid);
    return !first.starts_with("助") &&
           (last.starts_with("名詞") || last.starts_with("副詞") || last.starts_with("接続詞") ||
            last.starts_with("連体詞") || last.find(",基本形") != std::string::npos);
}

// Whether `text` is worth learning for places where `instead` comes out: another
// word is only if it is a noun. Which verb is meant (離す, 話す) is told by the
// sentence.
bool isWorthIt(const ReadWord &word, std::u32string_view text, std::u32string_view instead,
               const Connection &connection) {
    return connection.posName(word.rid).starts_with("名詞") || sameWord(text, instead);
}

// Which words of `text` are the same in `other`, another conversion of the
// reading, and what it has in the place of the others.
std::vector<std::u32string> insteadOf(const Clause &clause, std::u32string_view other,
                                      const SegmentData &data) {
    std::vector<std::u32string> instead; // by word (empty: the same)
    const auto theirs = alignWords(other, clause.reading, data);
    size_t reading = 0;
    for (size_t i = 0, j = 0; i < clause.words.size();) {
        // The shortest part that begins and ends with words of both.
        const size_t first = i, firstTheirs = j;
        size_t mine = reading + clause.words[i].reading.size(), their = reading;
        ++i;
        while (j < theirs.size() && their < mine) {
            their = theirs[j++].end;
            while (i < clause.words.size() && mine < their) {
                mine += clause.words[i++].reading.size();
            }
        }
        const size_t begin = clause.words[first].begin, end = clause.words[i - 1].end;
        const auto text = std::u32string_view(clause.text).substr(begin, end - begin);
        const auto there = j > firstTheirs ? other.substr(theirs[firstTheirs].textBegin,
                                                          theirs[j - 1].textEnd -
                                                              theirs[firstTheirs].textBegin)
                                           : std::u32string_view();
        size_t head = 0, tail = 0; // characters that are the same
        while (head < std::min(text.size(), there.size()) && text[head] == there[head]) {
            ++head;
        }
        while (tail < std::min(text.size(), there.size()) - head &&
               text[text.size() - 1 - tail] == there[there.size() - 1 - tail]) {
            ++tail;
        }
        for (size_t k = first; k < i; ++k) {
            const size_t from = clause.words[k].begin - begin, to = clause.words[k].end - begin;
            if (text == there || to <= head || from >= text.size() - tail) {
                instead.emplace_back();
                continue;
            }
            const size_t left = std::min(from, head), right = std::min(text.size() - to, tail);
            instead.emplace_back(there.substr(left, there.size() - left - right));
            if (instead.back().empty()) {
                instead.back() = U"?";
            }
        }
        reading = mine;
    }
    return instead;
}

} // namespace

TextWords findTextWords(const std::vector<std::u32string> &texts, Zenz *zenz,
                        const ConversionData &data, const LearnedWords::Choices &chosen,
                        const std::function<bool(double)> &progress) {
    TextWords found;
    std::vector<Clause> clauses;
    for (const auto &text : texts) {
        addClauses(text, clauses);
    }
    found.clauses = clauses.size();
    if (!data.dictionary || !data.connection || !data.connection->loaded()) {
        return found;
    }
    const SegmentData segmentData{data.dictionary, data.connection, data.lattice, data.user};
    read(clauses, {data.dictionary, data.connection, data.readings, data.user, data.names});
    LearnedOf learnedOf(segmentData, data.readings);
    for (auto &clause : clauses) {
        splitTitles(clause, learnedOf);
    }

    // What is known of a word (reading and text).
    struct Place {
        size_t clause = 0, word = 0;
    };
    struct Stats {
        TextWord word;
        bool learnable = false, name = false;
        std::vector<Place> right, wrong;
        size_t broken = 0;
    };
    std::map<std::pair<std::u32string, std::u32string>, Stats> words;
    std::map<std::u32string, size_t> ofReading; // words
    auto statsOf = [&](const Place &place) -> Stats & {
        const Clause &clause = clauses[place.clause];
        return words[{clause.words[place.word].reading, clause.wordText(place.word)}];
    };
    for (size_t c = 0; c < clauses.size(); ++c) {
        for (size_t i = 0; i < clauses[c].words.size(); ++i) {
            const std::u32string &reading = clauses[c].words[i].reading;
            ++ofReading[reading]; // (however it is written)
            Stats &stats = statsOf({c, i});
            if (++stats.word.count > 1) {
                continue;
            }
            const std::u32string text = clauses[c].wordText(i);
            stats.word.reading = toU8(reading);
            stats.word.text = toU8(text);
            // (That a word is written in kana, or one kanji, is not learned for
            // other sentences.)
            if (text.size() > 1 && !std::all_of(text.begin(), text.end(), isHiragana)) {
                const auto &learned = learnedOf(reading, text);
                stats.learnable = learned && learned->text == text;
                stats.name = learned && learned->allowance >= kName;
            }
        }
    }
    for (auto &[key, stats] : words) { // (written now this way, now that: not one to learn)
        stats.learnable = stats.learnable && (stats.name || stats.word.count >= kLeastCount) &&
                          stats.word.count * 10 >= ofReading[key.first] * 8;
    }
    // Whether the reading is that of this word, and not of a longer one that the
    // dictionary does not have (海藏).
    auto isSure = [&](const Place &place) {
        const Clause &clause = clauses[place.clause];
        auto isPart = [&](size_t i) {
            return clause.words[i].end - clause.words[i].begin == 1 &&
                   isKanji(clause.text[clause.words[i].begin]);
        };
        const size_t i = place.word;
        const ReadWord &word = clause.words[i];
        return word.known && word.otherwise >= kSure && isWhole(word, *data.connection) &&
               !(i > 0 && isPart(i - 1) && isKanji(clause.text[word.begin])) &&
               !(i + 1 < clause.words.size() && isPart(i + 1) && isKanji(clause.text[word.end - 1]));
    };
    // Whether the word is just before, too. The model takes it from there: how it
    // comes out does not tell what does in other places.
    auto isRepeated = [&](const Place &place) {
        const Clause &clause = clauses[place.clause];
        const std::u32string before =
            clause.before + clause.text.substr(0, clause.words[place.word].begin);
        return before.find(clause.wordText(place.word)) != std::u32string::npos;
    };

    // Which words come out in another way?
    LearnedWords before, after;
    before.assign(std::make_shared<const LearnedWords::Choices>(chosen), segmentData, data.readings);
    ConversionData with = data;
    with.learned = &before;
    auto requestFor = [&](size_t c) {
        ConversionRequest request;
        request.kana = clauses[c].reading;
        request.length = request.kana.size();
        request.condition.leftContext = toU8(clauses[c].before);
        return request;
    };
    auto convert = [&](size_t c) {
        auto candidates = ConversionWorker::convert(zenz, with, requestFor(c));
        ConversionWorker::applyNotation(candidates, clauses[c].reading, with);
        return candidates.empty() ? std::string() : candidates.front();
    };
    auto goesOn = [&](double done) {
        found.stopped = found.stopped || (progress && !progress(done));
        return !found.stopped;
    };
    std::vector<Stats *> learning;
    std::map<size_t, std::string> became; // by clause
    for (size_t c = 0; c < clauses.size(); ++c) {
        if (!goesOn(0.9 * static_cast<double>(c) / static_cast<double>(clauses.size()))) {
            return found;
        }
        std::vector<size_t> asked; // words
        for (size_t i = 0; i < clauses[c].words.size(); ++i) {
            const Stats &stats = statsOf({c, i});
            if (stats.learnable && isSure({c, i}) &&
                (stats.wrong.empty() ? stats.right.size() < kRight
                                     : stats.right.size() + stats.wrong.size() < kPlaces) &&
                !isRepeated({c, i})) {
                asked.push_back(i);
            }
        }
        if (asked.empty()) {
            continue;
        }
        const Clause &clause = clauses[c];
        const std::string text = toU8(clause.text);
        std::vector<float> sure;
        if (zenz) {
            const ConversionRequest request = requestFor(c);
            sure = zenz->scoreCharacters(toU8(request.kana), request.condition, text);
        }
        const bool doubtful = sure.size() != clause.text.size() ||
                              std::any_of(asked.begin(), asked.end(), [&](size_t i) {
                                  const ReadWord &word = clause.words[i];
                                  return std::accumulate(sure.begin() + word.begin,
                                                         sure.begin() + word.end, 0.0f) < kDoubt;
                              });
        became[c] = doubtful ? convert(c) : text;
        const auto instead = insteadOf(clause, toU32(became[c]), segmentData);
        for (const size_t i : asked) {
            Stats &stats = statsOf({c, i});
            if (instead[i].empty()) {
                stats.right.push_back({c, i});
            } else if (isWorthIt(clause.words[i], clause.wordText(i), instead[i], *data.connection)) {
                if (stats.wrong.empty()) {
                    stats.word.instead = toU8(instead[i]);
                    stats.word.example = text;
                    learning.push_back(&stats);
                }
                stats.wrong.push_back({c, i});
            }
        }
    }
    std::erase_if(learning,
                  [](const Stats *stats) { return stats->wrong.size() < stats->right.size(); });

    // Once they are learned, all of them.
    LearnedWords::Choices choices;
    for (const Stats *stats : learning) {
        choices.push_back({stats->word.reading, stats->word.text});
    }
    choices.insert(choices.end(), chosen.begin(), chosen.end());
    after.assign(std::make_shared<const LearnedWords::Choices>(choices), segmentData, data.readings);
    with.learned = &after;
    std::map<size_t, std::string> then;
    for (size_t k = 0; k < learning.size(); ++k) {
        if (!goesOn(0.9 + 0.1 * static_cast<double>(k) / static_cast<double>(learning.size()))) {
            return found;
        }
        Stats &stats = *learning[k];
        std::vector<Place> places = stats.wrong;
        places.insert(places.end(), stats.right.begin(), stats.right.end());
        for (const auto &[c, w] : places) {
            const auto [at, added] = then.try_emplace(c);
            if (added && zenz) {
                const ConversionRequest request = requestFor(c);
                std::vector<std::string> first = {became[c]};
                ConversionWorker::preferLearned(
                    first, request.kana, with, [&](const std::vector<std::string> &all) {
                        return zenz->score(toU8(request.kana), request.condition, all);
                    });
                ConversionWorker::applyNotation(first, request.kana, with);
                at->second = std::move(first.front());
            } else if (added) {
                at->second = convert(c);
            }
            const bool was = insteadOf(clauses[c], toU32(became[c]), segmentData)[w].empty();
            const bool is = insteadOf(clauses[c], toU32(at->second), segmentData)[w].empty();
            stats.word.mended += !was && is;
            stats.broken += was && !is;
        }
        if (stats.word.mended > stats.broken) {
            found.words.push_back(stats.word);
        }
    }
    std::stable_sort(found.words.begin(), found.words.end(), [](const TextWord &a, const TextWord &b) {
        return std::pair(a.mended, a.count) > std::pair(b.mended, b.count);
    });
    return found;
}

bool reportTextWords(const std::vector<std::string> &files, const SeenDocuments &seen, Zenz *zenz,
                     const ConversionData &data, const LearnedWords::Choices &chosen,
                     const std::function<bool(const std::string &line)> &write) {
    constexpr size_t kEnough = 200000; // characters of the documents in folders
    std::vector<std::u32string> texts;
    auto read = [&](const std::filesystem::path &path) -> std::optional<size_t> {
        const auto document = documentNow(path); // (before it is read: it may change meanwhile)
        const auto text = document ? documentText(path) : std::nullopt;
        if (!text) {
            return write(TextWordsReport::unreadableLine(toU8Path(path))) ? std::optional<size_t>(0) : std::nullopt;
        }
        texts.push_back(toU32(*text));
        return write(TextWordsReport::fileLine(*document)) ? std::optional(texts.back().size()) : std::nullopt;
    };
    size_t characters = 0, left = 0;
    for (const auto &file : files) {
        const auto path = pathFromUtf8(file);
        std::error_code ec;
        if (!std::filesystem::is_directory(path, ec)) {
            if (!read(path)) {
                return false;
            }
            continue;
        }
        for (const SeenDocument &document : documentsIn(path)) {
            if (seen.has(document)) {
                continue;
            }
            if (characters >= kEnough) {
                ++left;
                continue;
            }
            const auto length = read(pathFromUtf8(document.path));
            if (!length) {
                return false;
            }
            characters += *length;
        }
    }
    if (left > 0 && !write(TextWordsReport::leftLine(left))) {
        return false;
    }
    int told = -1;
    const auto found = findTextWords(texts, zenz, data, chosen, [&](double done) {
        const int now = static_cast<int>(done * 1000);
        return now == std::exchange(told, now) || write(TextWordsReport::progressLine(now));
    });
    if (found.stopped) {
        return false;
    }
    return std::all_of(found.words.begin(), found.words.end(),
                       [&](const TextWord &word) {
                           return write(TextWordsReport::wordLine(word));
                       }) &&
           write(TextWordsReport::endLine(found.clauses));
}

} // namespace aster
