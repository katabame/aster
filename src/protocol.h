#pragma once

// Messages between the Windows text service (one per application) and the
// conversion server. Each message is a frame: a 4-byte little-endian payload
// length, then the payload (a type byte and the fields).

#include "request.h"

#include <cstdint>
#include <string>
#include <string_view>

namespace aster::protocol {

enum class Type : uint8_t {
    Submit = 1,  // client → server: ConversionRequest
    Cancel = 2,  // client → server
    Preload = 3, // client → server: load the model (and re-read the settings)
    Record = 4,  // client → server: reading, text
    Result = 5,  // server → client: ConversionResult
    Usage = 6,   // client → server: characters, conversions committed (for the
                 // Discord presence and the numbers of each day; sent only when
                 // one of them is wanted, since servers before 0.7.0 close the
                 // connection on an unknown message)
    Forget = 7,  // client → server: reading, text (servers before 0.8.0 close
                 // the connection; the client connects again)
    ClearHistory = 8, // client → server (the settings window, which comes
                      // with the server)
    AddWord = 9, // client → server: reading, text, for the user's dictionary
                 // (servers before 0.12.0 close the connection)
    Hello = 10,  // client → server, and the server answers with one: what it
                 // takes since 0.14.0 (a Submit with the right context after
                 // its other fields). Servers before close the connection, so
                 // the client sends nothing else until the answer.
};

struct Message {
    Type type = Type::Cancel;
    ConversionRequest request; // Submit
    ConversionResult result;   // Result
    std::string reading;       // Record, Forget, AddWord
    std::string text;          // Record, Forget, AddWord
    uint32_t characters = 0;   // Usage
    uint32_t conversions = 0;  // Usage
};

constexpr uint32_t kMaxFrame = 1 << 20;

std::string encode(const Message &message); // a whole frame
bool decode(std::string_view payload, Message &message);

// Splits a byte stream into frame payloads.
class FrameReader {
public:
    void append(const char *data, size_t size) { buffer_.append(data, size); }
    // Takes the next complete payload. Returns false if there is none yet;
    // sets `error` if the stream is malformed.
    bool next(std::string &payload, bool &error);

private:
    std::string buffer_;
};

} // namespace aster::protocol
