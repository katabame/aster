#include "json.h"

#include "utf8.h"

#include <algorithm>
#include <cstdio>
#include <utility>

namespace aster::json {

namespace {

constexpr int kDeepest = 64;

class Parser {
public:
    explicit Parser(std::string_view in) : in_(in) {}

    std::optional<Value> all() {
        Value value;
        if (!read(value, 0)) {
            return std::nullopt;
        }
        space();
        return at_ == in_.size() ? std::optional(std::move(value)) : std::nullopt;
    }

private:
    void space() {
        while (at_ < in_.size() && (in_[at_] == ' ' || in_[at_] == '\t' || in_[at_] == '\n' ||
                                    in_[at_] == '\r')) {
            ++at_;
        }
    }

    bool take(char c) {
        space();
        if (at_ >= in_.size() || in_[at_] != c) {
            return false;
        }
        ++at_;
        return true;
    }

    bool word(std::string_view expected, Value::Type type, Value &value) {
        if (in_.substr(at_, expected.size()) != expected) {
            return false;
        }
        at_ += expected.size();
        value.type = type;
        value.text = expected;
        return true;
    }

    bool hex(char32_t &out) {
        out = 0;
        for (int i = 0; i < 4; ++i, ++at_) {
            const char c = at_ < in_.size() ? in_[at_] : 0;
            const int digit = c >= '0' && c <= '9'   ? c - '0'
                              : c >= 'a' && c <= 'f' ? c - 'a' + 10
                              : c >= 'A' && c <= 'F' ? c - 'A' + 10
                                                     : -1;
            if (digit < 0) {
                return false;
            }
            out = out * 16 + static_cast<char32_t>(digit);
        }
        return true;
    }

    // After its first quote.
    bool string(std::string &out) {
        while (at_ < in_.size()) {
            const char c = in_[at_++];
            if (c == '"') {
                return true;
            }
            if (c != '\\') {
                out += c;
                continue;
            }
            switch (at_ < in_.size() ? in_[at_++] : 0) {
            case '"': out += '"'; break;
            case '\\': out += '\\'; break;
            case '/': out += '/'; break;
            case 'b': out += '\b'; break;
            case 'f': out += '\f'; break;
            case 'n': out += '\n'; break;
            case 'r': out += '\r'; break;
            case 't': out += '\t'; break;
            case 'u': {
                char32_t unit = 0, low = 0;
                if (!hex(unit)) {
                    return false;
                }
                // (A character past U+FFFF is written as two of them.)
                const bool high = unit >= 0xD800 && unit < 0xDC00;
                const size_t next = at_;
                if (high && in_.substr(at_, 2) == "\\u") {
                    at_ += 2;
                    if (!hex(low)) {
                        return false;
                    }
                }
                if (low >= 0xDC00 && low < 0xE000) {
                    unit = 0x10000 + ((unit - 0xD800) << 10) + (low - 0xDC00);
                } else {
                    at_ = next;
                }
                out += toU8(unit >= 0xD800 && unit < 0xE000 ? char32_t{0xFFFD} : unit);
                break;
            }
            default: return false;
            }
        }
        return false;
    }

    bool read(Value &value, int depth) {
        space();
        if (at_ >= in_.size() || depth > kDeepest) {
            return false;
        }
        const char c = in_[at_];
        if (c == '"') {
            ++at_;
            value.type = Value::Type::String;
            return string(value.text);
        }
        if (c == '{' || c == '[') {
            ++at_;
            const bool object = c == '{';
            const char end = object ? '}' : ']';
            value.type = object ? Value::Type::Object : Value::Type::Array;
            if (take(end)) {
                return true;
            }
            do {
                if (object) {
                    std::string name;
                    if (!take('"') || !string(name) || !take(':')) {
                        return false;
                    }
                    value.names.push_back(std::move(name));
                }
                if (!read(value.items.emplace_back(), depth + 1)) {
                    return false;
                }
            } while (take(','));
            return take(end);
        }
        if (c == '-' || (c >= '0' && c <= '9')) {
            const size_t begin = at_;
            at_ = std::min(in_.find_first_not_of("0123456789+-.eE", at_), in_.size());
            value.type = Value::Type::Number;
            value.text = in_.substr(begin, at_ - begin);
            return true;
        }
        return word("true", Value::Type::Bool, value) || word("false", Value::Type::Bool, value) ||
               word("null", Value::Type::Null, value);
    }

    std::string_view in_;
    size_t at_ = 0;
};

const Value kNone{};

} // namespace

std::string quote(std::string_view text) {
    std::string out = "\"";
    for (const char c : text) {
        switch (c) {
        case '"': out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\n': out += "\\n"; break;
        default:
            if (static_cast<unsigned char>(c) < 0x20) {
                char code[8];
                std::snprintf(code, sizeof(code), "\\u%04x", c);
                out += code;
            } else {
                out += c;
            }
        }
    }
    return out + "\"";
}

const Value &Value::operator[](std::string_view name) const {
    for (size_t i = 0; i < names.size(); ++i) {
        if (names[i] == name) {
            return items[i];
        }
    }
    return kNone;
}

const Value &Value::at(size_t index) const {
    return type == Type::Array && index < items.size() ? items[index] : kNone;
}

std::optional<Value> parse(std::string_view json) { return Parser(json).all(); }

} // namespace aster::json
