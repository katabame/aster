// Files: what is a text in them, looking them over, and the server for editors.

#include "tests.h"

#include "filecheck.h"
#include "json.h"
#include "lsp.h"

#include <condition_variable>

namespace {

using aster::FileCheck;
using aster::FileKind;
using aster::Homophone;

// What the passages say, each in brackets; (p) for a paragraph.
std::string passages(const std::u32string &file, FileKind kind) {
    std::string out;
    for (const auto &passage : aster::passagesOf(file, kind)) {
        out += "[" + aster::toU8(passage.text) + "]" + (passage.paragraph ? "(p)" : "");
    }
    return out;
}

// Finds 以外と, and がを.
std::vector<Homophone> lookAt(const std::u32string &sentence, const std::u32string &) {
    std::vector<Homophone> found;
    if (const size_t at = sentence.find(U"以外と"); at != sentence.npos) {
        found.push_back({at, 2, U"意外"});
    }
    if (const size_t at = sentence.find(U"がを"); at != sentence.npos) {
        found.push_back({at, 2, U"を", "余分な字"});
    }
    return found;
}

// A client for the server: what it sent, and waiting for more.
class Editor {
public:
    explicit Editor(const std::string &ignored, aster::TextLooker looker)
        : server_(std::move(looker), ignored,
                  [this](const std::string &message) {
                      std::lock_guard lock(mutex_);
                      messages_.push_back(message);
                      there_.notify_all();
                  },
                  std::chrono::milliseconds(20)) {}

    bool send(const std::string &method, const std::string &params, const std::string &id = {}) {
        return server_.receive("{\"jsonrpc\":\"2.0\"" + (id.empty() ? "" : ",\"id\":" + id) +
                               ",\"method\":\"" + method + "\",\"params\":" + params + "}");
    }
    // The next message that has this in it ("": there was none for a while), without those before.
    std::string next(const std::string &what) {
        std::unique_lock lock(mutex_);
        for (;;) {
            while (!messages_.empty()) {
                std::string message = std::move(messages_.front());
                messages_.pop_front();
                if (message.find(what) != message.npos) {
                    return message;
                }
            }
            if (there_.wait_for(lock, std::chrono::seconds(10)) == std::cv_status::timeout) {
                return {};
            }
        }
    }
    int exitCode() const { return server_.exitCode(); }

private:
    std::mutex mutex_;
    std::condition_variable there_;
    std::deque<std::string> messages_;
    aster::LanguageServer server_; // (the last: it ends before what it writes to)
};

// line:character of each, with what is told of it.
std::string placesIn(const std::string &message) {
    const auto parsed = aster::json::parse(message);
    std::string out;
    for (const auto &one : parsed ? (*parsed)["params"]["diagnostics"].items
                                  : std::vector<aster::json::Value>()) {
        const auto &start = one["range"]["start"], &end = one["range"]["end"];
        out += start["line"].text + ":" + start["character"].text + "-" + end["character"].text + " " +
               one["message"].string() + ";";
    }
    return out;
}

} // namespace

void fileTests() {
    const std::u32string markdown = U"---\ntitle: 題\n---\n"
                                    "# 見出し `x` です\n"
                                    "\n"
                                    "Aster は **速い**です。[文書](https://example.com/a)と\n"
                                    "https://example.com/b を見て、`make` を使う。\n"
                                    "続きは snake_case と 3 * 4 です。\n"
                                    "\n"
                                    "- 一つ目の*項目*\n"
                                    "  その続き\n"
                                    "- [ ] 二つ目\n"
                                    "\n"
                                    "```sh\nコードの中\n```\n"
                                    "> 引用の中\n"
                                    "| 名前 | 説明 `a|b` です |\n"
                                    "|---|:--|\n"
                                    "<!-- 隠した\n文 -->\n"
                                    "表の後。<br>次![図](a.png)の行 &nbsp;です[^1]。\n"
                                    "\n"
                                    "    インデントのコード\n"
                                    "\n"
                                    "[名]: https://example.com/c\n"
                                    "English only.\n";
    expect("passages-markdown", passages(markdown, FileKind::Markdown),
           "[見出しこれです][Asterは速いです。文書とこれを見て、これを使う。続きはsnake_caseと3*4です。](p)"
           "[一つ目の項目その続き][二つ目][名前][説明これです][表の後。次の行です。](p)");
    expect("passages-text",
           passages(U"題名\n　これは幅を決めて折り返した文章なので、ここで行が\n変わっても続いています。\n"
                    U"・一つ\n・二つ\r\n\r\n最後 https://example.com です",
                    FileKind::Text),
           "[題名](p)[これは幅を決めて折り返した文章なので、ここで行が変わっても続いています。](p)"
           "[一つ][二つ][最後これです](p)");
    expect("passages-commit", passages(U"直した\n\n# 変更は無視される\n理由を書く\n", FileKind::Commit),
           "[直した](p)[理由を書く](p)");
    expect("passages-kind",
           std::to_string(static_cast<int>(aster::fileKindOf("docs/A.MD"))) +
               std::to_string(static_cast<int>(aster::fileKindOf("/x/.git/COMMIT_EDITMSG"))) +
               std::to_string(static_cast<int>(aster::fileKindOf("C:\\a.b\\memo"))),
           "120");

    const auto dir = std::filesystem::temp_directory_path() / "aster-test-files";
    std::filesystem::remove_all(dir);
    std::filesystem::create_directories(dir);
    const std::string ignoredPath = aster::toU8Path(dir / aster::kIgnoredFindings);
    {
        // What is found is told where it is in the file, each sentence once, and only what is new
        // is looked at again.
        FileCheck check;
        aster::IgnoredFindings ignored;
        ignored.setPath(ignoredPath);
        size_t looked = 0;
        auto look = [&](const std::u32string &file) {
            const auto parts = aster::passagesOf(file, FileKind::Markdown);
            looked = 0;
            for (const auto &sentence : check.unknown(parts)) {
                check.remember(sentence.text, lookAt(sentence.text, sentence.left));
                ++looked;
            }
            std::string out = std::to_string(looked) + "|";
            for (const auto &word : check.findings(parts, ignored)) {
                expect("files-place", aster::toU8(file.substr(word.begin, word.length)),
                       aster::toU8(word.before));
                out += std::to_string(word.begin) + " " + aster::lineOf(word) + ";";
            }
            return out;
        };
        expect("files-found", look(U"**以外と**簡単だ。設定がを変えた。\n\n- 以外と → 意外と\n"),
               "2|2 同音語: 以外 → 意外;13 余分な字: がを → を;");
        expect("files-again", look(U"前の行だ。以外と簡単だ。設定がを変えた。\n"),
               "1|5 同音語: 以外 → 意外;14 余分な字: がを → を;");
        // (A word that is always written so is meant so; a slip never is.)
        expect("files-meant",
               look(U"以外と一。\n以外と二。\n以外と三。\n設定がを。\n名前がを。\n理由がを。\n").substr(2),
               "20 余分な字: がを → を;26 余分な字: がを → を;32 余分な字: がを → を;");
        expect("files-ignore", ignored.add(U"以外") ? "y" : "n", "y");
        expect("files-ignored", look(U"以外と簡単だ。"), "0|");
        aster::IgnoredFindings other;
        other.setPath(ignoredPath);
        other.refresh();
        expect("files-ignored-file", other.has(U"以外") && !other.has(U"意外") ? "y" : "n", "y");
        // (The mark is between them: it cannot be put right in one go.)
        expect("files-apart", look(U"設定が**を**変えた。"), "0|");
        // What the whole is not of one mind about is looked for in its paragraphs only.
        std::string asked;
        const auto parts = aster::passagesOf(U"# 題です\n一つだ。\n二つです。\n\n- 三つです\n", FileKind::Markdown);
        const auto mixed = FileCheck::mixedIn(
            parts,
            [&](const std::u32string &text) {
                asked = aster::toU8(text);
                return std::vector<Homophone>{{text.find(U"です"), 2, U"だ", "文体の混在"}};
            },
            ignored);
        expect("files-mixed", asked + std::to_string(mixed.size()) +
                                  (mixed.empty() ? "" : std::to_string(mixed[0].begin) + aster::lineOf(mixed[0])),
               "一つだ。\n二つです。\n113文体の混在: です → だ");
        expect("files-together",
               std::to_string(FileCheck::together({{5, 2, U"a", U"b", ""}}, {{6, 2, U"c", U"d", ""}, {1, 1, U"e", U"f", ""}})
                                  .size()),
               "2");
    }
    std::filesystem::remove(dir / aster::kIgnoredFindings);
    {
        Editor editor(ignoredPath, {lookAt, {}, {}});
        editor.send("initialize", "{}", "1");
        expect("lsp-initialize", editor.next("\"id\":1").find("codeActionProvider") != std::string::npos ? "y" : "n", "y");
        editor.send("initialized", "{}");
        const std::string uri = "\"uri\":\"file:///a.md\"";
        editor.send("textDocument/didOpen", "{\"textDocument\":{" + uri +
                                                ",\"languageId\":\"markdown\",\"version\":7,\"text\":"
                                                "\"# 題\\n\\n😀以外と簡単だ。\\n設定がを変えた。\\n\"}}");
        const std::string found = editor.next("publishDiagnostics");
        // (The protocol counts in UTF-16.)
        expect("lsp-found", placesIn(found), "2:2-4 「以外」は「意外」かもしれません;3:2-4 余分な字: 「がを」→「を」;");
        expect("lsp-version", found.find("\"version\":7") != std::string::npos ? "y" : "n", "y");
        editor.send("textDocument/codeAction",
                    "{\"textDocument\":{" + uri + "},\"range\":{\"start\":{\"line\":2,\"character\":3},"
                                                  "\"end\":{\"line\":2,\"character\":3}}}",
                    "\"a\"");
        const auto actions = aster::json::parse(editor.next("\"id\":\"a\""));
        const auto &list = (*actions)["result"];
        expect("lsp-actions",
               std::to_string(list.items.size()) + list.at(0)["title"].string() +
                   list.at(0)["edit"]["changes"]["file:///a.md"].at(0)["newText"].string() +
                   list.at(1)["command"]["command"].string(),
               "2「以外」を「意外」に直す意外aster.ignore");
        // A change before it: it moves along at once.
        editor.send("textDocument/didChange",
                    "{\"textDocument\":{" + uri + ",\"version\":8},\"contentChanges\":[{\"text\":"
                                                  "\"一行目。\\n# 題\\n\\n😀以外と簡単だ。\\n\"}]}");
        expect("lsp-moved", placesIn(editor.next("\"version\":8")), "3:2-4 「以外」は「意外」かもしれません;");
        editor.send("workspace/executeCommand", "{\"command\":\"aster.ignore\",\"arguments\":[\"以外\"]}", "2");
        editor.next("\"id\":2");
        editor.send("textDocument/didChange",
                    "{\"textDocument\":{" + uri + ",\"version\":9},\"contentChanges\":[{\"text\":\"以外と簡単だ。\"}]}");
        expect("lsp-ignored", placesIn(editor.next("\"version\":9")), "");
        editor.send("textDocument/didClose", "{\"textDocument\":{" + uri + "}}");
        expect("lsp-closed", placesIn(editor.next("\"diagnostics\":[]")), "");
        editor.send("no/such", "{}", "3");
        expect("lsp-unknown", editor.next("\"id\":3").find("-32601") != std::string::npos ? "y" : "n", "y");
        expect("lsp-junk", editor.send("x\"", "") ? "y" : "n", "y");
        expect("lsp-exit-code", std::to_string(editor.exitCode()), "1");
        editor.send("shutdown", "null", "4");
        expect("lsp-exit", std::string(editor.send("exit", "null") ? "y" : "n") + std::to_string(editor.exitCode()), "n0");
    }
    {
        // Without the data it says so. And through streams, in pieces.
        std::string in, out;
        for (const std::string message :
             {"{\"id\":1,\"method\":\"initialize\",\"params\":{}}", "{\"method\":\"initialized\",\"params\":{}}",
              "{\"id\":2,\"method\":\"shutdown\"}", "{\"method\":\"exit\"}"}) {
            in += "Content-Type: x\r\ncontent-length: " + std::to_string(message.size()) + "\r\n\r\n" + message;
        }
        const int code = aster::serveEditor(
            {{}, {}, "モデルがありません"}, "",
            [&, at = size_t{0}](char *bytes, size_t) mutable {
                const size_t count = std::min<size_t>(7, in.size() - at);
                std::copy_n(in.begin() + static_cast<std::ptrdiff_t>(at), count, bytes);
                at += count;
                return count;
            },
            [&](std::string_view bytes) { out += bytes; });
        expect("lsp-stream", std::to_string(code) + (out.find("モデルがありません") != out.npos ? "y" : "n") +
                                 (out.starts_with("Content-Length: ") ? "y" : "n"), "0yy");
    }
    std::filesystem::remove_all(dir);
}
