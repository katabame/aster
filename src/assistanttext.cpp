#include "assistanttext.h"

#include "furigana.h"
#include "letters.h"
#include "utf8.h"

#include <algorithm>
#include <cctype>
#include <cstdint>

namespace aster {

namespace {

constexpr size_t kMostCommands = 10; // (one digit each)

// "127.0.0.1", or another address of this computer itself.
bool isLoopback(std::string_view host) {
    int parts = 0, value = -1, first = -1;
    for (size_t i = 0; i <= host.size(); ++i) {
        const char c = i < host.size() ? host[i] : '.';
        if (c >= '0' && c <= '9') {
            value = std::max(value, 0) * 10 + (c - '0');
            if (value > 255) {
                return false;
            }
        } else if (c == '.' && value >= 0) {
            first = parts++ == 0 ? value : first;
            value = -1;
        } else {
            return false;
        }
    }
    return parts == 4 && first == 127;
}

std::string_view trimmed(std::string_view text) {
    constexpr std::string_view kSpaces = " \t\r\n";
    const size_t begin = text.find_first_not_of(kSpaces);
    return begin == std::string_view::npos
               ? std::string_view()
               : text.substr(begin, text.find_last_not_of(kSpaces) - begin + 1);
}

} // namespace

std::optional<std::string> languageAsked(std::string_view instruction) {
    constexpr std::string_view kBegins = kToLanguage;
    return instruction == kToEnglish          ? std::optional(std::string())
           : instruction.starts_with(kBegins) ? std::optional(std::string(instruction.substr(kBegins.size())))
                                              : std::nullopt;
}

std::optional<std::string> assistantAddress(std::string_view url) {
    url = trimmed(url);
    std::string lower(url);
    std::transform(lower.begin(), lower.end(), lower.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    constexpr std::string_view kHttp = "http://";
    if (lower.starts_with(kHttp)) {
        url.remove_prefix(kHttp.size());
    } else if (lower.find("://") != std::string::npos) {
        return std::nullopt;
    }
    const size_t slash = std::min(url.find('/'), url.size());
    std::string_view host = url.substr(0, slash), path = url.substr(slash);
    std::string port;
    if (const size_t colon = host.rfind(':');
        colon != std::string_view::npos && host.find(']', colon) == std::string_view::npos) {
        port = host.substr(colon + 1);
        host = host.substr(0, colon);
        if (port.empty() || port.size() > 5 ||
            !std::all_of(port.begin(), port.end(), [](char c) { return c >= '0' && c <= '9'; }) ||
            std::stoi(port) == 0 || std::stoi(port) > 65535) {
            return std::nullopt;
        }
    }
    std::string name(host);
    std::transform(name.begin(), name.end(), name.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (name != "localhost" && name != "[::1]" && !isLoopback(name)) {
        return std::nullopt;
    }
    if (!std::all_of(path.begin(), path.end(), [](unsigned char c) {
            return std::isalnum(c) || std::string_view("/-._~%").find(static_cast<char>(c)) !=
                                          std::string_view::npos;
        })) {
        return std::nullopt;
    }
    if (path.ends_with(kAssistantChat)) {
        path.remove_suffix(kAssistantChat.size());
    }
    while (path.ends_with('/')) {
        path.remove_suffix(1);
    }
    return "http://" + name + (port.empty() ? "" : ":" + port) + std::string(path) +
           (path.ends_with("/v1") ? "" : "/v1");
}

bool runsElsewhere(std::string_view model) {
    model = trimmed(model);
    const size_t colon = model.rfind(':');
    std::string tag(colon == std::string_view::npos ? std::string_view() : model.substr(colon + 1));
    std::transform(tag.begin(), tag.end(), tag.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return tag == "cloud" || tag.ends_with("-cloud");
}

std::vector<AssistantCommand> assistantCommands(std::string_view own) {
    std::vector<AssistantCommand> commands = {
        {"誤字を直す", "誤字、脱字、漢字の誤変換（存在しない熟語や、同じ読みの別の漢字）、"
                       "送りがなと助詞の誤りを、1 文字ずつ確かめて直す。それ以外の言葉づかい、"
                       "語順、内容は変えない。誤りがなければ、文章をそのまま出力する。"},
        {"丁寧にする", "です・ます調の、丁寧で自然な文章に書き換える。内容は変えず、"
                       "書かれていないことを足さない。"},
        {"短くする", "大事な内容と文体を保ったまま、できるだけ短い文章に書き換える。"},
        {"英語にする", "自然な英語に翻訳する。"},
    };
    std::string list(own);
    for (const std::string_view wide : {"；", "＝"}) { // (typed in Japanese)
        for (size_t at = 0; (at = list.find(wide, at)) != std::string::npos;) {
            list.replace(at, wide.size(), wide == "；" ? ";" : "=");
        }
    }
    for (std::string_view rest = list; !rest.empty() && commands.size() < kMostCommands;) {
        const size_t end = std::min(rest.find(';'), rest.size());
        const std::string_view item = trimmed(rest.substr(0, end));
        rest.remove_prefix(std::min(end + 1, rest.size()));
        const size_t equals = item.find('=');
        const std::string_view name = trimmed(item.substr(0, equals));
        const std::string_view instruction =
            equals == std::string_view::npos ? name : trimmed(item.substr(equals + 1));
        if (!name.empty() && !instruction.empty()) {
            commands.push_back({std::string(name), std::string(instruction)});
        }
    }
    // (Behind the user's own: who chooses those by their digits knows where they are.)
    if (commands.size() < kMostCommands) {
        commands.push_back({"要点から文章にする",
                            "箇条書きやメモの要点を、つながりのある自然な文章にする。要点にあることは全部入れ、"
                            "ないことは足さない。です・ます調にし、改行は段落の切れ目だけにする。"});
    }
    return commands;
}

std::string continuationOf(const std::string &written, std::string_view answer) {
    const std::u32string before = toU32(written);
    std::u32string after = toU32(answer);
    const auto isSpace = [](char32_t c) { return c == U' ' || c == U'\n' || c == U'\t' || c == U'　'; };
    while (!after.empty() && isSpace(after.front())) {
        after.erase(0, 1);
    }
    // (A list that was begun, or the words before the caret: "- - 日付".)
    constexpr size_t kLeast = 2;
    for (size_t length = std::min(before.size(), after.size()); length >= kLeast; --length) {
        if (before.compare(before.size() - length, length, after, 0, length) == 0) {
            after.erase(0, length);
            break;
        }
    }
    const auto isWord = [](char32_t c) { return c < 0x80 && std::isalnum(static_cast<int>(c)) != 0; };
    const bool apart = !before.empty() && !after.empty() && isWord(after.front()) &&
                       (isWord(before.back()) || before.back() == U'.' || before.back() == U',');
    return (apart ? " " : "") + toU8(after);
}

namespace {

// Letters that make a word together, as far as one can tell from what they are.
enum class Letter { Other, Kanji, Katakana, Hiragana, Alnum };

Letter kindOf(char32_t c) {
    return hasKanji(std::u32string_view(&c, 1)) ? Letter::Kanji
           : (c >= U'ァ' && c <= U'ヿ')         ? Letter::Katakana
           : (c >= U'ぁ' && c <= U'ゟ')         ? Letter::Hiragana
           : isAlnum(c)                         ? Letter::Alnum
                                                : Letter::Other;
}

struct Change {
    size_t begin, end;       // in the text before
    size_t newBegin, newEnd; // and after
};

// The places where the texts differ, by their longest common subsequence.
std::vector<Change> differences(std::u32string_view a, std::u32string_view b) {
    const size_t width = b.size() + 1;
    std::vector<uint16_t> common((a.size() + 1) * width); // of what is left from there
    for (size_t i = a.size(); i-- > 0;) {
        for (size_t j = b.size(); j-- > 0;) {
            common[i * width + j] =
                a[i] == b[j] ? static_cast<uint16_t>(common[(i + 1) * width + j + 1] + 1)
                             : std::max(common[(i + 1) * width + j], common[i * width + j + 1]);
        }
    }
    std::vector<Change> out;
    size_t i = 0, j = 0;
    while (i < a.size() || j < b.size()) {
        if (i < a.size() && j < b.size() && a[i] == b[j]) {
            ++i, ++j;
            continue;
        }
        Change change{i, i, j, j};
        while (i < a.size() || j < b.size()) {
            if (i < a.size() && j < b.size() && a[i] == b[j]) {
                break;
            }
            if (j >= b.size() || (i < a.size() &&
                                  common[(i + 1) * width + j] >= common[i * width + j + 1])) {
                ++i;
            } else {
                ++j;
            }
        }
        change.end = i;
        change.newEnd = j;
        out.push_back(change);
    }
    return out;
}

} // namespace

std::string changesBetween(std::u32string_view before, std::u32string_view after) {
    constexpr size_t kLongest = 2000, kReach = 4, kShown = 36; // (characters)
    if (before.empty() || after.empty() || before.size() > kLongest || after.size() > kLongest) {
        return {};
    }
    const std::vector<Change> changes = differences(before, after);
    std::vector<Change> shown;
    for (size_t i = 0; i < changes.size(); ++i) {
        // A change is shown with the word it is in, and never as nothing. (Up to
        // the ones beside it, both texts are the same.)
        Change change = changes[i];
        const size_t first = i > 0 ? changes[i - 1].end : 0;
        const size_t last = i + 1 < changes.size() ? changes[i + 1].begin : before.size();
        auto goesOn = [&](Letter kind, size_t at, size_t newAt) {
            return kind != Letter::Other &&
                   ((change.begin < change.end && kind == kindOf(before[at])) ||
                    (change.newBegin < change.newEnd && kind == kindOf(after[newAt])));
        };
        auto left = [&] { --change.begin, --change.newBegin; };
        auto right = [&] { ++change.end, ++change.newEnd; };
        for (size_t n = 0; n < kReach && change.begin > first &&
                           goesOn(kindOf(before[change.begin - 1]), change.begin, change.newBegin);
             ++n) {
            left();
        }
        for (size_t n = 0; n < kReach && change.end < last &&
                           goesOn(kindOf(before[change.end]), change.end - 1, change.newEnd - 1);
             ++n) {
            right();
        }
        if (change.begin == change.end || change.newBegin == change.newEnd) {
            if (change.begin > first) {
                left();
            }
            if (change.end < last) {
                right();
            }
        }
        if (!shown.empty() && change.begin <= shown.back().end) { // (two in a word are one)
            shown.back().end = change.end;
            shown.back().newEnd = change.newEnd;
        } else {
            shown.push_back(change);
        }
    }
    size_t length = 0;
    for (const Change &change : shown) {
        length += change.end - change.begin;
    }
    if (length * 2 > before.size()) {
        return {}; // (it was written anew)
    }
    for (size_t i = 0; i < shown.size(); ++i) {
        // (Kana by themselves do not tell where: 機能わ → 機能は)
        Change &change = shown[i];
        const size_t first = i > 0 ? shown[i - 1].end : 0;
        if (kindOf(before[change.begin]) != Letter::Hiragana &&
            kindOf(after[change.newBegin]) != Letter::Hiragana) {
            continue;
        }
        for (size_t n = 0; n < kReach && change.begin > first &&
                           kindOf(before[change.begin - 1]) == Letter::Kanji;
             ++n) {
            --change.begin, --change.newBegin;
        }
    }
    std::u32string out;
    for (size_t i = 0; i < shown.size(); ++i) {
        const Change &change = shown[i];
        std::u32string one(before.substr(change.begin, change.end - change.begin));
        one += U" → ";
        one += after.substr(change.newBegin, change.newEnd - change.newBegin);
        std::replace_if(one.begin(), one.end(), [](char32_t c) { return c < U' '; }, U' ');
        if (i > 0 && out.size() + one.size() > kShown) {
            return toU8(out) + "、ほか " + std::to_string(shown.size() - i) + " か所";
        }
        out += (i > 0 ? U"、" : U"") + one;
    }
    return toU8(out);
}

} // namespace aster
