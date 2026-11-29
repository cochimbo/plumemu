// The MOS 6502 as Atari's consoles have it: the 2600's 6507 (the same core with 13 address
// lines) and the 7800's SALLY. NMOS, with decimal mode and every unofficial instruction,
// making each read and write the real one makes (dummy ones too) through its bus, one
// cycle each, so that the bus can keep the rest of the machine in step.
#pragma once

#include <cstdint>

namespace plumatari {

class M6502Bus {
public:
    virtual ~M6502Bus() = default;
    // One cycle each.
    virtual uint8_t read(uint16_t address) = 0;
    virtual void write(uint16_t address, uint8_t value) = 0;
};

class M6502 {
public:
    enum Flag : uint8_t { C = 1, Z = 2, I = 4, D = 8, B = 0x10, U = 0x20, V = 0x40, N = 0x80 };

    struct State {
        uint16_t pc = 0;
        uint8_t a = 0, x = 0, y = 0, sp = 0xFD, p = I | U;
        bool jammed = false;  // a JAM (KIL) instruction stopped it until reset
        bool nmiPending = false, nmiLine = false, irqLine = false;
    };

    explicit M6502(M6502Bus& bus) : bus_(bus) {}

    // The reset sequence: three dummy stack reads and the vector at FFFC.
    void reset();
    // One instruction (or the interrupt that comes before it).
    void step();

    // The IRQ line (held), and the NMI line (its falling edge, as set true, is taken).
    void setIrq(bool on) { s_.irqLine = on; }
    void setNmi(bool on) {
        if (on && !s_.nmiLine) s_.nmiPending = true;
        s_.nmiLine = on;
    }

    State& state() { return s_; }
    const State& state() const { return s_; }

    template <class Ar>
    void serialize(Ar& ar) {
        ar(s_.pc, s_.a, s_.x, s_.y, s_.sp, s_.p, s_.jammed, s_.nmiPending, s_.nmiLine, s_.irqLine);
    }

private:
    enum class Mode : uint8_t { Imp, Acc, Imm, Zero, ZeroX, ZeroY, Abs, AbsX, AbsY, AbsXW, AbsYW, Ind, IndX, IndY, IndYW, Rel, Special, None };
    static const Mode kModes[256];

    uint8_t read(uint16_t a) { return bus_.read(a); }
    void write(uint16_t a, uint8_t v) { bus_.write(a, v); }
    uint8_t fetch() { return read(s_.pc++); }
    uint16_t fetch16() {
        const uint8_t lo = fetch();
        return static_cast<uint16_t>(lo | fetch() << 8);
    }
    void push(uint8_t v) { write(static_cast<uint16_t>(0x100 | s_.sp--), v); }
    uint8_t pop() { return read(static_cast<uint16_t>(0x100 | ++s_.sp)); }
    void setZN(uint8_t v) { s_.p = static_cast<uint8_t>((s_.p & ~(Z | N)) | (v ? 0 : Z) | (v & N)); }
    void flag(Flag f, bool on) { s_.p = static_cast<uint8_t>(on ? s_.p | f : s_.p & ~f); }
    uint16_t operand(Mode m);
    uint8_t value(Mode m, uint16_t address) { return m == Mode::Imm ? static_cast<uint8_t>(address) : read(address); }
    template <class F>
    void rmw(uint16_t address, F&& change) {
        const uint8_t v = read(address);
        write(address, v);
        write(address, change(v));
    }
    void execute(uint8_t op);
    void branch(uint16_t offset, bool taken);
    void interrupt(bool brk);
    void adc(uint8_t v);
    void sbc(uint8_t v);
    void compare(uint8_t reg, uint8_t v);
    uint8_t asl(uint8_t v);
    uint8_t lsr(uint8_t v);
    uint8_t rol(uint8_t v);
    uint8_t ror(uint8_t v);
    void storeHigh(uint8_t index, uint8_t reg);

    M6502Bus& bus_;
    State s_;
    uint16_t base_ = 0;  // an indexed address before its index
};

}  // namespace plumatari
