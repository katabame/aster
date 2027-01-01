#include "lsp.h"

#include "json.h"
#include "update.h"
#include "utf8.h"

#include <algorithm>
#include <cstdlib>
#include <utility>

namespace aster {

namespace {

constexpr const char *kIgnore = "aster.ignore"; // a command: nothing more is told of a word

size_t unitsOf(char32_t c) { return c > 0xFFFF ? 2 : 1; } // (of UTF-16, which the protocol counts)

size_t numberOf(const json::Value &value) {
    return value.type == json::Value::Type::Number ? std::strtoul(value.text.c_str(), nullptr, 10) : 0;
}

std::string idOf(const json::Value &id) {
    return id.type == json::Value::Type::String   ? json::quote(id.text)
           : id.type == json::Value::Type::Number ? id.text
                                                  : "null";
}

std::string answerTo(const json::Value &id, const std::string &result) {
    return "{\"jsonrpc\":\"2.0\",\"id\":" + idOf(id) + ",\"result\":" + result + "}";
}

// What is likely a slip looks like a mistake; the rest is for the writer to judge.
int severityOf(const std::string &reason) {
    constexpr int kWarning = 2, kInformation = 3;
    constexpr std::string_view kSure[] = {"脱字", "余分な字", "打ち残し", "打ち間違い", "かなの誤り",
                                          "漢字の誤り", "助詞の重なり", "語の繰り返し"};
    return std::find(std::begin(kSure), std::end(kSure), reason) != std::end(kSure) ? kWarning
                                                                                    : kInformation;
}

} // namespace

LanguageServer::LanguageServer(TextLooker looker, const std::string &ignoredPath, Send send,
                               std::chrono::milliseconds pause)
    : looker_(std::move(looker)), send_(std::move(send)), pause_(pause) {
    ignored_.setPath(ignoredPath);
    thread_ = std::thread([this] { run(); });
}

LanguageServer::~LanguageServer() {
    {
        std::lock_guard lock(mutex_);
        stop_ = true;
    }
    wake_.notify_all();
    thread_.join();
}

bool LanguageServer::receive(std::string_view message) {
    const auto parsed = json::parse(message);
    if (!parsed) {
        return true;
    }
    const json::Value &all = *parsed, &id = all["id"], &params = all["params"];
    const std::string method = all["method"].string(), uri = params["textDocument"]["uri"].string();
    std::lock_guard lock(mutex_);
    if (method == "exit") {
        return false;
    }
    if (method == "initialize") {
        send_(answerTo(id, "{\"capabilities\":{\"textDocumentSync\":{\"openClose\":true,\"change\":1,"
                           "\"save\":true},\"codeActionProvider\":{\"codeActionKinds\":[\"quickfix\"]},"
                           "\"executeCommandProvider\":{\"commands\":[" +
                               json::quote(kIgnore) + "]}},\"serverInfo\":{\"name\":\"aster\",\"version\":" +
                               json::quote(update::currentVersion()) + "}}"));
    } else if (method == "initialized") {
        if (!looker_.look) {
            tell(looker_.error);
        }
    } else if (method == "shutdown") {
        ending_ = true;
        send_(answerTo(id, "null"));
    } else if (method == "textDocument/didOpen") {
        Document &document = documents_[uri];
        const std::string language = params["textDocument"]["languageId"].string();
        document.kind = language.find("markdown") != language.npos ? FileKind::Markdown
                        : language.find("commit") != language.npos ? FileKind::Commit
                                                                   : fileKindOf(uri);
        document.version = params["textDocument"]["version"].text;
        document.whole = true;
        setText(document, toU32(params["textDocument"]["text"].string()));
        latest_ = uri;
        next_ = std::chrono::steady_clock::now();
        wake_.notify_all();
    } else if (method == "textDocument/didChange") {
        const auto found = documents_.find(uri);
        const json::Value &changes = params["contentChanges"];
        if (found != documents_.end() && !changes.items.empty()) {
            found->second.version = params["textDocument"]["version"].text;
            setText(found->second, toU32(changes.items.back()["text"].string()));
            publish(uri, found->second); // (what is known moves with the text)
            latest_ = uri;
            next_ = std::chrono::steady_clock::now() + pause_;
            wake_.notify_all();
        }
    } else if (method == "textDocument/didSave") {
        if (const auto found = documents_.find(uri); found != documents_.end()) {
            found->second.whole = true;
            wake_.notify_all();
        }
    } else if (method == "textDocument/didClose") {
        documents_.erase(uri);
        send_("{\"jsonrpc\":\"2.0\",\"method\":\"textDocument/publishDiagnostics\",\"params\":{\"uri\":" +
              json::quote(uri) + ",\"diagnostics\":[]}}");
    } else if (method == "textDocument/codeAction") {
        send_(answerTo(id, actionsFor(uri, params["range"])));
    } else if (method == "workspace/executeCommand") {
        if (params["command"].string() == kIgnore) {
            if (!ignored_.add(toU32(params["arguments"].at(0).string()))) {
                tell("指摘しない語を保存できません: " + ignored_.path());
            }
            for (const auto &[other, document] : documents_) {
                publish(other, document);
            }
        }
        send_(answerTo(id, "null"));
    } else if (id) {
        send_("{\"jsonrpc\":\"2.0\",\"id\":" + idOf(id) +
              ",\"error\":{\"code\":-32601,\"message\":\"there is no such method\"}}");
    }
    return true;
}

void LanguageServer::tell(const std::string &message) {
    send_("{\"jsonrpc\":\"2.0\",\"method\":\"window/showMessage\",\"params\":{\"type\":2,\"message\":" +
          json::quote("Aster: " + message) + "}}");
}

void LanguageServer::setText(Document &document, std::u32string text) {
    const std::u32string &old = document.text;
    document.changed = static_cast<size_t>(
        std::mismatch(text.begin(), text.end(), old.begin(), old.end()).first - text.begin());
    document.text = std::move(text);
    document.lines = {0};
    for (size_t i = 0; i < document.text.size(); ++i) {
        if (document.text[i] == U'\n') {
            document.lines.push_back(i + 1);
        }
    }
    document.passages = passagesOf(document.text, document.kind);
    // (Where the words are that were found in all of it may not be known any more.)
    std::erase_if(document.mixed, [&](const FileFinding &one) {
        return one.begin + one.length > document.changed;
    });
    ++document.revision;
}

std::vector<FileFinding> LanguageServer::findingsOf(const Document &document) const {
    std::vector<FileFinding> mixed = document.mixed;
    std::erase_if(mixed, [&](const FileFinding &word) { return ignored_.has(word.before); });
    return FileCheck::together(check_.findings(document.passages, ignored_), mixed);
}

std::string LanguageServer::rangeOf(const Document &document, size_t begin, size_t end) const {
    auto position = [&](size_t at) {
        const auto after = std::upper_bound(document.lines.begin(), document.lines.end(), at);
        size_t units = 0;
        for (size_t i = *(after - 1); i < at; ++i) {
            units += unitsOf(document.text[i]);
        }
        return "{\"line\":" + std::to_string(after - document.lines.begin() - 1) +
               ",\"character\":" + std::to_string(units) + "}";
    };
    return "{\"start\":" + position(begin) + ",\"end\":" + position(end) + "}";
}

size_t LanguageServer::placeOf(const Document &document, const json::Value &position) const {
    const size_t line = numberOf(position["line"]);
    if (line >= document.lines.size()) {
        return document.text.size();
    }
    size_t at = document.lines[line];
    for (size_t left = numberOf(position["character"]);
         left > 0 && at < document.text.size() && document.text[at] != U'\n'; ++at) {
        left -= std::min(left, unitsOf(document.text[at]));
    }
    return at;
}

void LanguageServer::publish(const std::string &uri, const Document &document) {
    std::string found;
    for (const auto &word : findingsOf(document)) {
        found += std::string(found.empty() ? "" : ",") + "{\"range\":" +
                 rangeOf(document, word.begin, word.begin + word.length) +
                 ",\"severity\":" + std::to_string(severityOf(word.reason)) +
                 ",\"source\":\"aster\",\"message\":" + json::quote(messageOf(word)) + "}";
    }
    send_("{\"jsonrpc\":\"2.0\",\"method\":\"textDocument/publishDiagnostics\",\"params\":{\"uri\":" +
          json::quote(uri) + (document.version.empty() ? "" : ",\"version\":" + document.version) +
          ",\"diagnostics\":[" + found + "]}}");
}

// What may be done where the caret is: each word as it should be, or never told of again.
std::string LanguageServer::actionsFor(const std::string &uri, const json::Value &range) {
    const auto found = documents_.find(uri);
    if (found == documents_.end()) {
        return "[]";
    }
    const Document &document = found->second;
    const size_t begin = placeOf(document, range["start"]), end = placeOf(document, range["end"]);
    std::string out;
    auto add = [&](const std::string &title, const std::string &what) {
        out += std::string(out.empty() ? "" : ",") + "{\"title\":" + json::quote(title) +
               ",\"kind\":\"quickfix\"," + what + "}";
    };
    std::vector<FileFinding> here = findingsOf(document);
    std::erase_if(here, [&](const FileFinding &word) {
        return word.begin > end || word.begin + word.length < begin;
    });
    for (const auto &word : here) {
        const std::string place = rangeOf(document, word.begin, word.begin + word.length);
        add("「" + toU8(word.before) + "」を「" + toU8(word.instead) + "」に直す",
            "\"isPreferred\":true,\"edit\":{\"changes\":{" + json::quote(uri) + ":[{\"range\":" + place +
                ",\"newText\":" + json::quote(toU8(word.instead)) + "}]}}");
    }
    for (const auto &word : here) {
        const std::string title = "「" + toU8(word.before) + "」を今後指摘しない";
        add(title, "\"command\":{\"title\":" + json::quote(title) + ",\"command\":" + json::quote(kIgnore) +
                       ",\"arguments\":[" + json::quote(toU8(word.before)) + "]}");
    }
    return "[" + out + "]";
}

// Looks at what is new, the nearest to where something was changed first.
void LanguageServer::run() {
    std::unique_lock lock(mutex_);
    while (!stop_) {
        // What there is to do: first in the file that was changed last.
        std::string uri;
        std::vector<FileCheck::Sentence> sentences;
        auto find = [&](const std::string &name) {
            const auto found = documents_.find(name);
            if (!uri.empty() || found == documents_.end()) {
                return;
            }
            sentences = check_.unknown(found->second.passages);
            uri = sentences.empty() && !found->second.whole ? std::string() : name;
        };
        if (looker_.look) {
            find(latest_);
            for (const auto &[name, document] : documents_) {
                find(name);
            }
        }
        if (uri.empty()) {
            wake_.wait(lock);
            continue;
        }
        if (const auto now = std::chrono::steady_clock::now(); now < next_) {
            wake_.wait_for(lock, next_ - now);
            continue;
        }
        const int revision = documents_[uri].revision;
        const size_t changed = documents_[uri].changed;
        auto isSame = [&] {
            const auto found = documents_.find(uri);
            return !stop_ && found != documents_.end() && found->second.revision == revision;
        };
        std::stable_sort(sentences.begin(), sentences.end(), [&](const auto &a, const auto &b) {
            auto distance = [&](const auto &one) {
                const size_t end = one.at + one.text.size();
                return changed < one.at ? one.at - changed : changed > end ? changed - end : 0;
            };
            return distance(a) < distance(b);
        });
        ignored_.refresh(); // (another editor may have added some)
        auto told = std::chrono::steady_clock::now();
        for (const auto &sentence : sentences) {
            lock.unlock();
            auto found = looker_.look(sentence.text, sentence.left);
            lock.lock();
            const bool any = !found.empty();
            check_.remember(sentence.text, std::move(found));
            if (!isSame()) {
                break;
            }
            constexpr std::chrono::milliseconds kOften(300);
            if (const auto now = std::chrono::steady_clock::now(); any && now - told > kOften) {
                publish(uri, documents_[uri]);
                told = now;
            }
        }
        if (!isSame()) {
            continue;
        }
        if (std::exchange(documents_[uri].whole, false) && looker_.mixed) {
            const std::vector<Passage> passages = documents_[uri].passages;
            const IgnoredFindings ignored = ignored_;
            lock.unlock();
            auto mixed = FileCheck::mixedIn(passages, looker_.mixed, ignored);
            lock.lock();
            if (!isSame()) {
                if (const auto found = documents_.find(uri); found != documents_.end()) {
                    found->second.whole = true; // (once more, for what is there now)
                }
                continue;
            }
            documents_[uri].mixed = std::move(mixed);
        }
        publish(uri, documents_[uri]);
    }
}

int serveEditor(TextLooker looker, const std::string &ignoredPath,
                const std::function<size_t(char *, size_t size)> &read,
                const std::function<void(std::string_view)> &write) {
    LanguageServer server(std::move(looker), ignoredPath, [&](const std::string &message) {
        write("Content-Length: " + std::to_string(message.size()) + "\r\n\r\n" + message);
    });
    constexpr size_t kMost = size_t{64} << 20;
    std::string in;
    std::optional<size_t> length; // of the message, once its head is read
    for (char bytes[16384];;) {
        if (!length) {
            if (const size_t end = in.find("\r\n\r\n"); end != in.npos) {
                std::string head = in.substr(0, end);
                std::transform(head.begin(), head.end(), head.begin(),
                               [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c + 0x20) : c; });
                constexpr std::string_view kName = "content-length:";
                const size_t at = head.find(kName);
                length = at == head.npos ? 0 : std::strtoul(head.c_str() + at + kName.size(), nullptr, 10);
                if (*length == 0 || *length > kMost) {
                    return 1; // (that is no editor)
                }
                in.erase(0, end + 4);
            }
        }
        if (length && in.size() >= *length) {
            if (!server.receive(std::string_view(in).substr(0, *length))) {
                break;
            }
            in.erase(0, *length);
            length.reset();
            continue;
        }
        const size_t count = read(bytes, sizeof(bytes));
        if (count == 0) {
            break;
        }
        in.append(bytes, count);
    }
    return server.exitCode();
}

} // namespace aster
