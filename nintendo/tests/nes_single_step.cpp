// Runs SingleStepTests' tests of the NES's processor (https://github.com/SingleStepTests/65x02,
// its nes6502/v1 folder: the 2A03's 6502, without decimal mode) on plumnin's NES: one
// instruction from a known state, and the registers, the memory and every bus cycle it
// must end with. The console's bus is swapped for 64 KB of plain memory while they run.
// They are not part of plumemu: give the folder with their JSON files (a file cut short
// is fine: the tests before the cut are run). The JAM instructions, which stop the
// processor, are left out.
//
//   nes-single-step FOLDER [--limit N] [--verbose]
//
// The exit code is 1 if any test of an instruction that should pass fails.

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include "cpu_tracer.h"
#include "nes/nes.h"
#include "single_step_json.h"

using plumnin::Nes;
using single_step::Json;
using single_step::Parser;

namespace {

struct Cycle {
    bool write;
    uint16_t address;
    uint8_t value;
};

class Recorder : public plumnin::CpuTracer {
public:
    std::vector<Cycle> cycles;
    void instruction(uint16_t, uint16_t) override {}
    void call(uint16_t, uint16_t, bool) override {}
    void access(uint16_t address, uint8_t value, bool write) override { cycles.push_back({write, address, value}); }
};

// The instructions whose result depends on the chip (SHA, SHX, SHY, TAS's high byte, and
// the "magic" constant of ANE and LXA): their tests only count with --all.
const int kUnstable[] = {0x8B, 0x93, 0x9B, 0x9C, 0x9E, 0x9F, 0xAB};
const int kJams[] = {0x02, 0x12, 0x22, 0x32, 0x42, 0x52, 0x62, 0x72, 0x92, 0xB2, 0xD2, 0xF2};

bool runTest(Nes& nes, Recorder& rec, std::array<uint8_t, 0x10000>& mem, const Json& t, bool verbose) {
    const Json* in = t.get("initial");
    const Json* out = t.get("final");
    if (!in || !out) return false;
    mem.fill(0);
    if (const Json* r = in->get("ram"))
        for (const Json& e : r->items) mem[static_cast<uint16_t>(e.items[0].number)] = static_cast<uint8_t>(e.items[1].number);
    Nes::Cpu c;
    c.pc = static_cast<uint16_t>(in->num("pc"));
    c.sp = static_cast<uint8_t>(in->num("s"));
    c.a = static_cast<uint8_t>(in->num("a"));
    c.x = static_cast<uint8_t>(in->num("x"));
    c.y = static_cast<uint8_t>(in->num("y"));
    c.p = static_cast<uint8_t>(in->num("p"));
    nes.setCpu(c);
    rec.cycles.clear();
    nes.stepInstruction();
    const Nes::Cpu s = nes.cpu();
    std::string why;
    auto reg = [&](const char* name, long long got) {
        if (got != out->num(name)) why += std::string(" ") + name + "=" + std::to_string(got) + " not " + std::to_string(out->num(name));
    };
    reg("pc", s.pc);
    reg("s", s.sp);
    reg("a", s.a);
    reg("x", s.x);
    reg("y", s.y);
    // B and the unused bit are not flags the processor keeps: only what PHP and BRK push.
    if ((s.p | 0x30) != (out->num("p") | 0x30)) reg("p", s.p);
    if (const Json* r = out->get("ram"))
        for (const Json& e : r->items) {
            const uint16_t a = static_cast<uint16_t>(e.items[0].number);
            if (mem[a] != static_cast<uint8_t>(e.items[1].number)) why += " ram[" + std::to_string(a) + "]=" + std::to_string(mem[a]);
        }
    if (const Json* cy = t.get("cycles")) {
        if (cy->items.size() != rec.cycles.size()) {
            why += " cycles " + std::to_string(rec.cycles.size()) + " not " + std::to_string(cy->items.size());
        } else {
            for (size_t i = 0; i < rec.cycles.size(); ++i) {
                const Json& e = cy->items[i];
                const bool w = e.items[2].text == "write";
                if (rec.cycles[i].address != static_cast<uint16_t>(e.items[0].number) ||
                    rec.cycles[i].value != static_cast<uint8_t>(e.items[1].number) || rec.cycles[i].write != w) {
                    why += " cycle " + std::to_string(i);
                    break;
                }
            }
        }
    }
    if (!why.empty() && verbose) std::printf("  %s:%s\n", t.get("name") ? t.get("name")->text.c_str() : "?", why.c_str());
    return why.empty();
}

}  // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        std::fprintf(stderr, "usage: nes-single-step FOLDER [--all] [--limit N] [--verbose]\n");
        return 2;
    }
    const std::string folder = argv[1];
    long limit = -1;
    bool verbose = false, all = false;
    for (int i = 2; i < argc; ++i) {
        if (!std::strcmp(argv[i], "--limit") && i + 1 < argc) limit = std::atol(argv[++i]);
        else if (!std::strcmp(argv[i], "--verbose")) verbose = true;
        else if (!std::strcmp(argv[i], "--all")) all = true;
    }

    // An NROM cartridge, only so the console has one: the tests never see it.
    std::vector<uint8_t> rom(16 + 0x4000 + 0x2000, 0);
    const uint8_t header[16] = {'N', 'E', 'S', 0x1A, 1, 1};
    std::copy(header, header + 16, rom.begin());
    Nes nes;
    std::string error;
    if (!nes.loadRomData(rom, &error)) {
        std::fprintf(stderr, "%s\n", error.c_str());
        return 2;
    }
    static std::array<uint8_t, 0x10000> mem;
    Recorder rec;
    nes.setFlatMemory(mem.data());
    nes.setTracer(&rec);
    nes.holdInterrupts(true);

    int passed = 0, failed = 0, unexpected = 0, files = 0;
    for (int op = 0; op < 256; ++op) {
        if (std::find(std::begin(kJams), std::end(kJams), op) != std::end(kJams)) continue;
        const bool stable = std::find(std::begin(kUnstable), std::end(kUnstable), op) == std::end(kUnstable);
        if (!stable && !all) continue;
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
            if (runTest(nes, rec, mem, t, verbose && opFailed < 3)) ++passed;
            else ++failed, ++opFailed;
        });
        if (opFailed) {
            std::printf("%02X: %d failed%s\n", op, opFailed, stable ? "" : " (depends on the chip)");
            if (stable) unexpected += opFailed;
        }
    }
    std::printf("NES 6502: %d files, %d passed, %d failed\n", files, passed, failed);
    return files == 0 || unexpected ? 1 : 0;
}
