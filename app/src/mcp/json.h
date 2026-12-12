#pragma once

// A small JSON value for plumemu-mcp's protocol (JSON-RPC 2.0): parsed from text and
// written back, nothing more. Numbers are doubles (integers up to 2^53 are exact), objects
// keep the order their keys were added in.
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace plumemu {
namespace mcp {

class Json {
public:
    enum class Type { Null, Bool, Number, String, Array, Object };

    Json() = default;
    Json(std::nullptr_t) {}
    Json(bool b) : type_(Type::Bool), bool_(b) {}
    Json(int n) : type_(Type::Number), number_(n) {}
    Json(long n) : type_(Type::Number), number_(static_cast<double>(n)) {}
    Json(long long n) : type_(Type::Number), number_(static_cast<double>(n)) {}
    Json(unsigned n) : type_(Type::Number), number_(n) {}
    Json(unsigned long n) : type_(Type::Number), number_(static_cast<double>(n)) {}
    Json(unsigned long long n) : type_(Type::Number), number_(static_cast<double>(n)) {}
    Json(double n) : type_(Type::Number), number_(n) {}
    Json(const char* s) : type_(Type::String), string_(s) {}
    Json(std::string s) : type_(Type::String), string_(std::move(s)) {}

    static Json array() {
        Json j;
        j.type_ = Type::Array;
        return j;
    }
    static Json object() {
        Json j;
        j.type_ = Type::Object;
        return j;
    }

    Type type() const { return type_; }
    bool isNull() const { return type_ == Type::Null; }
    bool isBool() const { return type_ == Type::Bool; }
    bool isNumber() const { return type_ == Type::Number; }
    bool isString() const { return type_ == Type::String; }
    bool isArray() const { return type_ == Type::Array; }
    bool isObject() const { return type_ == Type::Object; }

    bool asBool(bool fallback = false) const { return isBool() ? bool_ : fallback; }
    double asNumber(double fallback = 0) const { return isNumber() ? number_ : fallback; }
    long long asInt(long long fallback = 0) const { return isNumber() ? static_cast<long long>(number_) : fallback; }
    const std::string& asString() const { return string_; }  // "" when it is not a string

    // Array: its items.
    const std::vector<Json>& items() const { return items_; }
    size_t size() const { return isArray() ? items_.size() : members_.size(); }
    void push(Json v) { items_.push_back(std::move(v)); }
    // Object: the member `key` (a null value if there is none), and setting one.
    const Json& operator[](const std::string& key) const;
    const Json& operator[](size_t index) const;
    bool has(const std::string& key) const;
    Json& set(const std::string& key, Json v);
    const std::vector<std::pair<std::string, Json>>& members() const { return members_; }

    // The text of the value on one line.
    std::string dump() const;
    // Parses `text`; false (and `error`) if it is not one JSON value.
    static bool parse(const std::string& text, Json* out, std::string* error);

private:
    void write(std::string& out) const;

    Type type_ = Type::Null;
    bool bool_ = false;
    double number_ = 0;
    std::string string_;
    std::vector<Json> items_;
    std::vector<std::pair<std::string, Json>> members_;
};

}  // namespace mcp
}  // namespace plumemu
