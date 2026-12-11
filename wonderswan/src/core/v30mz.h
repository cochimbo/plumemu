// The NEC V30MZ: the WonderSwan's processor, at 3.072 MHz. An 80186 in what it runs (the
// 8086's instructions plus PUSHA, POPA, BOUND, ENTER, LEAVE, PUSH and IMUL with immediates,
// shifts by an immediate, INS and OUTS), without the V30's own NEC instructions, and with
// its own timings: most simple instructions take one cycle.
#pragma once

#include <cstdint>

namespace plumws {

// What the processor reaches: 1 MB of memory (20-bit addresses) and 256 I/O ports (the
// WonderSwan decodes the low byte of the port's address).
class V30MZBus {
public:
    virtual ~V30MZBus() = default;
    virtual uint8_t read(uint32_t address) = 0;
    virtual void write(uint32_t address, uint8_t value) = 0;
    virtual uint8_t in(uint16_t port) = 0;
    virtual void out(uint16_t port, uint8_t value) = 0;
};

// Sacar canciones watches the processor through this: the calls it makes, the interrupts
// it takes and its returns from them.
class V30MZTracer {
public:
    virtual ~V30MZTracer() = default;
    // A CALL to `cs`:`ip` (`far` or near), with AL BL CL DL AH BH CH DH as they were.
    virtual void call(uint16_t cs, uint16_t ip, bool far, const uint8_t* regs) = 0;
    // An interrupt taken (hardware or INT), and an IRET.
    virtual void interrupt(uint8_t vector) = 0;
    virtual void returned() = 0;
};

class V30MZ {
public:
    // The registers, in the order the instructions number them.
    enum Reg16 { AX, CX, DX, BX, SP, BP, SI, DI };
    enum Seg { ES, CS, SS, DS };
    enum Flag : uint16_t {
        CF = 0x0001, PF = 0x0004, AF = 0x0010, ZF = 0x0040, SF = 0x0080,
        TF = 0x0100, IF = 0x0200, DF = 0x0400, OF = 0x0800
    };
    // The bits of the flags register that always read as 1.
    static constexpr uint16_t kFixedFlags = 0xF002;

    // Everything the processor holds, plain data so that savestates copy it as it is.
    struct State {
        uint16_t r[8] = {};
        uint16_t seg[4] = {};
        uint16_t ip = 0;
        uint16_t flags = kFixedFlags;
        uint8_t halted = 0;
        uint8_t irqLine = 0;    // the interrupt controller's line, held until it lets go
        uint8_t irqVector = 0;  // the vector it gives when the line is taken
        uint8_t nmi = 0;
        uint64_t cycles = 0;    // cycles since power on
    };

    // Savestates: every field, one by one (StateWriter or StateReader).
    template <class Ar>
    void serialize(Ar& ar) {
        State& s = st_;
        ar(s.r, s.seg, s.ip, s.flags, s.halted, s.irqLine, s.irqVector, s.nmi, s.cycles);
    }

    explicit V30MZ(V30MZBus& bus) : bus_(bus) {}

    // As the RESET pin: CS:IP at FFFF:0000, the other segments and the flags cleared.
    void reset();
    // One instruction (or the start of an interrupt, or a cycle halted); the cycles it took.
    // An instruction with REP runs one round each step, so interrupts get in between.
    int step();
    // Runs whole steps until at least `cycles` cycles have passed; the cycles it ran.
    int64_t run(int64_t cycles);

    // The interrupt controller's line and the vector it gives; taken when IF is set.
    void setIrq(bool on, uint8_t vector = 0) {
        st_.irqLine = on ? 1 : 0;
        st_.irqVector = vector;
    }
    void nmi() { st_.nmi = 1; }

    State& state() { return st_; }
    const State& state() const { return st_; }
    void setTracer(V30MZTracer* tracer) { tracer_ = tracer; }
    // Only the interrupts run: out of them the processor waits, as if the game's own
    // program were stopped (Sacar canciones, with the sound program's interrupt alone).
    void setInterruptsOnly(bool on) { interruptsOnly_ = on; }
    // How many interrupts it is serving (taken and not yet returned from with IRET): not in
    // a savestate, so kept beside one that is loaded again.
    int interruptDepth() const { return depth_; }
    void setInterruptDepth(int depth) { depth_ = depth; }

    // Memory at a segment and offset, as an instruction reaches it (the tests' way in).
    uint8_t read8(uint16_t seg, uint16_t off) { return bus_.read(((static_cast<uint32_t>(seg) << 4) + off) & 0xFFFFF); }
    uint16_t read16(uint16_t seg, uint16_t off) {
        return static_cast<uint16_t>(read8(seg, off) | (read8(seg, static_cast<uint16_t>(off + 1)) << 8));
    }
    void write8(uint16_t seg, uint16_t off, uint8_t v) { bus_.write(((static_cast<uint32_t>(seg) << 4) + off) & 0xFFFFF, v); }
    void write16(uint16_t seg, uint16_t off, uint16_t v) {
        write8(seg, off, static_cast<uint8_t>(v));
        write8(seg, static_cast<uint16_t>(off + 1), static_cast<uint8_t>(v >> 8));
    }

    // The Color's SoC (SPHINX) sets ZF on an unsigned multiply; the mono one (ASWAN) clears it.
    void setSphinx(bool on) { sphinx_ = on; }

private:
    bool sphinx_ = true;
    // The carry and overflow of the last 8x8 and 16x16 multiplies, which a division shows
    // (FluBBa's WSCpuTest). Not in savestates: only a division can show them.
    bool mul8Flags_ = false, mul16Flags_ = false;
    void divFlags(bool hidden) {
        setFlag(AF, false), setFlag(PF, false), setFlag(SF, false);
        setFlag(CF, hidden), setFlag(OF, hidden);
    }

    // The 8-bit registers: AL CL DL BL AH CH DH BH.
    uint8_t reg8(int n) const { return n < 4 ? static_cast<uint8_t>(st_.r[n]) : static_cast<uint8_t>(st_.r[n - 4] >> 8); }
    void setReg8(int n, uint8_t v) {
        uint16_t& r = st_.r[n & 3];
        r = n < 4 ? static_cast<uint16_t>((r & 0xFF00) | v) : static_cast<uint16_t>((r & 0x00FF) | (v << 8));
    }

    uint8_t fetch() { return read8(st_.seg[CS], st_.ip++); }
    uint16_t fetch16() {
        const uint8_t lo = fetch();
        return static_cast<uint16_t>(lo | (fetch() << 8));
    }
    void push(uint16_t v) {
        st_.r[SP] = static_cast<uint16_t>(st_.r[SP] - 2);
        write16(st_.seg[SS], st_.r[SP], v);
    }
    uint16_t pop() {
        const uint16_t v = read16(st_.seg[SS], st_.r[SP]);
        st_.r[SP] = static_cast<uint16_t>(st_.r[SP] + 2);
        return v;
    }

    // The ModRM byte of the instruction being run: its register field, and its operand
    // (a register, or memory at seg:offset).
    struct ModRM {
        int mod, reg, rm;
        uint16_t seg, off;
    };
    ModRM modrm();
    uint8_t getRM8(const ModRM& m);
    uint16_t getRM16(const ModRM& m);
    void setRM8(const ModRM& m, uint8_t v);
    void setRM16(const ModRM& m, uint16_t v);
    // The data segment, or the one a prefix chose.
    uint16_t dataSeg() const { return st_.seg[prefixSeg_ >= 0 ? prefixSeg_ : DS]; }

    bool flag(uint16_t f) const { return (st_.flags & f) != 0; }
    void setFlag(uint16_t f, bool on) { st_.flags = static_cast<uint16_t>(on ? (st_.flags | f) : (st_.flags & ~f)); }
    void setSZP8(uint8_t v);
    void setSZP16(uint16_t v);
    // ADD OR ADC SBB AND SUB XOR CMP (by `kind`, 0-7), with the flags.
    uint8_t alu8(int kind, uint8_t a, uint8_t b);
    uint16_t alu16(int kind, uint16_t a, uint16_t b);
    uint8_t inc8(uint8_t v, int d);
    uint16_t inc16(uint16_t v, int d);
    // ROL ROR RCL RCR SHL SHR (SHL) SAR (by `kind`), `count` times.
    uint8_t shift8(int kind, uint8_t v, int count);
    uint16_t shift16(int kind, uint16_t v, int count);
    bool condition(int cc) const;
    void interrupt(uint8_t vector);
    // One round of a string instruction (none if REP's count is already 0); with REP and
    // rounds left, IP goes back to the instruction's first prefix.
    void stringOp(uint8_t op);
    void group3(uint8_t op);
    void execute(uint8_t op);
    void setFlags(uint16_t v) { st_.flags = static_cast<uint16_t>((v & 0x0FD5) | kFixedFlags); }

    V30MZBus& bus_;
    State st_;
    int cycles_ = 0;
    // The instruction being run: its prefixes and where it started (REP goes back there).
    int prefixSeg_ = -1;
    int rep_ = 0;  // 0, 0xF2 (REPNE) or 0xF3 (REP / REPE)
    uint16_t start_ = 0;
    bool interruptsHeld_ = false;  // after MOV SS / POP SS / STI, none for one instruction
    V30MZTracer* tracer_ = nullptr;
    bool interruptsOnly_ = false;
    int depth_ = 0;  // interrupts being served, for setInterruptsOnly()
    void traceCall(bool far) {
        if (!tracer_) return;
        const uint8_t regs[8] = {reg8(0), reg8(3), reg8(1), reg8(2), reg8(4), reg8(7), reg8(5), reg8(6)};
        tracer_->call(st_.seg[CS], st_.ip, far, regs);
    }
};

}  // namespace plumws
