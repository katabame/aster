#include "protocol.h"

#include "utf8.h"

namespace aster::protocol {

namespace {

class Writer {
public:
    void u8(uint8_t v) { out_.push_back(static_cast<char>(v)); }
    void u32(uint32_t v) {
        for (int i = 0; i < 4; ++i) {
            u8(static_cast<uint8_t>(v >> (8 * i)));
        }
    }
    void u64(uint64_t v) {
        for (int i = 0; i < 8; ++i) {
            u8(static_cast<uint8_t>(v >> (8 * i)));
        }
    }
    void str(std::string_view s) {
        u32(static_cast<uint32_t>(s.size()));
        out_.append(s);
    }
    void strings(const std::vector<std::string> &list) {
        u32(static_cast<uint32_t>(list.size()));
        for (const auto &s : list) {
            str(s);
        }
    }
    std::string frame() const {
        Writer header;
        header.u32(static_cast<uint32_t>(out_.size()));
        return header.out_ + out_;
    }

private:
    std::string out_;
};

class Reader {
public:
    explicit Reader(std::string_view in) : in_(in) {}
    bool ok() const { return ok_; }
    bool atEnd() const { return pos_ == in_.size(); }

    uint8_t u8() {
        if (pos_ + 1 > in_.size()) {
            ok_ = false;
            return 0;
        }
        return static_cast<uint8_t>(in_[pos_++]);
    }
    uint32_t u32() {
        uint32_t v = 0;
        for (int i = 0; i < 4; ++i) {
            v |= static_cast<uint32_t>(u8()) << (8 * i);
        }
        return v;
    }
    uint64_t u64() {
        uint64_t v = 0;
        for (int i = 0; i < 8; ++i) {
            v |= static_cast<uint64_t>(u8()) << (8 * i);
        }
        return v;
    }
    std::string str() {
        const uint32_t size = u32();
        if (!ok_ || size > in_.size() - pos_) {
            ok_ = false;
            return {};
        }
        std::string s(in_.substr(pos_, size));
        pos_ += size;
        return s;
    }
    std::vector<std::string> strings() {
        const uint32_t count = u32();
        std::vector<std::string> list;
        // Each string takes at least its 4-byte length.
        if (!ok_ || count > (in_.size() - pos_) / 4) {
            ok_ = false;
            return list;
        }
        for (uint32_t i = 0; i < count && ok_; ++i) {
            list.push_back(str());
        }
        return list;
    }

private:
    std::string_view in_;
    size_t pos_ = 0;
    bool ok_ = true;
};

} // namespace

std::string encode(const Message &message) {
    Writer w;
    w.u8(static_cast<uint8_t>(message.type));
    switch (message.type) {
    case Type::Submit: {
        const auto &r = message.request;
        w.u64(r.id);
        w.u8(static_cast<uint8_t>(r.kind));
        w.str(toU8(r.kana));
        w.u32(static_cast<uint32_t>(r.length));
        w.str(r.condition.profile);
        w.str(r.condition.topic);
        w.str(r.condition.style);
        w.str(r.condition.preference);
        w.str(r.condition.leftContext);
        w.u32(static_cast<uint32_t>(r.numCandidates));
        w.u8(r.useHistory ? 1 : 0);
        if (!r.condition.rightContext.empty()) {
            w.str(r.condition.rightContext); // (only to servers that said Hello)
        }
        break;
    }
    case Type::Result: {
        const auto &r = message.result;
        w.u64(r.id);
        w.u8(static_cast<uint8_t>(r.kind));
        w.str(toU8(r.kana));
        w.u32(static_cast<uint32_t>(r.length));
        w.u8(r.modelAvailable ? 1 : 0);
        w.strings(r.candidates);
        w.strings(r.learned);
        break;
    }
    case Type::Record:
    case Type::Forget:
    case Type::AddWord:
        w.str(message.reading);
        w.str(message.text);
        break;
    case Type::Usage:
        w.u32(message.characters);
        w.u32(message.conversions);
        break;
    case Type::Cancel:
    case Type::Preload:
    case Type::ClearHistory:
    case Type::Hello:
        break;
    }
    return w.frame();
}

bool decode(std::string_view payload, Message &message) {
    Reader r(payload);
    message = Message{};
    const uint8_t type = r.u8();
    auto kind = [&r]() {
        const uint8_t k = r.u8();
        switch (k) {
        case static_cast<uint8_t>(RequestKind::Prediction): return RequestKind::Prediction;
        case static_cast<uint8_t>(RequestKind::Reading): return RequestKind::Reading;
        case static_cast<uint8_t>(RequestKind::Correction): return RequestKind::Correction;
        case static_cast<uint8_t>(RequestKind::Segments): return RequestKind::Segments;
        case static_cast<uint8_t>(RequestKind::Next): return RequestKind::Next;
        case static_cast<uint8_t>(RequestKind::Review): return RequestKind::Review;
        case static_cast<uint8_t>(RequestKind::Proofread): return RequestKind::Proofread;
        case static_cast<uint8_t>(RequestKind::Suggest): return RequestKind::Suggest;
        case static_cast<uint8_t>(RequestKind::Phrase): return RequestKind::Phrase;
        case static_cast<uint8_t>(RequestKind::Restyle): return RequestKind::Restyle;
        case static_cast<uint8_t>(RequestKind::English): return RequestKind::English;
        case static_cast<uint8_t>(RequestKind::Respell): return RequestKind::Respell;
        case static_cast<uint8_t>(RequestKind::Period): return RequestKind::Period;
        case static_cast<uint8_t>(RequestKind::Assist): return RequestKind::Assist;
        case static_cast<uint8_t>(RequestKind::Pace): return RequestKind::Pace;
        case static_cast<uint8_t>(RequestKind::Words): return RequestKind::Words;
        case static_cast<uint8_t>(RequestKind::Honorific): return RequestKind::Honorific;
        case static_cast<uint8_t>(RequestKind::Phrases): return RequestKind::Phrases;
        default: return RequestKind::Conversion;
        }
    };
    switch (type) {
    case static_cast<uint8_t>(Type::Submit): {
        message.type = Type::Submit;
        auto &q = message.request;
        q.id = r.u64();
        q.kind = kind();
        q.kana = toU32(r.str());
        q.length = r.u32();
        q.condition.profile = r.str();
        q.condition.topic = r.str();
        q.condition.style = r.str();
        q.condition.preference = r.str();
        q.condition.leftContext = r.str();
        q.numCandidates = static_cast<int>(r.u32());
        q.useHistory = r.u8() != 0;
        if (!r.atEnd()) {
            q.condition.rightContext = r.str(); // (not from clients before 0.14.0)
        }
        break;
    }
    case static_cast<uint8_t>(Type::Result): {
        message.type = Type::Result;
        auto &s = message.result;
        s.id = r.u64();
        s.kind = kind();
        s.kana = toU32(r.str());
        s.length = r.u32();
        s.modelAvailable = r.u8() != 0;
        s.candidates = r.strings();
        s.learned = r.strings();
        break;
    }
    case static_cast<uint8_t>(Type::Record):
    case static_cast<uint8_t>(Type::Forget):
    case static_cast<uint8_t>(Type::AddWord):
        message.type = static_cast<Type>(type);
        message.reading = r.str();
        message.text = r.str();
        break;
    case static_cast<uint8_t>(Type::Usage):
        message.type = Type::Usage;
        message.characters = r.u32();
        message.conversions = r.u32();
        break;
    case static_cast<uint8_t>(Type::Cancel):
        message.type = Type::Cancel;
        break;
    case static_cast<uint8_t>(Type::Preload):
        message.type = Type::Preload;
        break;
    case static_cast<uint8_t>(Type::ClearHistory):
        message.type = Type::ClearHistory;
        break;
    case static_cast<uint8_t>(Type::Hello):
        message.type = Type::Hello;
        break;
    default:
        return false;
    }
    return r.ok() && r.atEnd();
}

bool FrameReader::next(std::string &payload, bool &error) {
    error = false;
    if (buffer_.size() < 4) {
        return false;
    }
    uint32_t size = 0;
    for (int i = 0; i < 4; ++i) {
        size |= static_cast<uint32_t>(static_cast<uint8_t>(buffer_[i])) << (8 * i);
    }
    if (size > kMaxFrame) {
        error = true;
        return false;
    }
    if (buffer_.size() < 4 + static_cast<size_t>(size)) {
        return false;
    }
    payload.assign(buffer_, 4, size);
    buffer_.erase(0, 4 + static_cast<size_t>(size));
    return true;
}

} // namespace aster::protocol
