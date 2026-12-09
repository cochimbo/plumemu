// Runs SingleStepTests' tests of the HuC6280 (https://github.com/SingleStepTests/HuC6280, its
// v1 folder, made with Mesen) on the PC Engine's processor: one instruction from a known
// state (the registers and the eight MPRs), and the registers, the memory and the number of
// cycles it must end with. Memory is a flat 2 MB, reached through the MPRs. They are not
// part of plumemu: give the folder with their .json.bin files (a file cut short is fine:
// the tests before the cut are run).
//
//   huc6280-single-step FOLDER [--limit N] [--verbose]
//
// The exit code is 1 if any test of an instruction that should pass fails.

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include "huc6280.h"

namespace {

class FlatBus : public plumpce::HuC6280Bus {
public:
    std::vector<uint8_t> mem = std::vector<uint8_t>(0x200000, 0);
    std::vector<uint32_t> touched;
    uint8_t read(uint32_t a) override { return mem[a & 0x1FFFFF]; }
    void write(uint32_t a, uint8_t v) override {
        mem[a & 0x1FFFFF] = v;
        touched.push_back(a & 0x1FFFFF);
    }
    void clear() {
        for (uint32_t a : touched) mem[a] = 0;
        touched.clear();
    }
};

// The binary format (its transcode_json.py says how it is laid out), read as far as the
// file goes.
class Reader {
public:
    Reader(const std::vector<uint8_t>& d) : d_(d) {}
    bool ok(size_t n) const { return p_ + n <= d_.size(); }
    uint32_t u32() {
        uint32_t v = 0;
        for (int i = 0; i < 4; ++i) v |= static_cast<uint32_t>(d_[p_ + i]) << (8 * i);
        p_ += 4;
        return v;
    }
    uint16_t u16() {
        const uint16_t v = static_cast<uint16_t>(d_[p_] | d_[p_ + 1] << 8);
        p_ += 2;
        return v;
    }
    uint8_t u8() { return d_[p_++]; }
    void skip(size_t n) { p_ += n; }
    size_t pos() const { return p_; }
    void seek(size_t p) { p_ = p; }

private:
    const std::vector<uint8_t>& d_;
    size_t p_ = 0;
};

struct CpuState {
    uint8_t a, x, y, s, p;
    uint16_t pc;
    uint8_t mpr[8];
    std::vector<std::pair<uint32_t, uint8_t>> ram;
};

struct Test {
    std::string name;
    CpuState initial, final;
    uint32_t cycles = 0;
    uint32_t opcode = 0;
};

bool readState(Reader& r, CpuState& s) {
    if (!r.ok(4)) return false;
    const size_t start = r.pos();
    const uint32_t size = r.u32();
    if (!r.ok(size - 4)) return false;
    s.a = r.u8(), s.x = r.u8(), s.y = r.u8(), s.s = r.u8(), s.p = r.u8();
    s.pc = r.u16();
    for (auto& m : s.mpr) m = r.u8();
    const uint32_t n = r.u32();
    s.ram.clear();
    for (uint32_t i = 0; i < n; ++i) {
        const uint32_t a = r.u32();
        s.ram.emplace_back(a, r.u8());
    }
    r.seek(start + size);
    return true;
}

bool readTest(Reader& r, Test& t) {
    if (!r.ok(4)) return false;
    const size_t start = r.pos();
    const uint32_t size = r.u32();
    if (!r.ok(size - 4)) return false;
    char name[51] = {};
    for (int i = 0; i < 50; ++i) name[i] = static_cast<char>(r.u8());
    t.name = name;
    while (!t.name.empty() && (t.name.back() == ' ' || t.name.back() == '\0')) t.name.pop_back();
    t.opcode = r.u32();
    if (!readState(r, t.initial) || !readState(r, t.final)) return false;
    t.cycles = r.u32();
    r.seek(start + size);
    return true;
}

// The hardware page (0x1FE000-0x1FFFFF: the video chips, the PSG, the timer, the pads,
// the interrupt controller) is RAM to these tests but not to the processor, which keeps its
// timer and interrupt registers and adds a cycle on the video chips: such tests are left out.
// So are those the generator cut short (a block transfer whose memory is listed only up to
// 500 bytes, and whose last ones are then wrong), and TMA with no bit set, which reads
// whatever was last on the chip's internal bus.
bool leftOut(const Test& t) {
    if (t.final.ram.size() >= 499 || t.initial.ram.size() >= 499) return true;
    if (t.opcode == 0x43 && t.initial.ram.size() >= 2) {
        for (const auto& [a, v] : t.initial.ram)
            if (a == ((static_cast<uint32_t>(t.initial.mpr[(t.initial.pc + 1) >> 13 & 7]) << 13) | ((t.initial.pc + 1) & 0x1FFF)))
                return v == 0;
    }
    return false;
}

bool touchesHardware(const Test& t) {
    // ST0, ST1 and ST2 write to the VDC, with its extra cycle.
    if (t.opcode == 0x03 || t.opcode == 0x13 || t.opcode == 0x23) return true;
    for (const auto* list : {&t.initial.ram, &t.final.ram})
        for (const auto& [a, v] : *list)
            if ((a & 0x1FFFFF) >= 0x1FE000) return true;
    return false;
}

bool runTest(FlatBus& bus, const Test& t, bool verbose) {
    bus.clear();
    for (const auto& [a, v] : t.initial.ram) {
        bus.mem[a & 0x1FFFFF] = v;
        bus.touched.push_back(a & 0x1FFFFF);
    }
    plumpce::HuC6280 cpu(bus);
    auto& s = cpu.state();
    s.a = t.initial.a, s.x = t.initial.x, s.y = t.initial.y, s.s = t.initial.s, s.p = t.initial.p;
    s.pc = t.initial.pc;
    std::copy(std::begin(t.initial.mpr), std::end(t.initial.mpr), s.mpr);
    s.fast = 1;
    cpu.step();
    std::string why;
    auto reg = [&](const char* name, long got, long want) {
        if (got != want) {
            char b[64];
            std::snprintf(b, sizeof b, " %s=%lX not %lX", name, got, want);
            why += b;
        }
    };
    const CpuState& f = t.final;
    reg("a", s.a, f.a), reg("x", s.x, f.x), reg("y", s.y, f.y), reg("s", s.s, f.s), reg("p", s.p, f.p);
    reg("pc", s.pc, f.pc);
    for (int i = 0; i < 8; ++i)
        if (s.mpr[i] != f.mpr[i]) reg("mpr", s.mpr[i], f.mpr[i]);
    for (const auto& [a, v] : f.ram)
        if (bus.mem[a & 0x1FFFFF] != v) {
            char b[48];
            std::snprintf(b, sizeof b, " ram[%06X]=%02X not %02X", a, bus.mem[a & 0x1FFFFF], v);
            why += b;
        }
    reg("cycles", cpu.lastCycles(), static_cast<long>(t.cycles));
    if (!why.empty() && verbose) std::printf("  %s:%s\n", t.name.c_str(), why.c_str());
    return why.empty();
}

}  // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        std::fprintf(stderr, "usage: huc6280-single-step FOLDER [--limit N] [--verbose]\n");
        return 2;
    }
    const std::filesystem::path folder = std::filesystem::u8path(argv[1]);
    long limit = -1;
    bool verbose = false;
    for (int i = 2; i < argc; ++i) {
        if (!std::strcmp(argv[i], "--limit") && i + 1 < argc) limit = std::atol(argv[++i]);
        else if (!std::strcmp(argv[i], "--verbose")) verbose = true;
    }
    FlatBus bus;
    long passed = 0, failed = 0, files = 0, skipped = 0;
    for (int op = 0; op < 256; ++op) {
        char name[16];
        std::snprintf(name, sizeof name, "%02x.json.bin", op);
        std::ifstream f(folder / name, std::ios::binary);
        if (!f) continue;
        ++files;
        const std::vector<uint8_t> data((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
        Reader r(data);
        if (!r.ok(4)) continue;
        const uint32_t count = r.u32();
        long opFailed = 0;
        Test t;
        for (uint32_t i = 0; i < count && (limit < 0 || i < static_cast<uint32_t>(limit)) && readTest(r, t); ++i) {
            if (touchesHardware(t) || leftOut(t)) ++skipped;
            else if (runTest(bus, t, verbose && opFailed < 3)) ++passed;
            else ++failed, ++opFailed;
        }
        if (opFailed) std::printf("%02X: %ld failed\n", op, opFailed);
    }
    std::printf("HuC6280: %ld files, %ld passed, %ld failed, %ld left out\n", files, passed, failed,
                skipped);
    return files == 0 || failed ? 1 : 0;
}
