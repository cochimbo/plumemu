#include "json.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace plumemu {
namespace mcp {

namespace {
const Json kNull;
}

const Json& Json::operator[](const std::string& key) const {
    for (const auto& m : members_)
        if (m.first == key) return m.second;
    return kNull;
}

const Json& Json::operator[](size_t index) const { return index < items_.size() ? items_[index] : kNull; }

bool Json::has(const std::string& key) const {
    for (const auto& m : members_)
        if (m.first == key) return true;
    return false;
}

Json& Json::set(const std::string& key, Json v) {
    type_ = Type::Object;
    for (auto& m : members_)
        if (m.first == key) return m.second = std::move(v);
    members_.emplace_back(key, std::move(v));
    return members_.back().second;
}

static void writeString(std::string& out, const std::string& s) {
    out += '"';
    for (unsigned char c : s) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20) {
                    char buf[8];
                    std::snprintf(buf, sizeof buf, "\\u%04x", c);
                    out += buf;
                } else {
                    out += static_cast<char>(c);
                }
        }
    }
    out += '"';
}

void Json::write(std::string& out) const {
    switch (type_) {
        case Type::Null: out += "null"; break;
        case Type::Bool: out += bool_ ? "true" : "false"; break;
        case Type::Number: {
            char buf[40];
            if (std::isfinite(number_) && number_ == std::floor(number_) && std::fabs(number_) < 9e15)
                std::snprintf(buf, sizeof buf, "%lld", static_cast<long long>(number_));
            else if (std::isfinite(number_))
                std::snprintf(buf, sizeof buf, "%.17g", number_);
            else
                std::snprintf(buf, sizeof buf, "null");
            out += buf;
            break;
        }
        case Type::String: writeString(out, string_); break;
        case Type::Array: {
            out += '[';
            for (size_t i = 0; i < items_.size(); ++i) {
                if (i) out += ',';
                items_[i].write(out);
            }
            out += ']';
            break;
        }
        case Type::Object: {
            out += '{';
            for (size_t i = 0; i < members_.size(); ++i) {
                if (i) out += ',';
                writeString(out, members_[i].first);
                out += ':';
                members_[i].second.write(out);
            }
            out += '}';
            break;
        }
    }
}

std::string Json::dump() const {
    std::string out;
    write(out);
    return out;
}

namespace {

class Parser {
public:
    explicit Parser(const std::string& t) : t_(t) {}

    bool parseDocument(Json* out, std::string* error) {
        skip();
        if (!value(out, 0)) return fail(error);
        skip();
        if (i_ != t_.size()) {
            err_ = "unexpected text after the value";
            return fail(error);
        }
        return true;
    }

private:
    bool fail(std::string* error) {
        if (error) *error = err_ + " (at byte " + std::to_string(i_) + ")";
        return false;
    }
    bool bad(const char* what) {
        if (err_.empty()) err_ = what;
        return false;
    }
    void skip() {
        while (i_ < t_.size() && (t_[i_] == ' ' || t_[i_] == '\t' || t_[i_] == '\n' || t_[i_] == '\r')) ++i_;
    }
    bool literal(const char* word) {
        const size_t n = std::strlen(word);
        if (t_.compare(i_, n, word) != 0) return false;
        i_ += n;
        return true;
    }
    static void utf8(std::string& s, uint32_t c) {
        if (c < 0x80) s += static_cast<char>(c);
        else if (c < 0x800) {
            s += static_cast<char>(0xC0 | c >> 6);
            s += static_cast<char>(0x80 | (c & 0x3F));
        } else if (c < 0x10000) {
            s += static_cast<char>(0xE0 | c >> 12);
            s += static_cast<char>(0x80 | ((c >> 6) & 0x3F));
            s += static_cast<char>(0x80 | (c & 0x3F));
        } else {
            s += static_cast<char>(0xF0 | c >> 18);
            s += static_cast<char>(0x80 | ((c >> 12) & 0x3F));
            s += static_cast<char>(0x80 | ((c >> 6) & 0x3F));
            s += static_cast<char>(0x80 | (c & 0x3F));
        }
    }
    bool hex4(uint32_t* out) {
        if (i_ + 4 > t_.size()) return bad("short \\u escape");
        uint32_t v = 0;
        for (int k = 0; k < 4; ++k) {
            const char c = t_[i_++];
            v <<= 4;
            if (c >= '0' && c <= '9') v |= static_cast<uint32_t>(c - '0');
            else if (c >= 'a' && c <= 'f') v |= static_cast<uint32_t>(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') v |= static_cast<uint32_t>(c - 'A' + 10);
            else return bad("bad \\u escape");
        }
        *out = v;
        return true;
    }
    bool string(std::string* out) {
        ++i_;  // the opening quote
        while (i_ < t_.size()) {
            const char c = t_[i_++];
            if (c == '"') return true;
            if (static_cast<unsigned char>(c) < 0x20) return bad("control character in a string");
            if (c != '\\') {
                *out += c;
                continue;
            }
            if (i_ >= t_.size()) break;
            const char e = t_[i_++];
            switch (e) {
                case '"': *out += '"'; break;
                case '\\': *out += '\\'; break;
                case '/': *out += '/'; break;
                case 'b': *out += '\b'; break;
                case 'f': *out += '\f'; break;
                case 'n': *out += '\n'; break;
                case 'r': *out += '\r'; break;
                case 't': *out += '\t'; break;
                case 'u': {
                    uint32_t c1 = 0;
                    if (!hex4(&c1)) return false;
                    if (c1 >= 0xD800 && c1 < 0xDC00 && t_.compare(i_, 2, "\\u") == 0) {
                        i_ += 2;
                        uint32_t c2 = 0;
                        if (!hex4(&c2)) return false;
                        if (c2 < 0xDC00 || c2 > 0xDFFF) return bad("bad surrogate pair");
                        c1 = 0x10000 + ((c1 - 0xD800) << 10) + (c2 - 0xDC00);
                    }
                    utf8(*out, c1);
                    break;
                }
                default: return bad("bad escape");
            }
        }
        return bad("unterminated string");
    }
    bool value(Json* out, int depth) {
        if (depth > 64) return bad("nested too deep");
        if (i_ >= t_.size()) return bad("unexpected end");
        const char c = t_[i_];
        if (c == '{') {
            ++i_;
            *out = Json::object();
            skip();
            if (i_ < t_.size() && t_[i_] == '}') return ++i_, true;
            for (;;) {
                skip();
                if (i_ >= t_.size() || t_[i_] != '"') return bad("expected a key");
                std::string key;
                if (!string(&key)) return false;
                skip();
                if (i_ >= t_.size() || t_[i_] != ':') return bad("expected ':'");
                ++i_;
                skip();
                Json v;
                if (!value(&v, depth + 1)) return false;
                out->set(key, std::move(v));
                skip();
                if (i_ < t_.size() && t_[i_] == ',') {
                    ++i_;
                    continue;
                }
                if (i_ < t_.size() && t_[i_] == '}') return ++i_, true;
                return bad("expected ',' or '}'");
            }
        }
        if (c == '[') {
            ++i_;
            *out = Json::array();
            skip();
            if (i_ < t_.size() && t_[i_] == ']') return ++i_, true;
            for (;;) {
                skip();
                Json v;
                if (!value(&v, depth + 1)) return false;
                out->push(std::move(v));
                skip();
                if (i_ < t_.size() && t_[i_] == ',') {
                    ++i_;
                    continue;
                }
                if (i_ < t_.size() && t_[i_] == ']') return ++i_, true;
                return bad("expected ',' or ']'");
            }
        }
        if (c == '"') {
            std::string s;
            if (!string(&s)) return false;
            *out = Json(std::move(s));
            return true;
        }
        if (literal("true")) return *out = Json(true), true;
        if (literal("false")) return *out = Json(false), true;
        if (literal("null")) return *out = Json(), true;
        if (c == '-' || (c >= '0' && c <= '9')) {
            const char* begin = t_.c_str() + i_;
            char* end = nullptr;
            const double d = std::strtod(begin, &end);
            if (end == begin) return bad("bad number");
            i_ += static_cast<size_t>(end - begin);
            *out = Json(d);
            return true;
        }
        return bad("unexpected character");
    }

    const std::string& t_;
    size_t i_ = 0;
    std::string err_;
};

}  // namespace

bool Json::parse(const std::string& text, Json* out, std::string* error) {
    Parser p(text);
    return p.parseDocument(out, error);
}

}  // namespace mcp
}  // namespace plumemu
