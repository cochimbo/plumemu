#pragma once

// A small reader for SingleStepTests' JSON files (https://github.com/SingleStepTests):
// objects, arrays, numbers, strings and null, and a file's tests one at a time, as far as
// it goes (a file cut short is fine: the tests before the cut are read).

#include <algorithm>
#include <cstdlib>
#include <string>
#include <utility>
#include <vector>

namespace single_step {

// A JSON value, just what these files hold: objects, arrays, numbers, strings and null.
struct Json {
    enum class Type { Null, Number, String, Array, Object } type = Type::Null;
    double number = 0;
    std::string text;
    std::vector<Json> items;
    std::vector<std::pair<std::string, Json>> fields;
    const Json* get(const char* key) const {
        for (const auto& f : fields)
            if (f.first == key) return &f.second;
        return nullptr;
    }
    long long num(const char* key) const {
        const Json* j = get(key);
        return j ? static_cast<long long>(j->number) : 0;
    }
};

class Parser {
public:
    Parser(const char* p, const char* end) : p_(p), end_(end) {}
    bool value(Json& out) {
        skip();
        if (p_ >= end_) return false;
        const char c = *p_;
        if (c == '{') {
            ++p_;
            out.type = Json::Type::Object;
            skip();
            if (p_ < end_ && *p_ == '}') return ++p_, true;
            for (;;) {
                skip();
                Json key;
                if (!string(key)) return false;
                skip();
                if (p_ >= end_ || *p_ != ':') return false;
                ++p_;
                Json v;
                if (!value(v)) return false;
                out.fields.emplace_back(key.text, std::move(v));
                skip();
                if (p_ >= end_) return false;
                if (*p_ == ',') {
                    ++p_;
                    continue;
                }
                if (*p_ == '}') return ++p_, true;
                return false;
            }
        }
        if (c == '[') {
            ++p_;
            out.type = Json::Type::Array;
            skip();
            if (p_ < end_ && *p_ == ']') return ++p_, true;
            for (;;) {
                Json v;
                if (!value(v)) return false;
                out.items.push_back(std::move(v));
                skip();
                if (p_ >= end_) return false;
                if (*p_ == ',') {
                    ++p_;
                    continue;
                }
                if (*p_ == ']') return ++p_, true;
                return false;
            }
        }
        if (c == '"') return string(out);
        if (c == 'n') {
            if (end_ - p_ < 4) return false;
            p_ += 4;
            out.type = Json::Type::Null;
            return true;
        }
        char* stop = nullptr;
        const std::string digits(p_, static_cast<size_t>(std::min<ptrdiff_t>(end_ - p_, 32)));
        out.number = std::strtod(digits.c_str(), &stop);
        if (stop == digits.c_str()) return false;
        p_ += stop - digits.c_str();
        out.type = Json::Type::Number;
        return p_ < end_;
    }
    // The tests of a file: the elements of its top array, as far as the file goes.
    template <class F>
    void eachTest(F&& f) {
        skip();
        if (p_ >= end_ || *p_ != '[') return;
        ++p_;
        for (;;) {
            Json t;
            if (!value(t)) return;
            f(t);
            skip();
            if (p_ >= end_ || *p_ != ',') return;
            ++p_;
        }
    }

private:
    void skip() {
        while (p_ < end_ && (*p_ == ' ' || *p_ == '\n' || *p_ == '\r' || *p_ == '\t')) ++p_;
    }
    bool string(Json& out) {
        if (p_ >= end_ || *p_ != '"') return false;
        ++p_;
        out.type = Json::Type::String;
        while (p_ < end_ && *p_ != '"') out.text += *p_++;
        if (p_ >= end_) return false;
        ++p_;
        return true;
    }
    const char* p_;
    const char* end_;
};

}  // namespace single_step
