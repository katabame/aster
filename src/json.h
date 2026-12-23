#pragma once

// As much of JSON as Aster needs: to write a text into a request, and to read
// an answer.

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace aster::json {

// The text as a string of JSON, with its quotes.
std::string quote(std::string_view text);

class Value {
public:
    enum class Type { None, Null, Bool, Number, String, Array, Object };

    Type type = Type::None;  // (there is no such value)
    std::string text;        // String: what it says; Bool, Number: as written
    std::vector<Value> items;       // Array, Object
    std::vector<std::string> names; // Object: those of the items

    explicit operator bool() const { return type != Type::None; }
    // A member of an object, or an item of an array: None, if it has none.
    const Value &operator[](std::string_view name) const;
    const Value &at(size_t index) const;
    // What it says, if it is a string.
    std::string string() const { return type == Type::String ? text : std::string(); }
};

// nullopt: that is no JSON.
std::optional<Value> parse(std::string_view json);

} // namespace aster::json
