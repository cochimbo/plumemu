// Runs SingleStepTests' tests of the ARM7TDMI (https://github.com/SingleStepTests/ARM7TDMI,
// its v1 folder, made with NanoBoyAdvance) on the Game Boy Advance's processor: one
// instruction from a known state (the registers of every mode, CPSR, the SPSRs and the two
// instructions in the pipeline), and the registers, the pipeline and the writes it must end
// with. Reads get what the test's list of bus transactions says. They are not part of
// plumemu: give the folder with their .json.bin files (a file cut short is fine: the tests
// before the cut are run).
//
//   gba-single-step FOLDER [--only NAME] [--limit N] [--verbose [--verbose]]
//
// Instructions ARM's manual calls UNPREDICTABLE (or UNDEFINED, Thumb's B with condition
// 1110) are not run, as each emulator does something of its own there. The PC is compared
// without its low bits and the PSRs without their reserved bits: see runTest.
//
// The exit code is 1 if any test that is run fails.

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <string>
#include <vector>

#include "gba/gba_cpu.h"

using plumnin::gba::Arm7;

namespace {

struct Transaction {
    uint32_t kind, size, addr, data;  // kind: 0 fetch, 1 read, 2 write
};

struct State {
    uint32_t r[16], fiq[7], svc[2], abt[2], irq[2], und[2], cpsr, spsr[5], pipeline[2], access;
};

struct Test {
    State initial, final;
    std::vector<Transaction> transactions;
    uint32_t opcode = 0;
};

class Reader {
public:
    explicit Reader(const std::vector<uint8_t>& d) : d_(d) {}
    bool ok(size_t n) const { return p_ + n <= d_.size(); }
    uint32_t u32() {
        uint32_t v = 0;
        for (int i = 0; i < 4; ++i) v |= static_cast<uint32_t>(d_[p_ + i]) << (8 * i);
        p_ += 4;
        return v;
    }
    size_t pos() const { return p_; }
    void seek(size_t p) { p_ = p; }

private:
    const std::vector<uint8_t>& d_;
    size_t p_ = 0;
};

bool readState(Reader& r, State& s) {
    const size_t start = r.pos();
    if (!r.ok(8)) return false;
    const uint32_t size = r.u32();
    if (!r.ok(size - 4)) return false;
    r.u32();
    uint32_t v[40];
    for (auto& x : v) x = r.u32();
    std::copy(v, v + 16, s.r);
    std::copy(v + 16, v + 23, s.fiq);
    std::copy(v + 23, v + 25, s.svc);
    std::copy(v + 25, v + 27, s.abt);
    std::copy(v + 27, v + 29, s.irq);
    std::copy(v + 29, v + 31, s.und);
    s.cpsr = v[31];
    std::copy(v + 32, v + 37, s.spsr);
    s.pipeline[0] = v[37], s.pipeline[1] = v[38];
    s.access = v[39];
    r.seek(start + size);
    return true;
}

bool readTest(Reader& r, Test& t) {
    const size_t start = r.pos();
    if (!r.ok(4)) return false;
    const uint32_t size = r.u32();
    if (!r.ok(size - 4)) return false;
    if (!readState(r, t.initial) || !readState(r, t.final)) return false;
    const size_t trStart = r.pos();
    const uint32_t trSize = r.u32();
    r.u32();
    const uint32_t n = r.u32();
    t.transactions.clear();
    for (uint32_t i = 0; i < n; ++i) {
        Transaction x;
        x.kind = r.u32(), x.size = r.u32(), x.addr = r.u32(), x.data = r.u32();
        r.u32(), r.u32();  // the cycle and the access kind
        t.transactions.push_back(x);
    }
    r.seek(trStart + trSize);
    r.u32(), r.u32();
    t.opcode = r.u32();
    r.seek(start + size);
    return true;
}

class TestBus : public plumnin::gba::Bus {
public:
    const std::vector<Transaction>* list = nullptr;
    std::vector<Transaction> writes;
    bool lookup(uint32_t kind, uint32_t addr, uint32_t size, uint32_t& data) const {
        for (const Transaction& t : *list)
            if (t.kind == kind && t.size == size && (t.addr & ~(size - 1)) == (addr & ~(size - 1))) {
                data = t.data;
                return true;
            }
        return false;
    }
    uint32_t find(uint32_t kind, uint32_t addr, uint32_t size) const {
        uint32_t data;
        if (lookup(kind, addr, size, data)) return data;
        // Not in the list: an instruction fetch gives its address, as the tests' memory does.
        return kind == 0 ? addr : 0;
    }
    // A byte the tests list as a wider read (LDRSH from an odd address, which loads one
    // sign-extended byte: the list has the halfword around it) comes from its lane.
    uint8_t findByte(uint32_t addr) const {
        uint32_t data;
        if (lookup(1, addr, 1, data)) return static_cast<uint8_t>(data);
        if (lookup(1, addr, 2, data)) return static_cast<uint8_t>(data >> (8 * (addr & 1)));
        if (lookup(1, addr, 4, data)) return static_cast<uint8_t>(data >> (8 * (addr & 3)));
        return 0;
    }
    uint32_t read32(uint32_t a, bool) override { return find(1, a, 4); }
    uint16_t read16(uint32_t a, bool) override { return static_cast<uint16_t>(find(1, a, 2)); }
    uint8_t read8(uint32_t a, bool) override { return findByte(a); }
    void write32(uint32_t a, uint32_t v, bool) override { writes.push_back({2, 4, a, v}); }
    void write16(uint32_t a, uint16_t v, bool) override { writes.push_back({2, 2, a, v}); }
    void write8(uint32_t a, uint8_t v, bool) override { writes.push_back({2, 1, a, v}); }
    uint32_t fetch32(uint32_t a, bool) override { return find(0, a, 4); }
    uint16_t fetch16(uint32_t a, bool) override { return static_cast<uint16_t>(find(0, a, 2)); }
    void idle(int) override {}
    bool softwareInterrupt(uint8_t) override { return false; }
};

// The SPSRs in the tests' order: FIQ, supervisor, abort, IRQ, undefined.
const uint32_t kSpsrModes[5] = {Arm7::Fiq, Arm7::Supervisor, Arm7::Abort, Arm7::Irq, Arm7::Undefined};

// R holds the user bank (r8-r14 included, whatever the mode) and R_fiq, R_svc... each
// mode's own registers, those of the mode it runs in too.
void load(Arm7& cpu, const State& s) {
    cpu.setCpsr(Arm7::System | 0xC0);
    for (int i = 0; i < 15; ++i) cpu.setReg(i, s.r[i]);
    auto bank = [&](uint32_t mode, const uint32_t* r13r14, uint32_t spsr) {
        cpu.setCpsr(mode | 0xC0);
        cpu.setReg(13, r13r14[0]);
        cpu.setReg(14, r13r14[1]);
        cpu.setSpsr(spsr);
    };
    cpu.setCpsr(Arm7::Fiq | 0xC0);
    for (int i = 0; i < 7; ++i) cpu.setReg(8 + i, s.fiq[i]);
    cpu.setSpsr(s.spsr[0]);
    bank(Arm7::Supervisor, s.svc, s.spsr[1]);
    bank(Arm7::Abort, s.abt, s.spsr[2]);
    bank(Arm7::Irq, s.irq, s.spsr[3]);
    bank(Arm7::Undefined, s.und, s.spsr[4]);
    cpu.setCpsr(s.cpsr);
}

// What a register of `mode` should hold, in the tests' layout.
uint32_t expected(const State& s, uint32_t mode, int i) {
    if (i < 8 || i == 15) return s.r[i];
    if (mode == Arm7::Fiq) return s.fiq[i - 8];
    if (i < 13) return s.r[i];
    switch (mode) {
        case Arm7::Supervisor: return s.svc[i - 13];
        case Arm7::Abort: return s.abt[i - 13];
        case Arm7::Irq: return s.irq[i - 13];
        case Arm7::Undefined: return s.und[i - 13];
        default: return s.r[i];
    }
}

// Whether ARM's architecture manual (ARM DDI 0100E, ARMv4T) calls the ARM instruction
// UNPREDICTABLE: mostly R15 where it may not go, or a base register that is also loaded or
// written back. Each emulator does something of its own there; the tests have
// NanoBoyAdvance's, so they are not run.
bool unpredictable(uint32_t op) {
    const uint32_t rn = op >> 16 & 15, rd = op >> 12 & 15, rs = op >> 8 & 15, rm = op & 15;
    const bool writeback = (op & (1u << 21)) || !(op & (1u << 24));
    switch (op >> 25 & 7) {
        case 0:
            if ((op & 0x0FC000F0) == 0x00000090)  // MUL, MLA
                return rn == 15 || rm == 15 || rs == 15 || ((op & (1u << 21)) && rd == 15) || rn == rm;  // Rd is 19-16
            if ((op & 0x0F8000F0) == 0x00800090)  // UMULL, UMLAL, SMULL, SMLAL
                return rn == 15 || rd == 15 || rm == 15 || rs == 15 || rn == rd || rn == rm || rd == rm;
            if ((op & 0x0FB00FF0) == 0x01000090)  // SWP, SWPB
                return rn == 15 || rd == 15 || rm == 15 || rn == rm || rn == rd;
            if ((op & 0x0E000090) == 0x00000090) {  // LDRH, STRH, LDRSB, LDRSH
                if (rd == 15 || (writeback && (rn == 15 || rn == rd))) return true;
                return !(op & (1u << 22)) && rm == 15;
            }
            if ((op & 0x0FBF0FFF) == 0x010F0000) return rd == 15;  // MRS
            if ((op & 0x01900000) != 0x01000000 && (op & 0x90) == 0x10)  // a shift by a register
                return rn == 15 || rd == 15 || rm == 15 || rs == 15;
            return false;
        case 2:
        case 3:  // LDR, STR
            if (writeback && (rn == 15 || (rn == rd && (op & (1u << 20))))) return true;
            return (op & (1u << 25)) && rm == 15;
        case 4:  // LDM, STM
            if (rn == 15 || (op & 0xFFFF) == 0) return true;
            if ((op & (1u << 21)) && (op & (1u << 20)) && (op >> rn & 1)) return true;
            return (op & (1u << 22)) && (op & (1u << 21));
        default: return false;
    }
}

// Whether an ARM instruction's condition passes: one whose condition fails does nothing,
// whatever it would have done, so it is run even when it is UNPREDICTABLE.
bool conditionPasses(uint32_t op, uint32_t cpsr) {
    const bool n = cpsr >> 31 & 1, z = cpsr >> 30 & 1, c = cpsr >> 29 & 1, v = cpsr >> 28 & 1;
    switch (op >> 28) {
        case 0: return z;
        case 1: return !z;
        case 2: return c;
        case 3: return !c;
        case 4: return n;
        case 5: return !n;
        case 6: return v;
        case 7: return !v;
        case 8: return c && !z;
        case 9: return !c || z;
        case 10: return n == v;
        case 11: return n != v;
        case 12: return !z && n == v;
        case 13: return z || n != v;
        default: return true;  // 15 (NV) is UNPREDICTABLE on ARMv4 too
    }
}

// An MSR that would change CPSR's T bit, which ARM's manual calls UNPREDICTABLE (MSR must
// not switch between ARM and Thumb). NanoBoyAdvance switches; plumemu keeps T as it was.
bool msrChangesThumb(const Test& t) {
    const uint32_t op = t.opcode;
    if ((op & 0x0DB0F000) != 0x0120F000 || !(op & (1u << 16))) return false;  // MSR CPSR, c field
    uint32_t value;
    if (op & (1u << 25)) {
        const uint32_t rot = (op >> 8 & 15) * 2, imm = op & 0xFF;
        value = rot ? (imm >> rot) | (imm << (32 - rot)) : imm;
    } else {
        value = expected(t.initial, t.initial.cpsr & 0x1F, op & 15);
    }
    return (t.initial.cpsr & 0x1F) != Arm7::User && ((value ^ t.initial.cpsr) & 0x20) != 0;
}

std::string runTest(TestBus& bus, const Test& t) {
    bus.list = &t.transactions;
    bus.writes.clear();
    Arm7 cpu;
    cpu.setBus(&bus);
    load(cpu, t.initial);
    cpu.setPipeline(t.initial.r[15], t.initial.pipeline[0], t.initial.pipeline[1], t.initial.access & 1);
    cpu.step(false);
    cpu.fillPipeline();

    std::string why;
    auto check = [&](const char* name, uint32_t got, uint32_t want) {
        if (got != want) {
            char b[64];
            std::snprintf(b, sizeof b, " %s=%08X not %08X", name, got, want);
            why += b;
        }
    };
    static const char* const kNames[16] = {"r0", "r1", "r2",  "r3",  "r4",  "r5", "r6", "r7",
                                           "r8", "r9", "r10", "r11", "r12", "sp", "lr", "pc"};
    const State& f = t.final;
    const uint32_t mode = f.cpsr & 0x1F;
    for (int i = 0; i < 15; ++i) check(kNames[i], cpu.reg(i), expected(f, mode, i));
    // NanoBoyAdvance keeps the low bits of a value written to R15 (they come back in the
    // tests' PC, 8 or 4 bytes on), where the ARM7TDMI drops them: only the fetch address counts.
    const uint32_t pcMask = (f.cpsr & 0x20) ? ~1u : ~3u;
    check("pc", cpu.reg(15) & pcMask, f.r[15] & pcMask);
    // MSR keeps the PSRs' reserved bits (27-8) in NanoBoyAdvance; ARM leaves them undefined
    // (software must write them unchanged), and plumemu keeps them at 0.
    constexpr uint32_t kPsrBits = 0xF00000FF;
    check("cpsr", cpu.cpsr() & kPsrBits, f.cpsr & kPsrBits);
    for (int i = 0; i < 5; ++i)
        if (mode == kSpsrModes[i]) check("spsr", cpu.spsr() & kPsrBits, f.spsr[i] & kPsrBits);
    check("pipe0", cpu.pipeline(0), f.pipeline[0]);
    check("pipe1", cpu.pipeline(1), f.pipeline[1]);
    std::vector<Transaction> want;
    for (const Transaction& x : t.transactions)
        if (x.kind == 2) want.push_back(x);
    if (want.size() != bus.writes.size()) {
        why += " " + std::to_string(bus.writes.size()) + " writes not " + std::to_string(want.size());
    } else {
        for (size_t i = 0; i < want.size(); ++i)
            if ((want[i].addr & ~(want[i].size - 1)) != (bus.writes[i].addr & ~(bus.writes[i].size - 1)) || want[i].size != bus.writes[i].size ||
                want[i].data != bus.writes[i].data) {
                char b[96];
                std::snprintf(b, sizeof b, " write %zu: %u@%08X=%08X not %u@%08X=%08X", i, bus.writes[i].size,
                              bus.writes[i].addr, bus.writes[i].data, want[i].size, want[i].addr, want[i].data);
                why += b;
                break;
            }
    }
    return why;
}

}  // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        std::fprintf(stderr, "usage: gba-single-step FOLDER [--only NAME] [--limit N] [--verbose [--verbose]]\n");
        return 2;
    }
    const std::filesystem::path folder = std::filesystem::u8path(argv[1]);
    long limit = -1;
    int verbose = 0;
    std::string only;
    for (int i = 2; i < argc; ++i) {
        if (!std::strcmp(argv[i], "--only") && i + 1 < argc) only = argv[++i];
        else
        if (!std::strcmp(argv[i], "--limit") && i + 1 < argc) limit = std::atol(argv[++i]);
        else if (!std::strcmp(argv[i], "--verbose")) ++verbose;
    }
    std::vector<std::filesystem::path> files;
    std::error_code ec;
    for (const auto& e : std::filesystem::directory_iterator(folder, ec))
        if (e.path().filename().string().size() > 9 &&
            e.path().filename().string().compare(e.path().filename().string().size() - 9, 9, ".json.bin") == 0)
            if (only.empty() || e.path().filename().string().find(only) != std::string::npos)
                files.push_back(e.path());
    std::sort(files.begin(), files.end());
    TestBus bus;
    long passed = 0, failed = 0, skipped = 0;
    for (const auto& path : files) {
        std::ifstream f(path, std::ios::binary);
        const std::vector<uint8_t> data((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
        Reader r(data);
        if (!r.ok(8) || r.u32() != 0xD33DBAE0) continue;
        const uint32_t count = r.u32();
        long fileFailed = 0, fileSkipped = 0, n = 0;
        Test t;
        for (uint32_t i = 0; i < count && (limit < 0 || n < limit) && readTest(r, t); ++i, ++n) {
            const bool thumb = t.initial.cpsr & 0x20;
            // Thumb's B with condition 1110 is UNDEFINED; NanoBoyAdvance branches.
            if (thumb ? (t.opcode & 0xFF00) == 0xDE00 : conditionPasses(t.opcode, t.initial.cpsr) && (unpredictable(t.opcode) || msrChangesThumb(t))) {
                ++skipped, ++fileSkipped;
                continue;
            }
            const std::string why = runTest(bus, t);
            if (why.empty()) {
                ++passed;
                continue;
            }
            ++failed;
            if (verbose && fileFailed < (verbose > 1 ? 100000 : 3)) std::printf("  %s #%u %08X:%s\n", path.filename().string().c_str(), i, t.opcode, why.c_str());
            ++fileFailed;
        }
        std::printf("%-40s %5ld of %5ld passed (%ld unpredictable, not run)\n", path.filename().string().c_str(),
                    n - fileFailed - fileSkipped, n - fileSkipped, fileSkipped);
    }
    std::printf("ARM7TDMI: %zu files, %ld passed, %ld failed, %ld not run\n", files.size(), passed, failed, skipped);
    return files.empty() || failed ? 1 : 0;
}
