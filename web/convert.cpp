// The model in a web page, in a worker of the browser: one thread, and no dictionary. It takes
// one request at a time, as a frame of protocol.h, and answers with another.

#include "dictionary.h"
#include "numberstyle.h"
#include "protocol.h"
#include "utf8.h"
#include "worker.h"
#include "zenz.h"

#include <algorithm>
#include <emscripten.h>

#include <memory>

namespace {

using namespace aster;

constexpr int kCandidates = 3; // (input.cpp asks for as many)
std::unique_ptr<Zenz> zenz;
std::string answer; // what was returned last

} // namespace

extern "C" {

// Why it cannot be used, or nothing.
EMSCRIPTEN_KEEPALIVE const char *aster_load(const char *model) {
    zenz = std::make_unique<Zenz>();
    ZenzOptions options;
    options.modelPath = model;
    options.threads = 1;
    options.beamWidth = 3; // (half the time of 6. Mozc 396 → 393 of 538 without the dictionary)
    answer.clear();
    if (!zenz->load(options, &answer) && answer.empty()) {
        answer = "?";
    }
    return answer.c_str();
}

// The size of the answer (0: that asks for none); aster_answer has it.
EMSCRIPTEN_KEEPALIVE int aster_convert(const char *data, int size) {
    protocol::FrameReader reader;
    reader.append(data, static_cast<size_t>(size));
    std::string payload;
    bool error = false;
    protocol::Message message;
    if (!zenz || !reader.next(payload, error) || !protocol::decode(payload, message) ||
        message.type != protocol::Type::Submit) {
        return 0;
    }
    const ConversionRequest &request = message.request;
    protocol::Message result;
    result.type = protocol::Type::Result;
    result.result.id = request.id;
    result.result.kind = request.kind;
    result.result.kana = request.kana;
    result.result.length = request.length;
    result.result.modelAvailable = true;
    // (Not the readings of each kanji either: without the words of the dictionary 今日 would not
    // be read as きょう.)
    const ConversionData known;
    // (What it converts to so far is shown while typing, too: nothing can stop what is being
    // computed here, and this is what Space asks for next, which is then known.)
    if (request.kind == RequestKind::Conversion || request.kind == RequestKind::Prediction) {
        ConversionRequest whole = request;
        whole.numCandidates = std::max(whole.numCandidates, kCandidates);
        if (request.kind == RequestKind::Prediction) {
            whole.kind = RequestKind::Conversion;
            whole.length = whole.kana.size();
        }
        result.result.candidates = ConversionWorker::convert(zenz.get(), known, whole);
        dropOtherNumbers(result.result.candidates,
                         std::u32string_view(request.kana).substr(0, whole.length));
    } // (What else there is needs the dictionary: nothing is found.)
    answer = protocol::encode(result);
    return static_cast<int>(answer.size());
}

EMSCRIPTEN_KEEPALIVE const char *aster_answer() { return answer.data(); }
}
