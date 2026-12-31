// The input method in a web page: the field to try it in (Trial), without the model, which
// convert.cpp has in a worker of its own. What is asked of that goes out through
// Module.submit, and its answers come back through aster_result.

#include "json.h"
#include "keymap.h"
#include "protocol.h"
#include "trial.h"
#include "utf8.h"

#include <emscripten.h>

#include <memory>

namespace {

using namespace aster;

EM_JS(void, sendFrame, (const char *data, int size), {
    Module.submit(HEAPU8.slice(data, data + size));
});

struct Posting : Backend {
    void submit(ConversionRequest request) override { send(protocol::Type::Submit, std::move(request)); }
    void cancel() override { send(protocol::Type::Cancel, {}); }
    void preload() override {}
    void record(const std::string &, const std::string &) override {}
    static void send(protocol::Type type, ConversionRequest request) {
        protocol::Message message;
        message.type = type;
        message.request = std::move(request);
        const std::string frame = protocol::encode(message);
        sendFrame(frame.data(), static_cast<int>(frame.size()));
    }
};

Posting posting;
std::unique_ptr<Trial> trial;
std::string answer; // what was returned last

std::string viewOf(const Trial &field) {
    const SessionView &view = field.view();
    std::string out = "{\"left\":" + json::quote(toU8(field.left())) +
                      ",\"right\":" + json::quote(toU8(field.right())) + ",\"preedit\":[";
    size_t at = 0;
    for (const auto &segment : view.preedit) {
        out += (at++ ? "," : "") + ("[" + json::quote(segment.text)) +
               (segment.highlighted ? ",1]" : ",0]");
    }
    out += "],\"cursor\":" +
           std::to_string(toU32(view.preeditText().substr(0, view.cursor)).size()) +
           ",\"aux\":" + json::quote(view.aux) + ",\"told\":" + json::quote(field.told()) +
           ",\"description\":" + json::quote(view.description) + ",\"candidates\":[";
    at = 0;
    for (const auto &candidate : view.candidates) {
        out += (at++ ? ",[" : "[") + json::quote(candidate.text) + "," +
               json::quote(candidate.comment) + "]";
    }
    return out + "],\"conversion\":" + (view.conversion ? "true" : "false") +
           ",\"selected\":" + std::to_string(view.selected) +
           ",\"pageSize\":" + std::to_string(view.pageSize) + "}";
}

// `name`: as the keyboard event has it.
Key keyOf(const std::string &name, unsigned code, unsigned modifiers, double time) {
    using S = Key::Sym;
    Key key;
    key.shift = (modifiers & 1) != 0;
    key.ctrl = (modifiers & 2) != 0;
    key.alt = (modifiers & 4) != 0;
    key.super = (modifiers & 8) != 0;
    key.code = code;
    key.time = static_cast<uint32_t>(time);
    static constexpr std::pair<const char *, S> kNames[] = {
        {" ", S::Space},          {"Enter", S::Return},    {"Backspace", S::BackSpace},
        {"Delete", S::Delete},    {"ArrowLeft", S::Left},  {"ArrowRight", S::Right},
        {"ArrowUp", S::Up},       {"ArrowDown", S::Down},  {"Home", S::Home},
        {"End", S::End},          {"PageUp", S::PageUp},   {"PageDown", S::PageDown},
        {"Tab", S::Tab},          {"Escape", S::Escape},   {"Convert", S::Henkan},
        {"NonConvert", S::Muhenkan}, {"F6", S::F6},        {"F7", S::F7},
        {"F8", S::F8},            {"F9", S::F9},           {"F10", S::F10}};
    for (const auto &[known, sym] : kNames) {
        if (name == known) {
            key.sym = sym;
            return key;
        }
    }
    key.modifier = name == "Shift" || name == "Control" || name == "Alt" || name == "Meta";
    if (name.size() == 1 && name[0] > ' ' && name[0] < 0x7f) {
        key.sym = S::Char;
        key.ch = name[0];
    }
    return key;
}

} // namespace

extern "C" {

EMSCRIPTEN_KEEPALIVE void aster_start() {
    trial = std::make_unique<Trial>(posting, Trial::Data{"/mozc-extras.tsv", "/emoji-shortcodes.tsv", ""},
                                    [] {});
}

// What needs data that the page does not have is off.
EMSCRIPTEN_KEEPALIVE void aster_settings(bool live, bool predictions) {
    SessionConfig config;
    config.liveConversion = live;
    config.numCandidates = 3; // (as many as convert.cpp keeps: it takes the longer the more)
    config.enablePrediction = predictions;
    config.enableEnglishCompletion = config.correctEnglish = config.correctTypos = false;
    config.keepTyped = config.enableTranslations = config.enableKanjiParts = false;
    config.enablePostalCode = config.showMeanings = config.showMeaningList = false;
    trial->setConfig(config);
}

EMSCRIPTEN_KEEPALIVE void aster_press(const char *name, unsigned code, unsigned modifiers, double time) {
    trial->press(keyOf(name, code, modifiers, time));
}

EMSCRIPTEN_KEEPALIVE void aster_release(const char *name, unsigned code, unsigned modifiers, double time) {
    trial->release(keyOf(name, code, modifiers, time));
}

EMSCRIPTEN_KEEPALIVE void aster_clear() { trial->clear(); }

EMSCRIPTEN_KEEPALIVE void aster_result(const char *data, int size) {
    protocol::FrameReader reader;
    reader.append(data, static_cast<size_t>(size));
    std::string payload;
    bool error = false;
    protocol::Message message;
    if (reader.next(payload, error) && protocol::decode(payload, message) &&
        message.type == protocol::Type::Result) {
        trial->onResult(std::move(message.result));
    }
}

EMSCRIPTEN_KEEPALIVE const char *aster_view() {
    answer = viewOf(*trial);
    return answer.c_str();
}
}
