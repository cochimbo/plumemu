#include "bot.h"

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>

#include "pad_names.h"

namespace plumemu {
namespace mcp {

namespace {

bool number(const Json& v, long long* out) {
    if (v.isNumber()) {
        *out = v.asInt();
        return true;
    }
    if (!v.isString() || v.asString().empty()) return false;
    std::string s = v.asString();
    int base = 10;
    if (s[0] == '$') s = s.substr(1), base = 16;
    else if (s.size() > 2 && s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) s = s.substr(2), base = 16;
    char* end = nullptr;
    const long long n = std::strtoll(s.c_str(), &end, base);
    if (end == s.c_str() || *end) return false;
    *out = n;
    return true;
}

int varIndex(const BotSpec& spec, const std::string& name) {
    for (size_t i = 0; i < spec.vars.size(); ++i)
        if (spec.vars[i].name == name) return static_cast<int>(i);
    return -1;
}

}  // namespace

bool BotSpec::parse(const Json& json, BotSpec* out, std::string* error) {
    BotSpec spec;
    auto fail = [&](const std::string& why) {
        if (error) *error = why;
        return false;
    };
    if (!json.isObject()) return fail("a bot is an object with vars and rules");
    for (const auto& m : json["vars"].members()) {
        Var v;
        v.name = m.first;
        long long n = 0;
        if (!number(m.second["address"], &n) || n < 0) return fail("var '" + m.first + "' needs an address");
        v.address = static_cast<uint32_t>(n);
        v.size = static_cast<int>(m.second.has("size") ? m.second["size"].asInt() : 1);
        if (v.size < 1 || v.size > 4) return fail("var '" + m.first + "': size is 1-4 bytes");
        v.bigEndian = m.second["big_endian"].asBool(false);
        v.isSigned = m.second["signed"].asBool(false);
        spec.vars.push_back(v);
    }
    if (!json["rules"].isArray() || json["rules"].size() == 0) return fail("rules must be a list with at least one rule");
    int ruleNo = 0;
    for (const Json& r : json["rules"].items()) {
        ++ruleNo;
        const std::string where = "rule " + std::to_string(ruleNo) + ": ";
        Rule rule;
        std::vector<std::string> names;
        for (const Json& b : r["press"].items()) names.push_back(b.asString());
        std::string bad;
        if (!pressButtons(rule.press, names, &bad)) return fail(where + "'" + bad + "' is not a button");
        if (names.empty()) return fail(where + "press needs at least one button");
        for (const Json& c : r["when"].items()) {
            Condition cond;
            cond.var = varIndex(spec, c["var"].asString());
            if (cond.var < 0) return fail(where + "unknown var '" + c["var"].asString() + "'");
            const std::string op = c["op"].asString();
            if (op == "==") cond.op = Op::Eq;
            else if (op == "!=") cond.op = Op::Ne;
            else if (op == "<") cond.op = Op::Lt;
            else if (op == "<=") cond.op = Op::Le;
            else if (op == ">") cond.op = Op::Gt;
            else if (op == ">=") cond.op = Op::Ge;
            else if (op == "&") cond.op = Op::BitsSet;
            else if (op == "!&") cond.op = Op::BitsClear;
            else return fail(where + "op is one of == != < <= > >= & !&");
            if (c.has("var2")) {
                cond.var2 = varIndex(spec, c["var2"].asString());
                if (cond.var2 < 0) return fail(where + "unknown var '" + c["var2"].asString() + "'");
                if (c.has("offset") && !number(c["offset"], &cond.value)) return fail(where + "offset is a number");
            } else if (!number(c["value"], &cond.value)) {
                return fail(where + "a condition needs value or var2");
            }
            rule.when.push_back(cond);
        }
        rule.every = r.has("every") ? r["every"].asInt() : 0;
        rule.forFrames = r.has("for") ? r["for"].asInt() : 1;
        rule.chance = static_cast<int>(r.has("chance") ? r["chance"].asInt() : 100);
        if (rule.every < 0 || rule.forFrames < 1 || rule.chance < 0 || rule.chance > 100) return fail(where + "every >= 0, for >= 1, chance 0-100");
        spec.rules.push_back(std::move(rule));
    }
    *out = std::move(spec);
    return true;
}

plum::PadState BotController::next(plum::ConsoleBase& console) {
    // The variables, read once.
    values_.assign(spec_.vars.size(), 0);
    for (size_t i = 0; i < spec_.vars.size(); ++i) {
        const BotSpec::Var& v = spec_.vars[i];
        uint8_t b[4] = {0, 0, 0, 0};
        if (console.readAchievementsMemory(v.address, b, static_cast<uint32_t>(v.size)) != static_cast<uint32_t>(v.size)) continue;
        uint32_t n = 0;
        for (int k = 0; k < v.size; ++k) n = v.bigEndian ? (n << 8 | b[k]) : (n | static_cast<uint32_t>(b[k]) << (8 * k));
        long long value = n;
        if (v.isSigned && v.size < 4 && (n & (1u << (8 * v.size - 1)))) value = static_cast<long long>(n) - (1ll << (8 * v.size));
        else if (v.isSigned && v.size == 4) value = static_cast<int32_t>(n);
        values_[i] = value;
    }
    const uint64_t frame = console.frames();
    plum::PadState pad;
    for (const BotSpec::Rule& rule : spec_.rules) {
        bool holds = true;
        for (const BotSpec::Condition& c : rule.when) {
            const long long a = values_[static_cast<size_t>(c.var)];
            const long long b = c.var2 >= 0 ? values_[static_cast<size_t>(c.var2)] + c.value : c.value;
            switch (c.op) {
                case BotSpec::Op::Eq: holds = a == b; break;
                case BotSpec::Op::Ne: holds = a != b; break;
                case BotSpec::Op::Lt: holds = a < b; break;
                case BotSpec::Op::Le: holds = a <= b; break;
                case BotSpec::Op::Gt: holds = a > b; break;
                case BotSpec::Op::Ge: holds = a >= b; break;
                case BotSpec::Op::BitsSet: holds = (a & b) != 0; break;
                case BotSpec::Op::BitsClear: holds = (a & b) == 0; break;
            }
            if (!holds) break;
        }
        if (!holds) continue;
        if (rule.every > 0 && static_cast<long>(frame % static_cast<uint64_t>(rule.every)) >= rule.forFrames) continue;
        if (rule.chance < 100) {
            rng_ = rng_ * 1103515245u + 12345u;
            if (static_cast<int>((rng_ >> 16) % 100) >= rule.chance) continue;
        }
        for (const std::string& n : pressedButtons(rule.press)) pressButtons(pad, {n}, nullptr);
    }
    last_ = pad;
    return pad;
}

}  // namespace mcp

namespace mcp {

std::unique_ptr<BotController> loadBotFile(const std::string& path, std::string* error) {
    std::ifstream in(std::filesystem::u8path(path), std::ios::binary);
    if (!in) {
        if (error) *error = "cannot read " + path;
        return nullptr;
    }
    std::stringstream text;
    text << in.rdbuf();
    Json json;
    BotSpec spec;
    std::string why;
    if (!Json::parse(text.str(), &json, &why) || !BotSpec::parse(json, &spec, &why)) {
        if (error) *error = why;
        return nullptr;
    }
    std::string name = std::filesystem::u8path(path).filename().u8string();
    for (const char* ext : {".bot.json", ".json"}) {
        const std::string e = ext;
        if (name.size() > e.size() && name.compare(name.size() - e.size(), e.size(), e) == 0) {
            name.resize(name.size() - e.size());
            break;
        }
    }
    return std::make_unique<BotController>(name, std::move(spec));
}

}  // namespace mcp
}  // namespace plumemu
