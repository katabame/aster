#include "textwords.h"

#include <algorithm>
#include <charconv>
#include <system_error>

namespace aster {

namespace {

std::vector<std::string_view> fieldsOf(std::string_view line) {
    std::vector<std::string_view> fields;
    for (size_t begin = 0; begin <= line.size();) {
        const size_t end = std::min(line.find('\t', begin), line.size());
        fields.push_back(line.substr(begin, end - begin));
        begin = end + 1;
    }
    return fields;
}

template <typename Number>
bool readNumber(std::string_view text, Number &number) {
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), number);
    return error == std::errc() && end == text.data() + text.size();
}

} // namespace

std::string TextWordsReport::progressLine(int done) {
    return "progress\t" + std::to_string(done) + "\n";
}

std::string TextWordsReport::wordLine(const TextWord &word) {
    return "word\t" + word.reading + "\t" + word.text + "\t" + word.instead + "\t" +
           std::to_string(word.count) + "\t" + std::to_string(word.mended) + "\t" + word.example +
           "\n";
}

std::string TextWordsReport::unreadableLine(std::string file) {
    std::replace_if(file.begin(), file.end(), [](char c) { return c == '\t' || c == '\n'; }, ' ');
    return "unreadable\t" + file + "\n";
}

std::string TextWordsReport::fileLine(const SeenDocument &document) {
    return "file\t" + std::to_string(document.time) + "\t" + std::to_string(document.size) + "\t" +
           document.path + "\n";
}

std::string TextWordsReport::leftLine(size_t count) { return "left\t" + std::to_string(count) + "\n"; }

std::string TextWordsReport::endLine(size_t clauses) {
    return "end\t" + std::to_string(clauses) + "\n";
}

std::string TextWordsReport::told() const {
    if (nothingNew()) {
        return "前に調べてから変わった文書はありません。";
    }
    std::string out;
    if (files.size() > 1 || left > 0) {
        out = std::to_string(files.size()) + " 個のファイルを調べました。";
    }
    if (left > 0) {
        out += "まだ " + std::to_string(left) + " 個あります（もう一度フォルダーを選ぶと、続きを調べます）。";
    }
    return out;
}

void TextWordsReport::remember(const std::string &path, const std::string &folder) const {
    SeenDocuments seen;
    seen.load(path);
    for (const SeenDocument &file : files) {
        seen.add(file);
    }
    seen.folder = folder.empty() ? seen.folder : folder;
    seen.save();
}

void TextWordsReport::read(std::string_view bytes) {
    rest_ += bytes;
    size_t begin = 0;
    for (size_t end; (end = rest_.find('\n', begin)) != std::string::npos; begin = end + 1) {
        const auto fields = fieldsOf(std::string_view(rest_).substr(begin, end - begin));
        if (fields[0] == "progress" && fields.size() == 2) {
            readNumber(fields[1], progress);
        } else if (fields[0] == "word" && fields.size() == 7) {
            TextWord word{std::string(fields[1]), std::string(fields[2]), std::string(fields[3]),
                          std::string(fields[6])};
            if (readNumber(fields[4], word.count) && readNumber(fields[5], word.mended)) {
                words.push_back(std::move(word));
            }
        } else if (fields[0] == "unreadable" && fields.size() == 2) {
            unreadable.emplace_back(fields[1]);
        } else if (fields[0] == "file" && fields.size() == 4) {
            SeenDocument document{std::string(fields[3])};
            if (readNumber(fields[1], document.time) && readNumber(fields[2], document.size)) {
                files.push_back(std::move(document));
            }
        } else if (fields[0] == "left" && fields.size() == 2) {
            readNumber(fields[1], left);
        } else if (size_t all = 0;
                   fields[0] == "end" && fields.size() == 2 && readNumber(fields[1], all)) {
            clauses = all;
        }
    }
    rest_.erase(0, begin);
}

} // namespace aster
