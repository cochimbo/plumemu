// Runs SingleStepTests' tests of the Z80 (https://github.com/SingleStepTests/z80, its v1
// folder) on plumemu's Z80, the one the Sega consoles, the ColecoVision, the MSX and the
// Neo Geo share: one instruction from a known state, and the registers (the undocumented
// flags and MEMPTR included), the memory, the ports it writes and the number of cycles it
// must end with. They are not part of plumemu: give the folder with their JSON files (a
// file cut short is fine: the tests before the cut are run).
//
//   z80-single-step FOLDER [--limit N] [--verbose] [--allow-failures N]
//
// The exit code is 1 if more tests fail than --allow-failures (0 by default).

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <unordered_map>
#include <vector>

#include "core/z80.h"
#include "single_step_json.h"

using single_step::Json;
using single_step::Parser;

namespace {

struct Port {
    uint16_t address;
    uint8_t value;
    bool write;
};

class FlatBus : public plumsg::Z80Bus {
public:
    std::unordered_map<uint16_t, uint8_t> ram;
    std::vector<Port> reads;   // what the test says IN gets, in order
    std::vector<Port> writes;  // what OUT did
    size_t nextRead = 0;
    uint8_t read(uint16_t a) override {
        auto it = ram.find(a);
        return it == ram.end() ? 0 : it->second;
    }
    void write(uint16_t a, uint8_t v) override { ram[a] = v; }
    uint8_t in(uint16_t port) override {
        if (nextRead < reads.size()) return reads[nextRead++].value;
        (void)port;
        return 0xFF;
    }
    void out(uint16_t port, uint8_t v) override { writes.push_back({port, v, true}); }
};

uint16_t u16(const Json& j, const char* key) { return static_cast<uint16_t>(j.num(key)); }
uint8_t u8(const Json& j, const char* key) { return static_cast<uint8_t>(j.num(key)); }

bool runTest(const Json& t, bool verbose, std::string* why) {
    const Json* in = t.get("initial");
    const Json* out = t.get("final");
    if (!in || !out) return false;
    FlatBus bus;
    plumsg::Z80 cpu(bus);
    cpu.af.b.h = u8(*in, "a"), cpu.af.b.l = u8(*in, "f");
    cpu.bc.b.h = u8(*in, "b"), cpu.bc.b.l = u8(*in, "c");
    cpu.de.b.h = u8(*in, "d"), cpu.de.b.l = u8(*in, "e");
    cpu.hl.b.h = u8(*in, "h"), cpu.hl.b.l = u8(*in, "l");
    cpu.ix.w = u16(*in, "ix"), cpu.iy.w = u16(*in, "iy");
    cpu.af2.w = u16(*in, "af_"), cpu.bc2.w = u16(*in, "bc_"), cpu.de2.w = u16(*in, "de_"), cpu.hl2.w = u16(*in, "hl_");
    cpu.sp = u16(*in, "sp"), cpu.pc = u16(*in, "pc"), cpu.wz = u16(*in, "wz");
    cpu.i = u8(*in, "i"), cpu.r = u8(*in, "r");
    cpu.iff1 = in->num("iff1") != 0, cpu.iff2 = in->num("iff2") != 0;
    cpu.im = static_cast<int>(in->num("im"));
    cpu.setQ(u8(*in, "q"));
    if (const Json* r = in->get("ram"))
        for (const Json& e : r->items) bus.ram[static_cast<uint16_t>(e.items[0].number)] = static_cast<uint8_t>(e.items[1].number);
    std::vector<Port> expectedWrites;
    if (const Json* p = t.get("ports"))
        for (const Json& e : p->items) {
            const Port port{static_cast<uint16_t>(e.items[0].number), static_cast<uint8_t>(e.items[1].number),
                            e.items[2].text == "w"};
            (port.write ? expectedWrites : bus.reads).push_back(port);
        }

    const int cycles = cpu.step();

    auto reg = [&](const char* name, long long got) {
        if (got != out->num(name)) {
            char b[64];
            std::snprintf(b, sizeof b, " %s=%llX not %llX", name, got, out->num(name));
            *why += b;
        }
    };
    reg("a", cpu.af.b.h), reg("f", cpu.af.b.l), reg("b", cpu.bc.b.h), reg("c", cpu.bc.b.l);
    reg("d", cpu.de.b.h), reg("e", cpu.de.b.l), reg("h", cpu.hl.b.h), reg("l", cpu.hl.b.l);
    reg("ix", cpu.ix.w), reg("iy", cpu.iy.w), reg("sp", cpu.sp), reg("pc", cpu.pc), reg("wz", cpu.wz);
    reg("af_", cpu.af2.w), reg("bc_", cpu.bc2.w), reg("de_", cpu.de2.w), reg("hl_", cpu.hl2.w);
    reg("q", cpu.q()), reg("i", cpu.i), reg("r", cpu.r), reg("iff1", cpu.iff1), reg("iff2", cpu.iff2), reg("im", cpu.im);
    if (const Json* r = out->get("ram"))
        for (const Json& e : r->items) {
            const uint16_t a = static_cast<uint16_t>(e.items[0].number);
            if (bus.ram[a] != static_cast<uint8_t>(e.items[1].number)) {
                char b[48];
                std::snprintf(b, sizeof b, " ram[%04X]=%02X", a, bus.ram[a]);
                *why += b;
            }
        }
    if (bus.writes.size() != expectedWrites.size()) {
        *why += " " + std::to_string(bus.writes.size()) + " port writes";
    } else {
        for (size_t i = 0; i < bus.writes.size(); ++i)
            if (bus.writes[i].address != expectedWrites[i].address || bus.writes[i].value != expectedWrites[i].value)
                *why += " port write " + std::to_string(i);
    }
    if (const Json* c = t.get("cycles"); c && static_cast<int>(c->items.size()) != cycles)
        *why += " cycles " + std::to_string(cycles) + " not " + std::to_string(c->items.size());
    if (!why->empty() && verbose) std::printf("  %s:%s\n", t.get("name") ? t.get("name")->text.c_str() : "?", why->c_str());
    return why->empty();
}

}  // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        std::fprintf(stderr, "usage: z80-single-step FOLDER [--limit N] [--verbose] [--allow-failures N]\n");
        return 2;
    }
    const std::filesystem::path folder = std::filesystem::u8path(argv[1]);
    long limit = -1, allowed = 0;
    bool verbose = false;
    for (int i = 2; i < argc; ++i) {
        if (!std::strcmp(argv[i], "--limit") && i + 1 < argc) limit = std::atol(argv[++i]);
        else if (!std::strcmp(argv[i], "--allow-failures") && i + 1 < argc) allowed = std::atol(argv[++i]);
        else if (!std::strcmp(argv[i], "--verbose")) verbose = true;
    }
    std::vector<std::filesystem::path> files;
    std::error_code ec;
    for (const auto& e : std::filesystem::directory_iterator(folder, ec))
        if (e.path().extension() == ".json") files.push_back(e.path());
    std::sort(files.begin(), files.end());
    long passed = 0, failed = 0;
    // Which register or check fails, over every test: what to look at first.
    std::map<std::string, long> reasons;
    for (const auto& path : files) {
        std::ifstream f(path, std::ios::binary);
        std::stringstream ss;
        ss << f.rdbuf();
        const std::string text = ss.str();
        Parser p(text.data(), text.data() + text.size());
        long n = 0, fileFailed = 0;
        std::string first;
        p.eachTest([&](const Json& t) {
            if (limit >= 0 && n++ >= limit) return;
            std::string why;
            if (runTest(t, verbose && fileFailed < 3, &why)) {
                ++passed;
                return;
            }
            ++failed;
            if (!fileFailed++) first = why;
            std::istringstream words(why);
            for (std::string w; words >> w;)
                if (w.find('=') != std::string::npos) ++reasons[w.substr(0, w.find('='))];
                else if (w == "cycles" || w == "port") ++reasons[w];
        });
        if (fileFailed) std::printf("%s: %ld failed (first:%s)\n", path.stem().string().c_str(), fileFailed, first.c_str());
    }
    if (!reasons.empty()) {
        std::printf("what differs:");
        for (const auto& [what, count] : reasons) std::printf(" %s %ld", what.c_str(), count);
        std::printf("\n");
    }
    std::printf("Z80: %zu files, %ld passed, %ld failed\n", files.size(), passed, failed);
    return files.empty() || failed > allowed ? 1 : 0;
}
