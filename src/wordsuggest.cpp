#include "wordsuggest.h"

#include "dictionary.h"
#include "furigana.h"
#include "kana.h"
#include "lattice.h"
#include "userdictionary.h"
#include "utf8.h"

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <optional>
#include <sstream>
#include <system_error>

namespace aster {

namespace {

bool starts(const std::string &name, std::string_view what) {
    return name.compare(0, what.size(), what) == 0;
}

enum class Part { No, Noun, Suffix };

// Said of anything: what they make is no name (江戸時代初期, 市役所関係者).
bool isGeneral(std::u32string_view text) {
    static constexpr std::u32string_view kGeneral[] = {
        U"以外", U"以内", U"以上", U"以下", U"以前", U"以後", U"以降", U"以来", U"内部", U"外部",
        U"内容", U"相互", U"全体", U"全部", U"一部", U"一帯", U"各地", U"各国", U"市内", U"県内",
        U"国内", U"時代", U"時期", U"時点", U"時間", U"期間", U"当時", U"当初", U"初期", U"中期",
        U"後期", U"前期", U"末期", U"最初", U"最後", U"前後", U"同時", U"同様", U"同士", U"関係",
        U"関連", U"関係者", U"場合", U"状態", U"状況", U"方法", U"手法", U"形式", U"形態", U"理由",
        U"目的", U"結果", U"原因", U"問題", U"対象", U"成果", U"効果", U"程度", U"部分", U"周辺",
        U"付近", U"中心", U"以遠", U"本人", U"自身", U"自体", U"一大", U"本場", U"最大", U"最小",
        U"決定", U"確認", U"実施", U"開始", U"終了", U"使用", U"利用", U"予定", U"必要", U"可能",
        U"存在", U"活動", U"行為", U"志向", U"維持", U"現象", U"要素", U"体系", U"領域", U"分野", U"付属", U"派生", U"通例", U"資料", U"対象者", U"発展", U"移行"};
    return std::find(std::begin(kGeneral), std::end(kGeneral), text) != std::end(kGeneral);
}

// Whether the words may be one of the two parts of a name: not one character
// alone (but 林, a surname), nor 〜的, 〜時, 〜たち.
bool isSubstantial(std::u32string_view text, const std::vector<AlignedWord> &words, size_t count,
                   const Connection &connection) {
    const size_t begin = words[0].textBegin, end = words[count - 1].textEnd;
    const std::u32string_view part = text.substr(begin, end - begin);
    const AlignedWord &last = words[count - 1];
    const bool person = starts(connection.posName(words[0].lid), "名詞,固有名詞,人名");
    const bool hiragana = std::all_of(part.begin(), part.end(),
                                      [](char32_t c) { return c >= U'ぁ' && c <= U'ゖ'; });
    return (part.size() >= 2 || person) && !hiragana &&
           std::u32string_view(U"的時期後前中内外用達ち").find(part.back()) ==
               std::u32string_view::npos && !isGeneral(part) &&
           !isGeneral(text.substr(last.textBegin, last.textEnd - last.textBegin));
}

// Whether a word may be part of a name: not those that stand for something else
// (これ, 今日), or have a number.
Part partOf(const AlignedWord &word, const Connection &connection) {
    const std::string &name = connection.posName(word.lid);
    const std::string &end = connection.posName(word.rid);
    for (const std::string_view kind : {"名詞,一般", "名詞,固有名詞", "名詞,サ変接続"}) {
        if (word.known && starts(name, kind) && starts(end, "名詞")) {
            return Part::Noun;
        }
    }
    for (const std::string_view kind : {"名詞,接尾,一般", "名詞,接尾,地域", "名詞,接尾,サ変接続"}) {
        if (word.known && starts(name, kind)) {
            return Part::Suffix;
        }
    }
    return Part::No;
}

} // namespace

std::optional<CompoundWord> compoundOf(std::u32string_view text, std::u32string_view reading,
                                       std::u32string_view nextText,
                                       std::u32string_view nextReading, const SegmentData &data) {
    constexpr size_t kMinText = 3, kMaxText = 16;
    const auto first = alignWords(text, reading, data);
    const auto second = alignWords(nextText, nextReading, data);
    if (first.empty() || second.empty()) {
        return std::nullopt;
    }
    for (size_t i = 0; i < first.size(); ++i) {
        const Part part = partOf(first[i], *data.connection);
        if (part == Part::No || (part == Part::Suffix && i == 0)) {
            return std::nullopt;
        }
    }
    size_t count = 0;
    while (count < second.size()) {
        const Part part = partOf(second[count], *data.connection);
        if (part == Part::No || (part == Part::Suffix && count == 0)) {
            break;
        }
        ++count;
    }
    if (count == 0 || !isSubstantial(text, first, first.size(), *data.connection) ||
        !isSubstantial(nextText, second, count, *data.connection)) {
        return std::nullopt;
    }
    if (count < second.size()) { // what follows is no part of the noun
        const std::string &name = data.connection->posName(second[count].lid);
        if (!starts(name, "助詞") && !starts(name, "助動詞") && !starts(name, "記号")) {
            return std::nullopt;
        }
    }
    const AlignedWord &last = second[count - 1];
    CompoundWord word{std::u32string(reading) + std::u32string(nextReading.substr(0, last.end)),
                      std::u32string(text) + std::u32string(nextText.substr(0, last.textEnd))};
    // (民衆の生活 is a noun of the dictionary.)
    if (word.text.find(U'の') != std::u32string::npos || word.text.size() < kMinText || word.text.size() > kMaxText || !hasKanji(word.text)) {
        return std::nullopt;
    }
    const std::string key = toU8(katakanaToHiragana(word.reading)), whole = toU8(word.text);
    if (data.user && data.user->contains(key, whole)) {
        return std::nullopt;
    }
    const auto entries = data.dictionary->lookup(key, 1000);
    if (std::any_of(entries.begin(), entries.end(),
                    [&](const auto &entry) { return entry.word == whole; })) {
        return std::nullopt;
    }
    return word;
}

void WordCounts::setPath(const std::string &path) {
    path_ = path;
    items_.clear();
    const auto file = pathFromUtf8(path);
    const auto text = path.empty() ? std::nullopt : fileContents(file);
    std::error_code ec;
    if (!text && std::filesystem::exists(file, ec)) {
        path_.clear(); // (it cannot be read now: what is in it would be lost)
    }
    std::istringstream in(text.value_or(std::string()));
    for (std::string line; std::getline(in, line);) {
        std::vector<std::string> fields(1);
        for (const char c : line) {
            if (c == '\t') {
                fields.emplace_back();
            } else if (c != '\r') {
                fields.back() += c;
            }
        }
        if (fields.size() >= 4 && !fields[0].empty() && !fields[1].empty()) {
            items_.push_back({fields[0], fields[1], std::atoi(fields[2].c_str()),
                              std::strtoll(fields[3].c_str(), nullptr, 10)});
        }
    }
}

WordCounts::Item &WordCounts::item(const std::string &reading, const std::string &text) {
    constexpr size_t kMax = 2000;
    const auto found = std::find_if(items_.begin(), items_.end(), [&](const Item &item) {
        return item.reading == reading && item.text == text;
    });
    if (found != items_.end()) {
        return *found;
    }
    if (items_.size() >= kMax) { // the one written longest ago goes
        items_.erase(std::min_element(items_.begin(), items_.end(),
                                      [](const Item &a, const Item &b) { return a.time < b.time; }));
    }
    items_.push_back({reading, text, -1, 0});
    return items_.back();
}

bool WordCounts::count(const std::string &reading, const std::string &text, int64_t time) {
    Item &item = this->item(reading, text);
    if (item.times == 0) {
        return false;
    }
    item.times = std::min(std::max(item.times, 0) + 1, 1000);
    item.time = time;
    const bool often = item.times >= often_;
    save();
    return often;
}

void WordCounts::offered(const std::string &reading, const std::string &text, int64_t time) {
    Item &item = this->item(reading, text);
    item.times = 0;
    item.time = time;
    save();
}

bool WordCounts::never(const std::string &text, int64_t time) {
    bool found = false;
    for (auto &item : items_) {
        if (item.text == text && item.times != 0) {
            item.times = 0;
            item.time = time;
            found = true;
        }
    }
    if (found) {
        save();
    }
    return found;
}

void WordCounts::clear() {
    items_.clear();
    if (!path_.empty()) {
        std::error_code ec;
        std::filesystem::remove(pathFromUtf8(path_), ec);
    }
}

// (What cannot be written is counted again the next time: nothing is lost.)
void WordCounts::save() {
    if (path_.empty()) {
        return;
    }
    const auto path = linkTarget(pathFromUtf8(path_));
    std::error_code ec;
    std::filesystem::create_directories(path.parent_path(), ec);
    auto temporary = path;
    temporary += ".new";
    {
        std::ofstream out(temporary, std::ios::binary | std::ios::trunc);
        for (const auto &item : items_) {
            out << item.reading << '\t' << item.text << '\t'
                << (item.times > 0 ? std::to_string(item.times) : "-") << '\t' << item.time << '\n';
        }
        out.close();
        if (!out) {
            return;
        }
    }
    replaceFile(temporary, path);
}

} // namespace aster
