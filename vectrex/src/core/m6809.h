// Motorola's MC6809, the Vectrex's processor (1.5 MHz): A and B (together D), X and Y, the
// two stacks U and S, the direct page DP and the flags CC; all its instructions with their
// cycles, and its three interrupts (IRQ, FIRQ, NMI), SWI, CWAI and SYNC.
#pragma once

#include <cstdint>

namespace plumvec {

class M6809Bus {
public:
    virtual ~M6809Bus() = default;
    virtual uint8_t read(uint16_t address) = 0;
    virtual void write(uint16_t address, uint8_t value) = 0;
};

class M6809 {
public:
    // The flags of CC.
    static constexpr uint8_t kC = 0x01, kV = 0x02, kZ = 0x04, kN = 0x08, kI = 0x10, kH = 0x20, kF = 0x40, kE = 0x80;

    explicit M6809(M6809Bus& bus) : bus_(bus) {}

    void reset();
    // One instruction (or an interrupt taken, or a cycle of waiting): its cycles.
    int step();
    // The interrupt lines, as they are now (IRQ and FIRQ by level, NMI by its edge).
    void setIrq(bool on) { irq_ = on; }
    void setFirq(bool on) { firq_ = on; }
    void nmi() { nmiPending_ = true; }
    // Waiting (CWAI or SYNC) for an interrupt.
    bool waiting() const { return cwai_ || sync_; }

    uint16_t pc = 0, x = 0, y = 0, u = 0, s = 0;
    uint8_t a = 0, b = 0, dp = 0, cc = 0;
    uint16_t d() const { return static_cast<uint16_t>(a << 8 | b); }
    void setD(uint16_t v) {
        a = static_cast<uint8_t>(v >> 8);
        b = static_cast<uint8_t>(v);
    }

    template <class Ar>
    void state(Ar& ar) {
        ar(pc, x, y, u, s, a, b, dp, cc, irq_, firq_, nmiPending_, nmiArmed_, cwai_, sync_);
    }

private:
    uint8_t rd(uint16_t addr) { return bus_.read(addr); }
    void wr(uint16_t addr, uint8_t v) { bus_.write(addr, v); }
    uint16_t rd16(uint16_t addr) { return static_cast<uint16_t>(rd(addr) << 8 | rd(static_cast<uint16_t>(addr + 1))); }
    void wr16(uint16_t addr, uint16_t v) {
        wr(addr, static_cast<uint8_t>(v >> 8));
        wr(static_cast<uint16_t>(addr + 1), static_cast<uint8_t>(v));
    }
    uint8_t fetch() { return rd(pc++); }
    uint16_t fetch16() {
        const uint16_t v = rd16(pc);
        pc = static_cast<uint16_t>(pc + 2);
        return v;
    }
    void push8(uint16_t& sp, uint8_t v) { wr(--sp, v); }
    void push16(uint16_t& sp, uint16_t v) {
        push8(sp, static_cast<uint8_t>(v));
        push8(sp, static_cast<uint8_t>(v >> 8));
    }
    uint8_t pull8(uint16_t& sp) { return rd(sp++); }
    uint16_t pull16(uint16_t& sp) {
        const uint8_t hi = pull8(sp);
        return static_cast<uint16_t>(hi << 8 | pull8(sp));
    }
    int pushRegs(uint16_t& sp, uint16_t& other, uint8_t list);
    int pullRegs(uint16_t& sp, uint16_t& other, uint8_t list);
    void pushAll();
    int interrupt(uint16_t vector, bool all, uint8_t mask);

    // The effective addresses (with the indexed mode's extra cycles).
    uint16_t direct() { return static_cast<uint16_t>(dp << 8 | fetch()); }
    uint16_t indexed(int& cycles);
    uint16_t& indexReg(int r);

    void flagsNZ8(uint8_t v) { cc = static_cast<uint8_t>((cc & ~(kN | kZ)) | (v & 0x80 ? kN : 0) | (v ? 0 : kZ)); }
    void flagsNZ16(uint16_t v) { cc = static_cast<uint8_t>((cc & ~(kN | kZ)) | (v & 0x8000 ? kN : 0) | (v ? 0 : kZ)); }
    uint8_t add8(uint8_t l, uint8_t r, int carry);
    uint8_t sub8(uint8_t l, uint8_t r, int borrow);
    uint16_t add16(uint16_t l, uint16_t r);
    uint16_t sub16(uint16_t l, uint16_t r);
    // The read-modify-write ones (NEG ... CLR, opcodes x0-xF of rows 0, 4-7).
    uint8_t rmw(int op, uint8_t v);
    bool condition(int c) const;
    int page0(uint8_t op);
    int page2(uint8_t op);
    int page3(uint8_t op);
    uint16_t regValue(int code) const;
    void setReg(int code, uint16_t v);

    M6809Bus& bus_;
    bool irq_ = false, firq_ = false, nmiPending_ = false, nmiArmed_ = false;
    bool cwai_ = false, sync_ = false;
};

}  // namespace plumvec
