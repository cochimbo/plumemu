// Runs SingleStepTests' tests of the Game Boy's processor (https://github.com/SingleStepTests/sm83,
// its v1 folder) on plumnin's Game Boy: one instruction from a known state, and the
// registers, the memory and the number of M-cycles it must end with. The console's bus is
// swapped for 64 KB of plain memory while they run. They are not part of plumemu: give the
// folder with their JSON files (a file cut short is fine: the tests before the cut are run).
//
//   gb-single-step FOLDER [--limit N] [--verbose]
//
// STOP (10) and HALT (76) are left out: their tests stop the processor in a way of their
// own (HALT runs three cycles, STOP takes one byte), not what the console does with them.
//
// The exit code is 1 if any test fails.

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

#include "gb/gb.h"
#include "single_step_json.h"

using plumnin::GameBoy;
using single_step::Json;
using single_step::Parser;

namespace {

bool runTest(GameBoy& gb, std::array<uint8_t, 0x10000>& mem, const Json& t, bool verbose) {
    const Json* in = t.get("initial");
    const Json* out = t.get("final");
    if (!in || !out) return false;
    mem.fill(0);
    if (const Json* r = in->get("ram"))
        for (const Json& e : r->items) mem[static_cast<uint16_t>(e.items[0].number)] = static_cast<uint8_t>(e.items[1].number);
    GameBoy::Cpu c;
    auto u8 = [](const Json& j, const char* k) { return static_cast<uint8_t>(j.num(k)); };
    c.a = u8(*in, "a"), c.f = u8(*in, "f"), c.b = u8(*in, "b"), c.c = u8(*in, "c");
    c.d = u8(*in, "d"), c.e = u8(*in, "e"), c.h = u8(*in, "h"), c.l = u8(*in, "l");
    c.sp = static_cast<uint16_t>(in->num("sp"));
    c.pc = static_cast<uint16_t>(in->num("pc"));
    c.ime = in->num("ime") != 0;
    gb.setCpu(c);
    const uint64_t before = gb.cycleCount();
    gb.stepInstruction();
    const uint64_t cycles = gb.cycleCount() - before;
    const GameBoy::Cpu s = gb.cpu();
    std::string why;
    auto reg = [&](const char* name, long long got) {
        if (got != out->num(name)) {
            char b[64];
            std::snprintf(b, sizeof b, " %s=%llX not %llX", name, got, out->num(name));
            why += b;
        }
    };
    reg("a", s.a), reg("f", s.f), reg("b", s.b), reg("c", s.c), reg("d", s.d), reg("e", s.e), reg("h", s.h);
    reg("l", s.l), reg("sp", s.sp), reg("pc", s.pc), reg("ime", s.ime);
    if (const Json* r = out->get("ram"))
        for (const Json& e : r->items) {
            const uint16_t a = static_cast<uint16_t>(e.items[0].number);
            if (mem[a] != static_cast<uint8_t>(e.items[1].number)) {
                char b[48];
                std::snprintf(b, sizeof b, " ram[%04X]=%02X", a, mem[a]);
                why += b;
            }
        }
    if (const Json* cy = t.get("cycles"); cy && cy->items.size() != cycles)
        why += " cycles " + std::to_string(cycles) + " not " + std::to_string(cy->items.size());
    if (!why.empty() && verbose) std::printf("  %s:%s\n", t.get("name") ? t.get("name")->text.c_str() : "?", why.c_str());
    return why.empty();
}

}  // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        std::fprintf(stderr, "usage: gb-single-step FOLDER [--limit N] [--verbose]\n");
        return 2;
    }
    const std::filesystem::path folder = std::filesystem::u8path(argv[1]);
    long limit = -1;
    bool verbose = false;
    for (int i = 2; i < argc; ++i) {
        if (!std::strcmp(argv[i], "--limit") && i + 1 < argc) limit = std::atol(argv[++i]);
        else if (!std::strcmp(argv[i], "--verbose")) verbose = true;
    }
    // A cartridge with nothing on it, only so the console has one: the tests never see it.
    std::vector<uint8_t> rom(0x8000, 0);
    GameBoy gb;
    std::string error;
    if (!gb.loadRomData(rom, &error)) {
        std::fprintf(stderr, "%s\n", error.c_str());
        return 2;
    }
    static std::array<uint8_t, 0x10000> mem;
    gb.setFlatMemory(mem.data());

    std::vector<std::filesystem::path> files;
    std::error_code ec;
    for (const auto& e : std::filesystem::directory_iterator(folder, ec))
        if (e.path().extension() == ".json" && e.path().stem() != "10" && e.path().stem() != "76")
            files.push_back(e.path());
    std::sort(files.begin(), files.end());
    long passed = 0, failed = 0;
    for (const auto& path : files) {
        std::ifstream f(path, std::ios::binary);
        std::stringstream ss;
        ss << f.rdbuf();
        const std::string text = ss.str();
        Parser p(text.data(), text.data() + text.size());
        long n = 0, fileFailed = 0;
        p.eachTest([&](const Json& t) {
            if (limit >= 0 && n++ >= limit) return;
            if (runTest(gb, mem, t, verbose && fileFailed < 3)) ++passed;
            else ++failed, ++fileFailed;
        });
        if (fileFailed) std::printf("%s: %ld failed\n", path.stem().string().c_str(), fileFailed);
    }
    std::printf("SM83: %zu files, %ld passed, %ld failed\n", files.size(), passed, failed);
    return files.empty() || failed ? 1 : 0;
}
