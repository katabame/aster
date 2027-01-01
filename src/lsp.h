#pragma once

#include "filecheck.h"

#include <chrono>
#include <condition_variable>
#include <functional>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace aster::json {
class Value;
}

namespace aster {

// A server for editors, in the Language Server Protocol: it marks what may be wrong in the files
// that are open there, and has the editor put it right when it is asked to. The texts stay in
// this program.
class LanguageServer {
public:
    using Send = std::function<void(const std::string &message)>;
    // `pause`: nothing is looked at until nobody has typed for so long.
    LanguageServer(TextLooker looker, const std::string &ignoredPath, Send send,
                   std::chrono::milliseconds pause = std::chrono::milliseconds(600));
    ~LanguageServer();
    LanguageServer(const LanguageServer &) = delete;
    LanguageServer &operator=(const LanguageServer &) = delete;

    // A message of the editor's. False: that was the last one.
    bool receive(std::string_view message);
    // As the protocol has it: an error, unless it was told before that it was to end.
    int exitCode() const { return ending_ ? 0 : 1; }

private:
    struct Document {
        std::u32string text;
        std::vector<size_t> lines; // where they begin
        std::string version;       // (as the editor wrote it)
        FileKind kind = FileKind::Text;
        std::vector<Passage> passages;
        size_t changed = 0;  // where it was changed last
        int revision = 0;
        bool whole = false; // to be looked at as a whole, too (it was just opened or saved)
        std::vector<FileFinding> mixed;
    };
    void run();
    void setText(Document &document, std::u32string text);
    std::vector<FileFinding> findingsOf(const Document &document) const;
    void publish(const std::string &uri, const Document &document);
    std::string rangeOf(const Document &document, size_t begin, size_t end) const;
    size_t placeOf(const Document &document, const json::Value &position) const;
    std::string actionsFor(const std::string &uri, const json::Value &range);
    void tell(const std::string &message);

    TextLooker looker_;
    Send send_; // (one message at a time: with the lock)
    const std::chrono::milliseconds pause_;
    mutable std::mutex mutex_;
    std::condition_variable wake_;
    std::map<std::string, Document> documents_; // by their addresses
    std::string latest_;                        // the one that was changed last
    std::chrono::steady_clock::time_point next_{};
    FileCheck check_;
    IgnoredFindings ignored_;
    bool stop_ = false;
    bool ending_ = false;
    std::thread thread_;
};

// Serves an editor at the other end of two streams until it is done. `read` puts up to `size`
// bytes there and returns how many (0: there is no more).
int serveEditor(TextLooker looker, const std::string &ignoredPath,
                const std::function<size_t(char *, size_t size)> &read,
                const std::function<void(std::string_view)> &write);

} // namespace aster
