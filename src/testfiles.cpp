// Files: what is a text in them, looking them over, and the server for editors.

#include "tests.h"
#include "contacts.h"
#include "importwords.h"
#include "keypresets.h"
#include "documents.h"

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

namespace {

// An archive with these files, as they are.
std::string packed(const std::vector<std::pair<std::string, std::string>> &files, unsigned flags = 0) {
    auto number = [](size_t value, size_t size) {
        std::string out;
        for (size_t i = 0; i < size; ++i) out += static_cast<char>((value >> (8 * i)) & 0xFF);
        return out;
    };
    std::string out, list;
    for (const auto &[name, content] : files) {
        const std::string sizes = number(0, 4) + number(content.size(), 4) + number(content.size(), 4) + number(name.size(), 2);
        list += "PK\x01\x02" + number(20, 2) + number(20, 2) + number(flags, 2) + number(0, 2) + number(0, 4) + sizes +
                number(0, 2) + number(0, 2) + number(0, 2) + number(0, 2) + number(0, 4) + number(out.size(), 4) + name;
        out += "PK\x03\x04" + number(20, 2) + number(flags, 2) + number(0, 2) + number(0, 4) + sizes + number(0, 2) + name + content;
    }
    const size_t at = out.size();
    return out + list + "PK\x05\x06" + number(0, 4) + number(files.size(), 2) + number(files.size(), 2) +
           number(list.size(), 4) + number(at, 4) + number(0, 2);
}

} // namespace

// The text of Word files and the like.
void documentTests() {
    using aster::Markup;
    auto oneLine = [](std::string text) {
        std::replace(text.begin(), text.end(), '\n', '/');
        return text;
    };
    expect("document-word",
           oneLine(aster::textOfMarkup(
               "<?xml version=\"1.0\"?><w:body><w:p w:x=\"a>b\"><w:r><w:t>一つ</w:t></w:r><w:r><w:tab/><w:t xml:space=\"preserve\">"
               "&amp; 二つ</w:t></w:r></w:p>\n<w:p/><w:p><w:del><w:r><w:delText>消した</w:delText><w:t>x</w:t></w:r></w:del>"
               "<w:ruby><w:rt><w:r><w:t>いさはや</w:t></w:r></w:rt><w:rubyBase><w:r><w:t>諫早</w:t></w:r></w:rubyBase></w:ruby>"
               "<w:r><w:t>市</w:t><w:br/><w:t>三つ&#x3042;&#12356;</w:t></w:r></w:p><w:instrText>PAGE</w:instrText></w:body>", Markup::Word)),
           "一つ & 二つ//諫早市/三つあい/");
    expect("document-open",
           oneLine(aster::textOfMarkup(
               "<office:body><text:h>題</text:h><text:p>一つ<text:s/><text:span>目</text:span><office:annotation><text:p>注"
               "</text:p></office:annotation>の<text:line-break/>行</text:p><text:tracked-changes><text:p>前</text:p>"
               "</text:tracked-changes><text:p><text:ruby><text:ruby-base>漢</text:ruby-base><text:ruby-text>かん</text:ruby-text>"
               "</text:ruby>字</text:p></office:body>", Markup::OpenDocument)),
           "題/一つ目の/行/漢字/");
    expect("document-html",
           oneLine(aster::textOfMarkup(
               "<!DOCTYPE html><html><head><title>題</title><body><!-- <p>x</p> --><h1>見出し</h1><p>長い文が\n  続く。Word と\n"
               "Excel。<ruby>漢<rt>かん<rb>字<rp>(</rp><rt>じ</ruby>だ</p><script>if (a < b) x = '<p>';</script><style>p>q{}</style>"
               "<nav><a>戻る</a></nav><ul><li>一&nbsp;&hellip;<li>二 &unknown; &", Markup::Html)),
           "見出し//長い文が続く。Word と Excel。漢字だ//一 …/二 &unknown; &/");
    for (const Markup kind : {Markup::Word, Markup::OpenDocument, Markup::Html}) { // (nothing is read behind it)
        const std::string cut = "<w:t><text:p>a<![CDATA[b]]><!-- c --><rt>d</rt>&#x3042;<p x=\"<\">";
        for (size_t i = 0; i <= cut.size(); ++i) aster::textOfMarkup(cut.substr(0, i), kind);
    }

    const auto all = [](std::string_view) { return true; };
    const std::string archive = packed({{"a", "one"}, {"b/c", ""}, {"d", std::string(300, 'x')}});
    auto names = [&](const std::string &bytes) {
        const auto found = aster::unpack(bytes, all);
        std::string out = found ? "" : "none";
        for (const auto &part : found.value_or(std::vector<aster::Packed>())) {
            out += part.name + ":" + std::to_string(part.content.size()) + ",";
        }
        return out;
    };
    expect("archive", names(archive) + names(archive + std::string("")), "a:3,b/c:0,d:300,a:3,b/c:0,d:300,");
    expect("archive-not", names("") + names("PK") + names(std::string(100, 'x')) + names(packed({{"a", "secret"}}, 1)), "nonenonenonenone");
    for (size_t i = 0; i < archive.size(); ++i) { // (broken ones)
        names(archive.substr(0, i));
        std::string wrong = archive;
        wrong[i] = static_cast<char>(wrong[i] ^ 0xFF);
        names(wrong);
    }
    // One that is packed, by another program.
    const std::string_view hex =
        "504b03041400000008000000905d38c5fd99860000003302000011000000776f72642f646f63756d656e742e786d6cb3b1afc8cd"
        "51284b2d2acecccfb35532d43350b2b7b329b74ac94f2ecd4dcd2b51a8c8cdc92bb62ab7552a57028927e5a75482e80210510422"
        "4aec9eaf5963f86cddd61713f63e6e5cf76c5afbf3d50b1e372e7fdc38f37143938d3e4805882c02930558341b51a2d99812cd26"
        "946836a544b319259acd29d16c4182667d5884eb2352841d00504b010214031400000008000000905d38c5fd9986000000330200"
        "00110000000000000000000000800100000000776f72642f646f63756d656e742e786d6c504b050600000000010001003f000000"
        "b50000000000";
    std::string word;
    for (size_t i = 0; i + 1 < hex.size(); i += 2) {
        word += static_cast<char>(std::strtol(std::string(hex.substr(i, 2)).c_str(), nullptr, 16));
    }
#ifdef __SANITIZE_THREAD__ // (it fails at the longjmp by which puff tells that the end is missing)
    constexpr bool kBroken = false;
#else
    constexpr bool kBroken = true;
#endif
    for (size_t i = 0; kBroken && i < word.size(); ++i) {
        std::string wrong = word;
        wrong[i] = static_cast<char>(wrong[i] ^ 0x55);
        names(wrong);
        names(word.substr(0, i));
    }
    const auto dir = std::filesystem::temp_directory_path() / "aster-test-documents";
    std::filesystem::remove_all(dir);
    std::filesystem::create_directories(dir / ".hidden");
    auto text = [&](const char *name, const std::string &bytes) {
        std::ofstream(dir / name, std::ios::binary) << bytes;
        return oneLine(aster::documentText(dir / name).value_or("none"));
    };
    expect("document-docx", text("a.DOCX", word).substr(0, 57), "第1段落の文章です。/第2段落の文章です。");
    expect("document-docx-none", text("b.docx", "no archive") + text("c.docx", packed({{"word/other.xml", "x"}})), "nonenone");
    expect("document-odt", text("a.odt", packed({{"mimetype", "x"}, {"content.xml", "<text:p>文</text:p>"}, {"meta.xml", "<text:p>x</text:p>"}})), "文/");
    expect("document-epub", text("a.epub", packed({{"OEBPS/1.xhtml", "<p>一</p>"}, {"toc.ncx", "<p>x</p>"}, {"OEBPS/2.HTML", "<p>二</p>"}})), "一/二/");
    expect("document-plain", text("a.txt", "\xEF\xBB\xBF<p>文</p>") + text("a.html", "<p>文</p>") + text("b.html", "\x93\xFA\x96\x7B") +
                                 text("a.pdf", "%PDF-0.0 no"), "<p>文</p>文/nonenone");
    expect("document-line-spaces",
           aster::withoutLineSpaces("今日は、 いい天気です。 明日も 晴れ Aster を 使う 「あ」 x y "),
           "今日は、いい天気です。 明日も晴れ Aster を使う 「あ」 x y ");
    expect("document-missing", aster::documentText(dir / "none.docx") || aster::documentText(dir) ? "?" : "none", "none");
    expect("document-packed", std::string(aster::isPackedDocument("/x/a.DocX") ? "y" : "n") + (aster::isPackedDocument("a.md") ? "y" : "n"), "yn");

    // Those of a folder, and which were seen.
    std::ofstream(dir / ".hidden" / "x.txt") << "x";
    std::ofstream(dir / "~$a.docx") << "x";
    std::ofstream(dir / "a.cpp") << "x";
    std::filesystem::last_write_time(dir / "a.html", std::filesystem::file_time_type::clock::now() + std::chrono::hours(1));
    const auto found = aster::documentsIn(dir);
    expect("documents", std::to_string(found.size()) + aster::toU8Path(aster::pathFromUtf8(found.at(0).path).filename()), "9a.html");
    const std::string list = aster::toU8Path(dir / "new" / "seen.tsv");
    aster::SeenDocuments seen;
    seen.load(list);
    seen.folder = "/文書";
    seen.add(found[0]);
    seen.add({"with\ttab", 1, 2});
    expect("documents-save", seen.save() ? "y" : "n", "y");
    aster::SeenDocuments again;
    again.load(list);
    auto changed = found[0];
    changed.time += 1;
    expect("documents-seen", std::string(again.has(found[0]) ? "y" : "n") + (again.has(found[1]) ? "y" : "n") + (again.has(changed) ? "y" : "n") + again.folder,
           "ynn/文書");
    expect("documents-none", std::to_string(aster::documentsIn(dir / "no such").size()), "0");
    std::filesystem::remove_all(dir);
}

// The names of an address book.
void contactTests() {
    auto read = [](const std::string &cards, bool old = false) {
        const auto found = aster::readContacts(cards, [&](const std::string &bytes) {
            return old ? std::optional((bytes.starts_with("\x93\xFA") ? "日" : "ﾆﾁ") + bytes.substr(2)) : std::nullopt;
        });
        if (!found) return std::string("none");
        std::string out;
        for (const auto &word : found->words) out += word.reading + " " + word.text + " " + word.pos + ",";
        return out + std::to_string(found->people) + "/" + std::to_string(found->unread);
    };
    // As Google Contacts and iPhones have them, with a line that is folded.
    expect("contacts",
           read("BEGIN:VCARD\r\nVERSION:3.0\r\nFN:齋藤 翔太\r\nN:齋藤;翔太;;;\r\nX-PHONETIC-FIRST-NAME:しょうた\r\n"
                "X-PHONETIC-LAST-NAME:サイ\r\n トウ\r\nitem1.ORG:株式会社 試作\\; 所;営業部\r\nX-PHONETIC-ORG:シサクショ\r\n"
                "TEL:090-0000-0000\r\nEMAIL;TYPE=INTERNET:a@example.com\r\nEND:VCARD\r\n"
                "BEGIN:VCARD\nN:齋藤;花;;;\nX-PHONETIC-LAST-NAME:さいとう\nEND:VCARD\n"
                "BEGIN:VCARD\nN:川舩;みさき;;;\nEND:VCARD\nBEGIN:VCARD\nN:Smith;John;;;\nEND:VCARD\n"),
           "さいとう 齋藤 姓,しょうた 翔太 名,しさくしょ 株式会社 試作; 所 組織,4/1");
    // Of other programs: how it is sorted, in one (vCard 3) or in the parameter (vCard 4).
    expect("contacts-sorted",
           read("BEGIN:VCARD\nN:川舩;渚;;;\nSORT-STRING:かわふね　なぎさ\nEND:VCARD\n"
                "BEGIN:VCARD\nVERSION:4.0\nN;SORT-AS=\"わたなべ,けん: a\":渡邉;賢;;;\nORG;SORT-AS=\"ためし\":試し;x\nEND:VCARD\n"),
           "かわふね 川舩 姓,なぎさ 渚 名,わたなべ 渡邉 姓,ためし 試し 組織,2/0");
    // Of old phones: in hexadecimal digits, and in Shift_JIS.
    expect("contacts-quoted",
           read("BEGIN:VCARD\nVERSION:2.1\nN;CHARSET=UTF-8;ENCODING=QUOTED-PRINTABLE:=E5=B7=9D=\n=E8=88=A9;;;;\n"
                "SOUND;X-IRMC-N;CHARSET=UTF-8;ENCODING=QUOTED-PRINTABLE:=EF=BD=B6=EF=BE=9C;;;;\nEND:VCARD\n"),
           "かわ 川舩 姓,1/0");
    expect("contacts-shift-jis",
           read("BEGIN:VCARD\nN;CHARSET=SHIFT_JIS;ENCODING=QUOTED-PRINTABLE:=93=FA;;;;\n"
                "SOUND;X-IRMC-N;CHARSET=SHIFT_JIS;ENCODING=QUOTED-PRINTABLE:=C6=C1;;;;\nEND:VCARD\n", true),
           "にち 日 姓,1/0");
    expect("contacts-not", read("reading\tword") + read("") + read("BEGIN:VCARD\n") + read("\x93\xFA"), "nonenone0/0none");
    // (What is no reading is none; and a name in kana needs no word.)
    expect("contacts-unread",
           read("BEGIN:VCARD\nN:山田;さくら;;;\nX-PHONETIC-LAST-NAME:Yamada\nX-PHONETIC-FIRST-NAME:さくら\nEND:VCARD\n"), "1/1");
    const auto one = aster::dictionaryText({{"かわふね", "川舩", "姓", "連絡先"}}, "連絡先");
    aster::UserDictionary dictionary;
    expect("contacts-dictionary", one + (dictionary.assign(one) && dictionary.contains("かわふね", "川舩") ? "y" : "n"),
           "# 連絡先\nかわふね\t川舩\t姓\t連絡先\ny");
}

// The keys of other input methods.
void presetTests() {
    using aster::KeyAction;
    using aster::KeyState;
    using A = KeyAction;
    expect("presets", std::to_string(aster::keyPresets().size()) + aster::keyPresets()[1].name + aster::keyPresets()[2].name, "3MS-IME 風ATOK 風");
    auto settings = [](const aster::KeyPreset &preset) {
        std::map<std::string, std::string> out;
        for (const auto &[key, value] : aster::settingsOf(preset)) out[key] = value;
        return out;
    };
    const std::vector<std::vector<std::tuple<const char *, KeyState, A>>> wanted = {
        {{"Left", KeyState::Conversion, A::PrevSegment}, {"Shift+Left", KeyState::Conversion, A::Shrink}, {"Left", KeyState::Input, A::Left}},
        {{"Control+u", KeyState::Input, A::Hiragana}, {"Control+t", KeyState::Conversion, A::HalfAlpha}, {"Muhenkan", KeyState::Input, A::Katakana},
         {"Control+k", KeyState::Conversion, A::Shrink}, {"Control+k", KeyState::Input, A::Left}, {"Control+s", KeyState::Conversion, A::PrevSegment},
         {"Control+x", KeyState::Conversion, A::NextCandidate}, {"Control+x", KeyState::Input, A::End}, {"Control+e", KeyState::Conversion, A::PrevCandidate},
         {"Control+z", KeyState::Conversion, A::Cancel}, {"Left", KeyState::Conversion, A::PrevSegment}, {"Shift+Right", KeyState::Conversion, A::Expand},
         {"Control+Return", KeyState::Input, A::Commit}, {"Shift+Down", KeyState::Conversion, A::NextPage}, {"space", KeyState::Input, A::Convert}},
        {{"Left", KeyState::Conversion, A::Shrink}, {"Right", KeyState::Conversion, A::Expand}, {"Left", KeyState::Input, A::Left},
         {"Shift+Left", KeyState::Conversion, A::PrevSegment}, {"Shift+Right", KeyState::Conversion, A::NextSegment},
         {"Shift+space", KeyState::Input, A::Convert}, {"Shift+space", KeyState::Conversion, A::NextCandidate},
         {"Control+at", KeyState::Input, A::HalfAlpha}, {"Control+bracketleft", KeyState::Input, A::Cancel}, {"Up", KeyState::Conversion, A::PrevCandidate},
         {"Control+l", KeyState::Conversion, A::Expand}, {"Shift+Henkan_Mode", KeyState::Idle, A::Reconvert}}};
    for (size_t i = 0; i < aster::keyPresets().size(); ++i) {
        const auto &preset = aster::keyPresets()[i];
        const auto made = settings(preset);
        expect("preset-settings", std::to_string(made.size() == settings(aster::keyPresets()[0]).size()), "1");
        aster::Keymap keymap;
        for (const auto &info : aster::keyActions()) {
            const auto it = made.find(std::string("Key") + info.name);
            std::vector<std::string> unknown;
            if (it != made.end() && !it->second.empty()) keymap.set(info.action, aster::parseKeyBindings(it->second, &unknown));
            expect("preset-known", unknown.empty() ? "" : unknown[0], "");
        }
        for (const auto &[name, state, action] : wanted[i]) {
            const auto binding = *aster::parseKeyBinding(name);
            aster::Key key = binding.sym == aster::Key::Sym::Char ? aster::Key::character(static_cast<char32_t>(binding.ch))
                                                                 : aster::Key::special(binding.sym);
            key.shift = binding.shift, key.ctrl = binding.ctrl, key.alt = binding.alt;
            const auto found = keymap.lookup(key, state);
            expect("preset-key " + std::string(preset.name) + " " + name, found ? std::to_string(static_cast<int>(*found)) : "none",
                   std::to_string(static_cast<int>(action)));
        }
        // What is there already is no change, however it is written.
        expect("preset-same", std::to_string(aster::keyChanges([&](const std::string &key) { return made.count(key) ? made.at(key) : ""; }, preset).size()), "0");
    }
    const auto changes = aster::keyChanges([](const std::string &key) { return std::string(key == "KeyCancel" ? "Esc  Ctrl+[" : key == "KeyDelete" ? "none" : ""); },
                                           aster::keyPresets()[2]);
    std::string told;
    for (const auto &change : changes) {
        if (change.setting == "KeyCancel" || change.setting == "KeyDelete" || change.setting == "KeyShrink") {
            told += change.action + ": " + change.before + " → " + change.after + ";";
        }
    }
    expect("preset-changes", told, "右の文字を削除: （なし） → Delete  Ctrl+G;変換範囲を縮める: Shift+← → ←  Ctrl+K  Ctrl+Shift+←;");
}

// The words of other input methods.
void importTests() {
    auto shown = [](const std::optional<std::vector<aster::UserWord>> &words) {
        if (!words) return std::string("none");
        std::string out;
        for (const auto &word : *words) out += word.reading + " " + word.text + " " + word.pos + (word.comment.empty() ? "" : " " + word.comment) + ",";
        return out;
    };
    // As the library of Google writes it, by the definition that Mozc has.
    const std::string_view hex =
        "080112f50108d295fcd8ceb1aaaa2b1a14e383a6e383bce382b6e383bce8be9ee69bb8203122190a09e38182e38199e3819f120541737465"
        "722203494d452804221a0a0ce382abe383afe38395e3838d1206e5b79de888a92200280622140a06e3818be3818f1206e68f8fe3818f2200"
        "281a221e0a09e38281e38182e381a9120d61406578616d706c652e636f6d2200280222140a06e3818de3828b1206e58887e3828b2200282c"
        "22200a0fe38186e381a4e3818fe38197e381841209e9ba97e38197e381842200282822130a09e381b2e38293e381971206e59381e8a99e22"
        "190a06e38188e382931209e88bb1e58d98e8aa9e280162026a6112111a0132220c0a03e381ab1203e5bc90280c";
    std::string bytes;
    for (size_t i = 0; i + 1 < hex.size(); i += 2) {
        bytes += static_cast<char>(std::strtol(std::string(hex.substr(i, 2)).c_str(), nullptr, 16));
    }
    expect("mozc-words", shown(aster::mozcWords(bytes)),
           "あすた Aster 固有名詞 IME,かわふね 川舩 姓,かく 描く 動詞カ行五段,めあど a@example.com 短縮よみ,うつくしい 麗しい 形容詞,"
           "ひんし 品詞 名詞,えん 英単語 名詞,に 弐 数,");
    for (size_t i = 0; i < bytes.size(); ++i) { // (broken ones)
        std::string wrong = bytes;
        wrong[i] = static_cast<char>(wrong[i] ^ 0xFF);
        aster::mozcWords(wrong);
        aster::mozcWords(bytes.substr(0, i));
    }
    expect("mozc-not", shown(aster::mozcWords("")) + shown(aster::mozcWords("text")) + shown(aster::mozcWords(bytes.substr(0, 100))), "nonenonenone");
    std::string names;
    for (const char *name : {"名詞", "さ行五段", "サ行五段*", "一段動詞", "サ変動詞$", "固有人姓*", "あわ行五段", "さ変名詞", "形容詞", "短縮よみ", "知らない品詞", "ワ行五段音便", "", "動詞ラ変"}) {
        names += aster::mozcPosOf(name) + ",";
    }
    expect("mozc-pos", names, "名詞,動詞サ行五段,動詞サ行五段,動詞一段,動詞サ変,姓,動詞ワ行五段,名詞サ変,形容詞,短縮よみ,知らない品詞,動詞ワ行五段,,動詞ラ変,");

    const auto dir = std::filesystem::temp_directory_path() / "aster-test-import";
    std::filesystem::remove_all(dir);
    std::filesystem::create_directories(dir);
    auto read = [&](const char *name, const std::string &content) {
        std::ofstream(dir / name, std::ios::binary) << content;
        return shown(aster::wordsFrom(dir / name, [](const std::string &old) {
            return old == "\x82\xA9\t\x89\xC4\n" ? std::optional<std::string>("か\t夏\n") : std::nullopt;
        }));
    };
    expect("import-db", read("user_dictionary.db", bytes).substr(0, 25), "あすた Aster 固有名");
    expect("import-text", read("a.txt", "!Microsoft IME\nえがく\t描く\tか行五段\tコメント\nx"), "えがく 描く 動詞カ行五段 コメント,");
    expect("import-shift-jis", read("b.txt", "\x82\xA9\t\x89\xC4\n") + read("c.txt", "\x82\xA9 no"), "か 夏 ,none");
    expect("import-none", read("d.txt", "") + read("d.db", "x") + shown(aster::wordsFrom(dir / "none")), "nonenonenone");
    std::filesystem::remove_all(dir);
}
