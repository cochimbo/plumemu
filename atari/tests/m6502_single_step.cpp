// Runs SingleStepTests' tests of the NMOS 6502 (https://github.com/SingleStepTests/65x02,
// its 6502/v1 folder) on plumemu's 6502 for the Atari consoles: one instruction from a
// known state, and the registers, the memory and every bus cycle it must end with. They are
// not part of plumemu: give the folder with their JSON files (a file cut short is fine: the
// tests before the cut are run). The JAM instructions, which stop the processor, are left out.
// With --cmos, its synertek65c02/v1 folder on the Lynx's 65SC02: the registers, the memory
// and the number of cycles (it does not make each cycle's access).
//
//   atari-single-step FOLDER [--cmos] [--limit N] [--verbose]
//
// The exit code is 1 if any test fails.

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <unordered_map>
#include <vector>

#include "c65sc02.h"
#include "m6502.h"

namespace {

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

struct Cycle {
    bool write;
    uint16_t address;
    uint8_t value;
};

class FlatBus : public plumatari::M6502Bus {
public:
    std::unordered_map<uint16_t, uint8_t> ram;
    std::vector<Cycle> cycles;
    uint8_t read(uint16_t a) override {
        auto it = ram.find(a);
        const uint8_t v = it == ram.end() ? 0 : it->second;
        cycles.push_back({false, a, v});
        return v;
    }
    void write(uint16_t a, uint8_t v) override {
        ram[a] = v;
        cycles.push_back({true, a, v});
    }
};

class CmosBus : public plumatari::C65SC02Bus {
public:
    std::unordered_map<uint16_t, uint8_t> ram;
    uint8_t read(uint16_t a) override {
        auto it = ram.find(a);
        return it == ram.end() ? 0 : it->second;
    }
    void write(uint16_t a, uint8_t v) override { ram[a] = v; }
};

bool runTest(const Json& t, bool verbose, bool cmos) {
    FlatBus bus;
    CmosBus cbus;
    plumatari::M6502 nmos(bus);
    plumatari::C65SC02 cmosCpu(cbus);
    if (cmos) return [&] {
        const Json* in = t.get("initial");
        const Json* out = t.get("final");
        if (!in || !out) return false;
        plumatari::C65SC02::State& s = cmosCpu.state();
        s.pc = static_cast<uint16_t>(in->num("pc"));
        s.sp = static_cast<uint8_t>(in->num("s"));
        s.a = static_cast<uint8_t>(in->num("a"));
        s.x = static_cast<uint8_t>(in->num("x"));
        s.y = static_cast<uint8_t>(in->num("y"));
        s.p = static_cast<uint8_t>(in->num("p"));
        if (const Json* r = in->get("ram"))
            for (const Json& e : r->items) cbus.ram[static_cast<uint16_t>(e.items[0].number)] = static_cast<uint8_t>(e.items[1].number);
        const int cycles = cmosCpu.step();
        std::string why;
        auto reg = [&](const char* name, long long got) {
            if (got != out->num(name)) why += std::string(" ") + name + "=" + std::to_string(got) + " not " + std::to_string(out->num(name));
        };
        reg("pc", s.pc);
        reg("s", s.sp);
        reg("a", s.a);
        reg("x", s.x);
        reg("y", s.y);
        reg("p", s.p);
        if (const Json* r = out->get("ram"))
            for (const Json& e : r->items) {
                const uint16_t a = static_cast<uint16_t>(e.items[0].number);
                if (cbus.ram[a] != static_cast<uint8_t>(e.items[1].number)) why += " ram[" + std::to_string(a) + "]=" + std::to_string(cbus.ram[a]);
            }
        if (const Json* c = t.get("cycles"); c && static_cast<int>(c->items.size()) != cycles)
            why += " cycles " + std::to_string(cycles) + " not " + std::to_string(c->items.size());
        if (!why.empty() && verbose) std::printf("%s:%s\n", t.get("name") ? t.get("name")->text.c_str() : "?", why.c_str());
        return why.empty();
    }();
    plumatari::M6502& cpu = nmos;
    const Json* in = t.get("initial");
    const Json* out = t.get("final");
    if (!in || !out) return false;
    plumatari::M6502::State& s = cpu.state();
    s.pc = static_cast<uint16_t>(in->num("pc"));
    s.sp = static_cast<uint8_t>(in->num("s"));
    s.a = static_cast<uint8_t>(in->num("a"));
    s.x = static_cast<uint8_t>(in->num("x"));
    s.y = static_cast<uint8_t>(in->num("y"));
    s.p = static_cast<uint8_t>(in->num("p"));
    if (const Json* r = in->get("ram"))
        for (const Json& e : r->items) bus.ram[static_cast<uint16_t>(e.items[0].number)] = static_cast<uint8_t>(e.items[1].number);
    cpu.step();
    std::string why;
    auto reg = [&](const char* name, long long got) {
        if (got != out->num(name)) why += std::string(" ") + name + "=" + std::to_string(got) + " not " + std::to_string(out->num(name));
    };
    reg("pc", s.pc);
    reg("s", s.sp);
    reg("a", s.a);
    reg("x", s.x);
    reg("y", s.y);
    reg("p", s.p);
    if (const Json* r = out->get("ram"))
        for (const Json& e : r->items) {
            const uint16_t a = static_cast<uint16_t>(e.items[0].number);
            if (bus.ram[a] != static_cast<uint8_t>(e.items[1].number))
                why += " ram[" + std::to_string(a) + "]=" + std::to_string(bus.ram[a]);
        }
    if (const Json* c = t.get("cycles")) {
        if (c->items.size() != bus.cycles.size()) {
            why += " cycles " + std::to_string(bus.cycles.size()) + " not " + std::to_string(c->items.size());
        } else {
            for (size_t i = 0; i < bus.cycles.size(); ++i) {
                const Json& e = c->items[i];
                const bool w = e.items[2].text == "write";
                if (bus.cycles[i].address != static_cast<uint16_t>(e.items[0].number) ||
                    bus.cycles[i].value != static_cast<uint8_t>(e.items[1].number) || bus.cycles[i].write != w) {
                    why += " cycle " + std::to_string(i);
                    break;
                }
            }
        }
    }
    if (!why.empty() && verbose) std::printf("%s:%s\n", t.get("name") ? t.get("name")->text.c_str() : "?", why.c_str());
    return why.empty();
}

}  // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        std::fprintf(stderr, "usage: atari-single-step FOLDER [--limit N] [--verbose]\n");
        return 2;
    }
    const std::string folder = argv[1];
    long limit = -1;
    bool verbose = false, cmos = false;
    for (int i = 2; i < argc; ++i) {
        if (!std::strcmp(argv[i], "--cmos")) cmos = true;
        if (!std::strcmp(argv[i], "--limit") && i + 1 < argc) limit = std::atol(argv[++i]);
        else if (!std::strcmp(argv[i], "--verbose")) verbose = true;
    }
    static const int kJams[] = {0x02, 0x12, 0x22, 0x32, 0x42, 0x52, 0x62, 0x72, 0x92, 0xB2, 0xD2, 0xF2};
    int passed = 0, failed = 0, files = 0;
    for (int op = 0; op < 256; ++op) {
        if (!cmos && std::find(std::begin(kJams), std::end(kJams), op) != std::end(kJams)) continue;
        char name[8];
        std::snprintf(name, sizeof name, "%02x.json", op);
        std::ifstream f(std::filesystem::u8path(folder) / name, std::ios::binary);
        if (!f) continue;
        ++files;
        std::stringstream ss;
        ss << f.rdbuf();
        const std::string text = ss.str();
        Parser p(text.data(), text.data() + text.size());
        int opFailed = 0;
        long n = 0;
        p.eachTest([&](const Json& t) {
            if (limit >= 0 && n++ >= limit) return;
            if (runTest(t, verbose && opFailed < 3, cmos)) ++passed;
            else ++failed, ++opFailed;
        });
        if (opFailed) std::printf("%02X: %d failed\n", op, opFailed);
    }
    std::printf("%s: %d files, %d passed, %d failed\n", cmos ? "65SC02" : "6502", files, passed, failed);
    return files == 0 || failed ? 1 : 0;
}
