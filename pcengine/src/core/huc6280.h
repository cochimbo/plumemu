// The HuC6280: the PC Engine's processor. A 65C02 with an MMU that maps its 64 KB onto a
// 2 MB physical space in eight 8 KB pages (MPR0-7), two speeds (1.79 and 7.16 MHz), block
// transfer instructions, the T flag (ADC, AND, EOR and ORA work on the zero page byte at
// X instead of A), direct writes to the video chip (ST0-ST2), and on the same chip its
// timer and interrupt controller. The PSG is on the chip too; it is the bus's.
#pragma once

#include <cstdint>

namespace plumpce {

// What the processor reaches through its pins: physical addresses (21 bits, 0-0x1FFFFF).
// The timer and interrupt registers (0x1FEC00-0x1FEFFF, 0x1FF400-0x1FF7FF) are the
// processor's own and never reach the bus.
class HuC6280Bus {
public:
    virtual ~HuC6280Bus() = default;
    virtual uint8_t read(uint32_t address) = 0;
    virtual void write(uint32_t address, uint8_t value) = 0;
};

// Sacar canciones watches the processor through this: the calls it makes, the interrupts
// it takes and its returns from them.
class HuC6280Tracer {
public:
    virtual ~HuC6280Tracer() = default;
    // A JSR or BSR to `to`, with the registers as they were at the call.
    virtual void call(uint16_t to, uint8_t a, uint8_t x, uint8_t y) = 0;
    // An interrupt taken (by its vector), and an RTI.
    virtual void interrupt(uint16_t vector) = 0;
    virtual void returned() = 0;
};

class HuC6280 {
public:
    enum Flag : uint8_t { C = 0x01, Z = 0x02, I = 0x04, D = 0x08, B = 0x10, T = 0x20, V = 0x40, N = 0x80 };
    // The interrupt lines, as the controller's mask (0x1402) and status (0x1403) bits, at the I/O page's offsets.
    enum Irq : uint8_t { Irq2 = 0x01, Irq1 = 0x02, TimerIrq = 0x04 };

    // Master clocks (21.477 MHz) per processor cycle at each speed, and per timer tick.
    static constexpr int kFastClocks = 3;
    static constexpr int kSlowClocks = 12;
    static constexpr int kTimerClocks = 1024 * 3;

    // Everything the processor holds, plain data so that savestates copy it as it is.
    struct State {
        uint16_t pc = 0;
        uint8_t a = 0, x = 0, y = 0, s = 0, p = I;
        uint8_t mpr[8] = {};
        uint8_t fast = 0;          // CSH: 7.16 MHz; CSL (and after reset): 1.79 MHz
        uint8_t irqMask = 0;       // 0x1402: lines that may not interrupt
        uint8_t irqLines = 0;      // Irq1 and Irq2, as the chips outside hold them
        uint8_t timerPending = 0;  // TimerIrq until 0x1403 is written
        uint8_t timerReload = 0;   // 0x0C00 (of the I/O page): 7 bits
        uint8_t timerCounter = 0;
        uint8_t timerOn = 0;       // 0x0C01 bit 0
        uint8_t ioBuffer = 0;      // last byte through the internal registers
        uint8_t nmi = 0;
        int32_t timerClock = kTimerClocks;  // master clocks to the next tick
        uint64_t clock = 0;                 // master clocks since power on
    };

    // Savestates: every field, one by one (StateWriter or StateReader).
    template <class Ar>
    void serialize(Ar& ar) {
        State& s = st_;
        ar(s.pc, s.a, s.x, s.y, s.s, s.p, s.mpr, s.fast, s.irqMask, s.irqLines, s.timerPending, s.timerReload,
           s.timerCounter, s.timerOn, s.ioBuffer, s.nmi, s.timerClock, s.clock);
    }

    explicit HuC6280(HuC6280Bus& bus) : bus_(bus) {}

    // As the RESET pin: MPR7 to bank 0, slow speed, interrupts off, the timer stopped,
    // and PC from the vector at 0xFFFE.
    void reset();
    // One instruction (or the start of an interrupt); the master clocks it took.
    int step();
    // Runs whole instructions until at least `clocks` master clocks have passed; the
    // clocks it ran.
    int64_t run(int64_t clocks);

    // The VDC's line (Irq1) and the CD's (Irq2): held until the chip lets go.
    void setIrq(Irq line, bool on);
    void nmi() { st_.nmi = 1; }

    // The physical address a logical one is at with the current MPRs.
    uint32_t physical(uint16_t logical) const {
        return (static_cast<uint32_t>(st_.mpr[logical >> 13]) << 13) | (logical & 0x1FFF);
    }
    // Reads and writes at a logical address, as an instruction would (the debugger's and
    // the tests' way in).
    uint8_t read(uint16_t logical) { return readPhysical(physical(logical)); }
    void write(uint16_t logical, uint8_t value) { writePhysical(physical(logical), value); }

    State& state() { return st_; }
    const State& state() const { return st_; }
    void setTracer(HuC6280Tracer* tracer) { tracer_ = tracer; }
    // Only the interrupts run: out of them the processor waits, as if the game's own
    // program were stopped (Sacar canciones, with the sound program's interrupt alone).
    void setInterruptsOnly(bool on) { interruptsOnly_ = on; }
    // How many interrupts it is serving (taken and not yet returned from with RTI): not in a
    // savestate, so kept beside one that is loaded again.
    int interruptDepth() const { return depth_; }
    void setInterruptDepth(int depth) { depth_ = depth; }
    // Cycles of the last step (at whichever speed).
    int lastCycles() const { return cycles_; }

private:
    uint8_t readPhysical(uint32_t address);
    void writePhysical(uint32_t address, uint8_t value);
    uint8_t fetch() { return read(st_.pc++); }
    uint16_t fetch16() {
        const uint8_t lo = fetch();
        return static_cast<uint16_t>(lo | (fetch() << 8));
    }
    uint8_t zeroPage(uint8_t z) { return read(static_cast<uint16_t>(0x2000 | z)); }
    uint16_t zeroPage16(uint8_t z) {
        return static_cast<uint16_t>(zeroPage(z) | (zeroPage(static_cast<uint8_t>(z + 1)) << 8));
    }
    void push(uint8_t v) { write(static_cast<uint16_t>(0x2100 | st_.s--), v); }
    uint8_t pull() { return read(static_cast<uint16_t>(0x2100 | ++st_.s)); }

    // Effective addresses of the addressing modes.
    uint16_t addrZero() { return static_cast<uint16_t>(0x2000 | fetch()); }
    uint16_t addrZeroX() { return static_cast<uint16_t>(0x2000 | static_cast<uint8_t>(fetch() + st_.x)); }
    uint16_t addrZeroY() { return static_cast<uint16_t>(0x2000 | static_cast<uint8_t>(fetch() + st_.y)); }
    uint16_t addrAbs() { return fetch16(); }
    uint16_t addrAbsX() { return static_cast<uint16_t>(fetch16() + st_.x); }
    uint16_t addrAbsY() { return static_cast<uint16_t>(fetch16() + st_.y); }
    uint16_t addrIndX() { return zeroPage16(static_cast<uint8_t>(fetch() + st_.x)); }
    uint16_t addrIndY() { return static_cast<uint16_t>(zeroPage16(fetch()) + st_.y); }
    uint16_t addrInd() { return zeroPage16(fetch()); }
    // The address of the group's operand (ORA AND EOR ADC STA LDA CMP SBC) by the
    // opcode's low five bits.
    uint16_t groupAddress(uint8_t op);

    void setNZ(uint8_t v) { st_.p = static_cast<uint8_t>((st_.p & ~(N | Z)) | (v & N) | (v ? 0 : Z)); }
    void setFlag(uint8_t f, bool on) { st_.p = static_cast<uint8_t>(on ? (st_.p | f) : (st_.p & ~f)); }
    uint8_t adc(uint8_t a, uint8_t m);
    uint8_t sbc(uint8_t a, uint8_t m);
    void compare(uint8_t r, uint8_t m);
    void bit(uint8_t m);
    uint8_t shift(uint8_t op, uint8_t v);
    void branch(bool taken);
    // ORA, AND, EOR, ADC on A, or with T on the zero page byte at X.
    void accumulate(int kind, uint8_t m, bool t);
    void blockTransfer(uint8_t op);
    void interrupt(uint16_t vector);
    void execute(uint8_t op);
    void tickTimer(int clocks);

    HuC6280Bus& bus_;
    State st_;
    int cycles_ = 0;
    HuC6280Tracer* tracer_ = nullptr;
    bool interruptsOnly_ = false;
    int depth_ = 0;  // interrupts being served, for setInterruptsOnly()
};

}  // namespace plumpce
