#include "evaluation.h"

#include "utf8.h"

#include <algorithm>
#include <charconv>
#include <istream>
#include <regex>
#include <utility>

namespace aster {

namespace {

size_t editDistance(const std::u32string &a, const std::u32string &b) {
    std::vector<size_t> row(b.size() + 1);
    for (size_t j = 0; j <= b.size(); ++j) {
        row[j] = j;
    }
    for (size_t i = 1; i <= a.size(); ++i) {
        size_t diagonal = row[0];
        row[0] = i;
        for (size_t j = 1; j <= b.size(); ++j) {
            const size_t above = row[j];
            row[j] = std::min({above + 1, row[j - 1] + 1, diagonal + (a[i - 1] != b[j - 1])});
            diagonal = above;
        }
    }
    return row[b.size()];
}

bool parseKind(const std::string &text, EvalItem &item) {
    if (text == "match") {
        item.kind = EvalItem::Kind::Match;
    } else if (text == "not-match") {
        item.kind = EvalItem::Kind::NotMatch;
    } else if (text.rfind("expect:", 0) == 0) {
        const char *end = text.data() + text.size();
        const auto [last, error] = std::from_chars(text.data() + 7, end, item.within);
        return error == std::errc() && last == end && item.within > 0;
    } else {
        return text == "expect";
    }
    return true;
}

} // namespace

bool readEvalItems(std::istream &in, std::vector<EvalItem> &items, size_t *badLine) {
    size_t number = 0;
    for (std::string line; std::getline(in, line);) {
        ++number;
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        if (line.empty() || line[0] == '#') {
            continue;
        }
        std::vector<std::string> fields;
        for (size_t from = 0;;) {
            const size_t tab = line.find('\t', from);
            fields.push_back(line.substr(from, tab - from));
            if (tab == std::string::npos) {
                break;
            }
            from = tab + 1;
        }
        EvalItem item;
        bool ok = fields.size() >= 4 && !fields[2].empty() && parseKind(fields[0], item);
        if (ok) {
            // (left<U+EE07>right: the text on either side of the caret)
            item.leftContext = fields[1];
            if (const size_t at = item.leftContext.find("\uEE07"); at != std::string::npos) {
                item.rightContext = item.leftContext.substr(at + 3);
                item.leftContext.resize(at);
            }
            item.reading = fields[2];
            item.answers.assign(fields.begin() + 3, fields.end());
            if (item.kind != EvalItem::Kind::Expect) {
                try {
                    for (const auto &answer : item.answers) {
                        std::regex check(answer);
                    }
                } catch (const std::regex_error &) {
                    ok = false;
                }
            }
        }
        if (!ok) {
            if (badLine) {
                *badLine = number;
            }
            return false;
        }
        items.push_back(std::move(item));
    }
    return true;
}

std::string foldWidth(std::string_view text) {
    std::u32string out = toU32(text);
    for (char32_t &c : out) {
        if ((c >= U'０' && c <= U'９') || (c >= U'Ａ' && c <= U'Ｚ') || (c >= U'ａ' && c <= U'ｚ')) {
            c -= 0xFEE0;
        }
    }
    return toU8(out);
}

EvalOutcome evaluate(const EvalItem &item, const std::vector<std::string> &candidates) {
    EvalOutcome out;
    const std::string first = candidates.empty() ? std::string() : candidates.front();
    if (item.kind != EvalItem::Kind::Expect) {
        const bool matches =
            std::any_of(item.answers.begin(), item.answers.end(), [&first](const auto &answer) {
                return std::regex_match(first, std::regex(answer));
            });
        out.correct = out.correctFolded =
            !first.empty() && matches == (item.kind == EvalItem::Kind::Match);
        return out;
    }
    const std::u32string first32 = toU32(foldWidth(first));
    bool any = false;
    for (const auto &answer : item.answers) {
        const std::string folded = foldWidth(answer);
        for (size_t i = 0; i < candidates.size(); ++i) {
            out.correct = out.correct || (i < item.within && candidates[i] == answer);
            if (foldWidth(candidates[i]) == folded) {
                out.found = true;
                out.correctFolded = out.correctFolded || i < item.within;
            }
        }
        const std::u32string answer32 = toU32(folded);
        const size_t errors = editDistance(first32, answer32);
        if (!any || errors < out.errors) {
            out.errors = errors;
            out.length = answer32.size();
            any = true;
        }
    }
    return out;
}

} // namespace aster
